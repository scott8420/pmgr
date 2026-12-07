#include "Shell.hpp"
#include "AboutWindow.hpp"
#include "ColourWindow.hpp"
#include "ShortcutsDialog.hpp"
#include "Log.hpp"
#include "core/Recents.hpp"

#include <filesystem>

// Shell_handlers.cpp -- HANDLERS. What a user action actually does.

namespace pmgr {

void Shell::on_open() {  // handler: Ctrl+O -> the Preview page's Open...
    m_stack.set_visible_child("preview");
    m_preview.choose_file();
}

// `pmgr FILE` / "Open with pmgr" / a recent: show the Preview page with it.
void Shell::open_for_print(const std::string& path) {  // handler
    m_stack.set_visible_child("preview");
    m_preview.open_file(path);
}

void Shell::on_recent_open(const std::string& path) {  // handler: open a recent
    if (path.empty()) return;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        core::recents_remove(m_recents, path);
        core::save_recents(m_recents_file, m_recents);
        rebuild_recents_menu();
        if (auto lg = log::get(log::Area::Recents)) lg->warn("open '{}': gone -- pruned", path);
        show_error("“" + std::filesystem::path(path).filename().string() + "” is not there any more",
                   "It has been taken off the recent list.");
        return;
    }
    open_for_print(path);
}

void Shell::on_recent_clear() {  // handler: empty the recents list
    m_recents.clear();
    core::save_recents(m_recents_file, m_recents);
    rebuild_recents_menu();
}

void Shell::on_shortcuts() {  // handler: the keyboard reference (renders from core::shortcut_registry)
    if (!m_shortcuts) m_shortcuts = std::make_unique<ShortcutsDialog>();
    m_shortcuts->show(*this);
}

void Shell::on_colour() {  // handler: the Window colour picker -- applies on click, saves at once
    if (!m_colour_window) {
        m_colour_window = std::make_unique<ColourWindow>(*this, m_colour);
        m_colour_window->on_pick = [this](const core::colour::Settings& s) {
            m_colour = s;
            apply_colour();
            if (!core::colour::save(m_colour_file, m_colour))
                if (auto lg = log::get(log::Area::Shell)) lg->warn("could not save '{}'", m_colour_file);
        };
    }
    m_colour_window->present();
}

void Shell::on_about() {  // handler: the About window -- built once, hidden on close (CANON)
    if (!m_about) m_about = std::make_unique<AboutWindow>(*this);
    m_about->present();
}

}  // namespace pmgr
