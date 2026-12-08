#pragma once
#include <giomm/menumodel.h>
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
#include <gtkmm/entry.h>
#include <gtkmm/button.h>
#include <gtkmm/dropdown.h>
#include <gtkmm/box.h>
#include <gtkmm/label.h>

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

    // s027: the Shell's "Open recent" menu, shown from a button beside Open...;
    // `count` greys it when the list is empty.
    void set_recents(const Glib::RefPtr<Gio::MenuModel>& menu, std::size_t count);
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
    void draw_sheet(const Cairo::RefPtr<Cairo::Context>& cr, double ox, double oy, double k, int page, bool dims,
                    bool head = false);   // s032; s033: head = the HEAD mark on the art
    bool m_by_sheet = false;                  // s032: m_page counts sheets (two-sided)
    void go(int delta);                       // prev / next
    void open_pdf_or_image(const std::string& file, const std::string& shown_as);   // s007
    void on_converted();                      // s007: the LibreOffice worker finished (UI thread)
    std::string fresh_tmp_pdf();

    // s006 -- presets
    void rebuild_presets(const std::string& select);   // the dropdown from m_presets
    void apply_preset(const core::Preset& p, bool defaults = false);
    void reset_to_defaults();   // s054: "(none)" = the printer's default page and settings
    void on_save_preset();
    void on_delete_preset();

    bool have_sheet() const;
    const core::MediaSize& sheet() const;
    core::Rect area() const;            // the printable area, in the chosen orientation
    core::Rect area_portrait() const;   // the same on the sheet as fed (what compose_pdf takes)
    bool landscape() const;
    void sheet_pt(double& w, double& h) const;   // the sheet in the chosen orientation                  // the printable area in points (the whole sheet when borderless)

    // Left: the controls.
    widgets::Box         m_side;
    widgets::Button      m_open;
    widgets::MenuButton  m_recent;            // s027: the recent files, beside Open...
    widgets::Button      m_clear;             // unload the file, back to an empty sheet
    widgets::Label       m_file;
    widgets::Label       m_printer;
    widgets::DropDown    m_preset;            // s006: "(none)" + the saved ones
    widgets::Button      m_preset_delete;
    widgets::Entry       m_preset_name;
    widgets::Button      m_preset_save;
    widgets::DropDown    m_sheet;
    // s043: the sheet list's last item "Custom size (mm)", on printers that
    // take one; the width and height typed below it.
    Gtk::Box             m_custom_row{Gtk::Orientation::HORIZONTAL, 6};
    Gtk::Entry           m_custom_w, m_custom_h;
    Gtk::DropDown        m_custom_unit;          // s045: mm / in (Scott: "should allow inches or mm dropdown")
    bool custom_inches() const { return m_custom_unit.get_selected() == 1; }
    void show_area();
    std::string custom_len(int hmm) const;
    Gtk::Label           m_custom_said;
    core::MediaSize      m_custom;
    bool                 m_custom_ok = false;
    bool custom_picked() const;
    // s048: saved custom sizes, between the printer's sizes and "Custom size..."
    std::vector<core::MediaSize> m_saved;
    Gtk::Box             m_save_row{Gtk::Orientation::HORIZONTAL, 6};
    Gtk::Entry           m_save_name;
    Gtk::Button          m_save_size{"Save size"};
    Gtk::Button          m_forget_size{"Forget this size"};
    guint saved_at() const { return static_cast<guint>(m_facts.media.size()); }
    bool saved_picked() const;
    void on_save_size();
    void on_forget_size();
    void commit_custom(bool quiet);
    void show_custom(int w_hmm, int h_hmm);
    widgets::CheckButton m_borderless;
    Gtk::Label           m_area;      // s049: the margins and printable area, so art can be made to fit
    Gtk::Label           m_bl_note;   // s049: why Borderless is greyed, or that pmgr asks anyway
    widgets::DropDown    m_orient;            // s025: Portrait / Landscape (pmgr turns the art)
    widgets::DropDown    m_duplex;            // s028: One-sided / long edge / short edge
    Gtk::Label*          m_duplex_caption = nullptr;
    // s040: paper source. Item 0 is the printer's default (Printers page);
    // the rest are the printer's sources, for this job.
    widgets::DropDown    m_feed{"preview.source"};
    Gtk::Label*          m_source_caption = nullptr;
    Glib::RefPtr<Gtk::StringList> m_source_names;
    std::vector<core::PaperSource> m_sources;
    std::string m_sources_for;                     // the printer the list is for
    std::string source_key() const;                // "" = the printer's default
    void set_source_key(const std::string& key);
    std::optional<core::PaperSource> source() const;   // what the job sends; nothing = the queue's own
    widgets::DropDown    m_across;            // Left edge / Centre / Right edge
    widgets::SpinButton  m_across_by;         // inches from that edge
    widgets::DropDown    m_down;              // Top edge / Centre / Bottom edge
    widgets::SpinButton  m_down_by;
    widgets::SpinButton  m_scale;             // percent
    widgets::Label       m_gaps;              // the four distances, and any warning
    widgets::Button      m_print;
    widgets::Label       m_said;
    JobStatus            m_job_status{"preview.job_status"};   // s008
    widgets::CheckButton m_crop{"preview.crop_marks", "Crop marks"};   // s025: trim marks at the page's corners
    widgets::CheckButton m_use_cal{"preview.use_calibration", "Use calibration"};   // s011: Scott's switch
    widgets::Label       m_cal{"preview.calibration"};          // s009: the correction in force, if any
    // s039 (Scott: "shouldn't the offsets be applied with normal printing
    // too? ... use alignment offsets and it should know if print front/back"):
    // the centring card's moves get their own switch and caption.
    widgets::CheckButton m_use_align{"preview.use_alignment", "Use alignment offsets"};
    widgets::Label       m_align{"preview.alignment"};
    widgets::ScrolledWindow m_side_scroll{"preview.side_scroll"};
    // s011: print quality, from the printer's own levels; the best by default.
    widgets::DropDown    m_quality{"preview.quality"};
    std::vector<std::string> m_quality_codes;     // parallel to the dropdown: "high", ... or ""
    std::string duplex() const;                    // s028: "", "long", "short"
    void set_duplex(const std::string& mode);
    std::string quality() const;                   // the picked code, "" = the queue's default
    void fill_quality(const std::string& want);    // rebuild for m_facts, picking `want` if offered
    std::string m_sides_for;                       // s037: the printer whose saved Sides is showing
    void remember_sides();
    void remember_alignment();
    void remember_sheet();                         // s046: the last sheet and Borderless, per printer
    std::string m_sheet_for;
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
