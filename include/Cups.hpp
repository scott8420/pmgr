#pragma once
// Cups.hpp -- s002: the one place pmgr talks to CUPS. It asks the local
// scheduler for its queues and each queue's IPP attributes, flattens them
// into core::Attrs and hands them to core::facts_from (core/Printers.hpp),
// so everything past the flattening is GTK-free, CUPS-free and selftested.
//
// Blocking: a network printer can take seconds to answer. Call it off the UI
// thread (PrintersPage does).

#include "core/Printers.hpp"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace pmgr::cups {

struct Lookup {
    std::vector<core::PrinterFacts> printers;   // the default queue first
    std::string error;                          // "" when CUPS answered
};

// s044: progress(queue, i, n) is called (on the caller's thread) before
// each queue is asked, so a slow network printer can be named while it waits.
Lookup list_printers(const std::function<void(const std::string&, int, int)>& progress = {});

// s003: send a PDF to a queue with these options (core::job_options).
// Returns the CUPS job id, or 0 with `error` set.
int print_file(const std::string& queue, const std::string& path, const std::string& title,
               const std::vector<std::pair<std::string, std::string>>& options, std::string& error);

// One queue's attributes, flattened (exposed for diagnosis and tests).
core::Attrs query(const std::string& queue, std::string* error = nullptr);

// s008: where a job is now. state: pending, held, processing, stopped,
// canceled, aborted, completed ("" when CUPS could not say).
struct JobStatus {
    std::string state;
    std::vector<std::string> reasons;   // job-state-reasons, e.g. "job-printing"
    std::string message;                // job-state-message / job-printer-state-message
    std::string error;                  // set when the question itself failed
    bool printer_stopped = false;       // the queue itself is stopped (disabled/paused)
    std::string printer_message;        // its printer-state-message, e.g. "Out of paper"
    bool done() const { return state == "completed" || state == "canceled" || state == "aborted"; }
};
JobStatus job_status(int job_id);
bool cancel_job(const std::string& queue, int job_id, std::string& error);

}  // namespace pmgr::cups
