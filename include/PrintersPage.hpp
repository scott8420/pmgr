#pragma once
// PrintersPage -- s002: every CUPS queue and what it can really do. Pick a
// printer; the page shows its state, whether the queue shrinks pages by
// default (print-scaling), its hardware margins and borderless support, and
// every sheet size with its printable area. The facts come from
// cups::list_printers() on a worker thread; the page only paints them.

#include "core/Printers.hpp"
#include "core/Calibration.hpp"
#include "core/Registration.hpp"
#include "core/Ruler.hpp"
#include "JobStatus.hpp"
#include "widgets/Widgets.hpp"

#include <glibmm/dispatcher.h>
#include <gtkmm/stringlist.h>

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace pmgr {

class PrintersPage : public widgets::Box {
public:
    explicit PrintersPage(std::string_view name);
    ~PrintersPage() override;

    void refresh();                                      // ask CUPS again (off the UI thread)
    const core::PrinterFacts* current() const;           // the picked printer, or null
    bool select(const std::string& queue);              // s006: pick by queue name (a preset's printer)
    std::function<void()> on_changed;                    // s004: loaded, or a different printer picked

private:
    void on_loaded();                                    // the worker finished (UI thread)
    void paint();                                        // the cards for the picked printer
    void paint_message(const std::string& heading, const std::string& line);
    Gtk::Widget* ruler_card(const core::PrinterFacts& p);   // s003
    core::RulerRequest ruler_request(const core::PrinterFacts& p) const;
    void on_print_ruler();                               // s003: one click -> the queue
    void on_save_ruler();                                // s003: the same PDF, to a file

    widgets::Box            m_bar;          // picker + refresh
    widgets::DropDown       m_picker;
    widgets::Button         m_refresh;
    widgets::Label          m_status;
    widgets::ScrolledWindow m_scroll;
    widgets::Box            m_cards;
    Glib::RefPtr<Gtk::StringList> m_names;

    std::vector<core::PrinterFacts> m_printers;
    std::string                     m_error;

    // The worker hands its result over under the mutex; the dispatcher wakes
    // the UI thread to take it.
    std::thread                         m_worker;
    std::mutex                          m_mu;
    std::vector<core::PrinterFacts>     m_incoming;
    std::string                         m_incoming_error;
    Glib::Dispatcher                    m_done;
    bool                                m_busy = false;
    // s044 (Scott: "the app ... can appear to be hung. We should have a dlg
    // telling the user it is looking for printers on the network"): a small
    // window while the worker asks CUPS, naming the queue it is on.
    std::string                         m_progress;      // under m_mu
    Glib::Dispatcher                    m_progress_ev;
    Gtk::Window*                        m_wait = nullptr;
    Gtk::Label*                         m_wait_said = nullptr;
    sigc::connection                    m_wait_timer;
    sigc::connection                    m_wait_pulse;    // the busy bar
    void show_wait();
    void close_wait();

    // s003 -- the ruler test: which sheet, bordered or not, and what happened.
    guint           m_ruler_sheet = GTK_INVALID_LIST_POSITION;   // index into media; invalid = the default
    bool            m_ruler_borderless = false;
    std::vector<core::MediaSize> m_rmedia;   // s050: the test sheets' list (printer's sizes + custom), as on the card
    std::string     m_rmedia_key;
    std::string     m_custom_note;
    Gtk::Button*    m_forget_btn = nullptr;  // s052: in the current Ruler card (rebuilt by paint)           // s052: what Add size / Forget last said, shown after the repaint
    void add_test_size(const core::PrinterFacts& p, const std::string& w, const std::string& h, bool inches,
                       std::string name);
    void forget_test_size(const core::PrinterFacts& p);            // what it was built from, to rebuild when Preview saves a size
    void build_rmedia(const core::PrinterFacts& p);
    std::string rmedia_key(const core::PrinterFacts& p) const;
    std::string     m_ruler_for;                                 // s046: the printer whose saved sheet is showing
    void remember_ruler_sheet();
    // s021: how the ruler goes to the printer (a diagnostic):
    // 0 = PDF the sheet's size (as before), 1 = PDF the printable area's
    // size, 2 = pmgr renders it as PWG raster at the resolution's dpi.
    guint           m_ruler_mode = 0;
    Gtk::Label*     m_ruler_said = nullptr;                      // in the current card (rebuilt by paint)
    JobStatus       m_ruler_status{"printers.ruler_status"};     // s008: survives repaints; re-seated in each card
    void submit_ruler();                                         // s008: after "Sending..." has painted

    // s009 -- calibration: what the printer itself still does, measured off
    // the ruler and undone on every print to this printer + sheet.
    Gtk::Widget* calibration_card(const core::PrinterFacts& p);
    void refresh_calibration();                                  // labels for the picked sheet
    void on_save_calibration();
    void update_cal_math();                                      // s018: "width: 200 / 199 = 1.005025"
    void on_reset_calibration();
    bool m_ruler_with_cal = false;                               // print the ruler corrected (to check)
    Gtk::Label* m_cal_said = nullptr;                            // the current state, in words
    Gtk::Label* m_cal_result = nullptr;                          // what Save / Reset did
    Gtk::Label* m_cal_across_label = nullptr;
    Gtk::Label* m_cal_down_label = nullptr;
    Gtk::Entry* m_cal_across_to = nullptr;   // s017: the mark measured to (default: the whole line)
    Gtk::Entry* m_cal_down_to = nullptr;
    Gtk::Label* m_cal_across_math = nullptr;
    Gtk::Label* m_cal_down_math = nullptr;
    Gtk::Entry* m_cal_across = nullptr;
    Gtk::Entry* m_cal_down = nullptr;
    Gtk::Button* m_cal_reset = nullptr;
    Gtk::CheckButton* m_cal_check = nullptr;

    // s029 -- centring and back-up, Quire's method: a sheet with a crosshair
    // and two 10 mm scales at the paper's centre (the back mirrored), read
    // against a crease; each side's move typed in signed mm (s038); the back's
    // shift and turn kept per flip edge. Per printer + the ruler card's sheet.
    Gtk::Widget* registration_card(const core::PrinterFacts& p);
    void refresh_registration();
    void on_jog(bool back, double dx_mm, double dy_mm, bool centre = false);
    void on_back_turn(guint pick);
    void on_type_offset(bool back);                     // s030: the gauge readings, typed
    Gtk::Entry* m_reg_entry[2][2] = {};                 // [front, back][across, down], mm
    void on_print_registration(bool corrected);
    void submit_registration(bool corrected);
    core::Registration current_registration() const;   // saved, or a new one for printer + sheet
    void save_registration(const core::Registration& r, const std::string& what);
    void remember_reg_choice();
    std::function<void(bool)> m_reg_set_duplex;         // s042: Duplex / No duplex, set from the card's dropdown                         // s037: Design + Flip on, per printer
    std::string m_reg_edge = "long";                    // which flip the back row shows
    bool m_reg_land = false;                            // s032: the landscape design (book signatures)
    Gtk::DropDown* m_reg_edges = nullptr;
    bool m_reg_duplex = false;                          // the printer can print both sides
    bool m_reg_syncing = false;
    Gtk::Label* m_reg_front = nullptr;                  // "1.5 mm right, 0.3 mm down"
    Gtk::Label* m_reg_back = nullptr;
    Gtk::Label* m_reg_back_title = nullptr;
    Gtk::DropDown* m_reg_turn = nullptr;               // not checked / same way up / upside down
    Gtk::Label* m_reg_said = nullptr;
    JobStatus m_reg_status{"printers.reg_status"};
};

}  // namespace pmgr
