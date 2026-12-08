#include "PreviewPage.hpp"
#include <gtkmm/eventcontrollerfocus.h>
#include "CalibrationFile.hpp"
#include "Convert.hpp"
#include <glibmm/main.h>
#include "Cups.hpp"
#include "Log.hpp"
#include "core/Ruler.hpp"   // job_options, hmm_to_pt

#include <giomm/file.h>
#include <glibmm/fileutils.h>
#include <glibmm/miscutils.h>
#include <filesystem>
#include <gtkmm/filedialog.h>
#include <gtkmm/filefilter.h>
#include <gtkmm/label.h>
#include <gtkmm/window.h>
#include <giomm/liststore.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <unistd.h>

namespace pmgr {

namespace {

Gtk::Label* caption(const std::string& text) {
    auto l = Gtk::make_managed<Gtk::Label>(text);
    l->set_xalign(0.0f);
    l->add_css_class("dim");
    l->set_margin_top(10);
    return l;
}

std::string inches(double pt) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.3f", pt / 72.0);
    std::string s(buf);
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    if (s == "-0") s = "0";
    return s + " in";
}

}  // namespace

PreviewPage::PreviewPage(std::string_view name)
    : widgets::Box(name, Gtk::Orientation::HORIZONTAL, 0),
      m_side("preview.side", Gtk::Orientation::VERTICAL, 4),
      m_open("preview.open", "Open…"),
      m_recent("preview.recent"),
      m_clear("preview.clear", "Clear"),
      m_file("preview.file", "No file open"),
      m_printer("preview.printer"),
      m_preset("preview.preset"),
      m_preset_delete("preview.preset_delete"),
      m_preset_name("preview.preset_name"),
      m_preset_save("preview.preset_save", "Save"),
      m_sheet("preview.sheet"),
      m_borderless("preview.borderless", "Borderless"),
      m_orient("preview.orientation"),
      m_duplex("preview.duplex"),
      m_across("preview.across"),
      m_across_by("preview.across_by"),
      m_down("preview.down"),
      m_down_by("preview.down_by"),
      m_scale("preview.scale"),
      m_gaps("preview.gaps"),
      m_print("preview.print", "Print"),
      m_said("preview.said"),
      m_main("preview.main", Gtk::Orientation::VERTICAL, 6),
      m_view("preview.view"),
      m_nav("preview.nav", Gtk::Orientation::HORIZONTAL, 8),
      m_prev("preview.prev"),
      m_next("preview.next"),
      m_page_of("preview.page_of") {
    // ── The controls ─────────────────────────────────────────────────────────
    m_side.set_size_request(300, -1);
    m_side.set_hexpand(false);   // its rows expand inside it; that must not reach the page
    m_side.set_margin(18);
    m_side.set_margin_end(6);

    m_open.signal_clicked().connect([this] { choose_file(); });
    m_open.set_hexpand(true);
    m_clear.set_tooltip_text("Unload the file (the sheet, placement and preset stay)");
    m_clear.set_sensitive(false);
    m_clear.signal_clicked().connect([this] { clear(); });
    auto open_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    open_row->append(m_open);
    // s027: Scott, "we should have a recents menu". The same list as the main
    // menu's Open recent, one click from Open...
    m_recent.set_label("Recent");
    m_recent.set_always_show_arrow(true);
    m_recent.set_tooltip_text("Open recent");
    m_recent.set_sensitive(false);
    open_row->append(m_recent);
    open_row->append(m_clear);
    m_side.append(*open_row);
    m_file.set_xalign(0.0f);
    m_file.set_ellipsize(Pango::EllipsizeMode::MIDDLE);
    m_file.set_margin_top(4);
    m_side.append(m_file);

    // ── s006: presets ─────────────────────────────────────────────────────────
    m_side.append(*caption("Preset"));
    m_presets_file = (std::filesystem::path(Glib::get_user_config_dir()) / "pmgr" / "presets.json").string();
    m_presets = core::load_presets(m_presets_file);
    m_preset_names = Gtk::StringList::create({});
    m_preset.set_model(m_preset_names);
    m_preset.set_hexpand(true);
    m_preset.set_tooltip_text("Saved settings: printer, sheet, placement and scale");
    m_preset.property_selected().signal_changed().connect([this] {
        if (m_syncing) return;
        const guint i = m_preset.get_selected();
        if (i >= 1 && i <= m_presets.size()) apply_preset(m_presets[i - 1]);
        else if (i == 0) reset_to_defaults();   // s054
        m_preset_delete.set_sensitive(i >= 1 && i <= m_presets.size());
    });
    m_preset_delete.set_icon_name("user-trash-symbolic");
    m_preset_delete.set_tooltip_text("Delete this preset");
    m_preset_delete.signal_clicked().connect([this] { on_delete_preset(); });
    auto preset_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    preset_row->append(m_preset);
    preset_row->append(m_preset_delete);
    m_side.append(*preset_row);
    m_preset_name.set_placeholder_text("Name, e.g. Super B jacket stock");
    m_preset_name.set_hexpand(true);
    m_preset_name.signal_activate().connect([this] { on_save_preset(); });
    m_preset_save.set_tooltip_text("Save the settings below under this name");
    m_preset_save.signal_clicked().connect([this] { on_save_preset(); });
    auto save_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    save_row->set_margin_top(4);
    save_row->append(m_preset_name);
    save_row->append(m_preset_save);
    m_side.append(*save_row);
    rebuild_presets("");

    m_side.append(*caption("Printer"));
    m_printer.set_xalign(0.0f);
    m_printer.set_ellipsize(Pango::EllipsizeMode::END);
    m_side.append(m_printer);

    m_side.append(*caption("Sheet"));
    m_sheet_names = Gtk::StringList::create({});
    m_sheet.set_model(m_sheet_names);
    m_sheet.property_selected().signal_changed().connect([this] {
        if (m_syncing) return;
        sync_controls();
        remember_sheet();   // s046
        update();
    });
    m_side.append(m_sheet);
    {   // s043: Scott, "You allow a custom page setup"
        for (auto* e : {&m_custom_w, &m_custom_h}) {
            e->set_width_chars(7);
            e->set_max_width_chars(7);
            e->signal_activate().connect([this] { commit_custom(false); });
            auto focus = Gtk::EventControllerFocus::create();
            focus->signal_leave().connect([this] { commit_custom(true); });
            e->add_controller(focus);
        }
        m_custom_w.set_placeholder_text("width");
        m_custom_h.set_placeholder_text("length");
        m_custom_w.set_tooltip_text("The sheet's width (304.80 mm or 12 in). Enter or leaving the field sets it.");
        m_custom_h.set_tooltip_text("The sheet's length (457.20 mm or 18 in). Enter or leaving the field sets it.");
        auto* by = Gtk::make_managed<Gtk::Label>("\u00d7");
        m_custom_unit.set_model(Gtk::StringList::create({"mm", "in"}));
        m_custom_unit.set_tooltip_text("Type the custom size in millimetres or inches");
        m_custom_unit.property_selected().signal_changed().connect([this] {
            if (m_syncing) return;
            // the same sheet, said in the other unit
            if (m_custom_ok) {
                m_custom_w.set_text(custom_len(m_custom.w));
                m_custom_h.set_text(custom_len(m_custom.h));
            }
            if (!m_facts.name.empty()) {
                auto pref = printer_pref(m_facts.name);
                pref.custom_inches = custom_inches();
                save_printer_pref(pref);
            }
            commit_custom(true);
        });
        m_custom_row.append(m_custom_w);
        m_custom_row.append(*by);
        m_custom_row.append(m_custom_h);
        m_custom_row.append(m_custom_unit);
        m_custom_row.set_margin_top(6);
        m_custom_row.set_visible(false);
        m_side.append(m_custom_row);
        m_custom_said.set_xalign(0.0f);
        m_custom_said.set_wrap(true);
        m_custom_said.set_max_width_chars(36);
        m_custom_said.add_css_class("dim");
        m_custom_said.set_visible(false);
        m_side.append(m_custom_said);
        // s048: name and save the typed size; forget a saved one
        m_save_name.set_placeholder_text("name (optional)");
        m_save_name.set_width_chars(10);
        m_save_name.set_hexpand(true);
        m_save_name.set_tooltip_text("What to call this size in the Sheet list, e.g. Jacket stock. Blank: its size.");
        m_save_name.signal_activate().connect([this] { on_save_size(); });
        m_save_size.set_tooltip_text("Keep this size in this printer's Sheet list");
        m_save_size.signal_clicked().connect([this] { on_save_size(); });
        m_save_row.append(m_save_name);
        m_save_row.append(m_save_size);
        m_save_row.set_margin_top(4);
        m_save_row.set_visible(false);
        m_side.append(m_save_row);
        m_forget_size.set_halign(Gtk::Align::START);
        m_forget_size.set_margin_top(4);
        m_forget_size.set_tooltip_text("Take this saved size out of the Sheet list");
        m_forget_size.signal_clicked().connect([this] { on_forget_size(); });
        m_forget_size.set_visible(false);
        m_side.append(m_forget_size);
    }
    m_borderless.signal_toggled().connect([this] {
        if (m_syncing) return;
        remember_sheet();   // s046
        sync_controls();    // s049: the note follows the box
        update();
    });
    m_side.append(m_borderless);
    // s049: the reason shows under the box, not only on hover
    m_bl_note.set_wrap(true);
    m_bl_note.set_xalign(0);
    m_bl_note.set_max_width_chars(30);
    m_bl_note.add_css_class("dim-label");
    m_bl_note.add_css_class("caption");
    m_bl_note.set_visible(false);
    m_side.append(m_bl_note);
    m_area.set_wrap(true);
    m_area.set_xalign(0);
    m_area.set_max_width_chars(30);
    m_area.set_selectable(true);
    m_area.add_css_class("caption");
    m_area.set_tooltip_text("Make the art this size to print all of it with borders. Margins are the paper's edges as "
                            "the art sits on it (Landscape turns them with the art).");
    m_area.set_visible(false);
    m_side.append(m_area);

    // s025: Scott, "also landscape/portrait". pmgr turns the art onto the
    // sheet itself; the page sent stays portrait (no rotation for CUPS).
    m_side.append(*caption("Orientation"));
    m_orient.set_model(Gtk::StringList::create({"Portrait", "Landscape"}));
    m_orient.set_selected(0);
    m_orient.set_tooltip_text("Landscape turns the art a quarter turn onto the sheet: its top runs along the "
                              "paper's left edge. The page sent is still the sheet as fed, so nothing else turns or "
                              "refits it, and the calibration stays on the paper's own across and down.");
    m_orient.property_selected().signal_changed().connect([this] { if (!m_syncing) update(); });
    m_side.append(m_orient);

    // s028: two-sided. Scott wants Quire's duplex calibration in pmgr; first
    // the choice itself, sent with every job and kept in presets.
    m_duplex_caption = caption("Sides");
    m_side.append(*m_duplex_caption);
    m_duplex.set_model(Gtk::StringList::create({"One-sided", "Two-sided, flip on long edge",
                                                "Two-sided, flip on short edge"}));
    m_duplex.set_selected(0);
    m_duplex.set_tooltip_text("Which edge of the paper (as fed, portrait) the sheet turns over for the back. "
                              "Long edge: pages read like a book with portrait art. Short edge: like a calendar "
                              "with portrait art, or a book with landscape art.");
    m_duplex.property_selected().signal_changed().connect([this] {
        if (m_syncing) return;
        remember_sides();   // s037
        update();
    });
    m_side.append(m_duplex);

    // s040: where the paper feeds from.
    m_source_caption = caption("Paper source");
    m_side.append(*m_source_caption);
    m_source_names = Gtk::StringList::create({});
    m_feed.set_model(m_source_names);
    m_feed.set_tooltip_text("Where this job's paper feeds from. The first item is this printer's default, set on "
                              "the Printers page; pick another source for this job only. Presets keep their own.");
    m_feed.property_selected().signal_changed().connect([this] { if (!m_syncing) update(); });
    m_side.append(m_feed);

    // s011: quality. Scott: "shouldn't it be set in the manager app".
    m_side.append(*caption("Resolution"));
    m_quality.set_model(Gtk::StringList::create({}));
    m_quality.set_tooltip_text("Sent with the job. The default is the printer's (Printers page, Resolution).");
    m_quality.property_selected().signal_changed().connect([this] { if (!m_syncing) update(); });   // s014: and the calibration for it
    m_side.append(m_quality);

    auto spin = [](widgets::SpinButton& s, double lo, double hi, double step, int digits, double v) {
        s.set_adjustment(Gtk::Adjustment::create(v, lo, hi, step, step * 4));
        s.set_digits(digits);
        s.set_numeric(true);
        s.set_width_chars(6);
    };
    m_side.append(*caption("Across"));
    m_across.set_model(Gtk::StringList::create({"From the left edge", "Centred", "From the right edge"}));
    m_across.set_selected(1);
    spin(m_across_by, -20, 20, 0.125, 3, 0.5);
    auto across_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    m_across.set_hexpand(true);
    across_row->append(m_across);
    across_row->append(m_across_by);
    across_row->append(*Gtk::make_managed<Gtk::Label>("in"));
    m_side.append(*across_row);

    m_side.append(*caption("Down"));
    m_down.set_model(Gtk::StringList::create({"From the top edge", "Centred", "From the bottom edge"}));
    m_down.set_selected(1);
    spin(m_down_by, -20, 20, 0.125, 3, 0.5);
    auto down_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    m_down.set_hexpand(true);
    down_row->append(m_down);
    down_row->append(m_down_by);
    down_row->append(*Gtk::make_managed<Gtk::Label>("in"));
    m_side.append(*down_row);

    m_side.append(*caption("Scale"));
    spin(m_scale, 1, 400, 0.1, 1, 100);
    auto scale_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
    scale_row->append(m_scale);
    scale_row->append(*Gtk::make_managed<Gtk::Label>("%  (100% is true size)"));
    m_side.append(*scale_row);

    for (auto* d : {&m_across, &m_down})
        d->property_selected().signal_changed().connect([this] { if (!m_syncing) { sync_controls(); update(); } });
    for (auto* s : {&m_across_by, &m_down_by, &m_scale})
        s->signal_value_changed().connect([this] { if (!m_syncing) update(); });

    m_gaps.set_xalign(0.0f);
    m_gaps.set_wrap(true);
    m_gaps.set_max_width_chars(36);   // a wrapping label asks for its whole line otherwise
    m_gaps.set_margin_top(14);
    m_side.append(m_gaps);
    m_cal.set_xalign(0.0f);
    m_cal.set_wrap(true);
    m_cal.set_max_width_chars(36);
    m_cal.set_margin_top(8);
    m_cal.set_visible(false);
    // s011: "there should be a checkbox to use the calibration or not" (Scott).
    // Off prints this job uncorrected; the stored calibration stays.
    // s025: "allow print crop marks ... so if the user wants to trim" (Scott).
    m_crop.set_margin_top(8);
    m_crop.set_tooltip_text("Print trim marks at the page's four corners: 1/4 in long, 1/8 in out from the "
                            "page's edge, hairline. Marks outside the printable area are cut off like the rest.");
    m_crop.signal_toggled().connect([this] { if (!m_syncing) update(); });
    m_side.append(m_crop);
    m_use_cal.set_active(true);
    m_use_cal.set_margin_top(8);
    m_use_cal.set_visible(false);
    m_use_cal.set_tooltip_text("Off: send this job at exactly 100%, without the printer's correction. "
                               "The calibration itself is kept (Printers page to change or reset it).");
    m_use_cal.signal_toggled().connect([this] { if (!m_syncing) update(); });
    m_side.append(m_use_cal);
    m_side.append(m_cal);
    m_use_align.set_active(true);
    m_use_align.set_margin_top(8);
    m_use_align.set_visible(false);
    m_use_align.set_tooltip_text("The Printers page's Centring and back-up moves, for the design that matches "
                                 "Orientation. One-sided: every page takes the front move. Two-sided: front pages "
                                 "take the front move, back pages the back move for the flip edge.");
    m_use_align.signal_toggled().connect([this] {
        if (m_syncing) return;
        remember_alignment();
        update();
    });
    m_side.append(m_use_align);
    m_align.set_xalign(0.0f);
    m_align.set_wrap(true);
    m_align.set_max_width_chars(36);
    m_align.set_margin_top(8);
    m_align.set_visible(false);
    m_side.append(m_align);

    m_print.add_css_class("suggested-action");
    m_print.set_margin_top(14);
    m_print.signal_clicked().connect([this] { on_print(); });
    m_side.append(m_print);
    m_said.set_xalign(0.0f);
    m_said.set_wrap(true);
    m_said.set_max_width_chars(36);
    m_said.add_css_class("dim");
    m_side.append(m_said);
    m_side.append(m_job_status);
    // s009: when the column is taller than the window, GTK widens its wrapping
    // labels to make it shorter. Scrolling keeps it at its own width.
    m_side_scroll.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
    m_side_scroll.set_propagate_natural_width(true);
    m_side_scroll.set_child(m_side);
    append(m_side_scroll);

    // ── The sheet ────────────────────────────────────────────────────────────
    m_view.set_hexpand(true);
    m_view.set_vexpand(true);
    m_view.set_draw_func([this](const Cairo::RefPtr<Cairo::Context>& cr, int w, int h) { draw(cr, w, h); });
    m_main.append(m_view);

    m_prev.set_icon_name("go-previous-symbolic");
    m_prev.set_tooltip_text("Previous page");
    m_prev.signal_clicked().connect([this] { go(-1); });
    m_next.set_icon_name("go-next-symbolic");
    m_next.set_tooltip_text("Next page");
    m_next.signal_clicked().connect([this] { go(+1); });
    m_nav.set_halign(Gtk::Align::CENTER);
    m_nav.append(m_prev);
    m_nav.append(m_page_of);
    m_nav.append(m_next);
    m_main.append(m_nav);
    m_main.set_margin(18);
    m_main.set_margin_start(6);
    m_main.set_hexpand(true);
    append(m_main);

    signal_map().connect([this] { printer_changed(); });
    m_worker_done.connect([this] { on_converted(); });
    sync_controls();
    update();
}

// ─────────────────────────────────────────────────────────────────────────────

bool PreviewPage::custom_picked() const {
    return m_facts.takes_custom() && m_sheet.get_selected() == saved_at() + m_saved.size();
}
bool PreviewPage::saved_picked() const {
    const auto i = m_sheet.get_selected();
    return i >= saved_at() && i < saved_at() + m_saved.size();
}
bool PreviewPage::have_sheet() const {
    return m_sheet.get_selected() < m_facts.media.size() || saved_picked() || (custom_picked() && m_custom_ok);
}
const core::MediaSize& PreviewPage::sheet() const {
    if (custom_picked()) return m_custom;
    if (saved_picked()) return m_saved[m_sheet.get_selected() - saved_at()];
    return m_facts.media.at(m_sheet.get_selected());
}

// s048 (Scott: "a save custom size button should be present on preview
// custom page area"): the typed size, named, joins this printer's Sheet list.
void PreviewPage::on_save_size() {
    commit_custom(true);
    if (!custom_picked() || !m_custom_ok || m_facts.name.empty()) {
        m_custom_said.set_text("Type a size that fits first, then save it.");
        m_custom_said.set_visible(true);
        return;
    }
    std::string name = m_save_name.get_text().raw();
    while (!name.empty() && name.back() == ' ') name.pop_back();
    if (name.empty())
        name = custom_inches() ? core::in3(m_custom.w) + " \u00d7 " + core::in3(m_custom.h) + " in"
                               : core::mm2(m_custom.w) + " \u00d7 " + core::mm2(m_custom.h) + " mm";
    auto pref = printer_pref(m_facts.name);
    bool have = false;
    for (auto& z : pref.saved_sizes)
        if (z.w == m_custom.w && z.h == m_custom.h) { z.name = name; have = true; }   // same sheet: renamed
    if (!have) pref.saved_sizes.push_back({name, m_custom.w, m_custom.h});
    save_printer_pref(pref);
    m_save_name.set_text("");
    printer_changed();   // the list again; the sheet now shows as the saved one
    m_said.set_text("Saved \u201C" + name + "\u201D for " + m_facts.name + ".");
}

void PreviewPage::on_forget_size() {
    if (!saved_picked()) return;
    const auto gone = sheet();
    auto pref = printer_pref(m_facts.name);
    std::erase_if(pref.saved_sizes, [&](const core::SavedSize& z) { return z.w == gone.w && z.h == gone.h; });
    save_printer_pref(pref);
    printer_changed();   // falls back to Custom size with the same numbers
    m_said.set_text("Forgot \u201C" + gone.label + "\u201D.");
}

// s043: read the typed size, check it against the printer's limits, keep it.
void PreviewPage::commit_custom(bool quiet) {
    if (!custom_picked()) return;
    auto mm = [this](const Gtk::Entry& e) -> int {
        std::string t = e.get_text().raw();
        for (auto& c : t)
            if (c == ',') c = '.';
        double v = 0;
        char extra = 0;
        if (std::sscanf(t.c_str(), "%lf %c", &v, &extra) < 1 || (extra && extra != 'm' && extra != 'i' && extra != '"'))
            return 0;
        // s045: a value typed with its own unit wins; else the dropdown's
        const bool in = extra == 'i' || extra == '"' || (!extra && custom_inches());
        return static_cast<int>(std::lround(v * (in ? 2540.0 : 100.0)));
    };
    const int w = mm(m_custom_w), h = mm(m_custom_h);
    if (quiet && (w <= 0 || h <= 0)) return;   // half typed
    const std::string why = core::custom_misfit(m_facts, w, h);
    m_custom_ok = why.empty();
    if (m_custom_ok) {
        m_custom = core::make_custom(m_facts, w, h);
        m_custom_w.set_text(custom_len(m_custom.w));   // as sent: the short side is the width
        m_custom_h.set_text(custom_len(m_custom.h));
        auto pref = printer_pref(m_facts.name);
        if (pref.custom_w != m_custom.w || pref.custom_h != m_custom.h) {
            pref.custom_w = m_custom.w;
            pref.custom_h = m_custom.h;
            save_printer_pref(pref);
        }
        const char* u = custom_inches() ? " in" : " mm";
        remember_sheet();   // s046
        m_custom_said.set_text(
            (custom_inches() ? core::in3(m_custom.w) + " \u00d7 " + core::in3(m_custom.h) + " in (" + core::mm2(m_custom.w) +
                                   " \u00d7 " + core::mm2(m_custom.h) + " mm). "
                             : core::mm2(m_custom.w) + " \u00d7 " + core::mm2(m_custom.h) + " mm. ") +
            m_facts.name + " takes " + custom_len(m_facts.custom_min_w) + "\u2013" + custom_len(m_facts.custom_max_w) +
            " \u00d7 " + custom_len(m_facts.custom_min_h) + "\u2013" + custom_len(m_facts.custom_max_h) + u + ".");
    } else {
        m_custom_said.set_text(why +
                               (custom_inches() && m_facts.takes_custom()
                                    ? " (" + core::in3(m_facts.custom_min_w) + "\u2013" + core::in3(m_facts.custom_max_w) +
                                          " \u00d7 " + core::in3(m_facts.custom_min_h) + "\u2013" +
                                          core::in3(m_facts.custom_max_h) + " in.)"
                                    : std::string{}));
    }
    m_custom_said.set_visible(true);
    sync_controls();
    update();
}

// s049 (Scott: "show the margin sizes so the art can be made to that size of
// the printable area"): as the art sits on the paper, in the custom unit for a
// custom sheet (with mm beside inches), else mm.
void PreviewPage::show_area() {
    if (!have_sheet() || (m_borderless.get_active() && sheet().borderless && !sheet().borderless_unlisted)) {
        m_area.set_visible(false);
        return;
    }
    const auto& s = sheet();
    core::Margins m = s.margins;
    int w = s.w, h = s.h;
    if (landscape()) {   // the art's top is the paper's left edge
        std::swap(w, h);
        m = {s.margins.left, s.margins.right, s.margins.bottom, s.margins.top};
    }
    const bool in = s.custom && custom_inches();
    auto len = [&](int hmm) { return in ? core::in3(hmm) : core::mm2(hmm); };
    const std::string u = in ? " in" : " mm";
    const int pw = w - m.left - m.right, ph = h - m.top - m.bottom;
    std::string t = std::string(m_borderless.get_active() && s.borderless ? "If it prints with borders: " : "") +
                    "Printable area " + len(pw) + " × " + len(ph) + u;
    if (in) t += " (" + core::mm2(pw) + " × " + core::mm2(ph) + " mm)";
    t += ". Margins: top " + len(m.top) + ", bottom " + len(m.bottom) + ", left " + len(m.left) + ", right " +
         len(m.right) + u + ".";
    m_area.set_text(t);
    m_area.set_visible(true);
}

std::string PreviewPage::custom_len(int hmm) const { return custom_inches() ? core::in3(hmm) : core::mm2(hmm); }

void PreviewPage::show_custom(int w_hmm, int h_hmm) {
    m_custom_w.set_text(w_hmm > 0 ? custom_len(std::min(w_hmm, h_hmm)) : "");
    m_custom_h.set_text(h_hmm > 0 ? custom_len(std::max(w_hmm, h_hmm)) : "");
    m_custom_ok = w_hmm > 0 && h_hmm > 0 && core::custom_misfit(m_facts, w_hmm, h_hmm).empty();
    if (m_custom_ok) m_custom = core::make_custom(m_facts, w_hmm, h_hmm);
}

bool PreviewPage::landscape() const { return m_orient.get_selected() == 1; }

std::string PreviewPage::source_key() const {
    const auto i = m_feed.get_selected();
    return i >= 1 && i <= m_sources.size() ? m_sources[i - 1].key : std::string{};
}

void PreviewPage::set_source_key(const std::string& key) {
    guint at = 0;
    for (guint i = 0; i < m_sources.size(); ++i)
        if (m_sources[i].key == key) at = i + 1;
    m_feed.set_selected(at);
}

std::optional<core::PaperSource> PreviewPage::source() const {
    if (const auto k = source_key(); !k.empty())
        if (const auto* s = core::find_source(m_sources, k)) return *s;
    return default_source(m_facts);
}

std::string PreviewPage::duplex() const {
    if (!m_duplex.get_visible()) return {};
    const auto i = m_duplex.get_selected();
    return i == 1 ? "long" : i == 2 ? "short" : "";
}

void PreviewPage::remember_sides() {
    if (m_facts.name.empty() || !m_duplex.get_visible()) return;
    auto pref = printer_pref(m_facts.name);
    if (pref.sides == duplex()) return;
    pref.sides = duplex();
    save_printer_pref(pref);
}

void PreviewPage::remember_sheet() {
    if (m_facts.name.empty() || !have_sheet()) return;
    auto pref = printer_pref(m_facts.name);
    const bool bl = m_borderless.get_active();
    if (pref.sheet == sheet().pwg && pref.borderless == bl) return;
    pref.sheet = sheet().pwg;
    pref.borderless = bl;
    save_printer_pref(pref);
}

void PreviewPage::remember_alignment() {
    if (m_facts.name.empty()) return;
    auto pref = printer_pref(m_facts.name);
    if (pref.use_alignment == m_use_align.get_active()) return;
    pref.use_alignment = m_use_align.get_active();
    save_printer_pref(pref);
}

void PreviewPage::set_duplex(const std::string& mode) {
    m_duplex.set_selected(mode == "long" ? 1 : mode == "short" ? 2 : 0);
}

void PreviewPage::sheet_pt(double& w, double& h) const {
    const auto& s = sheet();
    w = core::hmm_to_pt(s.w);
    h = core::hmm_to_pt(s.h);
    if (landscape()) std::swap(w, h);
}

core::Rect PreviewPage::area_portrait() const {
    const auto& s = sheet();
    const double w = core::hmm_to_pt(s.w), h = core::hmm_to_pt(s.h);
    if (m_borderless.get_active() && s.borderless) return {0, 0, w, h};
    const auto& m = s.margins;
    return {core::hmm_to_pt(m.left), core::hmm_to_pt(m.top),
            w - core::hmm_to_pt(m.left) - core::hmm_to_pt(m.right),
            h - core::hmm_to_pt(m.top) - core::hmm_to_pt(m.bottom)};
}

core::Rect PreviewPage::area() const {
    const auto a = area_portrait();
    return landscape() ? core::to_landscape(a, core::hmm_to_pt(sheet().h)) : a;
}

void PreviewPage::printer_changed() {
    const auto* p = printer ? printer() : nullptr;
    std::string keep = have_sheet() ? sheet().pwg : std::string{};
    m_facts = p ? *p : core::PrinterFacts{};
    const bool first_look = m_sheet_for != m_facts.name;   // s046: a printer's sheet comes back as left
    m_sheet_for = m_facts.name;
    const auto sheet_pref = printer_pref(m_facts.name);
    if (first_look) keep = sheet_pref.sheet;
    m_printer.set_text(p ? (p->info.empty() ? p->name : p->info) : "No printer (see Printers)");

    m_syncing = true;
    std::vector<Glib::ustring> names;
    guint pick = 0;
    for (guint i = 0; i < m_facts.media.size(); ++i) {
        const auto& m = m_facts.media[i];
        names.push_back(m.label + "  " + core::fmt_size(m.w, m.h));
        if (m.pwg == (keep.empty() ? m_facts.media_default : keep)) pick = i;
    }
    {   // s048: this printer's saved sizes (those that still fit it)
        m_saved.clear();
        for (const auto& z : sheet_pref.saved_sizes) {
            if (!core::custom_misfit(m_facts, z.w, z.h).empty()) continue;
            auto m = core::make_custom(m_facts, z.w, z.h);
            m.label = z.name;
            m_saved.push_back(m);
            if (m.pwg == keep) pick = saved_at() + static_cast<guint>(m_saved.size()) - 1;
            names.push_back(z.name + "  " + core::mm2(m.w) + " \u00d7 " + core::mm2(m.h) + " mm (" + core::in3(m.w) +
                            " \u00d7 " + core::in3(m.h) + " in)");   // s051
        }
    }
    if (m_facts.takes_custom()) {   // s043
        names.push_back("Custom size\u2026");
        const auto pref = printer_pref(m_facts.name);
        m_custom_unit.set_selected(pref.custom_inches ? 1 : 0);   // s045
        const auto kept = core::parse_custom_pwg(keep);
        const bool is_saved = std::ranges::any_of(m_saved, [&](const core::MediaSize& m) { return m.pwg == keep; });
        if (kept) {
            show_custom(kept->first, kept->second);
            if (m_custom_ok && !is_saved) pick = saved_at() + static_cast<guint>(m_saved.size());
        } else {
            show_custom(pref.custom_w, pref.custom_h);
        }
    }
    m_sheet_names->splice(0, m_sheet_names->get_n_items(), names);
    {   // s028: offered only where the printer can print both sides
        const bool two = prints_two_sided(m_facts);   // s042
        m_duplex.set_visible(two);
        if (m_duplex_caption) m_duplex_caption->set_visible(two);
        if (!two) m_duplex.set_selected(0);
    }
    if (!names.empty()) m_sheet.set_selected(pick);
    if (first_look) m_borderless.set_active(sheet_pref.borderless && have_sheet() && sheet().borderless);   // s046
    // s012: a new printer, or a new default for it on the Printers page, resets
    // Resolution and Use calibration to the printer's defaults; otherwise the
    // job's own picks stay.
    const auto pref = printer_pref(m_facts.name);
    if (!core::same_job_defaults(pref, m_pref_seen)) {
        m_pref_seen = pref;
        fill_quality("");
        m_use_cal.set_active(pref.use_calibration);
    } else {
        fill_quality(quality());
    }
    {   // s040: the source list, item 0 naming the printer's default now
        const std::string keep = m_sources_for == m_facts.name ? source_key() : std::string{};
        m_sources = core::paper_sources(m_facts);
        m_sources_for = m_facts.name;
        const auto def = default_source(m_facts);
        std::string queue_def;
        if (const auto* s = core::find_source(m_sources, m_facts.ppd_slot_default)) queue_def = s->label;
        std::vector<Glib::ustring> names{def ? "Default: " + def->label
                                             : "Default: queue's own" + (queue_def.empty() ? std::string{} : " (" + queue_def + ")")};
        for (const auto& s : m_sources) names.push_back(s.label);
        m_source_names->splice(0, m_source_names->get_n_items(), names);
        set_source_key(keep);
        m_feed.set_visible(!m_sources.empty());
        if (m_source_caption) m_source_caption->set_visible(!m_sources.empty());
    }
    // s037: a printer's Sides comes back as last picked (each launch, and on
    // changing printer); one-sided where it can't print two-sided.
    if (m_sides_for != m_facts.name) {
        m_sides_for = m_facts.name;
        set_duplex(m_duplex.get_visible() ? pref.sides : std::string{});
        m_use_align.set_active(pref.use_alignment);   // s039
    }
    m_syncing = false;
    sync_controls();
    update();
}

std::string PreviewPage::quality() const {
    const guint i = m_quality.get_selected();
    return i < m_quality_codes.size() ? m_quality_codes[i] : std::string{};
}

void PreviewPage::fill_quality(const std::string& want) {
    const bool was = m_syncing;
    m_syncing = true;
    m_quality_codes.clear();
    std::vector<Glib::ustring> labels;
    const auto* best = core::best_level(m_facts);
    for (const auto& l : m_facts.levels) {
        std::string n = core::level_label(l);
        if (&l == best) n += "  (best)";
        if (l.key == m_facts.level_default) n += "  (queue default)";
        m_quality_codes.push_back(l.key);
        labels.push_back(n);
    }
    if (m_quality_codes.empty()) {
        m_quality_codes.push_back("");
        labels.push_back("Queue default (no choices reported)");
    }
    m_quality.set_model(Gtk::StringList::create(labels));
    const auto* def = default_level(m_facts);
    const std::string pick = !want.empty() && core::find_level(m_facts, want) ? want : def ? def->key : std::string{};
    guint at = 0;
    for (guint i = 0; i < m_quality_codes.size(); ++i)
        if (m_quality_codes[i] == pick) at = i;
    m_quality.set_selected(at);
    m_quality.set_sensitive(m_quality_codes.size() > 1);
    m_syncing = was;
}

void PreviewPage::sync_controls() {
    m_syncing = true;
    m_custom_row.set_visible(custom_picked());   // s043
    m_save_row.set_visible(custom_picked());     // s048
    m_forget_size.set_visible(saved_picked());
    m_custom_said.set_visible(custom_picked() && !m_custom_said.get_text().empty());
    if (custom_picked() && !m_custom_ok && m_custom_said.get_text().empty()) {
        m_custom_said.set_text("Type the sheet's width and length.");
        m_custom_said.set_visible(true);
    }
    const bool can_bl = have_sheet() && sheet().borderless;
    m_borderless.set_sensitive(can_bl);
    // s046: say why it's greyed; s049: and say it under the box
    const std::string why =
        can_bl ? (sheet().borderless_unlisted
                      ? m_facts.name + " doesn't list borderless custom sizes. pmgr asks for zero margins anyway; "
                                       "if the print comes out with borders, the printer can't."
                      : std::string{})
               : !have_sheet() ? std::string{}
               : sheet().custom ? m_facts.name + " has no borderless sheets, so a custom sheet prints with borders."
                                : m_facts.name + " has no borderless mode for " + sheet().label + ".";
    m_borderless.set_tooltip_text(can_bl ? "Print to the paper's edges" : why.empty() ? "Pick a sheet first" : why);
    m_bl_note.set_text(why);
    m_bl_note.set_visible(!why.empty() && (!can_bl || m_borderless.get_active()));
    if (!can_bl) m_borderless.set_active(false);
    m_across_by.set_sensitive(m_across.get_selected() != 1);
    m_down_by.set_sensitive(m_down.get_selected() != 1);
    m_syncing = false;
}

void PreviewPage::update() {
    static const core::HAnchor H[] = {core::HAnchor::Left, core::HAnchor::Centre, core::HAnchor::Right};
    static const core::VAnchor V[] = {core::VAnchor::Top, core::VAnchor::Centre, core::VAnchor::Bottom};
    m_place.h = H[std::min<guint>(m_across.get_selected(), 2)];
    m_place.v = V[std::min<guint>(m_down.get_selected(), 2)];
    m_place.from_h = m_across_by.get_value() * 72.0;
    m_place.from_v = m_down_by.get_value() * 72.0;
    m_place.scale = m_scale.get_value() / 100.0;
    m_place.crop_marks = m_crop.get_active();
    m_place.landscape = landscape();
    show_area();   // s049

    // s032: two-sided steps through sheets (front + back), one-sided through pages.
    const int pages = m_job ? m_job->pages() : 0;
    const bool two = !duplex().empty();
    if (two != m_by_sheet) {   // keep the same page in view when Sides changes
        m_page = two ? m_page / 2 : m_page * 2;
        m_by_sheet = two;
    }
    const int n = two ? (pages + 1) / 2 : pages;
    m_page = std::clamp(m_page, 0, std::max(0, n - 1));
    m_page_of.set_text(n ? (two ? "Sheet " : "Page ") + std::to_string(m_page + 1) + " of " + std::to_string(n) : "");
    m_prev.set_sensitive(m_page > 0);
    m_next.set_sensitive(m_page + 1 < n);
    m_nav.set_visible(n > 1);

    m_print.set_sensitive(m_job && have_sheet() && m_facts.accepting);
    m_clear.set_sensitive(m_job != nullptr && !m_converting);
    m_gaps.remove_css_class("note");
    m_gaps.remove_css_class("stop");
    // s009: say when the printer's own scale is being undone for this sheet.
    std::optional<core::Calibration> cal;
    if (have_sheet())
        cal = find_calibration(m_facts.name, sheet().pwg, m_borderless.get_active() && sheet().borderless, quality());
    // s029: and the centring / back-up moves (Quire's method), same switch.
    std::optional<core::Registration> reg;
    if (have_sheet()) reg = find_registration(m_facts.name, sheet().pwg);
    if (reg && reg->identity()) reg.reset();
    // s039: calibration (size) and alignment (moves) are separate switches.
    m_use_cal.set_visible(cal.has_value());
    m_cal.set_visible(cal.has_value());
    m_cal.remove_css_class("ok");
    m_cal.remove_css_class("dim");
    if (cal && !m_use_cal.get_active()) {
        m_cal.set_text("Calibration off for this job: it goes at exactly 100%, so " + m_facts.name +
                       " will size it as its own tests showed.");
        m_cal.add_css_class("dim");
    } else if (cal) {
        m_cal.set_text("Calibrated for " + m_facts.name + ": " + core::describe(*cal) + ".");
        m_cal.add_css_class("ok");
    }
    m_use_align.set_visible(reg.has_value());
    m_align.set_visible(reg.has_value());
    m_align.remove_css_class("ok");
    m_align.remove_css_class("dim");
    if (reg && !m_use_align.get_active()) {
        m_align.set_text("Alignment offsets off for this job: no centring moves.");
        m_align.add_css_class("dim");
    } else if (reg) {   // s032: the design that matches the orientation
        const std::string d = duplex();
        const core::Design& des = reg->design(landscape());
        std::string t = std::string("Alignment (") + (landscape() ? "landscape" : "portrait") + " design): ";
        if (d.empty()) {
            t += "one-sided, every page takes the front move, " + core::describe(des.front) + ".";
        } else {
            t += "front pages (1, 3, ...) " + core::describe(des.front) + "; back pages (2, 4, ...), " + d +
                 " edge, " + core::describe(des.back(d));
            if (des.turn(d) == core::BackTurn::Turned) t += ", turned half round";
            t += ".";
        }
        m_align.set_text(t);
        m_align.add_css_class("ok");
    }
    if (!m_job || !have_sheet()) {
        m_gaps.set_text(!have_sheet() ? "Pick a printer on the Printers page." : "Open a PDF, an image, text, RTF or ODT.");
        m_view.queue_draw();
        return;
    }
    double w = 0, h = 0;
    m_job->page_size(two ? 2 * m_page : m_page, w, h);   // s032: the front's page
    const auto& s = sheet();
    double osw = 0, osh = 0;
    sheet_pt(osw, osh);
    const auto r = core::place(w, h, osw, osh, area(), m_place);
    std::string t = "Page " + inches(w) + " x " + inches(h) + " at " + std::to_string(int(std::lround(m_place.scale * 100))) +
                    "%.\nFrom the sheet's edges: left " + inches(r.left) + ", right " + inches(r.right) +
                    ", top " + inches(r.top) + ", bottom " + inches(r.bottom) + ".";
    if (!r.on_sheet) t += "\nPart of the page is off the sheet: it is cut off (shown faded). Nothing is shrunk.";
    else if (!r.in_area) t += "\nThe page reaches past the printable area (dashed): that part is cut off (shown faded). Nothing is shrunk.";
    m_gaps.set_text(t);
    if (!r.on_sheet) m_gaps.add_css_class("stop");
    else if (!r.in_area) m_gaps.add_css_class("note");
    m_view.queue_draw();
}

void PreviewPage::go(int delta) {
    m_page += delta;
    update();
}

// The sheet to true proportions: shadow, paper, the content placed exactly
// as it will print, the printable area dashed, the sheet's edge stroked, and
// the placement's distances drawn from the edges they are measured from.
void PreviewPage::draw(const Cairo::RefPtr<Cairo::Context>& cr, int W, int H) {
    if (!have_sheet()) return;
    double sw = 0, sh = 0;
    sheet_pt(sw, sh);   // s025: drawn as oriented
    const double pad = 34;
    const std::string sides = duplex();
    if (sides.empty()) {
        const double k = std::min((W - 2 * pad) / sw, (H - 2 * pad) / sh);
        if (k <= 0) return;
        draw_sheet(cr, (W - sw * k) / 2, (H - sh * k) / 2, k, m_job ? m_page : -1, true);
        return;
    }
    // s032 (Scott: "one thing always confuses users is the flipping on
    // duplex ... show two pages with the preview of how the pages view").
    // The sheet and its back side by side, as you see them turning the sheet
    // over by hand like a book page (over the dashed edge, the curved arrow).
    // Each side is drawn as it will read that way: when the printer flips on
    // the other edge, the back comes out upside down, so it is drawn upside
    // down, and the caption says the heads are opposite. Scott: "like book
    // printing it is landscape and short side flips so heads line up". The
    // paper's long edge runs up the screen for portrait art and across for
    // landscape art (Preview draws the art upright).
    // s033 (Scott: "if in landscape and flip on long side i would expect the
    // images stacked on top and short side would be side by side ... the
    // heads should be indicated"): the two sides are laid out as the sheet
    // really turns, hinged on the flip edge. The edge runs up the screen
    // (side by side, a book turn) or across it (stacked, back below, a
    // calendar turn); the back is shown as it reads once turned that way,
    // and every side carries a HEAD mark on the art.
    const bool long_edge = sides == "long";
    const bool paper_long_is_vertical = sh >= sw;
    const bool book = long_edge == paper_long_is_vertical;   // hinge runs up the screen
    const double gap = 54;
    const double k = book ? std::min((W - 2 * pad - gap) / (2 * sw), (H - 2 * pad - 60) / sh)
                          : std::min((W - 2 * pad) / sw, (H - 2 * pad - gap - 95) / (2 * sh));   // three caption lines
    if (k <= 0) return;
    const double tw = book ? 2 * sw * k + gap : sw * k, th = book ? sh * k : 2 * sh * k + gap;
    const double ox = (W - tw) / 2, oy = (H - th) / 2 - 10;
    const double bx = book ? ox + sw * k + gap : ox, by = book ? oy : oy + sh * k + gap;
    const int front = m_job ? 2 * m_page : -1;
    const int back = m_job && 2 * m_page + 1 < m_job->pages() ? 2 * m_page + 1 : -1;
    // s034 (Scott: "the only one right is landscape flip on short"): the
    // picture is the plain physics of a duplexer that works, nothing of the
    // printer's state. A book turn shows the back upright beside the front; a
    // calendar turn shows the sheet laid flat with the back below, head to
    // foot (half a turn from the front), BACK turned with it. The centring
    // card's state is only a caption line.
    enum class BackState { Right, Corrected, Unchecked, Wrong };
    BackState state = BackState::Unchecked;
    if (have_sheet()) {
        if (const auto reg = find_registration(m_facts.name, sheet().pwg)) {
            const auto t = reg->design(landscape()).turn(sides);
            if (t == core::BackTurn::Aligned) state = BackState::Right;
            else if (t == core::BackTurn::Turned) state = m_use_align.get_active() ? BackState::Corrected : BackState::Wrong;
        }
    }
    const bool wrong = state == BackState::Wrong;
    const bool head_to_foot = !book;
    draw_sheet(cr, ox, oy, k, front, true, true);
    cr->save();
    if (head_to_foot) {   // half a turn about the back's centre, its label with it
        cr->translate(bx + sw * k / 2, by + sh * k / 2);
        cr->rotate(M_PI);
        cr->translate(-(bx + sw * k / 2), -(by + sh * k / 2));
    }
    draw_sheet(cr, bx, by, k, back, false, true);

    cr->select_font_face("Sans", Cairo::ToyFontFace::Slant::NORMAL, Cairo::ToyFontFace::Weight::BOLD);
    cr->set_font_size(13);
    auto label = [&](double x, double y, const std::string& t, bool centre = true) {
        Cairo::TextExtents e;
        cr->get_text_extents(t, e);
        cr->move_to(centre ? x - e.x_advance / 2 : x, y);
        cr->show_text(t);
    };
    // FRONT / BACK: green when the side comes out right, amber when the back
    // has not been checked on the centring card, red when it will be upside down.
    auto side_label = [&](double x, double y, const std::string& t) {
        if (book) { label(x + sw * k / 2, y - 9, t); return; }
        cr->save();
        cr->translate(x - 12, y + sh * k / 2);
        cr->rotate(-M_PI / 2);
        label(0, 0, t);
        cr->restore();
    };
    const std::string back_name = "BACK" + (back >= 0 ? "  ·  page " + std::to_string(back + 1)
                                                      : std::string(m_job ? "  ·  blank" : ""));
    if (head_to_foot) cr->set_source_rgb(1.0, 0.55, 0.4);   // the flipped state
    else              cr->set_source_rgb(0.4, 0.9, 0.55);
    side_label(bx, by, back_name);
    cr->restore();
    cr->select_font_face("Sans", Cairo::ToyFontFace::Slant::NORMAL, Cairo::ToyFontFace::Weight::BOLD);
    cr->set_font_size(13);   // the restore dropped the label font
    cr->set_source_rgb(0.4, 0.9, 0.55);
    side_label(ox, oy, "FRONT" + (front >= 0 ? "  ·  page " + std::to_string(front + 1) : std::string{}));

    // The hinge (dashed) and the turn (half an ellipse over it, arrowhead on the back).
    cr->set_source_rgb(1.0, 0.78, 0.25);
    cr->set_line_width(1.5);
    const std::vector<double> dash{6, 4};
    cr->set_dash(dash, 0);
    const double hx = ox + sw * k + gap / 2, hy = oy + sh * k + gap / 2;
    if (book) { cr->move_to(hx, oy - 2); cr->line_to(hx, oy + sh * k + 2); }
    else      { cr->move_to(ox - 2, hy); cr->line_to(ox + sw * k + 2, hy); }
    cr->stroke();
    cr->unset_dash();
    cr->set_line_width(2);
    if (book) {
        const double r = std::min(sw * k * 0.42, 90.0), cy = oy + sh * k * 0.5;
        cr->save();
        cr->translate(hx, cy);
        cr->scale(1.0, 0.35);
        cr->arc(0, 0, r, M_PI, 2 * M_PI);
        cr->restore();
        cr->stroke();
        cr->move_to(hx + r, cy + 9);
        cr->line_to(hx + r - 5, cy);
        cr->line_to(hx + r + 5, cy);
    } else {
        const double r = std::min(sh * k * 0.42, 90.0), cx = ox + sw * k * 0.5;
        cr->save();
        cr->translate(cx, hy);
        cr->scale(0.35, 1.0);
        cr->arc(0, 0, r, -M_PI / 2, M_PI / 2);
        cr->restore();
        cr->stroke();
        cr->move_to(cx - 9, hy + r);
        cr->line_to(cx, hy + r - 5);
        cr->line_to(cx, hy + r + 5);
    }
    cr->close_path();
    cr->fill();

    // The caption: which edge, and where the heads end up.
    cr->select_font_face("Sans", Cairo::ToyFontFace::Slant::NORMAL, Cairo::ToyFontFace::Weight::NORMAL);
    cr->set_font_size(11);
    const std::string edge = long_edge ? "long" : "short", other = long_edge ? "short" : "long";
    double ly = oy + th + 20;
    const double lx = (W) / 2.0;
    {   // the back's state, first
        std::string t;
        if (wrong) { cr->set_source_rgb(1.0, 0.35, 0.3); t = "BACK UPSIDE DOWN: this printer turns it the other way. Tick Use calibration."; }
        else if (state == BackState::Corrected) { cr->set_source_rgb(0.4, 0.9, 0.55); t = "BACK right way up: pmgr turns it to suit this printer."; }
        else if (state == BackState::Right) { cr->set_source_rgb(0.4, 0.9, 0.55); t = "BACK right way up (checked on the centring sheet)."; }
        else { cr->set_source_rgb(1.0, 0.78, 0.25); t = "BACK not checked for this flip: see the centring sheet (Printers)."; }
        label(lx, ly, t);
        ly += 16;
    }
    if (book) {
        cr->set_source_rgb(1.0, 0.78, 0.25);
        label(lx, ly, "Flips on the " + edge + " edge, turns like a book (side to side).");
    } else {
        cr->set_source_rgb(1.0, 0.55, 0.4);
        label(lx, ly, "Flips on the " + edge + " edge, turns like a calendar: the back is head to foot.");
        label(lx, ly + 16, "For heads to line up side by side (a book), flip on the " + other + " edge.");
    }
}

// One sheet at (ox, oy), k screen px per point: page `page` placed on it
// (-1: blank), with the placement's distances when `dims`.
void PreviewPage::draw_sheet(const Cairo::RefPtr<Cairo::Context>& cr, double ox, double oy, double k, int page,
                             bool dims, bool head) {
    double sw = 0, sh = 0;
    sheet_pt(sw, sh);
    cr->save();
    cr->translate(ox, oy);
    cr->scale(k, k);

    // shadow + paper
    cr->set_source_rgba(0, 0, 0, 0.35);
    cr->rectangle(4 / k, 6 / k, sw, sh);
    cr->fill();
    cr->set_source_rgb(1, 1, 1);
    cr->rectangle(0, 0, sw, sh);
    cr->fill();

    // the content, placed
    core::Placed r;
    if (m_job && page >= 0) {
        double w = 0, h = 0;
        m_job->page_size(page, w, h);
        r = core::place(w, h, sw, sh, area(), m_place);
        // s023: art outside the printable area is cut off when printed
        // (at calibrated 100%, never shrunk). It is shown ghosted; what
        // prints is shown at full strength.
        cr->push_group();
        if (m_place.crop_marks) {   // s025: in the group, so they ghost like the art
            cr->save();
            cr->set_source_rgb(0, 0, 0);
            cr->set_line_width(std::max(core::kCropMarkWidth, 1 / k));
            for (const auto& m : core::crop_marks(r.content)) {
                cr->move_to(m.x1, m.y1);
                cr->line_to(m.x2, m.y2);
            }
            cr->stroke();
            cr->restore();
        }
        cr->translate(r.content.x, r.content.y);
        cr->scale(m_place.scale, m_place.scale);
        cr->rectangle(0, 0, w, h);
        cr->clip();
        m_job->draw(cr, page);
        auto art = cr->pop_group();
        const auto a = area();
        cr->save();   // the lost part: everything outside the area, faded
        cr->set_fill_rule(Cairo::Context::FillRule::EVEN_ODD);
        cr->rectangle(-sw, -sh, 3 * sw, 3 * sh);
        cr->rectangle(a.x, a.y, a.w, a.h);
        cr->clip();
        cr->set_source(art);
        cr->paint_with_alpha(0.22);
        cr->restore();
        cr->save();   // the kept part
        cr->rectangle(a.x, a.y, a.w, a.h);
        cr->clip();
        cr->set_source(art);
        cr->paint();
        cr->restore();
        // the content's own edge, faint, so a white page shows where it is
        cr->set_source_rgba(0.1, 0.5, 0.9, 0.55);
        cr->set_line_width(1 / k);
        cr->rectangle(r.content.x, r.content.y, r.content.w, r.content.h);
        cr->stroke();
    }

    // the printable area, dashed (bordered only)
    const auto a = area();
    if (a.w < sw || a.h < sh) {
        cr->set_source_rgba(0.4, 0.4, 0.4, 0.8);
        cr->set_line_width(1 / k);
        const std::vector<double> dash{4 / k, 3 / k};
        cr->set_dash(dash, 0);
        cr->rectangle(a.x, a.y, a.w, a.h);
        cr->stroke();
        cr->unset_dash();
    }

    // the sheet's edge
    cr->set_source_rgb(0.08, 0.08, 0.1);
    cr->set_line_width(1.5 / k);
    cr->rectangle(0, 0, sw, sh);
    cr->stroke();
    cr->restore();

    // s033: the art's top, marked on the art, so a back that would print
    // upside down shows it before anything is sent.
    if (head && m_job && page >= 0) {
        // At the art's top-right corner (s034: centred, it sat on the art's own heading).
        const double top = std::max(r.content.y, 0.0), right = std::min(r.content.x + r.content.w, sw);
        const double cy = oy + std::min(top, sh) * k + 4;
        cr->select_font_face("Sans", Cairo::ToyFontFace::Slant::NORMAL, Cairo::ToyFontFace::Weight::BOLD);
        cr->set_font_size(10);
        const std::string t = "\u25B2 HEAD";
        Cairo::TextExtents e;
        cr->get_text_extents(t, e);
        const double w = e.x_advance + 12, h = 16;
        const double cx = ox + right * k - w / 2 - 4;
        cr->set_source_rgba(0.85, 0.2, 0.45, 0.9);
        cr->rectangle(cx - w / 2, cy, w, h);
        cr->fill();
        cr->set_source_rgb(1, 1, 1);
        cr->move_to(cx - e.x_advance / 2, cy + 12);
        cr->show_text(t);
    }
    if (!m_job || page < 0 || !dims) return;

    // the distances, in screen space so the text stays readable
    auto X = [&](double x) { return ox + x * k; };
    auto Y = [&](double y) { return oy + y * k; };
    cr->select_font_face("Sans", Cairo::ToyFontFace::Slant::NORMAL, Cairo::ToyFontFace::Weight::NORMAL);
    cr->set_font_size(11);
    cr->set_source_rgb(0.85, 0.2, 0.45);
    cr->set_line_width(1);
    auto dim = [&](double x1, double y1, double x2, double y2, const std::string& text, bool horizontal) {
        if (std::abs(x2 - x1) < 1 && std::abs(y2 - y1) < 1) return;
        if ((horizontal && x2 < x1) || (!horizontal && y2 < y1)) return;   // off the sheet: the text says so
        cr->move_to(x1, y1);
        cr->line_to(x2, y2);
        cr->stroke();
        const double e = 4;   // end ticks
        if (horizontal) {
            cr->move_to(x1, y1 - e); cr->line_to(x1, y1 + e);
            cr->move_to(x2, y2 - e); cr->line_to(x2, y2 + e);
        } else {
            cr->move_to(x1 - e, y1); cr->line_to(x1 + e, y1);
            cr->move_to(x2 - e, y2); cr->line_to(x2 + e, y2);
        }
        cr->stroke();
        Cairo::TextExtents te;
        cr->get_text_extents(text, te);
        const double tx = horizontal ? (x1 + x2) / 2 - te.x_advance / 2 : x1 + 6;
        const double ty = horizontal ? y1 - 6 : (y1 + y2) / 2 + te.height / 2;
        cr->move_to(tx, ty);
        cr->show_text(text);
    };
    const double midy = Y(r.content.y + r.content.h / 2), midx = X(r.content.x + r.content.w / 2);
    const bool right = m_place.h == core::HAnchor::Right, bottom = m_place.v == core::VAnchor::Bottom;
    if (right) dim(X(r.content.x + r.content.w), midy, X(sw), midy, inches(r.right), true);
    else       dim(X(0), midy, X(r.content.x), midy, inches(r.left), true);
    if (bottom) dim(midx, Y(r.content.y + r.content.h), midx, Y(sh), inches(r.bottom), false);
    else        dim(midx, Y(0), midx, Y(r.content.y), inches(r.top), false);
}

// ─────────────────────────────────────────────────────────────────────────────

PreviewPage::~PreviewPage() {
    if (m_worker.joinable()) m_worker.join();
    if (!m_converted.empty()) std::remove(m_converted.c_str());
}

std::string PreviewPage::fresh_tmp_pdf() {
    std::string path;
    const int fd = Glib::file_open_tmp(path, "pmgr-converted-XXXXXX.pdf");
    ::close(fd);
    return path;
}

// s007: PDF and images open as they are; plain text is laid out here; RTF,
// ODT, DOC and DOCX go through headless LibreOffice on a worker thread.
void PreviewPage::set_recents(const Glib::RefPtr<Gio::MenuModel>& menu, std::size_t count) {
    m_recent.set_menu_model(menu);
    m_recent.set_sensitive(count > 0);
    m_recent.set_tooltip_text(count > 0 ? "Open recent (" + std::to_string(count) + ")" : "No recent files yet");
}

void PreviewPage::open_file(const std::string& path) {
    if (m_converting) { m_said.set_text("Still converting the last file\u2026"); return; }
    const auto kind = convert::kind_of(path);
    const std::string shown = std::filesystem::path(path).filename().string();
    switch (kind) {
    case convert::Kind::Pdf:
    case convert::Kind::Image:
        open_pdf_or_image(path, path);
        return;
    case convert::Kind::Text: {
        std::string out;
        try { out = fresh_tmp_pdf(); } catch (const Glib::Error& e) { m_said.set_text(e.what()); return; }
        if (auto err = convert::text_to_pdf(path, out); !err.empty()) {
            std::remove(out.c_str());
            m_said.set_text("Could not lay out " + shown + ": " + err);
            return;
        }
        open_pdf_or_image(out, path);
        if (m_job && m_source == path) m_said.set_text("Laid out as Letter pages, 1 in margins, 11 pt.");
        return;
    }
    case convert::Kind::Office: {
        if (!convert::have_office()) {
            m_said.set_text("Printing " + shown + " needs LibreOffice: sudo dnf install libreoffice-writer");
            return;
        }
        std::string out;
        try { out = fresh_tmp_pdf(); } catch (const Glib::Error& e) { m_said.set_text(e.what()); return; }
        m_converting = true;
        m_open.set_sensitive(false);
        m_said.set_text("Converting " + shown + " with LibreOffice\u2026");
        if (m_worker.joinable()) m_worker.join();
        m_worker_in = path;
        m_worker_out = out;
        m_worker = std::thread([this, path, out] {
            auto err = convert::office_to_pdf(path, out);
            { std::lock_guard lk(m_mu); m_worker_error = std::move(err); }
            m_worker_done.emit();
        });
        return;
    }
    case convert::Kind::Unknown:
        m_said.set_text("pmgr prints PDF, images (PNG, JPEG, TIFF), plain text, RTF and ODT; " + shown +
                        " is none of those.");
        return;
    }
}

void PreviewPage::clear() {
    if (m_converting) return;
    m_job.reset();
    if (!m_converted.empty()) std::remove(m_converted.c_str());
    m_converted.clear();
    m_source.clear();
    m_page = 0;
    m_file.set_text("No file open");
    m_file.set_tooltip_text("");
    m_said.set_text("");
    update();
}

void PreviewPage::on_converted() {
    m_converting = false;
    m_open.set_sensitive(true);
    std::string err;
    { std::lock_guard lk(m_mu); err = m_worker_error; }
    const std::string shown = std::filesystem::path(m_worker_in).filename().string();
    if (!err.empty()) {
        std::remove(m_worker_out.c_str());
        m_said.set_text("Could not convert " + shown + ": " + err);
        return;
    }
    open_pdf_or_image(m_worker_out, m_worker_in);
    if (m_job && m_source == m_worker_in) m_said.set_text("Converted with LibreOffice.");
}

void PreviewPage::open_pdf_or_image(const std::string& file, const std::string& source) {
    std::string err;
    auto job = Job::open(file, err);
    const std::string shown = std::filesystem::path(source).filename().string();
    if (!job) {
        if (file != source) std::remove(file.c_str());
        m_said.set_text("Could not open " + shown + ": " + err);
        return;
    }
    if (!m_converted.empty() && m_converted != file) std::remove(m_converted.c_str());
    m_converted = file != source ? file : std::string{};
    m_job = std::move(job);
    m_source = source;
    m_page = 0;
    m_file.set_text(shown);
    m_file.set_tooltip_text(source);
    m_said.set_text("");
    if (on_opened) on_opened(source);
    if (auto lg = log::get(log::Area::Io)) lg->info("preview: opened {} ({} page(s))", source, m_job->pages());
    update();
}

void PreviewPage::choose_file() {
    auto dialog = Gtk::FileDialog::create();
    dialog->set_title("Open a file to print");
    dialog->set_modal(true);
    auto filter = Gtk::FileFilter::create();
    filter->set_name("PDF, images, text, RTF and ODT");
    for (const char* t : {"application/pdf", "image/png", "image/jpeg", "image/tiff", "text/plain", "application/rtf",
                          "text/rtf", "application/vnd.oasis.opendocument.text", "application/msword",
                          "application/vnd.openxmlformats-officedocument.wordprocessingml.document"})
        filter->add_mime_type(t);
    auto filters = Gio::ListStore<Gtk::FileFilter>::create();
    filters->append(filter);
    dialog->set_filters(filters);
    auto* win = dynamic_cast<Gtk::Window*>(get_root());
    if (!win) return;
    dialog->open(*win, [this, dialog](const Glib::RefPtr<Gio::AsyncResult>& result) {
        try {
            auto file = dialog->open_finish(result);
            if (file && !file->get_path().empty()) open_file(file->get_path());
        } catch (const Glib::Error&) {
            // dismissed
        }
    });
}

void PreviewPage::on_print() {
    if (!m_job || !have_sheet()) return;
    m_said.set_text("");
    m_job_status.sending(std::filesystem::path(m_source).filename().string() + " to " + m_facts.name);
    Glib::signal_idle().connect_once([this] { submit_print(); });
}

void PreviewPage::submit_print() {
    if (!m_job || !have_sheet()) { m_job_status.fail("Nothing to print."); return; }
    const auto& s = sheet();
    const bool bl = m_borderless.get_active() && s.borderless;
    std::string path;
    try {
        const int fd = Glib::file_open_tmp(path, "pmgr-job-XXXXXX.pdf");
        ::close(fd);
    } catch (const Glib::Error& e) {
        m_job_status.fail(std::string("Not sent: could not make a temporary file (") + e.what() + ").");
        return;
    }
    // s009: read fresh, so a new one applies now; s011: only when "Use calibration" is ticked.
    const auto cal = m_use_cal.get_active() ? find_calibration(m_facts.name, s.pwg, bl, quality()) : std::nullopt;
    // s029: the centring moves and the back's turn go with the calibration.
    const auto reg = m_use_align.get_active() ? find_registration(m_facts.name, s.pwg) : std::nullopt;   // s039
    const std::string sides = duplex();
    const auto front_fix = core::page_fix(reg ? &*reg : nullptr, sides, false, landscape());   // s032
    const auto back_fix = core::page_fix(reg ? &*reg : nullptr, sides, true, landscape());
    if (auto err = compose_pdf(*m_job, core::hmm_to_pt(s.w), core::hmm_to_pt(s.h), area_portrait(), m_place, path,
                               cal ? &*cal : nullptr, front_fix, back_fix, !sides.empty());
        !err.empty()) {
        m_job_status.fail("Not sent: could not compose the sheet (" + err + ").");
        std::remove(path.c_str());
        return;
    }
    std::string err;
    const std::string title = std::filesystem::path(m_source).filename().string();
    const core::Level* level = core::find_level(m_facts, quality());
    const auto src = source();   // s040
    auto options = core::job_options(s, bl, level, src ? &*src : nullptr);
    if (prints_two_sided(m_facts)) options.push_back(core::duplex_option(m_facts, duplex()));   // s028; s036: always long-edge
    const int job = cups::print_file(m_facts.name, path, title, options, err);
    std::remove(path.c_str());
    if (job == 0) {
        m_job_status.fail("Not sent: " + m_facts.name + " refused the job -- " + err + ".");
        return;
    }
    const int n = m_job->pages();
    m_job_status.track(m_facts.name, job, title + ", " + std::to_string(n) + (n == 1 ? " sheet" : " sheets") + " of " +
                                              s.label + (bl ? " borderless" : "") + " at 100%" +
                                              (level ? ", " + core::level_label(*level) : std::string{}) +
                                              (cal ? ", calibrated" : "") +
                                              (reg && !reg->identity() ? ", centred" : "") +
                                              (src ? ", from " + src->label : std::string{}) +
                                              (duplex().empty() ? "" : duplex() == "long" ? ", two-sided (long edge)"
                                                                                          : ", two-sided (short edge)"));
}

// ─────────────────────────────────────────────────────────────────────────────
// s006 -- presets. A preset carries the printer, the sheet, borderless, the
// placement and the scale; applying one sets each control exactly as saved.

void PreviewPage::rebuild_presets(const std::string& select) {
    m_syncing = true;
    std::vector<Glib::ustring> names{"(none)"};
    guint pick = 0;
    for (guint i = 0; i < m_presets.size(); ++i) {
        names.push_back(m_presets[i].name);
        if (m_presets[i].name == select) pick = i + 1;
    }
    m_preset_names->splice(0, m_preset_names->get_n_items(), names);
    m_preset.set_selected(pick);
    m_preset_delete.set_sensitive(pick > 0);
    m_syncing = false;
}

// s054 (Scott: "If none it should be the default page and settings"): the
// printer's default sheet, bordered, portrait, one-sided, centred at 100%,
// no crop marks, its default source and resolution, and its Use calibration /
// Use alignment defaults from the Printers page.
void PreviewPage::reset_to_defaults() {
    core::Preset d;
    d.printer = m_facts.name;
    d.media = m_facts.media_default;
    const auto pref = printer_pref(m_facts.name);
    d.use_calibration = pref.use_calibration;
    d.use_alignment = pref.use_alignment;
    apply_preset(d, true);
}

void PreviewPage::apply_preset(const core::Preset& p, bool defaults) {
    std::string note;
    if (!p.printer.empty() && p.printer != m_facts.name) {
        if (!select_printer || !select_printer(p.printer))   // switches the Printers page; we follow
            note = "Printer \u201C" + p.printer + "\u201D is not here; kept " +
                   (m_facts.name.empty() ? std::string("none") : m_facts.name) + ". ";
    }
    m_syncing = true;
    bool found = false;
    for (guint i = 0; i < m_facts.media.size(); ++i)
        if (m_facts.media[i].pwg == p.media) { m_sheet.set_selected(i); found = true; break; }
    for (guint i = 0; !found && i < m_saved.size(); ++i)   // s048
        if (m_saved[i].pwg == p.media) { m_sheet.set_selected(saved_at() + i); found = true; }
    if (const auto c = core::parse_custom_pwg(p.media); !found && c) {   // s043
        if (const auto why = core::custom_misfit(m_facts, c->first, c->second); why.empty()) {
            if (p.custom_unit >= 0 && m_custom_unit.get_selected() != guint(p.custom_unit)) {   // s054
                m_custom_unit.set_selected(p.custom_unit);
                auto pref = printer_pref(m_facts.name);
                pref.custom_inches = p.custom_unit == 1;
                save_printer_pref(pref);
            }
            show_custom(c->first, c->second);
            m_sheet.set_selected(saved_at() + static_cast<guint>(m_saved.size()));
            found = true;
        } else {
            note += why + " ";
        }
    }
    if (!found && !p.media.empty()) note += "This printer has no " + p.media + "; kept the sheet. ";
    m_borderless.set_active(p.borderless && have_sheet() && sheet().borderless);
    m_across.set_selected(p.across);
    m_across_by.set_value(p.across_in);
    m_down.set_selected(p.down);
    m_down_by.set_value(p.down_in);
    m_scale.set_value(p.scale_pct);
    fill_quality(p.quality);   // "" or not offered here -> the best
    m_use_cal.set_active(p.use_calibration);
    m_use_align.set_active(p.use_alignment);   // s039
    if (!p.source.empty() && !core::find_source(m_sources, p.source))
        note += "This printer has no source \u201C" + p.source + "\u201D; its default. ";
    set_source_key(p.source);   // s040
    m_crop.set_active(p.crop_marks);
    m_orient.set_selected(p.landscape ? 1 : 0);
    if (!p.duplex.empty() && !m_duplex.get_visible()) note += "This printer can't print two-sided; one-sided. ";
    set_duplex(m_duplex.get_visible() ? p.duplex : std::string{});
    m_syncing = false;
    remember_sides();   // s037: a preset's Sides is the printer's last pick too
    remember_sheet();   // s046
    remember_alignment();
    m_preset_name.set_text(p.name);
    sync_controls();
    update();
    if (defaults)
        m_said.set_text(m_facts.name.empty() ? std::string("No printer picked.")
                                             : "Back to " + m_facts.name + "'s default page and settings.");
    else
        m_said.set_text(note.empty() ? "Preset \u201C" + p.name + "\u201D applied." : note);
}

void PreviewPage::on_save_preset() {
    std::string name = m_preset_name.get_text();
    while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back()))) name.pop_back();
    while (!name.empty() && std::isspace(static_cast<unsigned char>(name.front()))) name.erase(0, 1);
    if (name.empty()) { m_said.set_text("Name the preset first."); return; }
    core::Preset p;
    p.name = name;
    p.printer = m_facts.name;
    p.media = have_sheet() ? sheet().pwg : std::string{};
    p.borderless = m_borderless.get_active();
    p.across = static_cast<int>(std::min<guint>(m_across.get_selected(), 2));
    p.across_in = m_across_by.get_value();
    p.down = static_cast<int>(std::min<guint>(m_down.get_selected(), 2));
    p.down_in = m_down_by.get_value();
    p.scale_pct = m_scale.get_value();
    p.quality = quality();
    p.use_calibration = m_use_cal.get_active();
    p.use_alignment = m_use_align.get_active();   // s039
    p.source = source_key();                      // s040
    p.crop_marks = m_crop.get_active();
    p.landscape = landscape();
    p.duplex = duplex();
    if (have_sheet() && sheet().custom) p.custom_unit = custom_inches() ? 1 : 0;   // s054
    const bool replaced = core::presets_find(m_presets, name) != nullptr;
    core::presets_put(m_presets, p);
    if (!core::save_presets(m_presets_file, m_presets)) {
        m_said.set_text("Could not save presets to " + m_presets_file);
        return;
    }
    rebuild_presets(name);
    m_said.set_text(std::string(replaced ? "Updated" : "Saved") + " preset \u201C" + name + "\u201D.");
}

void PreviewPage::on_delete_preset() {
    const guint i = m_preset.get_selected();
    if (i < 1 || i > m_presets.size()) return;
    const std::string name = m_presets[i - 1].name;
    core::presets_remove(m_presets, name);
    core::save_presets(m_presets_file, m_presets);
    rebuild_presets("");
    m_said.set_text("Deleted preset \u201C" + name + "\u201D.");
}

}  // namespace pmgr
