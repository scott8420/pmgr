#pragma once
// core/Placement.hpp -- s004: where the content goes on the sheet. GTK-free.
// "Printers are dumb hardware" (CONCEPT.md): pmgr decides every position and
// size here, composes one sheet-sized page from it, and sends that at 100%.
// The preview draws exactly this rectangle; the composed PDF uses exactly
// this rectangle. One function, two consumers, so they cannot disagree.
//
// Units: PDF points (1/72 in), origin at the sheet's top-left, y down.

namespace pmgr::core {

enum class HAnchor { Left, Centre, Right };
enum class VAnchor { Top, Centre, Bottom };

struct Placement {
    HAnchor h = HAnchor::Centre;
    VAnchor v = VAnchor::Centre;
    double from_h = 0;     // distance from the chosen side edge (ignored when centred)
    double from_v = 0;     // distance from the chosen top/bottom edge (ignored when centred)
    double scale = 1.0;    // 1.0 = 100%, the default and the point of pmgr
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

}  // namespace pmgr::core
