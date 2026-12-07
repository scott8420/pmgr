#include "PrintersPage.hpp"
#include "Cups.hpp"
#include "RulerPdf.hpp"

#include <giomm/file.h>
#include <glibmm/datetime.h>
#include <glibmm/fileutils.h>
#include <glibmm/miscutils.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/filedialog.h>
#include <gtkmm/window.h>
#include <unistd.h>

#include <gtkmm/grid.h>
#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <gtkmm/separator.h>

namespace pmgr {

namespace {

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

    // ── s003: the ruler test ─────────────────────────────────────────────────
    m_cards.append(*ruler_card(*p));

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
    });
    bl->signal_toggled().connect([this, bl] { if (bl->get_sensitive()) m_ruler_borderless = bl->get_active(); });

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

void PrintersPage::on_print_ruler() {
    const auto* p = current();
    if (!p || m_ruler_sheet >= p->media.size()) return;
    const auto req = ruler_request(*p);
    std::string path;
    try {
        const int fd = Glib::file_open_tmp(path, "pmgr-ruler-XXXXXX.pdf");
        ::close(fd);
    } catch (const Glib::Error& e) {
        m_ruler_said->set_text(std::string("Could not make a temporary file: ") + e.what());
        return;
    }
    if (auto err = ruler::write_pdf(core::ruler_layout(req), path); !err.empty()) {
        m_ruler_said->set_text("Could not draw the ruler: " + err);
        return;
    }
    std::string err;
    const int job = cups::print_file(p->name, path, "pmgr ruler test",
                                     core::job_options(req.sheet, req.borderless), err);
    std::remove(path.c_str());   // CUPS has its own copy once the job is queued
    if (job == 0) {
        m_ruler_said->set_text("CUPS refused the job: " + err);
        return;
    }
    const auto L = core::ruler_layout(req);
    m_ruler_said->set_text("Sent as job " + std::to_string(job) + " to " + p->name + ", " + req.sheet.label +
                           (req.borderless ? " borderless" : "") + ". Measure: top line " +
                           std::to_string(L.inches_h) + " in, left line " + std::to_string(L.inches_v) +
                           " in, bottom line " + std::to_string(L.mm_h) + " mm.");
}

void PrintersPage::on_save_ruler() {
    const auto* p = current();
    if (!p || m_ruler_sheet >= p->media.size()) return;
    const auto req = ruler_request(*p);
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

}  // namespace pmgr
