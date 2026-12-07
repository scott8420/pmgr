#include "core/Jacket.hpp"

#include <algorithm>

namespace pmgr::core {

double jacket_width(const JacketSpec& s) { return 2 * s.board_w + s.spine + 2 * s.flap + s.wrap; }

JacketFit fit_jacket(const JacketSpec& s, double uw, double uh) {
    JacketFit f;
    f.w = jacket_width(s);
    f.h = s.board_h;
    f.usable_long = std::max(uw, uh);
    f.usable_short = std::min(uw, uh);
    f.spare_long = f.usable_long - f.w;
    f.spare_short = f.usable_short - f.h;
    const double e = 1e-9;
    f.fits = f.spare_long >= -e && f.spare_short >= -e;
    f.max_spine = f.usable_long - (2 * s.board_w + 2 * s.flap + s.wrap);
    f.max_flap = (f.usable_long - (2 * s.board_w + s.spine + s.wrap)) / 2;
    return f;
}

}  // namespace pmgr::core
