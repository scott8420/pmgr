#include "JobStatus.hpp"
#include "Cups.hpp"
#include "Log.hpp"

#include <glibmm/main.h>

namespace pmgr {

namespace {

// CUPS's reason keywords, in words a person would use.
std::string reason_words(const std::vector<std::string>& reasons) {
    std::string out;
    for (const auto& r : reasons) {
        std::string w = r;
        if (r == "job-printing" || r == "job-incoming" || r == "job-queued" || r == "job-completed-successfully" ||
            r == "processing-to-stop-point" || r == "job-transforming")
            continue;   // already said by the state
        if (r == "printer-stopped") w = "the printer is stopped (paused in CUPS)";
        else if (r == "printer-stopped-partly") w = "the printer is partly stopped";
        else if (r == "job-hold-until-specified") w = "it is on hold";
        else if (r == "document-format-error" || r == "unsupported-document-format") w = "the printer's driver could not read the file";
        else if (r == "job-canceled-by-user") w = "it was cancelled";
        else if (r == "aborted-by-system") w = "CUPS gave up on it (see the printer's error log)";
        out += (out.empty() ? "" : "; ") + w;
    }
    return out;
}

}  // namespace

JobStatus::JobStatus(std::string_view name)
    : widgets::Box(name, Gtk::Orientation::HORIZONTAL, 8),
      m_text(std::string(name) + ".text"),
      m_cancel(std::string(name) + ".cancel", "Cancel job") {
    m_spin.set_visible(false);
    m_spin.set_valign(Gtk::Align::CENTER);
    append(m_spin);
    m_text.set_xalign(0.0f);
    m_text.set_wrap(true);
    m_text.set_max_width_chars(48);
    m_text.set_hexpand(true);
    m_text.set_selectable(true);
    append(m_text);
    m_cancel.set_visible(false);
    m_cancel.set_valign(Gtk::Align::CENTER);
    m_cancel.signal_clicked().connect([this] {
        std::string err;
        if (m_job && !cups::cancel_job(m_queue, m_job, err)) say("Could not cancel job " + std::to_string(m_job) + ": " + err, "stop");
    });
    append(m_cancel);
    set_margin_top(8);
    set_visible(false);
}

JobStatus::~JobStatus() { stop_polling(); }

void JobStatus::say(const std::string& text, const char* tone) {
    set_visible(true);
    m_text.set_text(text);
    for (const char* t : {"ok", "note", "stop"}) m_text.remove_css_class(t);
    if (*tone) m_text.add_css_class(tone);
}

void JobStatus::stop_polling() {
    if (m_timer.connected()) m_timer.disconnect();
    m_job = 0;
    m_spin.stop();
    m_spin.set_visible(false);
    m_cancel.set_visible(false);
}

void JobStatus::sending(const std::string& what) {
    stop_polling();
    m_spin.set_visible(true);
    m_spin.start();
    say("Sending " + what + "…", "");
}

void JobStatus::fail(const std::string& why) {
    stop_polling();
    say(why, "stop");
}

void JobStatus::track(const std::string& queue, int job, const std::string& what) {
    stop_polling();
    m_queue = queue;
    m_what = what;
    m_job = job;
    m_polls = 0;
    m_same = 0;
    m_last.clear();
    m_spin.set_visible(true);
    m_spin.start();
    m_cancel.set_visible(true);
    say("Job " + std::to_string(job) + " (" + what + ") submitted to " + queue + ".", "");
    m_timer = Glib::signal_timeout().connect([this] { return poll(); }, 1000);
}

bool JobStatus::poll() {
    if (!m_job) return false;
    ++m_polls;
    const int job = m_job;
    const auto st = cups::job_status(job);
    const std::string id = "Job " + std::to_string(job);
    if (!st.error.empty()) {
        if (m_polls > 5) { fail(id + ": CUPS stopped answering about it (" + st.error + ")."); return false; }
        return true;
    }
    const std::string why = reason_words(st.reasons);
    const std::string more = !why.empty() ? " -- " + why : !st.message.empty() ? " -- " + st.message : "";
    std::string text;
    const char* tone = "";
    if (st.state == "pending") {
        if (st.printer_stopped) {
            text = id + " is waiting: " + m_queue + " is stopped" +
                   (st.printer_message.empty() ? "" : " -- " + st.printer_message) +
                   ". It prints once the printer is resumed (Settings > Printers, or: cupsenable " + m_queue + ").";
            tone = "stop";
        } else {
            text = id + " is waiting in " + m_queue + "'s queue" + more + ".";
            if (!why.empty()) tone = "note";
        }
    } else if (st.state == "held") {
        text = id + " is held" + more + ".";
        tone = "note";
    } else if (st.state == "processing") {
        std::string msg = st.message;
        while (!msg.empty() && (msg.back() == '.' || msg.back() == ' ')) msg.pop_back();
        text = id + " is printing on " + m_queue + (msg.empty() ? "…" : " -- " + msg + ".");
        if (!msg.empty()) tone = "note";   // usually the backend saying what is wrong
    } else if (st.state == "stopped") {
        text = id + " has stopped" + (more.empty() ? " (the printer reported a problem)" : more) +
               ". Fix the printer and it carries on, or cancel it.";
        tone = "stop";
    } else if (st.state == "completed") {
        text = id + " is done: CUPS handed all of " + m_what + " to " + m_queue + ".";
        tone = "ok";
    } else if (st.state == "canceled") {
        text = id + " was cancelled.";
        tone = "note";
    } else if (st.state == "aborted") {
        text = id + " failed" + (more.empty() ? " (CUPS aborted it; see the printer's error log)" : more) + ".";
        tone = "stop";
    } else {
        text = id + ": " + (st.state.empty() ? "no state yet" : st.state) + more + ".";
    }
    // s013: a job that sits in the same state for a minute is not "trying",
    // it is stuck; say so, with where to look (Scott: "the app no longer
    // actually prints the test page even though it is trying").
    if (text == m_last && !st.done()) {
        if (++m_same == 60) {
            say(text + " No change for a minute: the printer may have refused it. "
                       "Run lpstat -W not-completed -l " + m_queue + " to see what CUPS says, or cancel it.",
                "note");
            m_spin.set_visible(false);
        }
        return true;
    }
    m_same = 0;
    if (text != m_last) {
        m_last = text;
        say(text, tone);
        if (auto lg = log::get(log::Area::App)) lg->info("job {}: {}{}", job, st.state, more);
    }
    if (st.done()) {
        m_job = 0;
        m_spin.stop();
        m_spin.set_visible(false);
        m_cancel.set_visible(false);
        return false;
    }
    m_spin.set_visible(st.state != "stopped" && st.state != "held" && !st.printer_stopped);
    return true;
}

}  // namespace pmgr
