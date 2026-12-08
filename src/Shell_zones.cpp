#include "Look.hpp"
#include "Shell.hpp"
#include "Log.hpp"

#include <gtkmm/headerbar.h>

// Shell_zones.cpp -- ZONES. The window frame and header, the sidebar + stack,
// the pages, and the menu model.

namespace pmgr {

void Shell::build_shell() {  // zone: window + sidebar + stack
    set_title("pmgr");
    set_default_size(1100, 780);

    auto header = Gtk::make_managed<Gtk::HeaderBar>();
    // Brand logo: a symbolic icon from the compiled-in gresource; opens About.
    m_logo_button.set_icon_name("io.github.scott8420.Pmgr");   // s026: the round, glassy icon
    m_logo_button.set_has_frame(false);
    m_logo_button.set_tooltip_text("About pmgr");
    m_logo_button.set_action_name("win.about");
    header->pack_start(m_logo_button);

    m_menu_button.set_icon_name("open-menu-symbolic");
    m_menu_button.set_menu_model(build_menu());
    header->pack_end(m_menu_button);
    set_titlebar(*header);

    m_sidebar.set_stack(m_stack);
    m_sidebar.set_size_request(160, -1);
    if (look::enabled()) {
        // pmgr is a utility: Rouster's look. Teal unless Scott picked another
        // colour (Window colour..., s008).
        add_css_class("look");
        m_colour_file = colour_file();
        m_colour = core::colour::load(m_colour_file);
        apply_colour();
        m_sidebar.add_css_class("sidebar-pane");
    }
    m_stack.set_hexpand(true);
    m_stack.set_vexpand(true);
    m_stack.set_transition_type(Gtk::StackTransitionType::CROSSFADE);

    m_body.append(m_sidebar);
    m_body.append(m_stack);
    set_child(m_body);
}

void Shell::build_pages() {  // zone: Printers, Preview, Dust jacket
    // Printers first, so pmgr opens on it. The other pages follow its pick.
    m_stack.add(m_printers, "printers", "Printers");

    m_preview.printer = [this] { return m_printers.current(); };
    m_preview.on_opened = [this](const std::string& path) { note_recent(path); };
    m_preview.select_printer = [this](const std::string& q) { return m_printers.select(q); };
    m_stack.add(m_preview, "preview", "Preview");

    m_jacket.printer = [this] { return m_printers.current(); };
    m_stack.add(m_jacket, "jacket", "Dust jacket");

    m_printers.on_changed = [this] {
        m_preview.printer_changed();
        m_jacket.printer_changed();
    };
}

Glib::RefPtr<Gio::Menu> Shell::build_menu() {  // zone: hamburger model
    auto menu = Gio::Menu::create();

    auto file = Gio::Menu::create();
    file->append("Open…", "win.open");
    m_recents_menu = Gio::Menu::create();
    file->append_submenu("Open recent", m_recents_menu);
    menu->append_section(file);

    auto app = Gio::Menu::create();
    if (look::enabled()) app->append("Window colour…", "win.colour");
    app->append("Keyboard shortcuts", "win.shortcuts");
    app->append("About pmgr", "win.about");
    app->append("Quit", "win.quit");
    menu->append_section(app);
    return menu;
}

}  // namespace pmgr
