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

// s048: a custom size Scott saved from Preview, offered in that printer's Sheet list.
struct SavedSize {
    std::string name;
    int w = 0, h = 0;   // hundredths of a mm, portrait
    bool operator==(const SavedSize&) const = default;
};

struct PrinterPref {
    std::string printer;   // CUPS queue name
    std::string level;     // a Level key ("high", "600dpi"); "" = pmgr's pick (the best)
    bool use_calibration = true;   // apply this printer's calibrations unless a job says not to
    bool ruler_with_cal = false;   // s024: "Print the ruler with the calibration", kept across launches
    // s037 (Scott: "are you sure duplex settings are being saved?"): the
    // two-sided choices, kept across launches, per printer.
    std::string sides;             // Preview's last Sides: "" one-sided, "long", "short"
    bool reg_land = false;         // centring card: Landscape design
    std::string reg_edge;          // centring card: "long" / "short" ("" = the design's usual)
    bool use_alignment = true;     // s039: Preview's "Use alignment offsets", last left
    bool one_sided = false;        // s042: Scott says this printer can't print two-sided, whatever its queue lists
    // s046 (Scott: "Borderless is not being saved/restored on the printer"):
    // the last sheet and Borderless, on Preview and on the ruler test.
    std::string sheet;             // a pwg name, or custom_WxHmm
    bool borderless = false;
    std::string ruler_sheet;
    bool ruler_borderless = false;
    bool custom_inches = false;
    std::vector<SavedSize> saved_sizes;   // s048    // s045: the custom size typed in inches
    int custom_w = 0, custom_h = 0;   // s043: the last custom size typed for this printer (hundredths of a mm)
    std::string source;            // s040: pmgr's default paper source key; "" = the queue's own
    bool operator==(const PrinterPref&) const = default;
};

// s037: what the Preview resets Resolution and Use calibration from (s012);
// a change of Sides or of the centring card must not reset those.
inline bool same_job_defaults(const PrinterPref& a, const PrinterPref& b) {
    return a.printer == b.printer && a.level == b.level && a.use_calibration == b.use_calibration;
}

void prefs_put(std::vector<PrinterPref>& list, const PrinterPref& p);
const PrinterPref* prefs_find(const std::vector<PrinterPref>& list, const std::string& printer);

std::string encode_prefs(const std::vector<PrinterPref>& list);
std::vector<PrinterPref> decode_prefs(const std::string& text);
std::vector<PrinterPref> load_prefs(const std::string& file);
bool save_prefs(const std::string& file, const std::vector<PrinterPref>& list);

}  // namespace pmgr::core
