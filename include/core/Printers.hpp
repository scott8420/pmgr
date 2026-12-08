#pragma once
// core/Printers.hpp -- s002: what a printer really is, as CUPS/IPP reports it.
// GTK-free and CUPS-free: the CUPS side (Cups.cpp) flattens an IPP response
// into Attrs, and everything here turns Attrs into facts. That split is the
// seam: the selftest feeds fixture Attrs (an ET-8550-shaped printer) through
// the same facts_from() the app uses on a live response.
//
// Units: IPP gives sizes and margins in hundredths of a millimetre (2540 per
// inch). Facts keep that integer unit so nothing rounds until it is shown.

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pmgr::core {

// One IPP printer's attributes, flattened: every value as text, in order.
// A collection (media-col-database) is a list of member maps.
struct Attrs {
    std::map<std::string, std::vector<std::string>> values;
    std::vector<std::map<std::string, std::string>> media_cols;
    std::string ppd;   // s012: the queue's PPD text, when it has one (quality -> dpi lives there)   // flattened: "media-size.x-dimension", "media-top-margin", ...

    const std::vector<std::string>& all(const std::string& key) const;
    std::string first(const std::string& key) const;   // "" when absent
};

struct Margins {
    int top = 0, bottom = 0, left = 0, right = 0;      // hundredths of a mm
    bool zero() const { return top == 0 && bottom == 0 && left == 0 && right == 0; }
    bool operator==(const Margins&) const = default;
};

// One sheet size the printer takes, with the hardware margins that go with it.
struct MediaSize {
    std::string pwg;          // "na_letter_8.5x11in"; "" when only the dimensions are known
    std::string label;        // "Letter", "Super B", "A4", or "13 x 19 in"
    int w = 0, h = 0;         // hundredths of a mm, portrait
    Margins margins;          // the smallest bordered margins seen for this size
    bool borderless = false;  // some media-col entry for this size has all four at 0
    std::string borderless_pwg;   // a PPD queue's own name for it ("oe_letter-borderless_8.5x11in"), else ""

    int printable_w() const { return w - margins.left - margins.right; }
    int printable_h() const { return h - margins.top - margins.bottom; }
};

// s012: one print resolution / quality choice. `key` is what a preset keeps:
// "draft" / "normal" / "high" for quality levels, "600dpi" for a PPD
// Resolution choice.
struct Level {
    std::string key;
    std::string name;          // "High", "600dpi"
    int dpi = 0;               // the larger axis; 0 when nobody says
    int dpi_x = 0, dpi_y = 0;  // as the PPD sets it (Draft on a Brother is 300 x 150)
    std::string ipp;           // print-quality keyword to send, or ""
    std::string ppd_option;    // "cupsPrintQuality" / "Resolution" / ""
    std::string ppd_choice;    // "High" / "600dpi"
    bool operator==(const Level&) const = default;
};

struct PrinterFacts {
    std::string name;                 // the CUPS queue name
    std::string info, make_model, location, uri;
    std::string state;                // "idle", "processing", "stopped"
    std::string state_message;
    bool accepting = true;
    bool is_default = false;

    std::vector<MediaSize> media;     // one entry per distinct size, in the order the printer lists them
    std::string media_default;        // its pwg name

    // The hardware margins the printer can do at all (media-*-margin-supported).
    std::vector<int> margin_top, margin_bottom, margin_left, margin_right;
    bool borderless = false;          // 0 is supported on all four edges

    // The one that matters most to pmgr: does the queue shrink-to-fit by default?
    std::vector<std::string> scaling_supported;
    std::string scaling_default;      // "auto" is the CUPS default that shrinks pages

    std::vector<std::string> color_modes, sides, resolutions, sources, types;
    // s028: the PPD's Duplex choices ("None", "DuplexNoTumble", "DuplexTumble"),
    // empty when the queue has no PPD or no Duplex option.
    std::vector<std::string> ppd_duplex;

    // s011: print quality. IPP's print-quality: "draft", "normal", "high"
    // (CUPS maps it onto a PPD's cupsPrintQuality, e.g. a driverless queue's
    // Draft / Normal / High). Queues default to normal; exact work wants high.
    std::vector<std::string> qualities;          // print-quality-supported, in order
    std::string quality_default;                 // print-quality-default
    std::string resolution_default;              // printer-resolution-default, "600dpi"
    std::vector<std::string> raster_resolutions; // pwg-raster-document-resolution-supported

    // s012: what pmgr offers as Resolution: one level per choice, with its dpi
    // when the PPD says (Scott: "I don't see setting the dpi feature").
    std::vector<Level> levels;
    // What the printer itself reports, asked at its own address when the
    // queue's device is ipp:// or ipps:// (the queue may have been set up lower).
    std::vector<std::string> device_resolutions;   // printer-resolution-supported
    std::string device_resolution_default;
    std::string level_default;                   // the queue's default level's key

    bool scaling_off_by_default() const { return scaling_default == "none"; }
    bool can_turn_scaling_off() const;
    const MediaSize* find_media(std::string_view pwg) const;
};

// "na_letter_8.5x11in" -> Letter, 21590 x 27940. Self-describing PWG 5101.1
// names; custom_min_ / custom_max_ ranges are not sizes and give nothing.
std::optional<MediaSize> parse_pwg_media(std::string_view pwg);

// A friendly label for a known PWG class_name ("na_letter" -> "Letter").
std::string media_label(std::string_view pwg);

PrinterFacts facts_from(const Attrs& a);

// ── s011 / s012: quality and resolution ──────────────────────────────────────
// The choices a PPD offers: its cupsPrintQuality choices (with the dpi each
// sets through HWResolution), else its Resolution choices. `def` gets the
// default choice's key.
std::vector<Level> ppd_levels(std::string_view ppd, std::string& def);
// s028: the choice keywords of the PPD's *Duplex option, in order.
std::vector<std::string> ppd_duplex_choices(std::string_view ppd);
// The one pmgr picks unless told otherwise: the highest dpi, "high" on a tie.
const Level* best_level(const PrinterFacts& f);
const Level* find_level(const PrinterFacts& f, std::string_view key);
// "600 dpi (High)", "High", "600 dpi".
std::string level_label(const Level& l);
// The highest dots-per-inch the printer reports anywhere, 0 if none.
int max_dpi(const PrinterFacts& f);

// Showing: 21590 -> "8.5 in" / "215.9 mm" (shortest exact-ish form).
std::string fmt_in(int hmm);
std::string fmt_mm(int hmm);
std::string fmt_size(int w, int h);   // "8.5 x 11 in (215.9 x 279.4 mm)"

inline constexpr int kHmmPerInch = 2540;

}  // namespace pmgr::core
