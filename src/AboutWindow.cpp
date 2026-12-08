#include "AboutWindow.hpp"
#include "widgets/Widgets.hpp"
#include "Registry.hpp"

#include <gtkmm/box.h>
#include <gtkmm/enums.h>
#include <gtkmm/grid.h>
#include <gtkmm/headerbar.h>
#include <gtkmm/linkbutton.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/stack.h>
#include <gtkmm/stackswitcher.h>

#include <cairo.h>
#include <cups/cups.h>
#include <gtk/gtk.h>
#include <poppler.h>
#include <spdlog/version.h>

#include <string>

#ifndef PMGR_VERSION
#define PMGR_VERSION "0.1.0"
#endif

namespace pmgr {

namespace {

constexpr const char* kStep = "s052";

Gtk::Label* text(const std::string& markup, bool dim = false, bool centre = true) {
    auto* l = Gtk::make_managed<Gtk::Label>();
    l->set_markup(markup);
    l->set_wrap(true);
    l->set_max_width_chars(48);
    l->set_justify(centre ? Gtk::Justification::CENTER : Gtk::Justification::LEFT);
    l->set_xalign(centre ? 0.5f : 0.0f);
    if (dim) l->add_css_class("dim-label");
    return l;
}

Gtk::Box* column() {
    auto* b = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 10);
    b->set_margin(24);
    return b;
}

std::string v3(int a, int b, int c) { return std::to_string(a) + "." + std::to_string(b) + "." + std::to_string(c); }

}  // namespace

AboutWindow::AboutWindow(Gtk::Window& parent) {
    set_name("shell.about");
    registry::add("shell.about", this);

    set_title("About pmgr");
    set_modal(true);
    set_resizable(true);          // s026: fixed by size request below; a non-resizable
    set_default_size(500, 600);   // window would take the wrapped labels' natural width
    set_transient_for(parent);
    set_hide_on_close(true);   // singleton: X hides, never destructs mid-session

    // s026 (Scott: "the about dlg needs to be updated with tabs, credits and
    // acknowledgments"): three pages, switched from the header bar.
    auto* stack = Gtk::make_managed<widgets::Stack>(widgets::unregistered, "shell.about.stack");
    stack->set_transition_type(Gtk::StackTransitionType::CROSSFADE);
    stack->set_vhomogeneous(false);
    stack->set_size_request(500, 520);
    stack->set_hhomogeneous(false);

    auto* hb = Gtk::make_managed<Gtk::HeaderBar>();
    hb->set_show_title_buttons(true);
    auto* tabs = Gtk::make_managed<Gtk::StackSwitcher>();
    tabs->set_stack(*stack);
    hb->set_title_widget(*tabs);
    set_titlebar(*hb);

    // ── About ────────────────────────────────────────────────────────────
    {
        auto* page = column();
        auto* logo = Gtk::make_managed<widgets::Image>(widgets::unregistered, "shell.about.logo");
        logo->set_from_icon_name("io.github.scott8420.Pmgr");   // the round, glassy app icon
        logo->set_pixel_size(128);
        page->append(*logo);
        page->append(*text("<span size='xx-large' weight='bold'>pmgr</span>"));
        page->append(*text(std::string("Version ") + PMGR_VERSION + "  ·  " + kStep, true));
        page->append(*text("<b>Print at exactly 100%, placed where you say.</b>"));
        page->append(*text("A print manager for CUPS on Linux. pmgr composes the exact sheet itself and sends it "
                           "unscaled, corrected by a calibration measured per printer, sheet and resolution. "
                           "PDF, images, text, RTF and ODT; placement from any edge, portrait or landscape, crop "
                           "marks, presets, and a dust-jacket fit check.",
                           true));
        auto* link = Gtk::make_managed<Gtk::LinkButton>("https://github.com/scott8420/pmgr",
                                                        "github.com/scott8420/pmgr");
        link->set_halign(Gtk::Align::CENTER);
        page->append(*link);
        stack->add(*page, "about", "About");
    }

    // ── Credits ──────────────────────────────────────────────────────────
    {
        auto* page = column();
        {
            auto* h = text("<span size='large' weight='bold'>Written by</span>");
            h->set_margin_top(10);
            page->append(*h);
        }
        page->append(*text("Scott"));
        {
            auto* h = text("<span size='large' weight='bold'>Built with</span>");
            h->set_margin_top(10);
            page->append(*h);
        }
        page->append(*text("Claude (Anthropic), through Claude Code, working to Scott's requirements, "
                           "measurements and printouts.",
                           true));
        {
            auto* h = text("<span size='large' weight='bold'>Seeded from</span>");
            h->set_margin_top(10);
            page->append(*h);
        }
        page->append(*text("Cairn, Scott's C++23 / gtkmm 4 starter: the shell, the look (Rouster's skin), the "
                           "resource pipeline and this window's hide-on-close lifetime.",
                           true));
        {
            auto* h = text("<span size='large' weight='bold'>Tested on</span>");
            h->set_margin_top(10);
            page->append(*h);
        }
        page->append(*text("A Brother HL-L2360D at 600 dpi, with a steel rule.", true));
        stack->add(*page, "credits", "Credits");
    }

    // ── Acknowledgments ──────────────────────────────────────────────────
    {
        auto* page = column();
        page->append(*text("pmgr stands on these. Versions are the ones this copy runs with.", true));
        auto* g = Gtk::make_managed<Gtk::Grid>();
        g->set_row_spacing(8);
        g->set_column_spacing(14);
        g->set_margin_top(6);
        int r = 0;
        auto row = [&](const std::string& name, const std::string& version, const std::string& what,
                       const std::string& licence) {
            g->attach(*text("<b>" + name + "</b>" + (version.empty() ? "" : "  <small>" + version + "</small>"),
                            false, false),
                      0, r);
            g->attach(*text("<small>" + licence + "</small>", true, false), 1, r);
            ++r;
            auto* w = text("<small>" + what + "</small>", true, false);
            w->set_max_width_chars(60);
            g->attach(*w, 0, r, 2, 1);
            ++r;
        };
        row("GTK 4", v3(gtk_get_major_version(), gtk_get_minor_version(), gtk_get_micro_version()),
            "the toolkit: windows, widgets, drawing", "LGPL-2.1-or-later");
        row("gtkmm, glibmm, cairomm, pangomm", "", "the C++ bindings pmgr is written against", "LGPL-2.1-or-later");
        row("GLib and Pango", "", "the platform underneath GTK, and text layout", "LGPL-2.1-or-later");
        row("cairo", cairo_version_string(), "every sheet pmgr sends: PDF pages and the 600 dpi raster",
            "LGPL-2.1 or MPL-1.1");
        row("Poppler", poppler_get_version(), "reads and renders PDF pages for Preview and printing",
            "GPL-2.0-or-later");
        row("CUPS (libcups)", v3(CUPS_VERSION_MAJOR, CUPS_VERSION_MINOR, CUPS_VERSION_PATCH),
            "printers, their options and PPDs, jobs and their status, PWG raster", "Apache-2.0");
        row("spdlog and {fmt}", v3(SPDLOG_VER_MAJOR, SPDLOG_VER_MINOR, SPDLOG_VER_PATCH), "logging", "MIT");
        row("nlohmann/json", "3.11.3", "settings, presets, calibrations", "MIT");
        row("LibreOffice", "", "converts RTF and ODT to PDF; run as a separate program when installed",
            "MPL-2.0");
        page->append(*g);
        auto* scroll = Gtk::make_managed<Gtk::ScrolledWindow>();
        scroll->set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
        scroll->set_child(*page);
        scroll->set_max_content_width(500);
        scroll->set_min_content_height(470);
        stack->add(*scroll, "thanks", "Acknowledgments");
    }

    auto* outer = Gtk::make_managed<widgets::Box>(widgets::unregistered, "shell.about.page",
                                                   Gtk::Orientation::VERTICAL);
    outer->append(*stack);
    auto* close_btn = Gtk::make_managed<widgets::Button>(widgets::unregistered, "shell.about.close", "Close");
    close_btn->add_css_class("suggested-action");
    close_btn->set_halign(Gtk::Align::CENTER);
    close_btn->set_margin_bottom(18);
    close_btn->signal_clicked().connect([this]() { close(); });
    outer->append(*close_btn);
    set_child(*outer);
}

AboutWindow::~AboutWindow() {
    registry::remove(this);
}

}  // namespace pmgr
