#include "Shell.hpp"
#include "ColourWindow.hpp"
#include "AboutWindow.hpp"      // complete type for ~unique_ptr<AboutWindow> in ~Shell()
#include "ShortcutsDialog.hpp"  // ditto
#include "Log.hpp"

// Shell.cpp -- GLUE. The ctor and the ordered build_ui() pass; every other
// method body lives in a category file (see the index in Shell.hpp).

namespace pmgr {

Shell::Shell()
    : m_logo_button("shell.logo_button"),
      m_menu_button("shell.menu_button"),
      m_body("shell.body", Gtk::Orientation::HORIZONTAL),
      m_sidebar("shell.sidebar"),
      m_stack("shell.stack") {
    set_name("shell.window");
}

Shell::~Shell() = default;

void Shell::build_ui() {
    // The recents file first: bind_actions loads the list from it (Cairn s002's fix).
    m_recents_file = recents_file();
    build_shell();     // zone
    build_pages();     // zone
    bind_actions();    // bindings: also loads m_recents
    rebuild_recents_menu();
    if (auto lg = log::get(log::Area::Shell)) lg->info("ready");
}

}  // namespace pmgr
