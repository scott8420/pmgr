#pragma once
// ColourWindow -- pick the window colour (s008).
//
// Twelve swatches, one per Rouster tint, and a Custom swatch with a colour
// button for any colour at all. A click applies at once (on_pick) and the
// Shell saves it; there is no OK. Built once, hidden on close, like About.

#include "core/Colour.hpp"
#include "widgets/Widgets.hpp"

#include <gtkmm/colordialogbutton.h>
#include <gtkmm/window.h>

#include <functional>
#include <vector>

namespace pmgr {

class ColourWindow : public Gtk::Window {
public:
    ColourWindow(Gtk::Window& parent, const core::colour::Settings& now);

    // Called with the new choice every time it changes.
    std::function<void(const core::colour::Settings&)> on_pick;

private:
    void choose(const core::colour::Settings& s);   // mark the swatch, tell on_pick
    void mark();                                     // the chosen swatch gets .chosen

    core::colour::Settings m_now;
    std::vector<std::pair<std::string, Gtk::Button*>> m_swatches;   // tint name -> button
    Gtk::DrawingArea* m_custom_paint = nullptr;
    Gtk::ColorDialogButton* m_custom_button = nullptr;
    widgets::Label* m_custom_hex = nullptr;
};

}  // namespace pmgr
