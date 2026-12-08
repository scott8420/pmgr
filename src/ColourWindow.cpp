#include "ColourWindow.hpp"
#include "Registry.hpp"

#include <gdkmm/rgba.h>
#include <gtkmm/colordialog.h>
#include <gtkmm/drawingarea.h>
#include <gtkmm/flowbox.h>
#include <gtkmm/headerbar.h>

#include <cairomm/context.h>

#include <cmath>

namespace pmgr {

namespace col = core::colour;

namespace {

// A small picture of a tint: the three-stop gradient with the accent glow.
void paint_tint(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h, const col::Tint& t) {
    auto rgb = [](col::Rgb c, double a, const Cairo::RefPtr<Cairo::LinearGradient>& g, double at) {
        g->add_color_stop_rgba(at, c.r / 255.0, c.g / 255.0, c.b / 255.0, a);
    };
    const double r = 8;
    cr->begin_new_sub_path();
    cr->arc(w - r, r, r, -M_PI / 2, 0);
    cr->arc(w - r, h - r, r, 0, M_PI / 2);
    cr->arc(r, h - r, r, M_PI / 2, M_PI);
    cr->arc(r, r, r, M_PI, 3 * M_PI / 2);
    cr->close_path();
    cr->clip_preserve();
    auto lin = Cairo::LinearGradient::create(0, 0, w * 0.35, h);
    rgb(t.a, 1, lin, 0);
    rgb(t.b, 1, lin, 0.55);
    rgb(t.c, 1, lin, 1);
    cr->set_source(lin);
    cr->fill_preserve();
    auto glow = Cairo::RadialGradient::create(w * 0.75, h * 0.15, 0, w * 0.75, h * 0.15, w * 0.6);
    glow->add_color_stop_rgba(0, t.accent.r / 255.0, t.accent.g / 255.0, t.accent.b / 255.0, 0.55);
    glow->add_color_stop_rgba(1, t.accent.r / 255.0, t.accent.g / 255.0, t.accent.b / 255.0, 0);
    cr->set_source(glow);
    cr->fill();
}

Gdk::RGBA to_rgba(col::Rgb c) {
    Gdk::RGBA x;
    x.set_rgba(c.r / 255.0, c.g / 255.0, c.b / 255.0, 1.0);
    return x;
}

col::Rgb from_rgba(const Gdk::RGBA& x) {
    auto ch = [](double v) { return static_cast<int>(std::lround(v * 255)); };
    return {ch(x.get_red()), ch(x.get_green()), ch(x.get_blue())};
}

std::string title_case(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

}  // namespace

ColourWindow::ColourWindow(Gtk::Window& parent, const col::Settings& now) : m_now(now) {
    set_name("shell.colour");
    registry::add("shell.colour", this);
    set_title("Window colour");
    set_modal(true);
    set_resizable(false);
    set_transient_for(parent);
    set_hide_on_close(true);
    add_css_class("look");   // it wears the colour it is choosing
    auto* hb = Gtk::make_managed<Gtk::HeaderBar>();
    hb->set_show_title_buttons(true);
    set_titlebar(*hb);

    auto* page = Gtk::make_managed<widgets::Box>(widgets::unregistered, "shell.colour.page", Gtk::Orientation::VERTICAL, 12);
    page->set_margin(20);

    auto* intro = Gtk::make_managed<widgets::Label>(widgets::unregistered, "shell.colour.intro",
                                                    "Pick one of the Rouster tints, or any colour of your own.");
    intro->set_xalign(0);
    intro->add_css_class("dim-label");
    page->append(*intro);

    auto* flow = Gtk::make_managed<Gtk::FlowBox>();
    flow->set_selection_mode(Gtk::SelectionMode::NONE);
    flow->set_max_children_per_line(6);
    flow->set_min_children_per_line(6);
    flow->set_row_spacing(6);
    flow->set_column_spacing(6);
    flow->set_homogeneous(true);

    auto swatch = [&](Gtk::FlowBox* into, const std::string& name, const std::string& label, std::function<col::Tint()> tint) {
        auto* b = Gtk::make_managed<Gtk::Button>();
        b->set_has_frame(false);
        b->add_css_class("swatch");
        b->set_tooltip_text(label);
        auto* box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 4);
        auto* da = Gtk::make_managed<Gtk::DrawingArea>();
        da->set_content_width(72);
        da->set_content_height(48);
        da->set_draw_func([tint](const Cairo::RefPtr<Cairo::Context>& cr, int w, int h) { paint_tint(cr, w, h, tint()); });
        box->append(*da);
        auto* l = Gtk::make_managed<Gtk::Label>(label);
        l->add_css_class("caption");
        box->append(*l);
        b->set_child(*box);
        m_swatches.emplace_back(name, b);
        into->append(*b);
        return std::make_pair(b, da);
    };

    for (const auto& t : col::builtin()) {
        auto [b, da] = swatch(flow, t.name, title_case(t.name), [t] { return t; });
        b->signal_clicked().connect([this, name = t.name] {
            auto s = m_now;
            s.tint = name;
            choose(s);
        });
    }
    page->append(*flow);

    // Custom: its swatch re-applies the saved custom colour; the colour button
    // beside it picks a new one.
    auto* custom_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 12);
    auto* custom_flow = Gtk::make_managed<Gtk::FlowBox>();
    custom_flow->set_selection_mode(Gtk::SelectionMode::NONE);
    custom_flow->set_max_children_per_line(1);
    auto [cb, cda] = swatch(custom_flow, "custom", "Custom", [this] {
        return col::derive(col::parse_hex(m_now.custom).value_or(col::Rgb{45, 212, 191}));
    });
    m_custom_paint = cda;
    cb->signal_clicked().connect([this] {
        auto s = m_now;
        s.tint = "custom";
        choose(s);
    });
    custom_row->append(*custom_flow);

    auto* pick = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 6);
    pick->set_valign(Gtk::Align::CENTER);
    auto* pick_label = Gtk::make_managed<widgets::Label>(widgets::unregistered, "shell.colour.custom_label",
                                                         "Your own colour (the glow; the background is a dark shade of it):");
    pick_label->set_xalign(0);
    pick->append(*pick_label);
    auto* pick_line = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 10);
    auto dialog = Gtk::ColorDialog::create();
    dialog->set_title("Custom window colour");
    dialog->set_with_alpha(false);
    m_custom_button = Gtk::make_managed<Gtk::ColorDialogButton>(dialog);
    m_custom_button->set_rgba(to_rgba(col::parse_hex(m_now.custom).value_or(col::Rgb{45, 212, 191})));
    pick_line->append(*m_custom_button);
    m_custom_hex = Gtk::make_managed<widgets::Label>(widgets::unregistered, "shell.colour.custom_hex", m_now.custom);
    m_custom_hex->set_selectable(true);
    m_custom_hex->add_css_class("dim-label");
    pick_line->append(*m_custom_hex);
    pick->append(*pick_line);
    custom_row->append(*pick);
    page->append(*custom_row);

    m_custom_button->property_rgba().signal_changed().connect([this] {
        const std::string hex = col::to_hex(from_rgba(m_custom_button->get_rgba()));
        if (hex == m_now.custom && m_now.tint == "custom") return;
        auto s = m_now;
        s.custom = hex;
        s.tint = "custom";
        choose(s);
    });

    // s055 (Scott: "how dark the window looks in darkmode"): the background's
    // brightness, for any tint. Applies as it moves; kept with the colour.
    auto* bright_row = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 10);
    auto* bl = Gtk::make_managed<Gtk::Label>("Brightness");
    bright_row->append(*bl);
    auto* dark = Gtk::make_managed<Gtk::Label>("Darker");
    dark->add_css_class("dim-label");
    bright_row->append(*dark);
    auto* scale = Gtk::make_managed<Gtk::Scale>(Gtk::Orientation::HORIZONTAL);
    scale->set_range(-50, 50);
    scale->set_increments(5, 10);
    scale->set_digits(0);
    scale->set_draw_value(false);
    scale->add_mark(0, Gtk::PositionType::BOTTOM, "");
    scale->set_hexpand(true);
    scale->set_value(m_now.brightness);
    scale->set_tooltip_text("How light or dark the window's background is (the middle is the tint as made)");
    bright_row->append(*scale);
    auto* light = Gtk::make_managed<Gtk::Label>("Lighter");
    light->add_css_class("dim-label");
    bright_row->append(*light);
    auto* reset = Gtk::make_managed<Gtk::Button>("Reset");
    reset->set_tooltip_text("Back to the tint as made");
    reset->signal_clicked().connect([scale] { scale->set_value(0); });
    bright_row->append(*reset);
    scale->signal_value_changed().connect([this, scale] {
        const int v = static_cast<int>(std::lround(scale->get_value()));
        if (v == m_now.brightness) return;
        auto s = m_now;
        s.brightness = v;
        choose(s);
    });
    page->append(*bright_row);

    set_child(*page);
    mark();
}

void ColourWindow::choose(const col::Settings& s) {
    m_now = s;
    mark();
    if (on_pick) on_pick(m_now);
}

void ColourWindow::mark() {
    const std::string cls = col::css_class(m_now);
    const std::string chosen = cls.substr(5);   // drop "tint-"
    for (const auto& t : col::builtin()) remove_css_class("tint-" + t.name);
    remove_css_class("tint-custom");
    add_css_class(cls);
    add_css_class("shade");   // s055: the shell's rule carries the brightness
    for (auto& [name, b] : m_swatches) {
        if (name == chosen) b->add_css_class("chosen");
        else b->remove_css_class("chosen");
    }
    if (m_custom_hex) m_custom_hex->set_text(m_now.custom);
    if (m_custom_paint) m_custom_paint->queue_draw();
}

}  // namespace pmgr
