#pragma once
// JobStatus -- s008: what happened to the print you just sent. A spinner, a
// sentence and a Cancel button. track() starts asking CUPS about the job once
// a second and says each change: waiting, printing, stopped (with the
// printer's reason), finished. fail() says why it never got that far.
// One of these sits under the Ruler test card and one under Print on the
// Preview page, so no print goes out silently (Scott, 2026-12-07).

#include "widgets/Widgets.hpp"

#include <gtkmm/spinner.h>
#include <sigc++/connection.h>

#include <string>

namespace pmgr {

class JobStatus : public widgets::Box {
public:
    explicit JobStatus(std::string_view name);
    ~JobStatus() override;

    void sending(const std::string& what);                       // before the job is handed over
    void track(const std::string& queue, int job, const std::string& what);   // submitted: watch it
    void fail(const std::string& why);                           // never submitted
    bool busy() const { return m_job != 0; }

private:
    bool poll();                                                 // the timer
    void say(const std::string& text, const char* tone);         // tone: "", "ok", "note", "stop"
    void stop_polling();

    Gtk::Spinner     m_spin;
    widgets::Label   m_text;
    widgets::Button  m_cancel;
    sigc::connection m_timer;
    std::string      m_queue, m_what, m_last;
    int              m_job = 0;
    int              m_polls = 0;
    int              m_same = 0;      // s013: polls since the sentence last changed
};

}  // namespace pmgr
