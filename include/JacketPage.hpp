#pragma once
// JacketPage -- s005: the dust-jacket check (CONCEPT.md, requirement 6).
// Board size, spine, flaps and the wrap allowance in; out: the flat jacket's
// size, whether it fits the picked sheet (its printable area, or all of it
// when borderless), the thickest spine and widest flaps that would, and a
// drawing of the jacket's panels on the sheet. core::fit_jacket does the sums.

#include "core/Jacket.hpp"
#include "core/Printers.hpp"
#include "widgets/Widgets.hpp"

#include <gtkmm/stringlist.h>

#include <functional>
#include <string>

namespace pmgr {

class JacketPage : public widgets::Box {
public:
    explicit JacketPage(std::string_view name);

    std::function<const core::PrinterFacts*()> printer;   // the Printers page's pick
    void printer_changed();

private:
    void update();
    void draw(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h);
    bool have_sheet() const;
    void usable(double& w, double& h) const;   // inches

    widgets::Box         m_side;
    widgets::SpinButton  m_board_w, m_board_h, m_spine, m_flap, m_wrap;
    widgets::Label       m_printer;
    widgets::DropDown    m_sheet;
    widgets::CheckButton m_borderless;
    widgets::Label       m_result;
    widgets::DrawingArea m_view;

    Glib::RefPtr<Gtk::StringList> m_sheet_names;
    core::PrinterFacts m_facts;
    core::JacketSpec   m_spec;
    core::JacketFit    m_fit;
    bool               m_syncing = false;
};

}  // namespace pmgr
