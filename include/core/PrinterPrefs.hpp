#pragma once
// core/PrinterPrefs.hpp -- s012: pmgr's own per-printer defaults, kept apart
// from the CUPS queue (which pmgr does not change). For now: the resolution /
// quality level each printer prints at unless a job or preset says otherwise
// (Scott: "it should be also on the printer"), and whether its calibrations
// apply by default ("use calibration on the printer tab too").
// ~/.config/pmgr/printers.json.

#include <string>
#include <vector>

namespace pmgr::core {

struct PrinterPref {
    std::string printer;   // CUPS queue name
    std::string level;     // a Level key ("high", "600dpi"); "" = pmgr's pick (the best)
    bool use_calibration = true;   // apply this printer's calibrations unless a job says not to
    bool operator==(const PrinterPref&) const = default;
};

void prefs_put(std::vector<PrinterPref>& list, const PrinterPref& p);
const PrinterPref* prefs_find(const std::vector<PrinterPref>& list, const std::string& printer);

std::string encode_prefs(const std::vector<PrinterPref>& list);
std::vector<PrinterPref> decode_prefs(const std::string& text);
std::vector<PrinterPref> load_prefs(const std::string& file);
bool save_prefs(const std::string& file, const std::vector<PrinterPref>& list);

}  // namespace pmgr::core
