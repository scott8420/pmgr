#pragma once
// core/Placement.hpp -- s004: where the content goes on the sheet. GTK-free.
// "Printers are dumb hardware" (CONCEPT.md): pmgr decides every position and
// size here, composes one sheet-sized page from it, and sends that at 100%.
// The preview draws exactly this rectangle; the composed PDF uses exactly
// this rectangle. One function, two consumers, so they cannot disagree.
//
// Units: PDF points (1/72 in), origin at the sheet's top-left, y down.

#include <vector>

namespace pmgr::core {

enum class HAnchor { Left, Centre, Right };
enum class VAnchor { Top, Centre, Bottom };

struct Placement {
    HAnchor h = HAnchor::Centre;
    VAnchor v = VAnchor::Centre;
    double from_h = 0;     // distance from the chosen side edge (ignored when centred)
    double from_v = 0;     // distance from the chosen top/bottom edge (ignored when centred)
    double scale = 1.0;    // 1.0 = 100%, the default and the point of pmgr
    bool crop_marks = false;   // s025: trim marks at the placed page's corners
    bool landscape = false;    // s025: the art turned onto the sheet by pmgr (the page sent stays portrait)
};

struct Rect { double x = 0, y = 0, w = 0, h = 0; };

struct Placed {
    Rect content;                        // where the page lands on the sheet
    double left = 0, right = 0, top = 0, bottom = 0;   // gaps to each sheet edge (negative = off the sheet)
    bool on_sheet = true;                // all of it is on the paper
    bool in_area = true;                 // all of it is inside the printable area
};

Placed place(double content_w, double content_h, double sheet_w, double sheet_h, const Rect& area,
             const Placement& p);

// s025: landscape. pmgr turns the art itself; the page sent is the portrait
// sheet, with no rotation for CUPS or the printer. Landscape space is the
// sheet turned so its long side runs across: width = portrait height. A point
// (X, Y) there lands on the portrait sheet at (Y, sheet_h - X): the landscape
// top is the paper's left edge. The calibration stays on the paper's axes.
Rect to_landscape(const Rect& portrait, double sheet_h);   // a portrait rect in landscape space

// s025: crop (trim) marks for a placed page, in sheet points: at each corner
// one mark along each edge's line, starting `gap` outside the trim box and
// `len` long (0.125 in and 0.25 in by default). Eight segments {x1,y1,x2,y2}.
struct Segment { double x1, y1, x2, y2; };
std::vector<Segment> crop_marks(const Rect& trim, double len = 18, double gap = 9);
constexpr double kCropMarkWidth = 0.25;   // pt, a hairline that still prints

}  // namespace pmgr::core
