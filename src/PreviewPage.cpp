#include "PreviewPage.hpp"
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
      m_clear("preview.clear", "Clear"),
      m_file("preview.file", "No file open"),
      m_printer("preview.printer"),
      m_preset("preview.preset"),
      m_preset_delete("preview.preset_delete"),
      m_preset_name("preview.preset_name"),
      m_preset_save("preview.preset_save", "Save"),
      m_sheet("preview.sheet"),
      m_borderless("preview.borderless", "Borderless"),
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
    m_sheet.property_selected().signal_changed().connect([this] { if (!m_syncing) { sync_controls(); update(); } });
    m_side.append(m_sheet);
    m_borderless.signal_toggled().connect([this] { if (!m_syncing) update(); });
    m_side.append(m_borderless);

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
    m_use_cal.set_active(true);
    m_use_cal.set_margin_top(8);
    m_use_cal.set_visible(false);
    m_use_cal.set_tooltip_text("Off: send this job at exactly 100%, without the printer's correction. "
                               "The calibration itself is kept (Printers page to change or reset it).");
    m_use_cal.signal_toggled().connect([this] { if (!m_syncing) update(); });
    m_side.append(m_use_cal);
    m_side.append(m_cal);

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

bool PreviewPage::have_sheet() const { return m_sheet.get_selected() < m_facts.media.size(); }
const core::MediaSize& PreviewPage::sheet() const { return m_facts.media.at(m_sheet.get_selected()); }

core::Rect PreviewPage::area() const {
    const auto& s = sheet();
    const double w = core::hmm_to_pt(s.w), h = core::hmm_to_pt(s.h);
    if (m_borderless.get_active() && s.borderless) return {0, 0, w, h};
    const auto& m = s.margins;
    return {core::hmm_to_pt(m.left), core::hmm_to_pt(m.top),
            w - core::hmm_to_pt(m.left) - core::hmm_to_pt(m.right),
            h - core::hmm_to_pt(m.top) - core::hmm_to_pt(m.bottom)};
}

void PreviewPage::printer_changed() {
    const auto* p = printer ? printer() : nullptr;
    const std::string keep = have_sheet() ? sheet().pwg : std::string{};
    m_facts = p ? *p : core::PrinterFacts{};
    m_printer.set_text(p ? (p->info.empty() ? p->name : p->info) : "No printer (see Printers)");

    m_syncing = true;
    std::vector<Glib::ustring> names;
    guint pick = 0;
    for (guint i = 0; i < m_facts.media.size(); ++i) {
        const auto& m = m_facts.media[i];
        names.push_back(m.label + "  " + core::fmt_size(m.w, m.h));
        if (m.pwg == (keep.empty() ? m_facts.media_default : keep)) pick = i;
    }
    m_sheet_names->splice(0, m_sheet_names->get_n_items(), names);
    if (!names.empty()) m_sheet.set_selected(pick);
    // s012: a new printer, or a new default for it on the Printers page, resets
    // Resolution and Use calibration to the printer's defaults; otherwise the
    // job's own picks stay.
    const auto pref = printer_pref(m_facts.name);
    if (!(pref == m_pref_seen)) {
        m_pref_seen = pref;
        fill_quality("");
        m_use_cal.set_active(pref.use_calibration);
    } else {
        fill_quality(quality());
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
    const bool can_bl = have_sheet() && sheet().borderless;
    m_borderless.set_sensitive(can_bl);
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

    const int n = m_job ? m_job->pages() : 0;
    m_page = std::clamp(m_page, 0, std::max(0, n - 1));
    m_page_of.set_text(n ? "Page " + std::to_string(m_page + 1) + " of " + std::to_string(n) : "");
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
    m_use_cal.set_visible(cal.has_value());
    m_cal.set_visible(cal.has_value());
    m_cal.remove_css_class("ok");
    m_cal.remove_css_class("dim");
    if (cal && !m_use_cal.get_active()) {
        m_cal.set_text("Calibration off for this job: it goes at exactly 100%, so " + m_facts.name +
                       " will shrink or stretch it as the ruler test showed.");
        m_cal.add_css_class("dim");
    } else if (cal) {
        const std::string buf = "Calibrated for " + m_facts.name + ": " + core::describe(*cal) + ".";
        m_cal.set_text(buf);
        m_cal.add_css_class("ok");
    }
    if (!m_job || !have_sheet()) {
        m_gaps.set_text(!have_sheet() ? "Pick a printer on the Printers page." : "Open a PDF, an image, text, RTF or ODT.");
        m_view.queue_draw();
        return;
    }
    double w = 0, h = 0;
    m_job->page_size(m_page, w, h);
    const auto& s = sheet();
    const auto r = core::place(w, h, core::hmm_to_pt(s.w), core::hmm_to_pt(s.h), area(), m_place);
    std::string t = "Page " + inches(w) + " x " + inches(h) + " at " + std::to_string(int(std::lround(m_place.scale * 100))) +
                    "%.\nFrom the sheet's edges: left " + inches(r.left) + ", right " + inches(r.right) +
                    ", top " + inches(r.top) + ", bottom " + inches(r.bottom) + ".";
    if (!r.on_sheet) t += "\nPart of the page is off the sheet and will not print.";
    else if (!r.in_area) t += "\nThe page reaches past the printable area (dashed). Anything drawn there will not print.";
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
    const auto& s = sheet();
    const double sw = core::hmm_to_pt(s.w), sh = core::hmm_to_pt(s.h);
    const double pad = 34;
    const double k = std::min((W - 2 * pad) / sw, (H - 2 * pad) / sh);
    if (k <= 0) return;
    const double ox = (W - sw * k) / 2, oy = (H - sh * k) / 2;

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
    if (m_job) {
        double w = 0, h = 0;
        m_job->page_size(m_page, w, h);
        r = core::place(w, h, sw, sh, area(), m_place);
        cr->save();
        cr->rectangle(0, 0, sw, sh);
        cr->clip();
        cr->translate(r.content.x, r.content.y);
        cr->scale(m_place.scale, m_place.scale);
        cr->rectangle(0, 0, w, h);
        cr->clip();
        m_job->draw(cr, m_page);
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

    if (!m_job) return;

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
    if (auto err = compose_pdf(*m_job, core::hmm_to_pt(s.w), core::hmm_to_pt(s.h), area(), m_place, path,
                               cal ? &*cal : nullptr);
        !err.empty()) {
        m_job_status.fail("Not sent: could not compose the sheet (" + err + ").");
        std::remove(path.c_str());
        return;
    }
    std::string err;
    const std::string title = std::filesystem::path(m_source).filename().string();
    const core::Level* level = core::find_level(m_facts, quality());
    const int job = cups::print_file(m_facts.name, path, title, core::job_options(s, bl, level), err);
    std::remove(path.c_str());
    if (job == 0) {
        m_job_status.fail("Not sent: " + m_facts.name + " refused the job -- " + err + ".");
        return;
    }
    const int n = m_job->pages();
    m_job_status.track(m_facts.name, job, title + ", " + std::to_string(n) + (n == 1 ? " sheet" : " sheets") + " of " +
                                              s.label + (bl ? " borderless" : "") + " at 100%" +
                                              (level ? ", " + core::level_label(*level) : std::string{}) +
                                              (cal ? ", calibrated" : ""));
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

void PreviewPage::apply_preset(const core::Preset& p) {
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
    if (!found && !p.media.empty()) note += "This printer has no " + p.media + "; kept the sheet. ";
    m_borderless.set_active(p.borderless && have_sheet() && sheet().borderless);
    m_across.set_selected(p.across);
    m_across_by.set_value(p.across_in);
    m_down.set_selected(p.down);
    m_down_by.set_value(p.down_in);
    m_scale.set_value(p.scale_pct);
    fill_quality(p.quality);   // "" or not offered here -> the best
    m_use_cal.set_active(p.use_calibration);
    m_syncing = false;
    m_preset_name.set_text(p.name);
    sync_controls();
    update();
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
