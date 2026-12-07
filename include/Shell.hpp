#pragma once
#include "widgets/Widgets.hpp"
#include "PrintersPage.hpp"   // s002: every queue and what it can really do
#include "PreviewPage.hpp"    // s004: the job on the sheet, before it prints
#include "JacketPage.hpp"     // s005: will the dust jacket fit?

#include <gtkmm/applicationwindow.h>
#include <giomm/menu.h>
#include <giomm/simpleaction.h>
#include <gtkmm/cssprovider.h>

#include "core/Colour.hpp"

#include <memory>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// Shell -- the pmgr window: a sidebar of pages (Printers, Preview, Dust
// jacket) beside a stack, a header with the logo (About) and the menu.
//
// Split across TUs by CATEGORY OF CODE (CANON: "the header is the index",
// from the Cairn seed). Every method carries a `// category:` tag naming the
// file its body lives in:
//   Zones    -- the window frame, header, sidebar + stack, the menu model.
//               src/Shell_zones.cpp
//   Bindings -- win.* actions and the recents action group.  src/Shell_bindings.cpp
//   Handlers -- what a user action does (on_*).               src/Shell_handlers.cpp
//   Helpers  -- recents bookkeeping.                          src/Shell_helpers.cpp
//   Glue     -- the ctor and build_ui().                      src/Shell.cpp
//
// s005 retired the Cairn demo pages (Document, Recent menu, Registry, Undo,
// Tile) and their stones; the pages pmgr is made of took their place.
// ─────────────────────────────────────────────────────────────────────────────
namespace pmgr {

class AboutWindow;
class ShortcutsDialog;
class ColourWindow;

class Shell : public Gtk::ApplicationWindow {
public:
    Shell();
    ~Shell() override;

    void build_ui();                                // category: glue
    void open_for_print(const std::string& path);   // category: handler: `pmgr FILE` -> the Preview page

private:
    // ── zones ──────────────────────────────────────────────────────────────
    void build_shell();                          // category: zone: window + sidebar + stack
    void build_pages();                          // category: zone: Printers, Preview, Dust jacket
    Glib::RefPtr<Gio::Menu> build_menu();        // category: zone: hamburger model

    // ── bindings ───────────────────────────────────────────────────────────
    void bind_actions();                         // category: bindings: actions + recents group

    // ── handlers ───────────────────────────────────────────────────────────
    void on_open();                              // category: handler: Ctrl+O -> the Preview page's Open...
    void on_recent_open(const std::string& p);   // category: handler: open a recent (parameterised)
    void on_recent_clear();                      // category: handler: empty the recents list
    void on_about();                             // category: handler: the About window (hide-on-close)
    void on_shortcuts();                         // category: handler: the keyboard reference
    void on_colour();                            // category: handler: the Window colour picker (s008)

    // ── helpers ────────────────────────────────────────────────────────────
    void note_recent(const std::string& path);   // category: helper: push onto the list + persist
    void rebuild_recents_menu();                 // category: helper: repaint the submenu
    std::string recents_file() const;            // category: helper: the XDG path (UI-side resolution)
    void apply_colour();                         // category: helper: tint class + custom CSS (s008)
    std::string colour_file() const;             // category: helper: ~/.config/pmgr/settings.json
    void show_error(const std::string& heading, const std::string& detail);   // category: helper

    // Titlebar: brand logo (start) + hamburger (end).
    widgets::Button     m_logo_button;
    widgets::MenuButton m_menu_button;

    // Body: sidebar | stack.
    widgets::Box          m_body;
    widgets::StackSidebar m_sidebar;
    widgets::Stack        m_stack;
    PrintersPage          m_printers{"shell.printers"};
    PreviewPage           m_preview{"shell.preview"};
    JacketPage            m_jacket{"shell.jacket"};

    // Recent files (the print jobs opened), core::Recents behind them.
    std::vector<std::string>        m_recents;
    std::string                     m_recents_file;
    Glib::RefPtr<Gio::Menu>         m_recents_menu;
    Glib::RefPtr<Gio::SimpleAction> m_recents_clear;

    std::unique_ptr<AboutWindow>     m_about;
    std::unique_ptr<ShortcutsDialog> m_shortcuts;
    std::unique_ptr<ColourWindow>    m_colour_window;

    // s008: the window colour, saved in settings.json.
    core::colour::Settings          m_colour;
    std::string                     m_colour_file;
    Glib::RefPtr<Gtk::CssProvider>  m_custom_css;   // window.look.tint-custom, made at run time
};

}  // namespace pmgr
