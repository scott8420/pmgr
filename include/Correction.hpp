#pragma once
// Correction.hpp -- s029: everything pmgr does to a page on its way to the
// paper, as ONE matrix (s022: one cm, nothing baked into the coordinates):
//     sent = C^-1( T( p + shift ) )
// C the printer's scale calibration (s009), T the half turn for a back that
// the printer lands upside down, shift that side's centring (Quire's jog).

#include "core/Calibration.hpp"
#include "core/Registration.hpp"

#include <cairomm/context.h>

namespace pmgr {

inline bool needs_correction(const core::Calibration* cal, const core::PageFix& fix) {
    return (cal && !cal->identity()) || !fix.none();
}

inline void apply_correction(const Cairo::RefPtr<Cairo::Context>& cr, const core::Calibration* cal,
                             const core::PageFix& fix, double sheet_w, double sheet_h) {
    if (cal && !cal->identity()) {
        cr->scale(1 / cal->sx, 1 / cal->sy);
        cr->translate(-cal->ox, -cal->oy);
    }
    if (fix.turn) {
        cr->translate(sheet_w, sheet_h);
        cr->scale(-1, -1);
    }
    if (fix.dx_pt != 0 || fix.dy_pt != 0) cr->translate(fix.dx_pt, fix.dy_pt);
}

}  // namespace pmgr
