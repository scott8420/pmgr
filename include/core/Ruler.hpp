#pragma once
// core/Ruler.hpp -- s003: the ruler test sheet, as geometry. GTK-free and
// Cairo-free: a layout of lines and text in PDF points (1/72 in) on a sheet
// the exact size of the paper. RulerPdf.cpp draws it; the selftest proves
// the rulers are the length they claim, every mark lands inside the
// printable area, and the job options always turn scaling off.
//
// What it is for (CONCEPT.md, "First test"): print it, lay a steel rule on
// each line. Right length: nothing in the chain scales. Short: something
// still does, and the shortfall says by how much.

#include "core/Printers.hpp"

#include <string>
#include <utility>
#include <vector>

namespace pmgr::core {

inline constexpr double kPtPerInch = 72.0;
inline double hmm_to_pt(int hmm) { return hmm * kPtPerInch / kHmmPerInch; }

struct RulerLine { double x1, y1, x2, y2, width; };
struct RulerText { double x, y, size; std::string text; bool centre = false; bool bold = false; };

struct RulerLayout {
    double sheet_w = 0, sheet_h = 0;         // points
    double area_x = 0, area_y = 0, area_w = 0, area_h = 0;   // the printable area, points
    int inches_h = 0, inches_v = 0;          // the long rulers' lengths, whole inches
    int mm_h = 0;                            // the metric ruler, whole centimetres x 10
    double ruler_h_x = 0, ruler_h_y = 0;     // where the horizontal inch ruler starts
    double ruler_v_x = 0, ruler_v_y = 0;     // where the vertical inch ruler starts
    double metric_x = 0, metric_y = 0;       // where the metric ruler starts (s009: calibration)
    std::vector<RulerLine> lines;
    std::vector<RulerText> texts;
};

struct RulerRequest {
    MediaSize sheet;
    bool borderless = false;
    std::string printer;      // shown on the sheet
    std::string when;         // "2026-12-07 21:04", shown on the sheet
};

RulerLayout ruler_layout(const RulerRequest& r);

// The CUPS options for a pmgr job: exact size at every layer, always.
//   print-scaling=none, fit-to-page=false, media=<the sheet>.
// Borderless: the PPD's borderless media name when the queue has one,
// otherwise a media-col with all four margins at 0.
std::vector<std::pair<std::string, std::string>>
job_options(const MediaSize& sheet, bool borderless);

}  // namespace pmgr::core
