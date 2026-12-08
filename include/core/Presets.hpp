#pragma once
// core/Presets.hpp -- s006: named print settings ("Super B jacket stock").
// A preset is everything the Preview page decides: the printer, the sheet,
// borderless, where the page goes and at what scale. GTK-free; encode and
// decode sit together in Presets.cpp so a write cannot skew from its read
// (the Recents pump's discipline). The UI resolves the file
// (~/.config/pmgr/presets.json) and hands the core a plain path.

#include <string>
#include <vector>

namespace pmgr::core {

struct Preset {
    std::string name;
    std::string printer;          // CUPS queue name; "" = whichever is picked
    std::string media;            // PWG name of the sheet
    bool borderless = false;
    int across = 1;               // 0 from the left edge, 1 centred, 2 from the right edge
    double across_in = 0.5;
    int down = 1;                 // 0 from the top edge, 1 centred, 2 from the bottom edge
    double down_in = 0.5;
    double scale_pct = 100;
    bool use_calibration = true;  // s011: apply the printer + sheet calibration when there is one
    std::string quality;          // s011/s012: a resolution level key ("high", "600dpi"); "" = the printer default
    bool crop_marks = false;      // s025: trim marks at the page's corners
    bool landscape = false;       // s025: pmgr turns the art onto the sheet
    std::string duplex;           // s028: "" one-sided, "long" / "short" the edge the sheet turns over
    std::string source;           // s040: paper source key; "" = the printer's default (Printers page)
    int custom_unit = -1;         // s054: a custom sheet typed in 0 mm / 1 in; -1 = not kept (older presets)
    bool use_alignment = true;    // s039: apply the centring card's moves (front, and back when two-sided)
    bool operator==(const Preset&) const = default;
};

// Replace the one with the same name (keeping its place), else append.
void presets_put(std::vector<Preset>& list, const Preset& p);
void presets_remove(std::vector<Preset>& list, const std::string& name);
const Preset* presets_find(const std::vector<Preset>& list, const std::string& name);

std::string encode_presets(const std::vector<Preset>& list);
// Tolerant: garbage or a missing field gives the defaults, never a throw.
std::vector<Preset> decode_presets(const std::string& json);

std::vector<Preset> load_presets(const std::string& file);   // first run: empty
bool save_presets(const std::string& file, const std::vector<Preset>& list);

}  // namespace pmgr::core
