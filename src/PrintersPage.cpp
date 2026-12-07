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
        if (measured > 0 && to > 0) out += " (" + core::exact(to) + " / " + core::exact(measured) + ")";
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
    refresh();
}

PrintersPage::~PrintersPage() {
    if (m_worker.joinable()) m_worker.join();
}

void PrintersPage::refresh() {
    if (m_busy) return;
    m_busy = true;
    m_refresh.set_sensitive(false);
    m_status.set_text("Asking CUPS…");
    if (m_worker.joinable()) m_worker.join();
    m_worker = std::thread([this] {
        auto r = cups::list_printers();
        {
            std::lock_guard lk(m_mu);
            m_incoming = std::move(r.printers);
            m_incoming_error = std::move(r.error);
        }
        m_done.emit();
    });
}

void PrintersPage::on_loaded() {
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
    refresh_calibration();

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
        fact(*g, r++, "Paper sources", join(p->sources));
        fact(*g, r++, "Paper types", join(p->types));
        c->append(*g);
        m_cards.append(*c);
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
    guint def = 0;
    for (guint i = 0; i < p.media.size(); ++i) {
        sheets->append(p.media[i].label + "  " + core::fmt_size(p.media[i].w, p.media[i].h));
        if (p.media[i].pwg == p.media_default) def = i;
    }
    if (m_ruler_sheet >= p.media.size()) m_ruler_sheet = def;
    auto pick = Gtk::make_managed<Gtk::DropDown>(sheets);
    pick->set_selected(m_ruler_sheet);
    pick->set_hexpand(true);
    pick->set_tooltip_text("The sheet to print the ruler on");
    auto bl = Gtk::make_managed<Gtk::CheckButton>("Borderless");
    std::vector<bool> borderless;   // a copy: the lambda outlives no card, but must not hold m_printers
    for (const auto& m : p.media) borderless.push_back(m.borderless);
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
        refresh_calibration();
    });
    bl->signal_toggled().connect([this, bl] {
        if (bl->get_sensitive()) m_ruler_borderless = bl->get_active();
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

    m_ruler_said = label("", {"card-sub"});
    c->append(*m_ruler_said);
    // s008: the job's progress lives in one widget that outlives the card.
    if (auto* parent = dynamic_cast<Gtk::Box*>(m_ruler_status.get_parent())) parent->remove(m_ruler_status);
    c->append(m_ruler_status);
    return c;
}

core::RulerRequest PrintersPage::ruler_request(const core::PrinterFacts& p) const {
    core::RulerRequest r;
    r.sheet = p.media.at(m_ruler_sheet);
    r.borderless = m_ruler_borderless && r.sheet.borderless;
    r.printer = p.info.empty() ? p.name : p.info;
    r.when = Glib::DateTime::create_now_local().format("%Y-%m-%d %H:%M");
    return r;
}

// s008: say "Sending..." first, then hand the job over on the next idle so
// that sentence is on screen; JobStatus then follows the job to the end.
void PrintersPage::on_print_ruler() {
    const auto* p = current();
    if (!p || m_ruler_sheet >= p->media.size()) return;
    m_ruler_said->set_text("");
    m_ruler_status.sending("the ruler test to " + p->name);
    Glib::signal_idle().connect_once([this] { submit_ruler(); });
}

void PrintersPage::submit_ruler() {
    const auto* p = current();
    if (!p || m_ruler_sheet >= p->media.size()) { m_ruler_status.fail("No printer picked."); return; }
    auto req = ruler_request(*p);
    // s009: corrected only when asked, to check a calibration.
    const auto cal = m_ruler_with_cal ? find_calibration(p->name, req.sheet.pwg, req.borderless, level_key(*p)) : std::nullopt;
    req.stamp = ruler_stamp(*p, cal ? &*cal : nullptr);
    std::string path;
    try {
        const int fd = Glib::file_open_tmp(path, "pmgr-ruler-XXXXXX.pdf");
        ::close(fd);
    } catch (const Glib::Error& e) {
        m_ruler_status.fail(std::string("Not sent: could not make a temporary file (") + e.what() + ").");
        return;
    }
    const auto L = core::ruler_layout(req);
    if (auto err = ruler::write_pdf(L, path, cal ? &*cal : nullptr); !err.empty()) {
        m_ruler_status.fail("Not sent: could not draw the ruler (" + err + ").");
        return;
    }
    std::string err;
    const int job = cups::print_file(p->name, path, "pmgr ruler test",
                                     core::job_options(req.sheet, req.borderless, default_level(*p)), err);
    std::remove(path.c_str());   // CUPS has its own copy once the job is queued
    if (job == 0) {
        m_ruler_status.fail("Not sent: " + p->name + " refused the job -- " + err + ".");
        return;
    }
    m_ruler_said->set_text("When it comes out, measure in mm: top line " + std::to_string(L.mm_h) + " mm, left line " +
                           std::to_string(L.mm_v) + " mm." +
                           (cal ? " It was printed with the calibration: right lengths mean it works." : ""));
    m_ruler_status.track(p->name, job, "the ruler test, " + req.sheet.label + (req.borderless ? " borderless" : "") +
                                           (cal ? ", calibrated" : ""));
}

void PrintersPage::on_save_ruler() {
    const auto* p = current();
    if (!p || m_ruler_sheet >= p->media.size()) return;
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
    m_cal_check->set_active(m_ruler_with_cal);
    m_cal_check->set_hexpand(true);
    m_cal_check->set_tooltip_text("A check: with the box ticked the ruler prints corrected and should measure true. "
                                  "Type numbers only from a ruler printed with the box unticked.");
    m_cal_check->signal_toggled().connect([this] { m_ruler_with_cal = m_cal_check->get_active(); refresh_calibration(); });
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
    if (!m_cal_said || !p || m_ruler_sheet >= p->media.size()) return;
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
                const std::string m = core::exact(measured);
                return std::string(name) + " " + m + " mm at the " + t + " mark (" + t + " / " + m + ")";
            };
            typed = " Last measured: " + line("across", cal->measured_across_mm, cal->measured_across_to_mm, L.mm_h) +
                    ", " + line("down", cal->measured_down_mm, cal->measured_down_to_mm, L.mm_v) + ".";
        }
        m_cal_said->set_text(where + ": calibrated. " + core::describe(*cal) + "." + typed);
        // s018: the saved numbers stay in the fields, exactly as typed.
        auto put = [](Gtk::Entry* e, double v) { e->set_text(v > 0 ? core::exact(v) : ""); };
        put(m_cal_across_to, cal->measured_across_mm > 0 ? cal->measured_across_to_mm : 0);
        put(m_cal_across, cal->measured_across_mm);
        put(m_cal_down_to, cal->measured_down_mm > 0 ? cal->measured_down_to_mm : 0);
        put(m_cal_down, cal->measured_down_mm);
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
    if (!cal && m_cal_check->get_active()) m_cal_check->set_active(false);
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
        out->set_text(std::string(name) + ": " + core::exact(*to) + " / " + core::exact(*m) + " = " + f);
    };
    one(m_cal_across_math, "width", m_cal_across_to, m_cal_across);
    one(m_cal_down_math, "height", m_cal_down_to, m_cal_down);
}

void PrintersPage::on_save_calibration() {
    const auto* p = current();
    if (!p || m_ruler_sheet >= p->media.size() || !m_cal_result) return;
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
    if (across) what += "across " + core::exact(*across) + " mm at the " + core::exact(ta) + " mark";
    if (down) what += std::string(across ? ", " : "") + "down " + core::exact(*down) + " mm at the " + core::exact(td) + " mark";
    if (had && (!across || !down)) what += std::string("; ") + (across ? "down" : "across") + " kept as saved";
    m_cal_result->set_text("Saved (" + what + ", from a ruler printed without the calibration). Every print to "
                           "this printer and sheet is now corrected. A ruler printed with the box ticked should "
                           "measure true; those readings are a check, not new numbers for Save.");
    refresh_calibration();
    if (on_changed) on_changed();   // the Preview page shows the correction
}

void PrintersPage::on_reset_calibration() {
    const auto* p = current();
    if (!p || m_ruler_sheet >= p->media.size() || !m_cal_result) return;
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
