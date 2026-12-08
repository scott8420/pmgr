#include "core/Placement.hpp"

namespace pmgr::core {

Placed place(double cw, double ch, double sw, double sh, const Rect& area, const Placement& p) {
    Placed r;
    const double w = cw * p.scale, h = ch * p.scale;
    double x = 0, y = 0;
    switch (p.h) {
    case HAnchor::Left:   x = p.from_h; break;
    case HAnchor::Centre: x = (sw - w) / 2; break;
    case HAnchor::Right:  x = sw - p.from_h - w; break;
    }
    switch (p.v) {
    case VAnchor::Top:    y = p.from_v; break;
    case VAnchor::Centre: y = (sh - h) / 2; break;
    case VAnchor::Bottom: y = sh - p.from_v - h; break;
    }
    r.content = {x, y, w, h};
    r.left = x;
    r.top = y;
    r.right = sw - (x + w);
    r.bottom = sh - (y + h);
    const double e = 1e-6;   // a page exactly the sheet's size is on it
    r.on_sheet = r.left >= -e && r.top >= -e && r.right >= -e && r.bottom >= -e;
    r.in_area = x >= area.x - e && y >= area.y - e && x + w <= area.x + area.w + e && y + h <= area.y + area.h + e;
    return r;
}

Rect to_landscape(const Rect& a, double sheet_h) { return {sheet_h - a.y - a.h, a.x, a.h, a.w}; }

std::vector<Segment> crop_marks(const Rect& t, double len, double gap) {
    const double L = t.x, R = t.x + t.w, T = t.y, B = t.y + t.h;
    return {
        {L - gap - len, T, L - gap, T}, {L, T - gap - len, L, T - gap},   // top left
        {R + gap, T, R + gap + len, T}, {R, T - gap - len, R, T - gap},   // top right
        {L - gap - len, B, L - gap, B}, {L, B + gap, L, B + gap + len},   // bottom left
        {R + gap, B, R + gap + len, B}, {R, B + gap, R, B + gap + len},   // bottom right
    };
}

}  // namespace pmgr::core
