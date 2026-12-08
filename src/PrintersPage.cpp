#include "PrintersPage.hpp"
#include "Cups.hpp"
#include "RulerPdf.hpp"
#include "CalibrationFile.hpp"
#include <glibmm/main.h>

#include <giomm/file.h>
#include <glibmm/datetime.h>
#include <glibmm/fileutils.h>
#include <glibmm/miscutils.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/entry.h>
#include <gtkmm/progressbar.h>
#include <gtkmm/expander.h>
#include <gdkmm/clipboard.h>
#include <gtkmm/eventcontrollerfocus.h>
#include <gtkmm/filedialog.h>
#include <gtkmm/window.h>
#include <unistd.h>

#include <gtkmm/grid.h>
#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <gtkmm/separator.h>

namespace pmgr {

namespace {

// s014: the resolution the ruler prints at (the printer's default level), as
// the key its calibration is stored under.
std::string level_key(const core::PrinterFacts& p) {
    const auto* l = default_level(p);
    return l ? l->key : std::string{};
}
// s020: printed on every ruler sheet, so a printout says how it was made.
std::vector<std::string> ruler_stamp(const core::PrinterFacts& p, const core::Calibration* cal) {
    const auto* l = default_level(p);
    const std::string res = l ? core::level_label(*l) : std::string("the queue's default resolution");
    if (!cal) return {"This sheet: " + res + ", calibration OFF. Measure this one for Save."};
    auto axis = [](double s, double measured, double to) {
        char f[32];
        std::snprintf(f, sizeof f, "x%.6f", 1 / s);
        std::string out = f;
        if (measured > 0 && to > 0) out += " (" + core::exact(to) + " / " + core::exact_mm(measured) + ")";
        return out;
    };
    return {"This sheet: " + res + ", calibration ON: " + axis(cal->sx, cal->measured_across_mm, cal->measured_across_to_mm) +
                " across,",
            axis(cal->sy, cal->measured_down_mm, cal->measured_down_to_mm) +
                " down. It should measure true; it is a check, not for Save."};
}
std::string level_words(const core::PrinterFacts& p) {
    const auto* l = default_level(p);
    return l ? " at " + core::level_label(*l) : std::string{};
}

Gtk::Label* label(const std::string& text, std::initializer_list<const char*> classes = {}) {
    auto l = Gtk::make_managed<Gtk::Label>(text);
    l->set_xalign(0.0f);
    l->set_wrap(true);
    l->set_selectable(true);
    for (auto c : classes) l->add_css_class(c);
    return l;
}

Gtk::Box* card(const std::string& title) {
    auto c = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 6);
    c->add_css_class("card");
    c->set_margin_bottom(12);
    auto t = label(title, {"card-title"});
    t->set_selectable(false);
    c->append(*t);
    return c;
}

std::string join(const std::vector<std::string>& v, const char* sep = ", ") {
    std::string out;
    for (const auto& s : v) out += (out.empty() ? "" : sep) + s;
    return out.empty() ? "(not reported)" : out;
}

std::string margins_text(const std::vector<int>& v) {
    if (v.empty()) return "(not reported)";
    std::string out;
    for (int m : v) out += (out.empty() ? "" : ", ") + core::fmt_mm(m) + " (" + core::fmt_in(m) + ")";
    return out;
}

// A row in a two-column facts grid: dim key, value.
void fact(Gtk::Grid& g, int row, const std::string& key, const std::string& value) {
    auto k = label(key, {"dim"});
    k->set_selectable(false);
    k->set_valign(Gtk::Align::START);
    g.attach(*k, 0, row);
    auto v = label(value);
    v->set_hexpand(true);
    g.attach(*v, 1, row);
}

Gtk::Grid* facts_grid() {
    auto g = Gtk::make_managed<Gtk::Grid>();
    g->set_row_spacing(4);
    g->set_column_spacing(18);
    return g;
}

}  // namespace

PrintersPage::PrintersPage(std::string_view name)
    : widgets::Box(name, Gtk::Orientation::VERTICAL, 12),
      m_bar("printers.bar", Gtk::Orientation::HORIZONTAL, 8),
      m_picker("printers.picker"),
      m_refresh("printers.refresh"),
      m_status("printers.status"),
      m_scroll("printers.scroll"),
      m_cards("printers.cards", Gtk::Orientation::VERTICAL, 0) {
    set_margin(18);
    // s050: a size saved (or typed) on Preview joins the test sheets' list
    signal_map().connect([this] {
        if (const auto* p = current(); p && rmedia_key(*p) != m_rmedia_key) paint();
    });

    m_names = Gtk::StringList::create({});
    m_picker.set_model(m_names);
    m_picker.set_hexpand(true);
    m_picker.set_tooltip_text("The printer whose facts are shown");
    m_picker.property_selected().signal_changed().connect([this] {
        paint();
        if (on_changed) on_changed();
    });

    m_refresh.set_icon_name("view-refresh-symbolic");
    m_refresh.set_tooltip_text("Ask CUPS again");
    m_refresh.signal_clicked().connect([this] { refresh(); });

    m_bar.append(m_picker);
    m_bar.append(m_refresh);
    append(m_bar);

    m_status.set_xalign(0.0f);
    m_status.add_css_class("dim");
    append(m_status);

    m_scroll.set_child(m_cards);
    m_scroll.set_vexpand(true);
    m_scroll.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    append(m_scroll);

    m_done.connect([this] { on_loaded(); });
    m_progress_ev.connect([this] {   // s044
        std::string t;
        {
            std::lock_guard lk(m_mu);
            t = m_progress;
        }
        m_status.set_text(t);
        if (m_wait_said) m_wait_said->set_text(t);
    });
    refresh();
}

PrintersPage::~PrintersPage() {
    m_wait_timer.disconnect();
    m_wait_pulse.disconnect();
    if (m_wait) { m_wait->destroy(); delete m_wait; m_wait = nullptr; }
    if (m_worker.joinable()) m_worker.join();
}

// s044: shown only if the search takes more than a moment (no flash on a
// quick answer); closes itself when the printers are in.
void PrintersPage::show_wait() {
    if (!m_busy || m_wait) return;
    auto* parent = dynamic_cast<Gtk::Window*>(get_root());
    m_wait = new Gtk::Window();
    m_wait->set_title("Looking for printers");
    m_wait->set_modal(true);
    m_wait->set_resizable(false);
    m_wait->set_deletable(false);
    if (parent) m_wait->set_transient_for(*parent);
    auto* box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 10);
    box->set_margin(24);
    auto* head = Gtk::make_managed<Gtk::Label>("Looking for printers\u2026");
    head->add_css_class("title-3");
    head->set_xalign(0.0f);
    box->append(*head);
    // Scott: "Use the busy bar" -- a pulsing bar, for as long as CUPS takes.
    auto* bar = Gtk::make_managed<Gtk::ProgressBar>();
    bar->set_pulse_step(0.08);
    box->append(*bar);
    m_wait_pulse = Glib::signal_timeout().connect([bar] { bar->pulse(); return true; }, 100);
    auto* line = Gtk::make_managed<Gtk::Label>(
        "pmgr is asking CUPS for your printers, including ones on the network. A network printer can take "
        "a few seconds to answer; pmgr isn't stuck.");
    line->set_wrap(true);
    line->set_max_width_chars(46);
    line->set_xalign(0.0f);
    box->append(*line);
    m_wait_said = Gtk::make_managed<Gtk::Label>(m_status.get_text());
    m_wait_said->add_css_class("dim-label");
    m_wait_said->set_xalign(0.0f);
    m_wait_said->set_ellipsize(Pango::EllipsizeMode::MIDDLE);
    box->append(*m_wait_said);
    m_wait->set_child(*box);
    m_wait->present();
}

void PrintersPage::close_wait() {
    m_wait_timer.disconnect();
    m_wait_pulse.disconnect();
    if (!m_wait) return;
    m_wait_said = nullptr;
    m_wait->destroy();
    delete m_wait;
    m_wait = nullptr;
}

void PrintersPage::refresh() {
    if (m_busy) return;
    m_busy = true;
    m_refresh.set_sensitive(false);
    m_status.set_text("Asking CUPS…");
    // s044: say so on the page too, and in a small window if it takes a while.
    m_forget_btn = nullptr;   // s052: its card goes
    while (auto* w = m_cards.get_first_child()) m_cards.remove(*w);
    paint_message("Looking for printers\u2026",
                  "pmgr is asking CUPS for your printers, including ones on the network.");
    m_wait_timer.disconnect();
    m_wait_timer = Glib::signal_timeout().connect([this] { show_wait(); return false; }, 400);
    if (m_worker.joinable()) m_worker.join();
    m_worker = std::thread([this] {
        auto r = cups::list_printers([this](const std::string& q, int i, int n) {
            {
                std::lock_guard lk(m_mu);
                m_progress = "Asking " + q + " (" + std::to_string(i) + " of " + std::to_string(n) + ")\u2026";
            }
            m_progress_ev.emit();
        });
        {
            std::lock_guard lk(m_mu);
            m_incoming = std::move(r.printers);
            m_incoming_error = std::move(r.error);
        }
        m_done.emit();
    });
}

void PrintersPage::on_loaded() {
    close_wait();   // s044
    std::string keep;
    if (auto* c = current()) keep = c->name;
    {
        std::lock_guard lk(m_mu);
        m_printers = std::move(m_incoming);
        m_error = std::move(m_incoming_error);
    }
    m_busy = false;
    m_refresh.set_sensitive(true);

    std::vector<Glib::ustring> names;
    guint pick = 0;
    for (guint i = 0; i < m_printers.size(); ++i) {
        const auto& p = m_printers[i];
        names.push_back(p.name + (p.is_default ? "  (default)" : ""));
        if (p.name == keep) pick = i;
    }
    m_names->splice(0, m_names->get_n_items(), names);
    m_status.set_text(m_printers.empty() ? "" :
                      std::to_string(m_printers.size()) + (m_printers.size() == 1 ? " printer" : " printers"));
    if (!m_printers.empty()) m_picker.set_selected(pick);
    paint();
    if (on_changed) on_changed();
}

bool PrintersPage::select(const std::string& queue) {
    for (guint i = 0; i < m_printers.size(); ++i)
        if (m_printers[i].name == queue) {
            if (m_picker.get_selected() != i) m_picker.set_selected(i);   // paints + on_changed
            return true;
        }
    return false;
}

const core::PrinterFacts* PrintersPage::current() const {
    const guint i = m_picker.get_selected();
    return i < m_printers.size() ? &m_printers[i] : nullptr;
}

void PrintersPage::paint_message(const std::string& heading, const std::string& line) {
    auto box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 8);
    box->set_valign(Gtk::Align::CENTER);
    box->set_vexpand(true);
    box->set_margin_top(48);
    auto img = Gtk::make_managed<Gtk::Image>();
    img->set_from_icon_name("pmgr-logo-symbolic");
    img->set_pixel_size(72);
    img->add_css_class("dim-label");
    box->append(*img);
    auto h = label(heading, {"hero-title"});
    h->set_xalign(0.5f);
    box->append(*h);
    auto l = label(line, {"hero-sub"});
    l->set_xalign(0.5f);
    l->set_justify(Gtk::Justification::CENTER);
    box->append(*l);
    m_cards.append(*box);
}

void PrintersPage::paint() {
    m_forget_btn = nullptr;   // s052: its card goes
    while (auto* w = m_cards.get_first_child()) m_cards.remove(*w);

    const auto* p = current();
    if (!p) {
        if (m_busy) return;
        if (!m_error.empty())
            paint_message("CUPS did not answer", m_error + "\nIs the CUPS service running?");
        else
            paint_message("No printers", "CUPS has no print queues. Add a printer in Settings, then refresh.");
        return;
    }

    // ── The printer ──────────────────────────────────────────────────────────
    {
        auto c = card(p->info.empty() ? p->name : p->info);
        auto g = facts_grid();
        int r = 0;
        fact(*g, r++, "Queue", p->name + (p->is_default ? " (the default printer)" : ""));
        fact(*g, r++, "Model", p->make_model.empty() ? "(not reported)" : p->make_model);
        std::string state = p->state.empty() ? "unknown" : p->state;
        if (!p->accepting) state += ", not accepting jobs";
        if (!p->state_message.empty()) state += " -- " + p->state_message;
        fact(*g, r++, "State", state);
        if (!p->location.empty()) fact(*g, r++, "Location", p->location);
        if (!p->uri.empty()) fact(*g, r++, "Device", p->uri);
        c->append(*g);
        m_cards.append(*c);
    }

    // ── Scaling: the reason pmgr exists ──────────────────────────────────────
    {
        auto c = card("Scaling");
        std::string head, line;
        const char* tone = "ok";
        if (p->scaling_off_by_default()) {
            head = "This queue prints at 100% by default.";
            line = "print-scaling-default is none. pmgr sends print-scaling=none on every job anyway.";
        } else if (p->can_turn_scaling_off()) {
            head = "This queue shrinks pages to fit unless told not to.";
            line = (p->scaling_default.empty() ? std::string("The queue sets no print-scaling default, so CUPS uses auto")
                                               : "print-scaling-default is " + p->scaling_default) +
                   ". pmgr sends print-scaling=none on every job, so its prints are not resized. "
                   "Other apps still are; to change the queue's default, run:\n"
                   "lpoptions -p " + p->name + " -o print-scaling=none";
            tone = "note";
        } else {
            head = "This queue does not offer print-scaling=none.";
            line = "Supported: " + join(p->scaling_supported) + ". The driver may resize pages; "
                   "the ruler test will show by how much.";
            tone = "stop";
        }
        auto h = label(head, {"heading", tone});
        c->append(*h);
        c->append(*label(line, {"card-sub"}));
        auto g = facts_grid();
        fact(*g, 0, "Supported", join(p->scaling_supported));
        c->append(*g);
        m_cards.append(*c);
    }

    // ── s011/s012: resolution, pmgr's default for this printer ─────────────
    {
        auto c = card("Resolution");
        const auto* def = default_level(*p);
        const core::Level* queue_def = core::find_level(*p, p->level_default);
        std::string head, line;
        const char* tone = "ok";
        if (p->levels.empty()) {
            head = "This queue offers no resolution or quality choice.";
            line = "pmgr sends none, so the queue's own setting applies.";
            tone = "note";
        } else {
            head = "pmgr prints on " + p->name + " at " + core::level_label(*def) + ".";
            line = std::string("This is pmgr's default for this printer; the Preview page can change it per job, and a "
                               "preset keeps its own. The queue itself is left alone") +
                   (queue_def ? " (it defaults to " + core::level_label(*queue_def) + ")." : ".");
        }
        auto* head_label = label(head, {"heading", tone});
        c->append(*head_label);
        c->append(*label(line, {"card-sub"}));
        if (p->levels.size() > 1) {
            std::vector<Glib::ustring> names;
            guint at = 0;
            for (guint i = 0; i < p->levels.size(); ++i) {
                const auto& l = p->levels[i];
                std::string n = core::level_label(l);
                if (&l == core::best_level(*p)) n += "  (best)";
                if (l.key == p->level_default) n += "  (queue default)";
                names.push_back(n);
                if (def && l.key == def->key) at = i;
            }
            auto pick = Gtk::make_managed<Gtk::DropDown>(Gtk::StringList::create(names));
            pick->set_selected(at);
            pick->set_halign(Gtk::Align::START);
            pick->set_margin_top(6);
            pick->set_tooltip_text("pmgr's default for this printer");
            const std::string queue = p->name;
            std::vector<std::string> keys, labels;
            for (const auto& l : p->levels) { keys.push_back(l.key); labels.push_back(core::level_label(l)); }
            pick->property_selected().signal_changed().connect([this, pick, queue, keys, labels, head_label] {
                const guint i = pick->get_selected();
                if (i >= keys.size()) return;
                head_label->set_text("pmgr prints on " + queue + " at " + labels[i] + ".");
                auto pref = printer_pref(queue);
                pref.level = keys[i];
                save_printer_pref(pref);
                refresh_calibration();          // s014: calibrations are per resolution
                if (on_changed) on_changed();   // Preview follows the new default
            });
            c->append(*pick);
        }
        auto g = facts_grid();
        g->set_margin_top(6);
        int r = 0;
        const int dpi = core::max_dpi(*p);
        fact(*g, r++, "Highest the queue reports", dpi ? std::to_string(dpi) + " dpi" : "--");
        fact(*g, r++, "Resolutions (IPP)", p->resolutions.empty() ? "--" : join(p->resolutions));
        fact(*g, r++, "Raster resolutions", p->raster_resolutions.empty() ? "--" : join(p->raster_resolutions));
        if (!p->device_resolutions.empty())
            fact(*g, r++, "The printer itself", join(p->device_resolutions) +
                                                    (p->device_resolution_default.empty() ? "" : " (default " + p->device_resolution_default + ")"));
        c->append(*g);
        m_cards.append(*c);
    }

    // ── s003: the ruler test ─────────────────────────────────────────────────
    m_cards.append(*ruler_card(*p));
    m_cards.append(*calibration_card(*p));   // s009
    m_cards.append(*registration_card(*p));  // s029
    refresh_calibration();

    // ── s040: paper source, pmgr's default for this printer ────────────────
    // Scott: "the printer panel sets default. The preview panel has it set to
    // default and more available on the dropdown". The queue is left alone.
    if (const auto sources = core::paper_sources(*p); !sources.empty()) {
        auto c = card("Paper source");
        const auto pref = printer_pref(p->name);
        std::string queue_def;
        if (!p->ppd_slot_default.empty())
            if (const auto* s = core::find_source(sources, p->ppd_slot_default)) queue_def = s->label;
        auto head_text = [name = p->name, queue_def](const core::PaperSource* s) {
            return s ? "pmgr feeds " + name + " from " + s->label + "."
                     : "pmgr sends no source: " + name + " feeds from the queue's default" +
                           (queue_def.empty() ? std::string(".") : " (" + queue_def + ").");
        };
        const core::PaperSource* now = core::find_source(sources, pref.source);
        auto* head_label = label(head_text(now), {"heading", "ok"});
        c->append(*head_label);
        c->append(*label("pmgr's default for this printer, used by every print and test sheet. Preview starts on it "
                         "and can pick another source for one job; a preset keeps its own. The queue itself is "
                         "left alone.",
                         {"card-sub"}));
        std::vector<Glib::ustring> names{"Queue default" + (queue_def.empty() ? std::string{} : " (" + queue_def + ")")};
        std::vector<std::string> keys{""};
        guint at = 0;
        for (const auto& s : sources) {
            if (s.key == pref.source) at = static_cast<guint>(keys.size());
            names.push_back(s.label);
            keys.push_back(s.key);
        }
        auto pick = Gtk::make_managed<Gtk::DropDown>(Gtk::StringList::create(names));
        pick->set_selected(at);
        pick->set_halign(Gtk::Align::START);
        pick->set_margin_top(6);
        pick->set_tooltip_text("pmgr's default paper source for this printer");
        pick->property_selected().signal_changed().connect([this, pick, queue = p->name, keys, sources, head_label, head_text] {
            const guint i = pick->get_selected();
            if (i >= keys.size()) return;
            auto pref = printer_pref(queue);
            pref.source = keys[i];
            save_printer_pref(pref);
            head_label->set_text(head_text(core::find_source(sources, keys[i])));
            if (on_changed) on_changed();   // Preview follows the new default
        });
        c->append(*pick);
        m_cards.append(*c);
    }

    // ── Margins and borderless ───────────────────────────────────────────────
    {
        auto c = card("Hardware margins");
        auto g = facts_grid();
        int r = 0;
        fact(*g, r++, "Borderless", p->borderless ? "Yes, on some sizes (see below)" : "No");
        fact(*g, r++, "Top", margins_text(p->margin_top));
        fact(*g, r++, "Bottom", margins_text(p->margin_bottom));
        fact(*g, r++, "Left", margins_text(p->margin_left));
        fact(*g, r++, "Right", margins_text(p->margin_right));
        c->append(*g);
        m_cards.append(*c);
    }

    // ── Sheet sizes ──────────────────────────────────────────────────────────
    {
        auto c = card("Sheet sizes");
        auto g = facts_grid();
        const char* heads[] = {"Size", "Sheet", "Printable area (bordered)", "Borderless"};
        for (int i = 0; i < 4; ++i) {
            auto h = label(heads[i], {"dim"});
            h->set_selectable(false);
            g->attach(*h, i, 0);
        }
        int r = 1;
        for (const auto& m : p->media) {
            const bool def = !p->media_default.empty() && m.pwg == p->media_default;
            g->attach(*label(m.label + (def ? " (default)" : "")), 0, r);
            g->attach(*label(core::fmt_size(m.w, m.h)), 1, r);
            auto area = label(core::fmt_size(m.printable_w(), m.printable_h()));
            area->set_tooltip_text("Margins: top " + core::fmt_mm(m.margins.top) + ", bottom " +
                                   core::fmt_mm(m.margins.bottom) + ", left " + core::fmt_mm(m.margins.left) +
                                   ", right " + core::fmt_mm(m.margins.right));
            g->attach(*area, 2, r);
            g->attach(*label(m.borderless ? "Yes" : "--"), 3, r);
            ++r;
        }
        if (p->media.empty()) g->attach(*label("(no sizes reported)"), 0, r);
        c->append(*g);
        m_cards.append(*c);
    }

    // ── Everything else the queue reports ────────────────────────────────────
    {
        auto c = card("Other capabilities");
        auto g = facts_grid();
        int r = 0;
        fact(*g, r++, "Colour", join(p->color_modes));
        fact(*g, r++, "Sides", join(p->sides));
        fact(*g, r++, "Resolution", join(p->resolutions));
        {
            std::vector<std::string> names;
            for (const auto& s : core::paper_sources(*p)) names.push_back(s.label);
            fact(*g, r++, "Paper sources", join(names));
        }
        fact(*g, r++, "Paper types", join(p->types));
        c->append(*g);
        m_cards.append(*c);
    }

    // ── s041: what pmgr read from the queue (Scott: "shouldn't the app do
    // these probes"), the lpoptions -l view and the rest, copyable.
    {
        std::string t = "Queue      " + p->name +
                        (p->temporary ? "  (a network printer CUPS set up on demand for pmgr)" : "") + "\n";
        t += "Device     " + (p->uri.empty() ? std::string("(not reported)") : p->uri) + "\n";
        t += "CUPS       " + (p->query_error.empty() ? std::to_string(p->ipp_count) + " printer attributes"
                                                    : "did not answer: " + p->query_error) + "\n";
        t += "Sizes      " + std::to_string(p->media.size()) + "\n";
        for (const auto& m : p->media)   // s047: what Preview's Borderless follows
            t += "  " + m.label + " " + core::mm2(m.w) + "x" + core::mm2(m.h) + " mm" +
                 (m.borderless ? "  borderless" + (m.borderless_pwg.empty() ? std::string{} : " (" + m.borderless_pwg + ")")
                               : std::string("  bordered only")) + "\n";
        t += "Custom     " + (p->takes_custom()
                                  ? core::mm2(p->custom_min_w) + "-" + core::mm2(p->custom_max_w) + " x " +
                                        core::mm2(p->custom_min_h) + "-" + core::mm2(p->custom_max_h) + " mm, " +
                                        (p->custom_ppd ? "from the PPD" : "from IPP") +
                                        (p->custom_borderless ? ", borderless listed" : ", no borderless custom")
                                  : std::string("none")) + "\n";
        t += "PPD        " + (p->has_ppd ? std::to_string(p->ppd_opts.size()) + " options (as lpoptions -l shows them):"
                                         : std::string("none")) + "\n";
        for (const auto& o : p->ppd_opts) {
            t += "  " + o.keyword + "/" + o.label + ":";
            for (const auto& ch : o.choices) t += " " + std::string(ch == o.def ? "*" : "") + ch;
            t += "\n";
        }
        auto x = Gtk::make_managed<Gtk::Expander>("Printer details (what pmgr read from CUPS)");
        x->add_css_class("card");
        auto box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 6);
        box->set_margin_top(6);
        auto* text = label(t, {"monospace"});
        text->set_wrap(true);
        box->append(*text);
        auto copy = Gtk::make_managed<Gtk::Button>("Copy");
        copy->set_halign(Gtk::Align::START);
        copy->set_tooltip_text("Copy these details, to paste into a message");
        copy->signal_clicked().connect([copy, t] { copy->get_clipboard()->set_text(t); });
        box->append(*copy);
        x->set_child(*box);
        m_cards.append(*x);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// s003 -- the ruler test. One click prints a sheet-sized PDF with an inch
// ruler across, one down, and a metric one along the bottom, sent with
// print-scaling=none. Measure the lines: the right length means nothing in
// the chain scales. (CONCEPT.md, "First test".)
Gtk::Widget* PrintersPage::ruler_card(const core::PrinterFacts& p) {
    auto c = card("Ruler test");
    c->append(*label("Prints rulers of known length at 100%. Measure them with a steel rule to see "
                     "whether anything between pmgr and the paper still scales the page.", {"card-sub"}));

    auto row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    row->set_margin_top(6);
    auto sheets = Gtk::StringList::create({});
    build_rmedia(p);   // s050: with the saved / last typed custom sizes
    guint def = 0;
    for (guint i = 0; i < m_rmedia.size(); ++i) {
        const auto& m = m_rmedia[i];
        sheets->append(m.custom ? (m.label.starts_with("Custom ") ? std::string("Custom") : m.label) + "  " + core::mm2(m.w) + " \u00d7 " + core::mm2(m.h) + " mm (" +
                                      core::in3(m.w) + " \u00d7 " + core::in3(m.h) + " in)"   // s051
                                : m.label + "  " + core::fmt_size(m.w, m.h));
        if (m.pwg == p.media_default) def = i;
    }
    if (m_ruler_for != p.name) {   // s046: as last left on this printer
        m_ruler_for = p.name;
        const auto pref = printer_pref(p.name);
        m_ruler_sheet = def;
        for (guint i = 0; i < m_rmedia.size(); ++i)
            if (!pref.ruler_sheet.empty() && m_rmedia[i].pwg == pref.ruler_sheet) m_ruler_sheet = i;
        m_ruler_borderless = pref.ruler_borderless;
    }
    if (m_ruler_sheet >= m_rmedia.size()) m_ruler_sheet = def;
    m_forget_btn = nullptr;
    auto pick = Gtk::make_managed<Gtk::DropDown>(sheets);
    pick->set_selected(m_ruler_sheet);
    pick->set_hexpand(true);
    pick->set_tooltip_text("The sheet to print the ruler on");
    auto bl = Gtk::make_managed<Gtk::CheckButton>("Borderless");
    std::vector<bool> borderless;   // a copy: the lambda outlives no card, but must not hold m_printers
    for (const auto& m : m_rmedia) borderless.push_back(m.borderless);
    auto sync_bl = [this, bl, borderless] {
        const bool can = m_ruler_sheet < borderless.size() && borderless[m_ruler_sheet];
        bl->set_sensitive(can);
        bl->set_active(can && m_ruler_borderless);
        bl->set_tooltip_text(can ? "Print to the edges (and test the borderless path)"
                                 : "This printer has no borderless mode for this sheet");
    };
    sync_bl();
    pick->property_selected().signal_changed().connect([this, pick, sync_bl] {
        m_ruler_sheet = pick->get_selected();
        sync_bl();
        if (m_forget_btn) {   // s052: only for a saved size
            const auto* now = current();
            bool saved = false;
            if (now && m_ruler_sheet < m_rmedia.size() && m_rmedia[m_ruler_sheet].custom)
                for (const auto& z : printer_pref(now->name).saved_sizes)
                    saved = saved || (z.w == m_rmedia[m_ruler_sheet].w && z.h == m_rmedia[m_ruler_sheet].h);
            m_forget_btn->set_visible(saved);
        }
        remember_ruler_sheet();   // s046
        refresh_calibration();
    });
    bl->signal_toggled().connect([this, bl] {
        if (bl->get_sensitive()) m_ruler_borderless = bl->get_active();
        remember_ruler_sheet();   // s046
        refresh_calibration();
    });

    auto print = Gtk::make_managed<Gtk::Button>("Print ruler");
    print->add_css_class("suggested-action");
    print->set_sensitive(!p.media.empty() && p.accepting);
    print->signal_clicked().connect([this] { on_print_ruler(); });
    auto save = Gtk::make_managed<Gtk::Button>("Save PDF…");
    save->set_tooltip_text("The same sheet as a PDF, to print by hand with lp -o print-scaling=none");
    save->set_sensitive(!p.media.empty());
    save->signal_clicked().connect([this] { on_save_ruler(); });

    row->append(*pick);
    row->append(*bl);
    row->append(*save);
    row->append(*print);
    c->append(*row);

    // s052 (Scott: "and why can't we add a custom page too"): type a size here,
    // name it and add it; it is the same saved list Preview's Sheet shows.
    if (p.takes_custom()) {
        const auto pref = printer_pref(p.name);
        auto crow = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
        crow->set_margin_top(6);
        auto cl = label("Custom size");
        cl->set_selectable(false);
        cl->set_wrap(false);
        auto we = Gtk::make_managed<Gtk::Entry>();
        auto he = Gtk::make_managed<Gtk::Entry>();
        for (auto* e : {we, he}) { e->set_width_chars(7); e->set_max_width_chars(8); }
        we->set_placeholder_text("width");
        he->set_placeholder_text("length");
        auto x = label("\u00d7");
        x->set_selectable(false);
        auto unit = Gtk::make_managed<Gtk::DropDown>(Gtk::StringList::create({"mm", "in"}));
        unit->set_selected(pref.custom_inches ? 1 : 0);
        unit->set_tooltip_text("Type the size in millimetres or inches");
        auto ne = Gtk::make_managed<Gtk::Entry>();
        ne->set_placeholder_text("name (optional)");
        ne->set_hexpand(true);
        auto add = Gtk::make_managed<Gtk::Button>("Add size");
        add->set_tooltip_text("Keep this size in " + p.name + "'s sheet lists (here and on Preview)");
        auto go = [this, queue = p.name, we, he, unit, ne] {
            const auto* now = current();
            if (!now || now->name != queue) return;
            add_test_size(*now, we->get_text().raw(), he->get_text().raw(), unit->get_selected() == 1, ne->get_text().raw());
        };
        add->signal_clicked().connect(go);
        ne->signal_activate().connect(go);
        he->signal_activate().connect(go);
        crow->append(*cl);
        crow->append(*we);
        crow->append(*x);
        crow->append(*he);
        crow->append(*unit);
        crow->append(*ne);
        crow->append(*add);
        const bool saved_pick = m_ruler_sheet < m_rmedia.size() && m_rmedia[m_ruler_sheet].custom &&
                                std::ranges::any_of(pref.saved_sizes, [&](const core::SavedSize& z) {
                                    return z.w == m_rmedia[m_ruler_sheet].w && z.h == m_rmedia[m_ruler_sheet].h;
                                });
        auto forget = Gtk::make_managed<Gtk::Button>("Forget this size");
        forget->set_tooltip_text("Take the picked saved size out of " + p.name + "'s sheet lists");
        forget->set_visible(saved_pick);
        forget->signal_clicked().connect([this, queue = p.name] {
            const auto* now = current();
            if (now && now->name == queue) forget_test_size(*now);
        });
        crow->append(*forget);
        m_forget_btn = forget;
        c->append(*crow);
        auto range = label(p.name + " takes custom sizes " +
                               core::mm2(p.custom_min_w) + "\u2013" + core::mm2(p.custom_max_w) + " \u00d7 " +
                               core::mm2(p.custom_min_h) + "\u2013" + core::mm2(p.custom_max_h) + " mm (" +
                               core::in3(p.custom_min_w) + "\u2013" + core::in3(p.custom_max_w) + " \u00d7 " +
                               core::in3(p.custom_min_h) + "\u2013" + core::in3(p.custom_max_h) + " in)." +
                               (m_custom_note.empty() ? std::string{} : " " + m_custom_note),
                           {"card-sub"});
        m_custom_note.clear();
        c->append(*range);
    }

    // s021: a diagnostic. If the printer's own PDF / PostScript renderer is
    // what shrinks the page, the raster sheet will measure true.
    auto how = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    how->set_margin_top(6);
    auto how_label = label("Send as");
    how_label->set_selectable(false);
    how_label->set_wrap(false);
    auto modes = Gtk::StringList::create({"PDF, the sheet's size (normal)",
                                          "PDF, the printable area's size (all inside the margins)",
                                          "Raster, rendered by pmgr at the resolution's dpi"});
    auto mode = Gtk::make_managed<Gtk::DropDown>(modes);
    mode->set_selected(m_ruler_mode);
    mode->set_hexpand(true);
    mode->set_tooltip_text("A test of where a shrink comes from. Each sheet says on it how it was sent.");
    mode->property_selected().signal_changed().connect([this, mode] { m_ruler_mode = mode->get_selected(); });
    how->append(*how_label);
    how->append(*mode);
    c->append(*how);

    m_ruler_said = label("", {"card-sub"});
    c->append(*m_ruler_said);
    // s008: the job's progress lives in one widget that outlives the card.
    if (auto* parent = dynamic_cast<Gtk::Box*>(m_ruler_status.get_parent())) parent->remove(m_ruler_status);
    c->append(m_ruler_status);
    return c;
}

core::RulerRequest PrintersPage::ruler_request(const core::PrinterFacts& p) const {
    core::RulerRequest r;
    r.sheet = m_rmedia.at(m_ruler_sheet);
    r.borderless = m_ruler_borderless && r.sheet.borderless;
    r.printer = p.info.empty() ? p.name : p.info;
    r.when = Glib::DateTime::create_now_local().format("%Y-%m-%d %H:%M");
    return r;
}

// s008: say "Sending..." first, then hand the job over on the next idle so
// that sentence is on screen; JobStatus then follows the job to the end.
void PrintersPage::on_print_ruler() {
    const auto* p = current();
    if (!p || m_ruler_sheet >= m_rmedia.size()) return;
    m_ruler_said->set_text("");
    m_ruler_status.sending("the ruler test to " + p->name);
    Glib::signal_idle().connect_once([this] { submit_ruler(); });
}

void PrintersPage::submit_ruler() {
    const auto* p = current();
    if (!p || m_ruler_sheet >= m_rmedia.size()) { m_ruler_status.fail("No printer picked."); return; }
    auto req = ruler_request(*p);
    const auto sheet = req.sheet;   // what the job asks for (media=...), in every mode
    // s009: corrected only when asked, to check a calibration.
    const auto cal = m_ruler_with_cal ? find_calibration(p->name, req.sheet.pwg, req.borderless, level_key(*p)) : std::nullopt;
    req.stamp = ruler_stamp(*p, cal ? &*cal : nullptr);
    const auto* lvl = default_level(*p);
    const int dx = lvl && lvl->dpi_x > 0 ? lvl->dpi_x : 600, dy = lvl && lvl->dpi_y > 0 ? lvl->dpi_y : dx;
    if (m_ruler_mode == 1 && !req.borderless) {
        // s021: the PDF page is the printable area itself, so nothing on it
        // reaches into the margins; CUPS places it on the sheet unscaled.
        req.sheet.w = sheet.printable_w();
        req.sheet.h = sheet.printable_h();
        req.sheet.margins = {};
        req.stamp.push_back("Sent as a PDF the printable area's size, " + core::fmt_mm(req.sheet.w) + " x " +
                            core::fmt_mm(req.sheet.h) + ", on " + sheet.label + ".");
    } else if (m_ruler_mode == 2) {
        req.stamp.push_back("Sent as raster rendered by pmgr, " + std::to_string(dx) + " x " + std::to_string(dy) +
                            " dpi: the printer only places dots.");
    } else {
        req.stamp.push_back("Sent as a PDF the sheet's size (normal).");
    }
    std::string path;
    try {
        const int fd = Glib::file_open_tmp(path, m_ruler_mode == 2 ? "pmgr-ruler-XXXXXX.pwg" : "pmgr-ruler-XXXXXX.pdf");
        ::close(fd);
    } catch (const Glib::Error& e) {
        m_ruler_status.fail(std::string("Not sent: could not make a temporary file (") + e.what() + ").");
        return;
    }
    const auto L = core::ruler_layout(req);
    const std::string werr = m_ruler_mode == 2 ? ruler::write_pwg(L, sheet.pwg, dx, dy, path, cal ? &*cal : nullptr)
                                               : ruler::write_pdf(L, path, cal ? &*cal : nullptr);
    if (const auto& err = werr; !err.empty()) {
        m_ruler_status.fail("Not sent: could not draw the ruler (" + err + ").");
        return;
    }
    std::string err;
    const auto src = default_source(*p);   // s040: test sheets feed as pmgr's default
    const int job = cups::print_file(p->name, path, "pmgr ruler test",
                                     core::job_options(sheet, req.borderless, default_level(*p),
                                                       src ? &*src : nullptr), err);
    std::remove(path.c_str());   // CUPS has its own copy once the job is queued
    if (job == 0) {
        m_ruler_status.fail("Not sent: " + p->name + " refused the job -- " + err + ".");
        return;
    }
    m_ruler_said->set_text("When it comes out, measure in mm: top line " + std::to_string(L.mm_h) + " mm, left line " +
                           std::to_string(L.mm_v) + " mm." +
                           (cal ? " It was printed with the calibration: right lengths mean it works." : ""));
    static const char* how_words[] = {"", ", printable-area PDF", ", raster"};
    m_ruler_status.track(p->name, job, "the ruler test, " + sheet.label + how_words[m_ruler_mode < 3 ? m_ruler_mode : 0] + (req.borderless ? " borderless" : "") +
                                           (cal ? ", calibrated" : ""));
}

void PrintersPage::on_save_ruler() {
    const auto* p = current();
    if (!p || m_ruler_sheet >= m_rmedia.size()) return;
    auto req = ruler_request(*p);
    req.stamp = ruler_stamp(*p, nullptr);
    auto dialog = Gtk::FileDialog::create();
    dialog->set_title("Save the ruler test as PDF");
    dialog->set_modal(true);
    dialog->set_initial_name("ruler-" + req.sheet.label + (req.borderless ? "-borderless" : "") + ".pdf");
    auto* win = dynamic_cast<Gtk::Window*>(get_root());
    if (!win) return;
    dialog->save(*win, [this, dialog, req](const Glib::RefPtr<Gio::AsyncResult>& result) {
        try {
            auto file = dialog->save_finish(result);
            if (!file || file->get_path().empty()) return;
            const auto err = ruler::write_pdf(core::ruler_layout(req), file->get_path());
            if (m_ruler_said)
                m_ruler_said->set_text(err.empty() ? "Saved " + file->get_path() + ". To print it by hand: lp -d " +
                                                         (current() ? current()->name : std::string("PRINTER")) +
                                                         " -o print-scaling=none \"" + file->get_path() + "\""
                                                   : "Could not save: " + err);
        } catch (const Glib::Error&) {
            // dismissed
        }
    });
}

// ─────────────────────────────────────────────────────────────────────────────
// s009 -- calibration. Scott: "the mm read 197 instead of the print of 200.
// this info needs to have an input so it can adjust the printing." Type what
// the steel rule said; pmgr keeps the correction per printer + sheet and
// applies it to every print there (core::Calibration has the model).

Gtk::Widget* PrintersPage::calibration_card(const core::PrinterFacts& p) {
    auto c = card("Calibration");
    c->append(*label("If the ruler came out short or long, type what you measured on a ruler printed without the "
                     "calibration, in millimetres to two decimals (199.75). "
                     "pmgr keeps the correction for this printer and sheet and applies it to every "
                     "print on them, Preview's included.", {"card-sub"}));
    m_cal_said = label("", {"heading"});
    m_cal_said->set_margin_top(4);
    c->append(*m_cal_said);

    auto g = Gtk::make_managed<Gtk::Grid>();
    g->set_row_spacing(6);
    g->set_column_spacing(12);
    g->set_margin_top(6);
    // s017: for each line, the mark measured to (a line's end can be hard to
    // read, or clipped by the printer) and what the steel rule said there.
    auto head = [&](int col, const char* text) {
        auto* h = label(text, {"dim"});
        h->set_selectable(false);
        g->attach(*h, col, 0);
    };
    head(1, "From 0 to the mark (mm)");
    head(2, "Measured (mm)");
    auto entry = [&](Gtk::Entry*& e, const char* hint, int chars) {
        e = Gtk::make_managed<Gtk::Entry>();
        e->set_placeholder_text(hint);
        e->set_width_chars(chars);
        e->signal_activate().connect([this] { on_save_calibration(); });
        e->signal_changed().connect([this] { update_cal_math(); });
    };
    auto row = [&](int r, Gtk::Label*& lab, Gtk::Entry*& to, Gtk::Entry*& measured, const char* hint) {
        lab = label("");
        lab->set_selectable(false);
        lab->set_hexpand(true);
        g->attach(*lab, 0, r);
        entry(to, "", 8);
        g->attach(*to, 1, r);
        entry(measured, hint, 12);
        g->attach(*measured, 2, r);
    };
    row(1, m_cal_across_label, m_cal_across_to, m_cal_across, "e.g. 199.75");
    row(2, m_cal_down_label, m_cal_down_to, m_cal_down, "e.g. 218.25");
    // s018: the division beside each line, as Scott writes it.
    head(3, "Correction (mark / measured)");
    for (auto [lab, r] : {std::pair{&m_cal_across_math, 1}, std::pair{&m_cal_down_math, 2}}) {
        *lab = label("");
        (*lab)->set_selectable(false);
        (*lab)->set_width_chars(24);
        (*lab)->set_xalign(0);
        g->attach(**lab, 3, r);
    }
    c->append(*g);

    auto buttons = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    buttons->set_margin_top(8);
    m_cal_check = Gtk::make_managed<Gtk::CheckButton>("Print the ruler with the calibration, to check it");
    m_ruler_with_cal = printer_pref(p.name).ruler_with_cal;   // s024: as Scott left it, per printer
    m_cal_check->set_active(m_ruler_with_cal);
    m_cal_check->set_hexpand(true);
    m_cal_check->set_tooltip_text("A check: with the box ticked the ruler prints corrected and should measure true. "
                                  "Type numbers only from a ruler printed with the box unticked.");
    m_cal_check->signal_toggled().connect([this, queue = p.name] {
        m_ruler_with_cal = m_cal_check->get_active();
        auto pref = printer_pref(queue);
        if (pref.ruler_with_cal != m_ruler_with_cal) {
            pref.ruler_with_cal = m_ruler_with_cal;
            save_printer_pref(pref);
        }
        refresh_calibration();
    });
    buttons->append(*m_cal_check);
    m_cal_reset = Gtk::make_managed<Gtk::Button>("Reset");
    m_cal_reset->set_tooltip_text("Forget the calibration for this printer and sheet");
    m_cal_reset->signal_clicked().connect([this] { on_reset_calibration(); });
    buttons->append(*m_cal_reset);
    auto save = Gtk::make_managed<Gtk::Button>("Save calibration");
    save->add_css_class("suggested-action");
    save->set_sensitive(!p.media.empty());
    save->signal_clicked().connect([this] { on_save_calibration(); });
    buttons->append(*save);
    c->append(*buttons);

    // s012: whether this printer's calibrations apply by default (Scott: "use
    // calibration on the printer tab too"). Preview can still turn it off per job.
    auto use = Gtk::make_managed<Gtk::CheckButton>("Use calibration on " + p.name + " by default");
    use->set_active(printer_pref(p.name).use_calibration);
    use->set_margin_top(4);
    use->set_tooltip_text("Off: prints go uncorrected unless Preview's Use calibration is ticked for the job. "
                          "The calibrations are kept.");
    const std::string queue = p.name;
    use->signal_toggled().connect([this, use, queue] {
        auto pref = printer_pref(queue);
        pref.use_calibration = use->get_active();
        save_printer_pref(pref);
        if (on_changed) on_changed();
    });
    c->append(*use);

    m_cal_result = label("", {"card-sub"});
    c->append(*m_cal_result);
    return c;
}

void PrintersPage::refresh_calibration() {
    const auto* p = current();
    if (!m_cal_said || !p || m_ruler_sheet >= m_rmedia.size()) return;
    const auto req = ruler_request(*p);
    const auto L = core::ruler_layout(req);
    m_cal_across_label->set_text("Top line, across (0 to " + std::to_string(L.mm_h) + " mm)");
    m_cal_down_label->set_text("Left line, down (0 to " + std::to_string(L.mm_v) + " mm)");
    m_cal_across_to->set_placeholder_text(std::to_string(L.mm_h));
    m_cal_down_to->set_placeholder_text(std::to_string(L.mm_v));

    const std::string where = p->name + ", " + req.sheet.label + (req.borderless ? " borderless" : "") + level_words(*p);
    const auto cal = find_calibration(p->name, req.sheet.pwg, req.borderless, level_key(*p));
    for (const char* t : {"ok", "note"}) m_cal_said->remove_css_class(t);
    if (cal) {
        std::string typed;
        if (cal->measured_across_mm > 0 || cal->measured_down_mm > 0) {
            // s018: each line as the division that gives its factor.
            auto line = [](const char* name, double measured, double to, int full) {
                const std::string t = core::exact(to > 0 ? to : double(full));
                if (measured <= 0) return std::string(name) + " not measured";
                const std::string m = core::exact_mm(measured);
                return std::string(name) + " " + m + " mm at the " + t + " mark (" + t + " / " + m + ")";
            };
            typed = " Last measured: " + line("across", cal->measured_across_mm, cal->measured_across_to_mm, L.mm_h) +
                    ", " + line("down", cal->measured_down_mm, cal->measured_down_to_mm, L.mm_v) + ".";
        }
        m_cal_said->set_text(where + ": calibrated. " + core::describe(*cal) + "." + typed);
        // s018: the saved numbers stay in the fields, exactly as typed.
        auto put = [](Gtk::Entry* e, double v) { e->set_text(v > 0 ? core::exact(v) : ""); };
        put(m_cal_across_to, cal->measured_across_mm > 0 ? cal->measured_across_to_mm : 0);
        auto put_mm = [](Gtk::Entry* e, double v) { e->set_text(v > 0 ? core::exact_mm(v) : ""); };
        put_mm(m_cal_across, cal->measured_across_mm);
        put(m_cal_down_to, cal->measured_down_mm > 0 ? cal->measured_down_to_mm : 0);
        put_mm(m_cal_down, cal->measured_down_mm);
        m_cal_said->add_css_class("ok");
    } else {
        // s014: say so when there is one for another resolution (or from before
        // resolutions were tracked), so a re-measure is not a surprise.
        const auto all = core::load_calibrations(calibration_file());
        std::string other;
        for (const auto& c : all)
            if (c.printer == p->name && c.media == req.sheet.pwg && c.borderless == req.borderless)
                other = c.level.empty() ? "an older one, from before pmgr kept one per resolution"
                                        : "one for " + c.level;
        m_cal_said->set_text(where + ": not calibrated (prints are sent at exactly 100%)." +
                             (other.empty() ? "" : " There is " + other + "; print the ruler and measure it again here."));
    }
    if (!cal)
        for (auto* e : {m_cal_across, m_cal_down, m_cal_across_to, m_cal_down_to}) e->set_text("");
    update_cal_math();
    m_cal_reset->set_sensitive(cal.has_value());
    m_cal_check->set_sensitive(cal.has_value());
    // s024: not unticked here (that would overwrite the saved choice); with no
    // calibration for this sheet the box is greyed and the ruler prints plain.
    refresh_registration();   // s029: same sheet
}

void PrintersPage::update_cal_math() {
    if (!m_cal_across_math || !m_cal_down_math) return;
    auto one = [](Gtk::Label* out, const char* name, Gtk::Entry* to_e, Gtk::Entry* m_e) {
        const auto m = core::parse_mm(std::string(m_e->get_text()));
        const std::string to_text = to_e->get_text().empty() ? std::string(to_e->get_placeholder_text())
                                                             : std::string(to_e->get_text());
        const auto to = core::parse_mm(to_text);
        if (!m || !to) { out->set_text(std::string(name) + ": not measured (x1.000000)"); return; }
        char f[32];
        std::snprintf(f, sizeof f, "%.6f", *to / *m);
        out->set_text(std::string(name) + ": " + core::exact(*to) + " / " + core::exact_mm(*m) + " = " + f);
    };
    one(m_cal_across_math, "width", m_cal_across_to, m_cal_across);
    one(m_cal_down_math, "height", m_cal_down_to, m_cal_down);
}

void PrintersPage::on_save_calibration() {
    const auto* p = current();
    if (!p || m_ruler_sheet >= m_rmedia.size() || !m_cal_result) return;
    const auto req = ruler_request(*p);
    const auto L = core::ruler_layout(req);
    m_cal_result->remove_css_class("stop");
    auto fail = [&](const std::string& why) {
        m_cal_result->set_text(why);
        m_cal_result->add_css_class("stop");
    };
    auto read = [&](Gtk::Entry* e, const char* what, std::optional<double>& out) -> bool {
        const std::string t = e->get_text();
        if (t.empty()) return true;
        out = core::parse_mm(t);
        if (!out) { fail(std::string("\"") + t + "\" is not a length in mm (" + what + "). Type it like 199.75."); return false; }
        return true;
    };
    std::optional<double> across, down, across_to, down_to;
    if (!read(m_cal_across, "top line", across) || !read(m_cal_down, "left line", down) ||
        !read(m_cal_across_to, "top line's mark", across_to) || !read(m_cal_down_to, "left line's mark", down_to))
        return;
    if (!across && !down) { fail("Type at least one measured line."); return; }
    // s017: the mark measured to; empty = the whole line. It must be on the line.
    const double ta = across_to.value_or(L.mm_h), td = down_to.value_or(L.mm_v);
    if (ta < 10 || ta > L.mm_h) { fail("The top line's mark must be between 10 and " + std::to_string(L.mm_h) + " mm."); return; }
    if (td < 10 || td > L.mm_v) { fail("The left line's mark must be between 10 and " + std::to_string(L.mm_v) + " mm."); return; }
    // A line left empty is not re-measured (its saved value is kept below).
    core::AxisMeasure a{ta * core::kPtPerMm, L.ruler_h_x, across.value_or(ta), {}};
    core::AxisMeasure d{td * core::kPtPerMm, L.ruler_v_y, down.value_or(td), {}};
    const double sw = core::hmm_to_pt(req.sheet.w), sh = core::hmm_to_pt(req.sheet.h);
    std::string err;
    auto cal = core::calibrate(p->name, req.sheet.pwg, req.borderless, sw, sh, a, d, err);
    cal.level = level_key(*p);   // s014: measured at the resolution the ruler printed at
    cal.measured_across_mm = across.value_or(0);   // s015: shown back as typed
    cal.measured_down_mm = down.value_or(0);
    cal.measured_across_to_mm = across ? ta : 0;
    cal.measured_down_to_mm = down ? td : 0;
    if (!err.empty()) { fail(err); return; }
    auto all = core::load_calibrations(calibration_file());
    const auto* had = core::calibrations_find(all, p->name, req.sheet.pwg, req.borderless, cal.level);
    // s019: the numbers are always read from a ruler printed WITHOUT the
    // calibration (Scott's mark / measured). Save never looks at the "print
    // with the calibration" box, so it cannot compound onto an old value,
    // and the box stays as Scott set it.
    // s017: a line left empty keeps what was saved for it, so re-measuring
    // only the height does not undo a width that already prints true.
    if (had) {
        if (!across) {
            cal.sx = had->sx;
            cal.measured_across_mm = had->measured_across_mm;
            cal.measured_across_to_mm = had->measured_across_to_mm;
        }
        if (!down) {
            cal.sy = had->sy;
            cal.measured_down_mm = had->measured_down_mm;
            cal.measured_down_to_mm = had->measured_down_to_mm;
        }
    }
    // s017: scale only. The offsets are always "about the centre of the
    // sheet", also when refining one saved with the old edge measurements.
    cal.ox = sw / 2 * (1 - cal.sx);
    cal.oy = sh / 2 * (1 - cal.sy);
    core::calibrations_put(all, cal);
    if (!core::save_calibrations(calibration_file(), all)) { fail("Could not write " + calibration_file() + "."); return; }
    // s018: the fields keep what was saved (Scott: "keep them").
    std::string what;
    if (across) what += "across " + core::exact_mm(*across) + " mm at the " + core::exact(ta) + " mark";
    if (down) what += std::string(across ? ", " : "") + "down " + core::exact_mm(*down) + " mm at the " + core::exact(td) + " mark";
    if (had && (!across || !down)) what += std::string("; ") + (across ? "down" : "across") + " kept as saved";
    m_cal_result->set_text("Saved (" + what + ", from a ruler printed without the calibration). Every print to "
                           "this printer and sheet is now corrected. A ruler printed with the box ticked should "
                           "measure true; those readings are a check, not new numbers for Save.");
    refresh_calibration();
    if (on_changed) on_changed();   // the Preview page shows the correction
}

void PrintersPage::on_reset_calibration() {
    const auto* p = current();
    if (!p || m_ruler_sheet >= m_rmedia.size() || !m_cal_result) return;
    const auto req = ruler_request(*p);
    auto all = core::load_calibrations(calibration_file());
    core::calibrations_remove(all, p->name, req.sheet.pwg, req.borderless, level_key(*p));
    core::save_calibrations(calibration_file(), all);
    m_cal_result->remove_css_class("stop");
    m_cal_result->set_text("Calibration removed: prints to this printer and sheet go at exactly 100% again.");
    refresh_calibration();
    if (on_changed) on_changed();
}

}  // namespace pmgr

// ─────────────────────────────────────────────────────────────────────────────
// s029 -- centring and back-up. Scott: "we might want to adds quires duplex
// calibrations in it too." Quire's method (core/Registration.hpp): print the
// sheet, crease it through the paper's centre, see where each crease crosses
// the scales, and type that side's move in signed mm (s038: no nudge arrows).

namespace pmgr {

Gtk::Widget* PrintersPage::registration_card(const core::PrinterFacts& p) {
    m_reg_duplex = prints_two_sided(p);   // s042
    const bool queue_two = core::can_duplex(p);
    std::vector<Gtk::Widget*> back_widgets;   // s042: greyed when the printer is one-sided
    {   // s037: the card comes back with the design and flip last picked for this printer
        const auto pref = printer_pref(p.name);
        m_reg_land = pref.reg_land;
        m_reg_edge = !pref.reg_edge.empty() ? pref.reg_edge : m_reg_land ? "short" : "long";
    }
    auto c = card("Centring and back-up");
    c->append(*label(std::string("Quire's method. Print the sheet (the Ruler test's sheet size), fold it in half through "
                                 "the paper's centre and read the number each crease crosses on the CENTRE gauges "
                                 "(mm, + right / + up). Type those as the side's Across and Down "
                                 "and print the corrected sheet to look again. The gauges near the edges show "
                                 "drift across the page. pmgr keeps the moves for this printer and sheet and applies them to every "
                                 "print with Use alignment offsets on (Preview).") +
                         " The back is kept for each flip edge, and so is whether it lands upside down.",
                     {"card-sub"}));

    auto row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 8);
    row->set_margin_top(6);
    {   // s042 (Scott: "maybe there is a duplex no duplex dropdown"): per
        // printer; a queue that lists no two-sided printing is fixed at No duplex.
        auto how = label("Printer");
        how->set_selectable(false);
        how->set_wrap(false);
        auto pick = Gtk::make_managed<Gtk::DropDown>(Gtk::StringList::create({"Duplex", "No duplex"}));
        pick->set_selected(m_reg_duplex ? 0 : 1);
        pick->set_sensitive(queue_two);
        pick->set_tooltip_text(queue_two ? "Duplex: the printer turns the sheet itself. No duplex: one-sided only "
                                           "(its queue lists two-sided, but the printer can't): the back is greyed "
                                           "here and Preview offers one-sided only."
                                         : "Its queue offers no two-sided printing.");
        pick->property_selected().signal_changed().connect([this, pick] {
            if (m_reg_set_duplex) m_reg_set_duplex(pick->get_selected() == 0);
        });
        row->append(*how);
        row->append(*pick);
    }
    // s032: Scott, "the test page is either for portrait or a landscape design.
    // both are valid but needs to be different from the start". Each design
    // keeps its own moves (and its own back per flip edge).
    {
        auto how = label("Design");
        how->set_selectable(false);
        how->set_wrap(false);
        auto designs = Gtk::make_managed<Gtk::DropDown>(Gtk::StringList::create({"Portrait", "Landscape"}));
        designs->set_selected(m_reg_land ? 1 : 0);
        designs->set_tooltip_text("The art the moves are for: portrait pages (usually flipped on the long edge) or "
                                  "landscape, as in book signatures (flipped on the short edge, heads line up). "
                                  "Preview uses the design that matches its Orientation.");
        designs->property_selected().signal_changed().connect([this, designs] {
            m_reg_land = designs->get_selected() == 1;
            m_reg_edge = m_reg_land ? "short" : "long";   // the usual flip for each; can still be changed
            if (m_reg_edges) {
                m_reg_syncing = true;
                m_reg_edges->set_selected(m_reg_edge == "short" ? 1 : 0);
                m_reg_syncing = false;
            }
            remember_reg_choice();   // s037
            refresh_registration();
        });
        row->append(*how);
        row->append(*designs);
    }
    m_reg_edges = nullptr;
    {
        auto how = label("Flip on");
        how->set_selectable(false);
        how->set_wrap(false);
        auto edges = Gtk::make_managed<Gtk::DropDown>(Gtk::StringList::create({"Long edge", "Short edge"}));
        edges->set_selected(m_reg_edge == "short" ? 1 : 0);
        edges->set_tooltip_text("How the sheet is turned for the back: the same choice as Preview's Sides. "
                                "The back's moves are kept for each.");
        edges->property_selected().signal_changed().connect([this, edges] {
            if (m_reg_syncing) return;
            m_reg_edge = edges->get_selected() == 1 ? "short" : "long";
            remember_reg_choice();   // s037
            refresh_registration();
        });
        m_reg_edges = edges;
        row->append(*how);
        row->append(*edges);
        back_widgets.push_back(how);
        back_widgets.push_back(edges);
    }
    auto spacer = Gtk::make_managed<Gtk::Box>();
    spacer->set_hexpand(true);
    row->append(*spacer);
    auto check = Gtk::make_managed<Gtk::Button>("Print corrected sheet");
    check->set_tooltip_text("The same sheet with the moves (and the calibration) applied: each side should now sit "
                            "on its creases. Never read moves off this one.");
    check->set_sensitive(!p.media.empty() && p.accepting);
    check->signal_clicked().connect([this] { on_print_registration(true); });
    auto print = Gtk::make_managed<Gtk::Button>("Print sheet");
    print->add_css_class("suggested-action");
    print->set_tooltip_text("Uncorrected (front and back when two-sided): the sheet to read the moves from");
    print->set_sensitive(!p.media.empty() && p.accepting);
    print->signal_clicked().connect([this] { on_print_registration(false); });
    row->append(*check);
    row->append(*print);
    c->append(*row);

    auto g = Gtk::make_managed<Gtk::Grid>();
    g->set_row_spacing(6);
    g->set_column_spacing(6);
    g->set_margin_top(8);
    const std::string card_media = m_ruler_sheet < m_rmedia.size() ? m_rmedia[m_ruler_sheet].pwg : std::string{};
    auto side_row = [&](int r, bool back, Gtk::Label*& title, Gtk::Label*& said) {
        title = label(back ? "Back: move image" : "Front: move image");
        title->set_selectable(false);
        title->set_wrap(false);
        title->set_margin_end(6);
        g->attach(*title, 0, r);
        // s030: the centre gauges' readings, typed (+ right / + up, mm, two decimals).
        int col = 1;
        for (int axis = 0; axis < 2; ++axis) {
            auto* e = Gtk::make_managed<Gtk::Entry>();
            e->set_width_chars(7);
            e->set_placeholder_text(axis == 0 ? "across" : "down");
            e->set_tooltip_text(axis == 0 ? "The number the width crease crosses on the ACROSS, centre gauge (mm, + right). Enter, Set or leaving the field saves."
                                          : "The number the height crease crosses on the DOWN, centre gauge (mm, + up). Enter, Set or leaving the field saves.");
            e->signal_activate().connect([this, back] { on_type_offset(back); });
            // s037: leaving the field saves too (it used to need Enter or Set,
            // so a reading typed and left was lost). Only for the printer and
            // sheet the card was built for, and only a change.
            auto focus = Gtk::EventControllerFocus::create();
            focus->signal_leave().connect([this, back, queue = p.name, media = card_media] {
                const auto* now = current();
                if (!now || now->name != queue || m_ruler_sheet >= m_rmedia.size() ||
                    m_rmedia[m_ruler_sheet].pwg != media)
                    return;
                auto* ea = m_reg_entry[back ? 1 : 0][0];
                auto* ed = m_reg_entry[back ? 1 : 0][1];
                if (!ea || !ed) return;
                const auto a = core::parse_signed_mm(ea->get_text().raw());
                const auto d = core::parse_signed_mm(ed->get_text().raw());
                if (!a || !d) return;   // half typed: Enter or Set says what's wrong
                const auto r = current_registration();
                const core::Design& des = r.design(m_reg_land);
                const core::SideShift& was = back ? des.back(m_reg_edge) : des.front;
                if (std::abs(was.dx_mm - *a) < 0.005 && std::abs(was.dy_mm - *d) < 0.005) return;
                on_type_offset(back);
            });
            e->add_controller(focus);
            m_reg_entry[back ? 1 : 0][axis] = e;
            g->attach(*e, col++, r);
        }
        auto* set = Gtk::make_managed<Gtk::Button>("Set");
        set->set_tooltip_text("Save the two readings as this side's move");
        set->signal_clicked().connect([this, back] { on_type_offset(back); });
        g->attach(*set, col++, r);
        // s038 (Scott: the arrows "add/sub to the totals in fields", not what
        // he expected): no nudge arrows. The signed fields are the move;
        // Reset sets this side back to 0.00 / 0.00.
        auto* reset = Gtk::make_managed<Gtk::Button>("Reset");
        reset->set_tooltip_text("Set this side's move back to 0.00 across, 0.00 down");
        reset->signal_clicked().connect([this, back] { on_jog(back, 0, 0, true); });
        g->attach(*reset, col++, r);
        said = label("");
        said->set_selectable(false);
        said->set_wrap(false);
        said->set_margin_start(8);
        said->set_visible(false);   // s030: the typed fields show the move; a long sentence here widened the window
        g->attach(*said, col, r);
    };
    {   // column heads for the typed readings
        auto* h1 = label("Across (mm, + right)", {"dim"});
        auto* h2 = label("Down (mm, + up)", {"dim"});
        for (auto* h : {h1, h2}) { h->set_selectable(false); h->set_wrap(false); }
        g->attach(*h1, 1, 0);
        g->attach(*h2, 2, 0);
    }
    Gtk::Label* front_title = nullptr;
    m_reg_entry[1][0] = m_reg_entry[1][1] = nullptr;
    side_row(1, false, front_title, m_reg_front);
    m_reg_back = nullptr;
    m_reg_back_title = nullptr;
    m_reg_turn = nullptr;
    {
        side_row(2, true, m_reg_back_title, m_reg_back);
        auto t = label("Back side lands");
        t->set_selectable(false);
        t->set_wrap(false);
        g->attach(*t, 0, 3);
        m_reg_turn = Gtk::make_managed<Gtk::DropDown>(
            Gtk::StringList::create({"Not checked", "Same way up", "Upside down (pmgr turns the back)"}));
        m_reg_turn->set_tooltip_text("Read the back of the uncorrected sheet: if its words read upside down, this "
                                     "flip turns the sheet the other way. pmgr then turns the back's art half a turn.");
        m_reg_turn->property_selected().signal_changed().connect([this] {
            if (!m_reg_syncing && m_reg_turn) on_back_turn(m_reg_turn->get_selected());
        });
        g->attach(*m_reg_turn, 1, 3, 4, 1);
        for (auto* e : {m_reg_entry[1][0], m_reg_entry[1][1]})
            if (e) back_widgets.push_back(e);
        for (int row_i : {2, 3})
            for (int col = 0; col < 6; ++col)
                if (auto* w = g->get_child_at(col, row_i))
                    if (std::ranges::find(back_widgets, w) == back_widgets.end()) back_widgets.push_back(w);
    }
    c->append(*g);
    {   // s038: the sign convention, once
        auto* hint = label("Type the signed reading in mm: + moves the image right / up, \u2212 left / down. "
                           "Enter, Set or leaving the field saves.", {"dim"});
        hint->set_selectable(false);
        hint->set_margin_top(4);
        c->append(*hint);
    }
    {   // s042: one-sided printers: the back is greyed, and why
        auto* why = label("", {"card-sub", "note"});
        const std::string name = p.name;
        auto apply = [this, back_widgets, why, name, queue_two](bool two) {
            m_reg_duplex = two;
            for (auto* w : back_widgets) {
                w->set_sensitive(two);
                if (dynamic_cast<Gtk::Entry*>(w)) w->set_opacity(two ? 1.0 : 0.5);   // the theme doesn't dim entries
            }
            why->set_visible(!two);
            why->set_text(queue_two ? name + " is set to No duplex, so there is no back side to align and Preview "
                                          "offers one-sided only."
                                    : name + " is not a duplex printer: its queue offers no two-sided printing, so "
                                             "there is no back side to align.");
        };
        apply(m_reg_duplex);
        c->append(*why);
        m_reg_set_duplex = [this, apply, name](bool two) {
            auto pref = printer_pref(name);
            pref.one_sided = !two;
            save_printer_pref(pref);
            apply(two);
            refresh_registration();
            if (on_changed) on_changed();   // Preview's Sides follows
        };
    }

    m_reg_said = label("", {"card-sub"});
    c->append(*m_reg_said);
    if (auto* parent = dynamic_cast<Gtk::Box*>(m_reg_status.get_parent())) parent->remove(m_reg_status);
    c->append(m_reg_status);
    refresh_registration();
    return c;
}

core::Registration PrintersPage::current_registration() const {
    core::Registration r;
    const auto* p = current();
    if (!p || m_ruler_sheet >= m_rmedia.size()) return r;
    r.printer = p->name;
    r.media = m_rmedia[m_ruler_sheet].pwg;
    if (auto saved = find_registration(r.printer, r.media)) r = *saved;
    return r;
}

void PrintersPage::refresh_registration() {
    const auto* p = current();
    if (!m_reg_front || !p || m_ruler_sheet >= m_rmedia.size()) return;
    const auto reg = current_registration();
    const core::Design& r = reg.design(m_reg_land);   // s032
    m_reg_front->set_text(core::describe(r.front));
    auto put = [](Gtk::Entry* e, double v) {
        if (!e) return;
        char b[32];
        std::snprintf(b, sizeof b, "%+.2f", v);
        e->set_text(v == 0 ? "0.00" : b);
    };
    put(m_reg_entry[0][0], r.front.dx_mm);
    put(m_reg_entry[0][1], r.front.dy_mm);
    put(m_reg_entry[1][0], r.back(m_reg_edge).dx_mm);
    put(m_reg_entry[1][1], r.back(m_reg_edge).dy_mm);
    if (m_reg_back) {
        m_reg_back_title->set_text(m_reg_edge == "short" ? "Back (short edge): move image" : "Back (long edge): move image");
        m_reg_back->set_text(core::describe(r.back(m_reg_edge)));
    }
    if (m_reg_turn) {
        m_reg_syncing = true;
        const auto t = r.turn(m_reg_edge);
        m_reg_turn->set_selected(t == core::BackTurn::Aligned ? 1 : t == core::BackTurn::Turned ? 2 : 0);
        m_reg_syncing = false;
    }
}

void PrintersPage::remember_ruler_sheet() {
    const auto* p = current();
    if (!p || m_ruler_sheet >= m_rmedia.size()) return;
    auto pref = printer_pref(p->name);
    if (pref.ruler_sheet == m_rmedia[m_ruler_sheet].pwg && pref.ruler_borderless == m_ruler_borderless) return;
    pref.ruler_sheet = m_rmedia[m_ruler_sheet].pwg;
    pref.ruler_borderless = m_ruler_borderless;
    save_printer_pref(pref);
}

void PrintersPage::remember_reg_choice() {
    const auto* p = current();
    if (!p) return;
    auto pref = printer_pref(p->name);
    pref.reg_land = m_reg_land;
    pref.reg_edge = m_reg_edge;
    save_printer_pref(pref);
}

void PrintersPage::save_registration(const core::Registration& r, const std::string& what) {
    auto all = core::load_registrations(registration_file());
    core::registrations_put(all, r);
    if (!core::save_registrations(registration_file(), all)) {
        if (m_reg_said) m_reg_said->set_text("Could not save to " + registration_file() + ".");
        return;
    }
    if (m_reg_said) m_reg_said->set_text(what);
    refresh_registration();
    if (on_changed) on_changed();
}

void PrintersPage::on_jog(bool back, double dx_mm, double dy_mm, bool centre) {
    const auto* p = current();
    if (!p || m_ruler_sheet >= m_rmedia.size()) return;
    auto r = current_registration();
    core::Design& d = r.design(m_reg_land);
    core::SideShift& s = back ? d.back(m_reg_edge) : d.front;
    if (centre) s = {};
    else core::jog(s, dx_mm, dy_mm);
    const std::string side = std::string(m_reg_land ? "Landscape " : "Portrait ") +
                             (back ? std::string("back (") + m_reg_edge + " edge)" : std::string("front"));
    save_registration(r, side + ": " + core::describe(s) + ", saved for " + p->name + ", " +
                             m_rmedia[m_ruler_sheet].label + ".");
}

void PrintersPage::on_type_offset(bool back) {
    const auto* p = current();
    if (!p || m_ruler_sheet >= m_rmedia.size()) return;
    auto* ea = m_reg_entry[back ? 1 : 0][0];
    auto* ed = m_reg_entry[back ? 1 : 0][1];
    if (!ea || !ed) return;
    const auto a = core::parse_signed_mm(ea->get_text().raw());
    const auto d = core::parse_signed_mm(ed->get_text().raw());
    if (!a || !d) {
        if (m_reg_said)
            m_reg_said->set_text("Type each reading in mm, + right / + up, e.g. 1.50 or -0.25 (0 for none).");
        return;
    }
    auto r = current_registration();
    core::Design& des = r.design(m_reg_land);
    core::SideShift& s = back ? des.back(m_reg_edge) : des.front;
    s = {*a, *d};
    const std::string side = std::string(m_reg_land ? "Landscape " : "Portrait ") +
                             (back ? std::string("back (") + m_reg_edge + " edge)" : std::string("front"));
    save_registration(r, side + ": " + core::describe(s) + ", saved for " + p->name + ", " +
                             m_rmedia[m_ruler_sheet].label + ".");
}

void PrintersPage::on_back_turn(guint pick) {
    const auto* p = current();
    if (!p || m_ruler_sheet >= m_rmedia.size()) return;
    auto r = current_registration();
    auto& d = r.design(m_reg_land);
    d.turn(m_reg_edge) = pick == 1 ? core::BackTurn::Aligned : pick == 2 ? core::BackTurn::Turned : core::BackTurn::Unknown;
    save_registration(r, std::string(m_reg_land ? "Landscape" : "Portrait") + " back (" + m_reg_edge + " edge) lands " +
                             core::turn_words(d.turn(m_reg_edge)) + ".");
}

void PrintersPage::on_print_registration(bool corrected) {
    const auto* p = current();
    if (!p || m_ruler_sheet >= m_rmedia.size()) return;
    if (m_reg_said) m_reg_said->set_text("");
    m_reg_status.sending(std::string(corrected ? "the corrected centring sheet" : "the centring sheet") + " to " + p->name);
    Glib::signal_idle().connect_once([this, corrected] { submit_registration(corrected); });
}

void PrintersPage::submit_registration(bool corrected) {
    const auto* p = current();
    if (!p || m_ruler_sheet >= m_rmedia.size()) { m_reg_status.fail("No printer picked."); return; }
    const auto& sheet = m_rmedia[m_ruler_sheet];
    const bool bl = m_ruler_borderless && sheet.borderless;
    const auto r = current_registration();
    const core::Design& des = r.design(m_reg_land);
    const std::string duplex = m_reg_duplex ? m_reg_edge : std::string{};
    const auto cal = corrected ? find_calibration(p->name, sheet.pwg, bl, level_key(*p)) : std::nullopt;

    const std::string when = Glib::DateTime::create_now_local().format("%Y-%m-%d %H:%M");
    std::vector<std::string> stamp = {(p->info.empty() ? p->name : p->info) + "  ·  " + sheet.label + "  ·  " + when,
                                      "Printed" + level_words(*p) + (duplex.empty() ? std::string{} : ", flip on " + duplex + " edge")};
    stamp.push_back(corrected ? "CORRECTED: front " + core::describe(des.front) +
                                    (duplex.empty() ? std::string{} : ", back " + core::describe(des.back(duplex))) +
                                    (cal ? ", calibrated" : "") + ". Check only."
                              : "UNCORRECTED: read the moves from this sheet.");
    const std::string edge = duplex.empty() ? std::string("long") : duplex;
    std::vector<core::RulerLayout> pages{core::registration_sheet(sheet, bl, false, stamp, m_reg_land, edge)};
    // s036: an uncorrected sheet carries no moves, but its back is still
    // turned by pmgr for a short-edge flip (see core::page_fix).
    const core::Registration* use = corrected ? &r : nullptr;
    std::vector<core::PageFix> fixes{core::page_fix(use, duplex, false, m_reg_land)};
    if (!duplex.empty()) {
        pages.push_back(core::registration_sheet(sheet, bl, true, stamp, m_reg_land, edge));
        fixes.push_back(core::page_fix(use, duplex, true, m_reg_land));
    }

    std::string path;
    try {
        const int fd = Glib::file_open_tmp(path, "pmgr-centring-XXXXXX.pdf");
        ::close(fd);
    } catch (const Glib::Error& e) {
        m_reg_status.fail(std::string("Not sent: could not make a temporary file (") + e.what() + ").");
        return;
    }
    if (const auto err = ruler::write_pages(pages, path, cal ? &*cal : nullptr, fixes); !err.empty()) {
        m_reg_status.fail("Not sent: could not draw the sheet (" + err + ").");
        std::remove(path.c_str());
        return;
    }
    const auto src = default_source(*p);   // s040
    auto options = core::job_options(sheet, bl, default_level(*p), src ? &*src : nullptr);
    if (m_reg_duplex) options.push_back(core::duplex_option(*p, duplex));   // s036: always long-edge
    std::string err;
    const int job = cups::print_file(p->name, path, corrected ? "pmgr centring check" : "pmgr centring sheet", options, err);
    std::remove(path.c_str());
    if (job == 0) {
        m_reg_status.fail("Not sent: " + p->name + " refused the job -- " + err + ".");
        return;
    }
    if (m_reg_said)
        m_reg_said->set_text(corrected ? "Each side should sit on its creases now. If one doesn't, move it and print again."
                                       : "Fold across the width and read ACROSS; fold across the height and read DOWN"
                                         " (the sheet says which way to move).");
    m_reg_status.track(p->name, job, std::string(corrected ? "the corrected centring sheet, " : "the centring sheet, ") +
                                         (m_reg_land ? "landscape design, " : "portrait design, ") +
                                         sheet.label + (duplex.empty() ? "" : ", two-sided (" + duplex + " edge)"));
}


// s050: the printer's sizes, then its saved custom sizes, then the size last
// typed on Preview. Rebuilt when any of those change (see the map handler).
std::string PrintersPage::rmedia_key(const core::PrinterFacts& p) const {
    const auto pref = printer_pref(p.name);
    std::string k = p.name + "|" + std::to_string(p.media.size()) + "|" + std::to_string(pref.custom_w) + "x" +
                    std::to_string(pref.custom_h);
    for (const auto& z : pref.saved_sizes) k += "|" + z.name + ":" + std::to_string(z.w) + "x" + std::to_string(z.h);
    return k;
}

void PrintersPage::build_rmedia(const core::PrinterFacts& p) {
    const auto pref = printer_pref(p.name);
    const std::string keep = m_ruler_sheet < m_rmedia.size() && m_ruler_for == p.name ? m_rmedia[m_ruler_sheet].pwg : std::string{};
    m_rmedia = core::test_sheets(p, pref.saved_sizes, pref.custom_w, pref.custom_h);
    m_rmedia_key = rmedia_key(p);
    if (!keep.empty())   // the same sheet stays picked when the list grows
        for (guint i = 0; i < m_rmedia.size(); ++i)
            if (m_rmedia[i].pwg == keep) m_ruler_sheet = i;
}

// s052: add a typed size to the printer's saved sizes (same list as
// Preview's), pick it for the ruler, and tell Preview. The repaint waits for
// idle: the button that asked is in the card it rebuilds.
void PrintersPage::add_test_size(const core::PrinterFacts& p, const std::string& w, const std::string& h, bool inches,
                                 std::string name) {
    int wh = core::parse_len_hmm(w, inches), hh = core::parse_len_hmm(h, inches);
    std::string why = wh <= 0 || hh <= 0 ? "Type the width and length first." : core::custom_misfit(p, wh, hh);
    auto pref = printer_pref(p.name);
    pref.custom_inches = inches;
    if (why.empty()) {
        if (wh > hh) std::swap(wh, hh);
        while (!name.empty() && name.back() == ' ') name.pop_back();
        if (name.empty())
            name = inches ? core::in3(wh) + " \u00d7 " + core::in3(hh) + " in" : core::mm2(wh) + " \u00d7 " + core::mm2(hh) + " mm";
        bool have = false;
        for (auto& z : pref.saved_sizes)
            if (z.w == wh && z.h == hh) { z.name = name; have = true; }   // same sheet: renamed
        if (!have) pref.saved_sizes.push_back({name, wh, hh});
        pref.ruler_sheet = core::make_custom(p, wh, hh).pwg;
        m_ruler_for.clear();   // the repaint picks it from ruler_sheet
        m_custom_note = "Added \u201C" + name + "\u201D.";
    } else {
        m_custom_note = why;
    }
    save_printer_pref(pref);
    Glib::signal_idle().connect_once([this] {
        const double at = m_scroll.get_vadjustment()->get_value();   // stay on the Ruler card
        paint();
        if (on_changed) on_changed();
        Glib::signal_idle().connect_once([this, at] { m_scroll.get_vadjustment()->set_value(at); });   // Preview's Sheet list too
    });
}

void PrintersPage::forget_test_size(const core::PrinterFacts& p) {
    if (m_ruler_sheet >= m_rmedia.size() || !m_rmedia[m_ruler_sheet].custom) return;
    const auto gone = m_rmedia[m_ruler_sheet];
    auto pref = printer_pref(p.name);
    std::string name = gone.label;
    for (const auto& z : pref.saved_sizes)
        if (z.w == gone.w && z.h == gone.h) name = z.name;
    std::erase_if(pref.saved_sizes, [&](const core::SavedSize& z) { return z.w == gone.w && z.h == gone.h; });
    save_printer_pref(pref);
    m_custom_note = "Forgot \u201C" + name + "\u201D.";
    Glib::signal_idle().connect_once([this] {
        const double at = m_scroll.get_vadjustment()->get_value();   // stay on the Ruler card
        paint();
        if (on_changed) on_changed();
        Glib::signal_idle().connect_once([this, at] { m_scroll.get_vadjustment()->set_value(at); });
    });
}

}  // namespace pmgr
