#pragma once
// PreviewPage -- s004: the job on the sheet, before it prints. The sheet is
// drawn to true proportions with its edge stroked, the printable area dashed,
// and the content placed by core::place: centred, or measured from a chosen
// edge, at 100% unless the scale is changed. Prev / next walk a multi-page
// job. Print composes one sheet-sized PDF from the same placement and sends
// it with print-scaling=none (CONCEPT.md, requirements 3 and 7).

#include "Job.hpp"
#include "core/Placement.hpp"
#include "core/Printers.hpp"
#include "widgets/Widgets.hpp"

#include <gtkmm/stringlist.h>

#include <functional>
#include <memory>
#include <string>

namespace pmgr {

class PreviewPage : public widgets::Box {
public:
    explicit PreviewPage(std::string_view name);

    // Where the printer comes from (the Printers page's pick). Asked each time
    // the page is shown.
    std::function<const core::PrinterFacts*()> printer;

    void open_file(const std::string& path);   // also the Open... button's end
    void printer_changed();                     // the Printers page loaded or a new pick

private:
    void on_open();
    void on_print();
    void sync_controls();                     // borderless + distance spins follow the picks
    void update();                            // placement from the controls -> status + redraw
    void draw(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h);
    void go(int delta);                       // prev / next

    bool have_sheet() const;
    const core::MediaSize& sheet() const;
    core::Rect area() const;                  // the printable area in points (the whole sheet when borderless)

    // Left: the controls.
    widgets::Box         m_side;
    widgets::Button      m_open;
    widgets::Label       m_file;
    widgets::Label       m_printer;
    widgets::DropDown    m_sheet;
    widgets::CheckButton m_borderless;
    widgets::DropDown    m_across;            // Left edge / Centre / Right edge
    widgets::SpinButton  m_across_by;         // inches from that edge
    widgets::DropDown    m_down;              // Top edge / Centre / Bottom edge
    widgets::SpinButton  m_down_by;
    widgets::SpinButton  m_scale;             // percent
    widgets::Label       m_gaps;              // the four distances, and any warning
    widgets::Button      m_print;
    widgets::Label       m_said;

    // Right: the sheet and the page arrows.
    widgets::Box         m_main;
    widgets::DrawingArea m_view;
    widgets::Box         m_nav;
    widgets::Button      m_prev, m_next;
    widgets::Label       m_page_of;

    Glib::RefPtr<Gtk::StringList> m_sheet_names;
    core::PrinterFacts            m_facts;    // a copy, taken when shown
    std::unique_ptr<Job>          m_job;
    int                           m_page = 0;
    core::Placement               m_place;
    bool                          m_syncing = false;
};

}  // namespace pmgr
