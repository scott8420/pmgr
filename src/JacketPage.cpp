#include "JacketPage.hpp"
#include "core/Ruler.hpp"   // hmm_to_pt, kPtPerInch

#include <gtkmm/label.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace pmgr {

namespace {

Gtk::Label* caption(const std::string& text) {
    auto l = Gtk::make_managed<Gtk::Label>(text);
    l->set_xalign(0.0f);
    l->add_css_class("dim");
    l->set_margin_top(10);
    return l;
}

std::string in(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.3f", v);
    std::string s(buf);
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    if (s == "-0") s = "0";
    return s + " in";
}

}  // namespace

JacketPage::JacketPage(std::string_view name)
    : widgets::Box(name, Gtk::Orientation::HORIZONTAL, 0),
      m_side("jacket.side", Gtk::Orientation::VERTICAL, 4),
      m_board_w("jacket.board_w"), m_board_h("jacket.board_h"),
      m_spine("jacket.spine"), m_flap("jacket.flap"), m_wrap("jacket.wrap"),
      m_printer("jacket.printer"),
      m_sheet("jacket.sheet"),
      m_borderless("jacket.borderless", "Borderless"),
      m_result("jacket.result"),
      m_view("jacket.view") {
    m_side.set_size_request(300, -1);
    m_side.set_hexpand(false);
    m_side.set_margin(18);
    m_side.set_margin_end(6);

    auto row = [this](const char* text, widgets::SpinButton& s, double v, double hi) {
        auto r = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 6);
        auto l = Gtk::make_managed<Gtk::Label>(text);
        l->set_xalign(0.0f);
        l->set_hexpand(true);
        r->append(*l);
        s.set_adjustment(Gtk::Adjustment::create(v, 0, hi, 0.125, 0.5));
        s.set_digits(3);
        s.set_numeric(true);
        s.set_width_chars(6);
        s.signal_value_changed().connect([this] { if (!m_syncing) update(); });
        r->append(s);
        r->append(*Gtk::make_managed<Gtk::Label>("in"));
        m_side.append(*r);
    };
    m_side.append(*caption("The book"));
    row("Board width", m_board_w, m_spec.board_w, 20);
    row("Board height", m_board_h, m_spec.board_h, 20);
    row("Spine", m_spine, m_spec.spine, 6);
    m_side.append(*caption("The jacket"));
    row("Each flap", m_flap, m_spec.flap, 8);
    row("Joints and wrap", m_wrap, m_spec.wrap, 2);

    m_side.append(*caption("Printer"));
    m_printer.set_xalign(0.0f);
    m_printer.set_ellipsize(Pango::EllipsizeMode::END);
    m_side.append(m_printer);
    m_side.append(*caption("Sheet"));
    m_sheet_names = Gtk::StringList::create({});
    m_sheet.set_model(m_sheet_names);
    m_sheet.property_selected().signal_changed().connect([this] { if (!m_syncing) update(); });
    m_side.append(m_sheet);
    m_borderless.signal_toggled().connect([this] { if (!m_syncing) update(); });
    m_side.append(m_borderless);

    m_result.set_xalign(0.0f);
    m_result.set_wrap(true);
    m_result.set_max_width_chars(36);
    m_result.set_margin_top(14);
    m_side.append(m_result);
    append(m_side);

    m_view.set_hexpand(true);
    m_view.set_vexpand(true);
    m_view.set_margin(18);
    m_view.set_draw_func([this](const Cairo::RefPtr<Cairo::Context>& cr, int w, int h) { draw(cr, w, h); });
    append(m_view);

    signal_map().connect([this] { printer_changed(); });
    update();
}

bool JacketPage::have_sheet() const { return m_sheet.get_selected() < m_facts.media.size(); }

void JacketPage::usable(double& w, double& h) const {
    const auto& s = m_facts.media.at(m_sheet.get_selected());
    const bool bl = m_borderless.get_active() && s.borderless;
    const auto& m = s.margins;
    w = (s.w - (bl ? 0 : m.left + m.right)) / double(core::kHmmPerInch);
    h = (s.h - (bl ? 0 : m.top + m.bottom)) / double(core::kHmmPerInch);
}

void JacketPage::printer_changed() {
    const auto* p = printer ? printer() : nullptr;
    const std::string keep = have_sheet() ? m_facts.media[m_sheet.get_selected()].pwg : std::string{};
    m_facts = p ? *p : core::PrinterFacts{};
    m_printer.set_text(p ? (p->info.empty() ? p->name : p->info) : "No printer (see Printers)");
    m_syncing = true;
    std::vector<Glib::ustring> names;
    guint pick = 0, biggest = 0;
    for (guint i = 0; i < m_facts.media.size(); ++i) {
        const auto& m = m_facts.media[i];
        names.push_back(m.label + "  " + core::fmt_size(m.w, m.h));
        if (m.h > m_facts.media[biggest].h) biggest = i;
        if (!keep.empty() && m.pwg == keep) pick = i + 1;
    }
    m_sheet_names->splice(0, m_sheet_names->get_n_items(), names);
    // A jacket wants the biggest sheet the printer takes, unless one was picked.
    if (!names.empty()) m_sheet.set_selected(pick ? pick - 1 : biggest);
    m_syncing = false;
    update();
}

void JacketPage::update() {
    m_spec = {m_board_w.get_value(), m_board_h.get_value(), m_spine.get_value(), m_flap.get_value(),
              m_wrap.get_value()};
    const bool can_bl = have_sheet() && m_facts.media[m_sheet.get_selected()].borderless;
    m_borderless.set_sensitive(can_bl);
    if (!can_bl && m_borderless.get_active()) { m_syncing = true; m_borderless.set_active(false); m_syncing = false; }
    if (!have_sheet()) {
        m_result.set_text("Pick a printer on the Printers page.");
        m_view.queue_draw();
        return;
    }
    double uw = 0, uh = 0;
    usable(uw, uh);
    m_fit = core::fit_jacket(m_spec, uw, uh);
    const bool bl = m_borderless.get_active();
    std::string t = "Flat jacket: " + in(m_fit.w) + " x " + in(m_fit.h) + ".\n";
    t += std::string(bl ? "The sheet" : "The printable area") + ": " + in(m_fit.usable_long) + " x " +
         in(m_fit.usable_short) + ".\n\n";
    if (m_fit.fits)
        t += "It fits, with " + in(m_fit.spare_long) + " to spare along the sheet and " + in(m_fit.spare_short) +
             " across.\n";
    else if (m_fit.spare_long < 0)
        t += "Too long by " + in(-m_fit.spare_long) + ".\n";
    else
        t += "Too tall by " + in(-m_fit.spare_short) + ".\n";
    t += "Thickest spine with " + in(m_spec.flap) + " flaps: " + (m_fit.max_spine > 0 ? in(m_fit.max_spine) : "none") +
         ".\nWidest flaps with a " + in(m_spec.spine) + " spine: " + (m_fit.max_flap > 0 ? in(m_fit.max_flap) : "none") + ".";
    m_result.set_text(t);
    m_result.remove_css_class("ok");
    m_result.remove_css_class("stop");
    m_result.add_css_class(m_fit.fits ? "ok" : "stop");
    m_view.queue_draw();
}

// The sheet laid landscape (long side across), the usable area dashed, and
// the jacket centred on it, cut into its panels: flap | back | spine | front | flap.
void JacketPage::draw(const Cairo::RefPtr<Cairo::Context>& cr, int W, int H) {
    if (!have_sheet()) return;
    const auto& s = m_facts.media[m_sheet.get_selected()];
    const double sl = std::max(s.w, s.h) / double(core::kHmmPerInch), ss = std::min(s.w, s.h) / double(core::kHmmPerInch);
    const double k = std::min((W - 20.0) / sl, (H - 60.0) / ss);
    if (k <= 0) return;
    const double ox = (W - sl * k) / 2, oy = (H - ss * k) / 2;
    auto X = [&](double x) { return ox + x * k; };
    auto Y = [&](double y) { return oy + y * k; };

    cr->set_source_rgba(0, 0, 0, 0.35);
    cr->rectangle(X(0) + 4, Y(0) + 6, sl * k, ss * k);
    cr->fill();
    cr->set_source_rgb(1, 1, 1);
    cr->rectangle(X(0), Y(0), sl * k, ss * k);
    cr->fill();

    // the jacket, centred
    const double jx = (sl - m_fit.w) / 2, jy = (ss - m_fit.h) / 2;
    const double panels[] = {m_spec.flap, m_spec.board_w + m_spec.wrap / 4, m_spec.spine + m_spec.wrap / 2,
                             m_spec.board_w + m_spec.wrap / 4, m_spec.flap};
    const char* names[] = {"flap", "back", "spine", "front", "flap"};
    double x = jx;
    cr->select_font_face("Sans", Cairo::ToyFontFace::Slant::NORMAL, Cairo::ToyFontFace::Weight::NORMAL);
    cr->set_font_size(11);
    for (int i = 0; i < 5; ++i) {
        const double tint = (i == 2) ? 0.80 : (i == 0 || i == 4) ? 0.93 : 0.87;
        cr->set_source_rgb(tint, tint + 0.03, 1.0);
        cr->rectangle(X(x), Y(jy), panels[i] * k, m_fit.h * k);
        cr->fill();
        cr->set_source_rgb(0.3, 0.35, 0.5);
        cr->set_line_width(1);
        cr->rectangle(X(x), Y(jy), panels[i] * k, m_fit.h * k);
        cr->stroke();
        Cairo::TextExtents te;
        cr->get_text_extents(names[i], te);
        if (te.x_advance < panels[i] * k - 4) {
            cr->move_to(X(x + panels[i] / 2) - te.x_advance / 2, Y(jy + m_fit.h / 2));
            cr->show_text(names[i]);
        }
        x += panels[i];
    }

    // the usable area, dashed
    const bool bl = m_borderless.get_active() && s.borderless;
    if (!bl) {
        double uw = 0, uh = 0;
        usable(uw, uh);
        const double ul = std::max(uw, uh), us = std::min(uw, uh);
        cr->set_source_rgba(0.4, 0.4, 0.4, 0.8);
        cr->set_line_width(1);
        cr->set_dash(std::vector<double>{4, 3}, 0);
        cr->rectangle(X((sl - ul) / 2), Y((ss - us) / 2), ul * k, us * k);
        cr->stroke();
        cr->unset_dash();
    }
    cr->set_source_rgb(0.08, 0.08, 0.1);
    cr->set_line_width(1.5);
    cr->rectangle(X(0), Y(0), sl * k, ss * k);
    cr->stroke();

    if (!m_fit.fits) {
        cr->set_source_rgb(0.9, 0.25, 0.3);
        cr->set_line_width(2);
        cr->rectangle(X(jx), Y(jy), m_fit.w * k, m_fit.h * k);
        cr->stroke();
    }
}

}  // namespace pmgr
