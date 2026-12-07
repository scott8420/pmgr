#pragma once
// PreviewPage -- s004: the job on the sheet, before it prints. The sheet is
// drawn to true proportions with its edge stroked, the printable area dashed,
// and the content placed by core::place: centred, or measured from a chosen
// edge, at 100% unless the scale is changed. Prev / next walk a multi-page
// job. Print composes one sheet-sized PDF from the same placement and sends
// it with print-scaling=none (CONCEPT.md, requirements 3 and 7).

#include "Job.hpp"
#include "JobStatus.hpp"
#include "core/PrinterPrefs.hpp"
#include "core/Placement.hpp"
#include "core/Presets.hpp"
#include "core/Printers.hpp"
#include "widgets/Widgets.hpp"

#include <glibmm/dispatcher.h>
#include <gtkmm/stringlist.h>

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace pmgr {

class PreviewPage : public widgets::Box {
public:
    explicit PreviewPage(std::string_view name);
    ~PreviewPage() override;

    // Where the printer comes from (the Printers page's pick). Asked each time
    // the page is shown.
    std::function<const core::PrinterFacts*()> printer;

    void open_file(const std::string& path);   // also the Open... button's end; converts text / RTF / ODT first
    void printer_changed();                     // the Printers page loaded or a new pick
    void choose_file();                         // the Open... dialog (Ctrl+O)
    void clear();                               // unload the file; the settings stay
    std::function<void(const std::string&)> on_opened;   // a file opened (for Open recent)
    std::function<bool(const std::string&)> select_printer;   // s006: a preset names its printer

private:
    void on_print();
    void submit_print();                      // s008: after "Sending..." has painted
    void sync_controls();                     // borderless + distance spins follow the picks
    void update();                            // placement from the controls -> status + redraw
    void draw(const Cairo::RefPtr<Cairo::Context>& cr, int w, int h);
    void go(int delta);                       // prev / next
    void open_pdf_or_image(const std::string& file, const std::string& shown_as);   // s007
    void on_converted();                      // s007: the LibreOffice worker finished (UI thread)
    std::string fresh_tmp_pdf();

    // s006 -- presets
    void rebuild_presets(const std::string& select);   // the dropdown from m_presets
    void apply_preset(const core::Preset& p);
    void on_save_preset();
    void on_delete_preset();

    bool have_sheet() const;
    const core::MediaSize& sheet() const;
    core::Rect area() const;                  // the printable area in points (the whole sheet when borderless)

    // Left: the controls.
    widgets::Box         m_side;
    widgets::Button      m_open;
    widgets::Button      m_clear;             // unload the file, back to an empty sheet
    widgets::Label       m_file;
    widgets::Label       m_printer;
    widgets::DropDown    m_preset;            // s006: "(none)" + the saved ones
    widgets::Button      m_preset_delete;
    widgets::Entry       m_preset_name;
    widgets::Button      m_preset_save;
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
    JobStatus            m_job_status{"preview.job_status"};   // s008
    widgets::CheckButton m_use_cal{"preview.use_calibration", "Use calibration"};   // s011: Scott's switch
    widgets::Label       m_cal{"preview.calibration"};          // s009: the correction in force, if any
    widgets::ScrolledWindow m_side_scroll{"preview.side_scroll"};
    // s011: print quality, from the printer's own levels; the best by default.
    widgets::DropDown    m_quality{"preview.quality"};
    std::vector<std::string> m_quality_codes;     // parallel to the dropdown: "high", ... or ""
    std::string quality() const;                   // the picked code, "" = the queue's default
    void fill_quality(const std::string& want);    // rebuild for m_facts, picking `want` if offered
    core::PrinterPref m_pref_seen;                 // s012: the printer default last applied here   // s009: a tall column scrolls instead of widening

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
    Glib::RefPtr<Gtk::StringList> m_preset_names;
    std::vector<core::Preset>     m_presets;
    std::string                   m_presets_file;

    // s007 -- conversion. The source is what the user opened; m_converted is
    // the PDF made from it (deleted when the next file opens).
    std::string       m_source;
    std::string       m_converted;
    std::thread       m_worker;
    std::mutex        m_mu;
    std::string       m_worker_in, m_worker_out, m_worker_error;
    Glib::Dispatcher  m_worker_done;
    bool              m_converting = false;
};

}  // namespace pmgr
