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
inline constexpr double kPtPerMm = kPtPerInch / 25.4;
inline constexpr double kCornerMark = 10 * kPtPerMm;   // corner marks sit 10 mm in from each edge (s010)

struct RulerLine { double x1, y1, x2, y2, width; };
struct RulerText { double x, y, size; std::string text; bool centre = false; bool bold = false; };

struct RulerLayout {
    double sheet_w = 0, sheet_h = 0;         // points
    double area_x = 0, area_y = 0, area_w = 0, area_h = 0;   // the printable area, points
    // s010: millimetres only (Scott: "we should only use a mm rulers because it
    // is more accurate"). Both lengths are whole centimetres.
    int mm_h = 0, mm_v = 0;                  // the across (top) and down (left) rulers, mm
    double ruler_h_x = 0, ruler_h_y = 0;     // where the across ruler's 0 mark is
    double ruler_v_x = 0, ruler_v_y = 0;     // where the down ruler's 0 mark is
    std::vector<RulerLine> lines;
    std::vector<RulerText> texts;
    // s032: laid out on the sheet turned a quarter (landscape art): the paper
    // is sheet_h wide and sheet_w tall, and the writer turns the layout onto
    // it as pmgr turns landscape art, (X, Y) -> (Y, paper_h - X).
    bool turned = false;
};

struct RulerRequest {
    MediaSize sheet;
    bool borderless = false;
    std::string printer;      // shown on the sheet
    std::string when;         // "2026-12-07 21:04", shown on the sheet
    // s020: how this sheet was made, printed on it in bold so every printout
    // says its resolution and whether the calibration was on (and with what).
    std::vector<std::string> stamp;
};

RulerLayout ruler_layout(const RulerRequest& r);

// The CUPS options for a pmgr job: exact size at every layer, always.
//   print-scaling=none, fit-to-page=false, media=<the sheet>.
// Borderless: the PPD's borderless media name when the queue has one,
// otherwise a media-col with all four margins at 0.
// s011-s013: `level` adds exactly one setting: its PPD option
// (cupsPrintQuality=High, Resolution=600dpi) when it came from the PPD, else
// IPP's print-quality. Never both, never printer-resolution (s013: sending
// more stopped Scott's Brother). Null sends nothing; the queue's default applies.
std::vector<std::pair<std::string, std::string>>
job_options(const MediaSize& sheet, bool borderless, const Level* level = nullptr,
            const PaperSource* source = nullptr);   // s040: nullptr = the queue's own default

// s028: two-sided printing. `mode` is "" (one-sided), "long" (the back is
// turned over the sheet's long edge) or "short" (over its short edge); the
// edges are the paper's as fed, since pmgr always sends the sheet portrait.
// A PPD with a Duplex option gets that option alone (Duplex=None /
// DuplexNoTumble / DuplexTumble, the s013 rule: one way of saying it),
// anything else IPP's sides. One-sided is always sent, so a queue that
// defaults to two-sided can't turn a one-sided job over.
bool can_duplex(const PrinterFacts& f);
std::pair<std::string, std::string> duplex_option(const PrinterFacts& f, const std::string& mode);

}  // namespace pmgr::core
