#pragma once
// core/Jacket.hpp -- s005: will this dust jacket fit the sheet? GTK-free.
// CONCEPT.md, "Dust-jacket reference": jacket width = 2 x board width + spine
// + 2 x flap + about 1/4 in for joints and wrap; the height is the board's.
// The jacket lies along the sheet's long side (19 in on Super B).
//
// Units: inches (the house format is measured in inches).

namespace pmgr::core {

struct JacketSpec {
    double board_w = 5.5;    // one board, hinge to fore-edge
    double board_h = 8.5;
    double spine = 1.0;
    double flap = 3.0;       // each
    double wrap = 0.25;      // joints and wrap, all told
};

struct JacketFit {
    double w = 0, h = 0;         // the flat jacket
    double usable_long = 0, usable_short = 0;   // the sheet (or its printable area)
    double spare_long = 0, spare_short = 0;     // what is left over (negative = too big)
    bool fits = false;
    double max_spine = 0;        // the thickest spine that fits with these flaps
    double max_flap = 0;         // the widest flaps that fit with this spine
};

double jacket_width(const JacketSpec& s);

// usable_w / usable_h: the sheet's usable size in inches (the whole sheet when
// borderless, else its printable area), either orientation.
JacketFit fit_jacket(const JacketSpec& s, double usable_w, double usable_h);

}  // namespace pmgr::core
