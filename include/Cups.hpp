#pragma once
// Cups.hpp -- s002: the one place pmgr talks to CUPS. It asks the local
// scheduler for its queues and each queue's IPP attributes, flattens them
// into core::Attrs and hands them to core::facts_from (core/Printers.hpp),
// so everything past the flattening is GTK-free, CUPS-free and selftested.
//
// Blocking: a network printer can take seconds to answer. Call it off the UI
// thread (PrintersPage does).

#include "core/Printers.hpp"

#include <string>
#include <utility>
#include <vector>

namespace pmgr::cups {

struct Lookup {
    std::vector<core::PrinterFacts> printers;   // the default queue first
    std::string error;                          // "" when CUPS answered
};

Lookup list_printers();

// s003: send a PDF to a queue with these options (core::job_options).
// Returns the CUPS job id, or 0 with `error` set.
int print_file(const std::string& queue, const std::string& path, const std::string& title,
               const std::vector<std::pair<std::string, std::string>>& options, std::string& error);

// One queue's attributes, flattened (exposed for diagnosis and tests).
core::Attrs query(const std::string& queue, std::string* error = nullptr);

}  // namespace pmgr::cups
