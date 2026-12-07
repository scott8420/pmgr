#include "core/Ruler.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

// core/Ruler.cpp -- the ruler sheet's geometry. Points, origin top-left, y down
// (Cairo's convention, so RulerPdf.cpp draws these numbers as they are).

namespace pmgr::core {

namespace {

constexpr double kInset = 9.0;           // 1/8 in inside the printable area (Letter still fits 8 in)
constexpr double kPtPerMm = kPtPerInch / 25.4;

std::string num(double v, int decimals) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    return buf;
}

}  // namespace

RulerLayout ruler_layout(const RulerRequest& r) {
    RulerLayout L;
    L.sheet_w = hmm_to_pt(r.sheet.w);
    L.sheet_h = hmm_to_pt(r.sheet.h);
    const Margins m = r.borderless ? Margins{} : r.sheet.margins;
    L.area_x = hmm_to_pt(m.left);
    L.area_y = hmm_to_pt(m.top);
    L.area_w = L.sheet_w - hmm_to_pt(m.left) - hmm_to_pt(m.right);
    L.area_h = L.sheet_h - hmm_to_pt(m.top) - hmm_to_pt(m.bottom);

    const double left = L.area_x + kInset, right = L.area_x + L.area_w - kInset;
    const double top = L.area_y + kInset, bottom = L.area_y + L.area_h - kInset;
    // The corner marks own the 1/2 in squares (plus their arms) at each sheet
    // corner: the heading starts right of them, the metric ruler sits above.
    const double clear = kPtPerInch / 2 + 14 + 6;
    const double head_x = std::max(left, clear);

    // ── The horizontal inch ruler, under a two-line heading ────────────────
    L.inches_h = std::max(1, int(std::floor((right - left) / kPtPerInch)));
    L.ruler_h_x = left + ((right - left) - L.inches_h * kPtPerInch) / 2;
    L.ruler_h_y = std::max(top + 44, clear + 4);
    L.texts.push_back({head_x, top + 12, 12, "pmgr ruler test", false, true});
    L.texts.push_back({head_x, top + 28, 8,
                       r.printer + "  ·  " + r.sheet.label + " " + fmt_size(r.sheet.w, r.sheet.h) +
                           (r.borderless ? ", borderless" : ", bordered") + "  ·  " + r.when,
                       false, false});

    auto inch_ruler = [&](double x0, double y0, int n, bool horizontal) {
        const double len = n * kPtPerInch;
        if (horizontal) L.lines.push_back({x0, y0, x0 + len, y0, 0.5});
        else            L.lines.push_back({x0, y0, x0, y0 + len, 0.5});
        for (int i = 0; i <= n * 8; ++i) {
            const double t = i * kPtPerInch / 8;
            const double tick = i % 8 == 0 ? 18 : i % 4 == 0 ? 12 : i % 2 == 0 ? 8 : 5;
            if (horizontal) L.lines.push_back({x0 + t, y0, x0 + t, y0 + tick, 0.35});
            else            L.lines.push_back({x0, y0 + t, x0 + tick, y0 + t, 0.35});
            if (i % 8 == 0) {
                if (horizontal) L.texts.push_back({x0 + t, y0 + 28, 7, std::to_string(i / 8), true, false});
                else            L.texts.push_back({x0 + 22, y0 + t + 2.5, 7, std::to_string(i / 8), false, false});
            }
        }
    };
    inch_ruler(L.ruler_h_x, L.ruler_h_y, L.inches_h, true);

    // ── The metric ruler along the bottom ──────────────────────────────────
    const double metric_y = std::min(bottom - 30, L.sheet_h - clear - 24);
    L.mm_h = std::max(10, int(std::floor((right - left) / kPtPerMm / 10)) * 10);
    const double mx = left + ((right - left) - L.mm_h * kPtPerMm) / 2;
    L.metric_x = mx;
    L.metric_y = metric_y;
    L.lines.push_back({mx, metric_y, mx + L.mm_h * kPtPerMm, metric_y, 0.5});
    for (int i = 0; i <= L.mm_h; ++i) {
        const double t = i * kPtPerMm;
        const double tick = i % 10 == 0 ? 12 : i % 5 == 0 ? 8 : 4;
        L.lines.push_back({mx + t, metric_y, mx + t, metric_y + tick, 0.3});
        if (i % 10 == 0) L.texts.push_back({mx + t, metric_y + 21, 6, std::to_string(i / 10), true, false});
    }
    L.texts.push_back({mx + L.mm_h * kPtPerMm, metric_y - 4, 6, "cm", true, false});

    // ── The vertical inch ruler down the left, between the two ─────────────
    L.ruler_v_x = left + 4;
    L.ruler_v_y = L.ruler_h_y + 44;
    L.inches_v = std::max(1, int(std::floor((metric_y - 16 - L.ruler_v_y) / kPtPerInch)));
    inch_ruler(L.ruler_v_x, L.ruler_v_y, L.inches_v, false);

    // ── What to do with it ────────────────────────────────────────────────
    const double tx = L.ruler_v_x + 60;
    double ty = L.ruler_v_y + 14;
    auto say = [&](const std::string& s, double size = 9, bool bold = false) {
        L.texts.push_back({tx, ty, size, s, false, bold});
        ty += size + 6;
    };
    say("Measure each line with a steel rule.", 10, true);
    say("Top line: " + std::to_string(L.inches_h) + " in exactly (" + num(L.inches_h * 25.4, 1) + " mm).");
    say("Left line: " + std::to_string(L.inches_v) + " in exactly (" + num(L.inches_v * 25.4, 1) + " mm).");
    say("Bottom line: " + std::to_string(L.mm_h) + " mm exactly.");
    ty += 6;
    say("Right length: nothing between pmgr and the paper scales the page.");
    say("Short or long: something still does. Scale = measured / expected,");
    say("for example 7.89 in / 8 in = 98.6%.");
    ty += 6;
    say("The corner marks sit 1/2 in from each sheet edge. Measure them to");
    say("see whether the image is shifted on the sheet.");
    say("Sent with print-scaling=none and fit-to-page=false.", 8);

    // ── Corner marks, 1/2 in in from each sheet edge, where printable ──────
    const double c = kPtPerInch / 2, arm = 14;
    const double cx[2] = {c, L.sheet_w - c}, cy[2] = {c, L.sheet_h - c};
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j) {
            const double x = cx[i], y = cy[j];
            const double dx = i == 0 ? arm : -arm, dy = j == 0 ? arm : -arm;
            const bool inside = std::min(x, x + dx) >= L.area_x && std::max(x, x + dx) <= L.area_x + L.area_w &&
                                std::min(y, y + dy) >= L.area_y && std::max(y, y + dy) <= L.area_y + L.area_h;
            if (!inside) continue;
            L.lines.push_back({x, y, x + dx, y, 0.35});
            L.lines.push_back({x, y, x, y + dy, 0.35});
        }
    return L;
}

std::vector<std::pair<std::string, std::string>> job_options(const MediaSize& sheet, bool borderless) {
    std::vector<std::pair<std::string, std::string>> o{{"print-scaling", "none"}, {"fit-to-page", "false"}};
    if (!borderless) {
        o.emplace_back("media", sheet.pwg);
    } else if (!sheet.borderless_pwg.empty()) {
        o.emplace_back("media", sheet.borderless_pwg);
    } else {
        o.emplace_back("media-col", "{media-size={x-dimension=" + std::to_string(sheet.w) +
                                        " y-dimension=" + std::to_string(sheet.h) +
                                        "} media-top-margin=0 media-bottom-margin=0"
                                        " media-left-margin=0 media-right-margin=0}");
    }
    return o;
}

}  // namespace pmgr::core
