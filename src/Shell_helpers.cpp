#include "Shell.hpp"
#include "Log.hpp"
#include "core/Recents.hpp"

#include <giomm/menuitem.h>
#include <glibmm/miscutils.h>
#include <gtkmm/alertdialog.h>
#include <gdkmm/display.h>
#include <gtkmm/stylecontext.h>

#include <filesystem>

// Shell_helpers.cpp -- HELPERS. Recents bookkeeping and the error alert.

namespace pmgr {

std::string Shell::recents_file() const {  // helper: XDG path (UI-side resolution)
    return (std::filesystem::path(Glib::get_user_data_dir()) / "pmgr" / "recent.json").string();
}

std::string Shell::colour_file() const {  // helper: ~/.config/pmgr/settings.json (beside presets.json)
    return (std::filesystem::path(Glib::get_user_config_dir()) / "pmgr" / "settings.json").string();
}

void Shell::apply_colour() {  // helper: swap the tint class; a custom colour gets its own CSS rule
    for (const auto& t : core::colour::builtin()) remove_css_class("tint-" + t.name);
    remove_css_class("tint-custom");
    const std::string cls = core::colour::css_class(m_colour);
    {   // s055: every tint gets its own rule now, carrying the brightness
        auto display = Gdk::Display::get_default();
        if (display && !m_custom_css) {
            m_custom_css = Gtk::CssProvider::create();
            Gtk::StyleContext::add_provider_for_display(display, m_custom_css, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        }
        if (m_custom_css) m_custom_css->load_from_data(core::colour::tint_css(m_colour));
    }
    add_css_class(cls);
    add_css_class("shade");
    if (auto lg = log::get(log::Area::Shell)) lg->info("colour: {} ({})", cls, m_colour.custom);
}

void Shell::note_recent(const std::string& path) {  // helper: push + persist + repaint
    if (path.empty()) return;
    core::recents_add(m_recents, path);
    core::save_recents(m_recents_file, m_recents);
    rebuild_recents_menu();
}

void Shell::rebuild_recents_menu() {  // helper: repaint the submenu
    if (!m_recents_menu) return;
    m_recents_menu->remove_all();
    const auto names = core::recents_labels(m_recents);
    for (std::size_t i = 0; i < m_recents.size(); ++i) {
        // s027: a menu label reads "_" as a mnemonic (import_ruler.pdf showed
        // as importruler.pdf), so double it to show it.
        std::string label;
        for (char c : names[i]) label += c == '_' ? std::string("__") : std::string(1, c);
        auto item = Gio::MenuItem::create(label, "");
        item->set_action_and_target("recents.open", Glib::Variant<Glib::ustring>::create(m_recents[i]));
        m_recents_menu->append_item(item);
    }
    auto clear_section = Gio::Menu::create();
    clear_section->append("Clear recent", "recents.clear");
    m_recents_menu->append_section("", clear_section);
    if (m_recents_clear) m_recents_clear->set_enabled(!m_recents.empty());
    m_preview.set_recents(m_recents_menu, m_recents.size());   // s027
}

void Shell::show_error(const std::string& heading, const std::string& detail) {  // helper
    auto dialog = Gtk::AlertDialog::create(heading);
    dialog->set_detail(detail);
    dialog->set_modal(true);
    dialog->show(*this);
}

}  // namespace pmgr
