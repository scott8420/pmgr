#pragma once
// PrintersPage -- s002: every CUPS queue and what it can really do. Pick a
// printer; the page shows its state, whether the queue shrinks pages by
// default (print-scaling), its hardware margins and borderless support, and
// every sheet size with its printable area. The facts come from
// cups::list_printers() on a worker thread; the page only paints them.

#include "core/Printers.hpp"
#include "core/Calibration.hpp"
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

    // s003 -- the ruler test: which sheet, bordered or not, and what happened.
    guint           m_ruler_sheet = GTK_INVALID_LIST_POSITION;   // index into media; invalid = the default
    bool            m_ruler_borderless = false;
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
};

}  // namespace pmgr
