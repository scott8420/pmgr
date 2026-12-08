#include "core/Ruler.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string_view>

// core/Ruler.cpp -- the ruler sheet's geometry. Points, origin top-left, y down
// (Cairo's convention, so RulerPdf.cpp draws these numbers as they are).

namespace pmgr::core {

namespace {

constexpr double kInset = 9.0;           // 1/8 in inside the printable area (Letter still fits 200 mm)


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
    // The corner marks own the 10 mm squares (plus their arms) at each sheet
    // corner: the heading starts right of them, the rulers stay clear.
    const double clear = kCornerMark + 14 + 6;
    const double head_x = std::max(left, clear);
    L.texts.push_back({head_x, top + 12, 12, "pmgr ruler test", false, true});
    L.texts.push_back({head_x, top + 28, 8,
                       r.printer + "  ·  " + r.sheet.label + " " + fmt_mm(r.sheet.w) + " x " + fmt_mm(r.sheet.h) +
                           (r.borderless ? ", borderless" : ", bordered") + "  ·  " + r.when,
                       false, false});

    // One millimetre ruler: a line, a tick every mm (taller at 5 and 10), the
    // millimetre count every 10 mm.
    auto mm_ruler = [&](double x0, double y0, int n, bool horizontal) {
        const double len = n * kPtPerMm;
        if (horizontal) L.lines.push_back({x0, y0, x0 + len, y0, 0.5});
        else            L.lines.push_back({x0, y0, x0, y0 + len, 0.5});
        for (int i = 0; i <= n; ++i) {
            const double t = i * kPtPerMm;
            const double tick = i % 10 == 0 ? 12 : i % 5 == 0 ? 8 : 4;
            if (horizontal) L.lines.push_back({x0 + t, y0, x0 + t, y0 + tick, 0.3});
            else            L.lines.push_back({x0, y0 + t, x0 + tick, y0 + t, 0.3});
            if (i % 10 == 0) {
                if (horizontal) L.texts.push_back({x0 + t, y0 + 21, 6, std::to_string(i), true, false});
                else            L.texts.push_back({x0 + 15, y0 + t + 2.2, 6, std::to_string(i), false, false});
            }
        }
    };

    // ── Across: along the top, under the heading, centred ──────────────────
    L.mm_h = std::max(10, int(std::floor((right - left) / kPtPerMm / 10)) * 10);
    L.ruler_h_x = left + ((right - left) - L.mm_h * kPtPerMm) / 2;
    L.ruler_h_y = std::max(top + 40, clear + 4);
    mm_ruler(L.ruler_h_x, L.ruler_h_y, L.mm_h, true);
    L.texts.push_back({L.ruler_h_x + L.mm_h * kPtPerMm, L.ruler_h_y - 4, 6, "mm", true, false});

    // ── Down: the left side, from under the across ruler to the bottom ─────
    L.ruler_v_x = left + 4;
    L.ruler_v_y = L.ruler_h_y + 34;
    const double v_end = std::min(bottom, L.sheet_h - clear);
    L.mm_v = std::max(10, int(std::floor((v_end - L.ruler_v_y) / kPtPerMm / 10)) * 10);
    mm_ruler(L.ruler_v_x, L.ruler_v_y, L.mm_v, false);

    // ── What to do with it ────────────────────────────────────────────────
    const double tx = L.ruler_v_x + 60;
    double ty = L.ruler_v_y + 14;
    auto say = [&](const std::string& s, double size = 9, bool bold = false) {
        L.texts.push_back({tx, ty, size, s, false, bold});
        ty += size + 6;
    };
    for (const auto& line : r.stamp) say(line, 10, true);   // s020: how this sheet was made
    if (!r.stamp.empty()) ty += 6;
    say("Measure each line with a steel rule, in millimetres.", 10, true);
    say("Top line (across): " + std::to_string(L.mm_h) + " mm exactly.");
    say("Left line (down): " + std::to_string(L.mm_v) + " mm exactly.");
    ty += 6;
    say("Right length: nothing between pmgr and the paper scales the page.");
    say("Short or long, on a sheet printed with calibration OFF: type the mark");
    say("you measured to and what you measured into pmgr (Printers, Calibration).");
    say("pmgr enlarges by mark / measured, e.g. 220 / 218.25 = 1.008018.");
    ty += 6;
    say("The corner marks sit 10 mm in from each sheet edge. Measure them to");
    say("see whether the image is shifted on the sheet.");
    say("Sent with print-scaling=none and fit-to-page=false.", 8);

    // ── Corner marks, 10 mm in from each sheet edge, where printable ───────
    const double c = kCornerMark, arm = 14;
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

std::vector<std::pair<std::string, std::string>> job_options(const MediaSize& sheet, bool borderless, const Level* level,
                                                             const PaperSource* source) {
    std::vector<std::pair<std::string, std::string>> o{{"print-scaling", "none"}, {"fit-to-page", "false"}};
    if (sheet.custom && sheet.custom_ppd && !borderless) {
        // s043: a typed size on a PPD queue: the PPD's own custom page size.
        o.emplace_back("PageSize", "Custom." + mm2(sheet.w) + "x" + mm2(sheet.h) + "mm");
    } else if ((source && !source->ppd) || sheet.custom) {
        // s040: a queue with no PPD InputSlot takes the source inside media-col,
        // with the size (and the zero margins when borderless).
        o.emplace_back("media-col", "{media-size={x-dimension=" + std::to_string(sheet.w) +
                                        " y-dimension=" + std::to_string(sheet.h) + "}" +
                                        (borderless ? " media-top-margin=0 media-bottom-margin=0"
                                                      " media-left-margin=0 media-right-margin=0"
                                                    : "") +
                                        (source && !source->ppd ? " media-source=" + source->key : std::string{}) + "}");
    } else if (!borderless) {
        o.emplace_back("media", sheet.pwg);
    } else if (!sheet.borderless_pwg.empty()) {
        o.emplace_back("media", sheet.borderless_pwg);
    } else {
        o.emplace_back("media-col", "{media-size={x-dimension=" + std::to_string(sheet.w) +
                                        " y-dimension=" + std::to_string(sheet.h) +
                                        "} media-top-margin=0 media-bottom-margin=0"
                                        " media-left-margin=0 media-right-margin=0}");
    }
    // s013: one way of saying it, the one the queue understands. Scott's
    // Brother stopped printing when s011/s012 sent print-quality=high and
    // printer-resolution=600dpi as well: the printer itself lists only
    // print-quality normal, and the queue's own printer-resolution list is
    // 300dpi. A PPD choice already carries its dpi (HWResolution), so a level
    // from the PPD goes as that PPD option alone; only a queue without one
    // gets IPP's print-quality.
    if (level) {
        if (!level->ppd_option.empty() && !level->ppd_choice.empty()) {
            o.emplace_back(level->ppd_option, level->ppd_choice);
        } else if (level->ipp == "draft" || level->ipp == "normal" || level->ipp == "high") {
            o.emplace_back("print-quality", level->ipp == "draft" ? "3" : level->ipp == "normal" ? "4" : "5");
        }
    }
    if (source && source->ppd) o.emplace_back("InputSlot", source->key);   // s040: one way, the PPD's
    return o;
}

namespace {
bool has(const std::vector<std::string>& v, const std::string& x) { return std::ranges::find(v, x) != v.end(); }
}  // namespace

bool can_duplex(const PrinterFacts& f) {
    if (has(f.ppd_duplex, "DuplexNoTumble") || has(f.ppd_duplex, "DuplexTumble")) return true;
    for (const auto& s : f.sides)
        if (s.starts_with("two-sided")) return true;
    return false;
}

// s036: every two-sided job goes to the queue as LONG-edge. Scott's Brother
// turned the sheet the same way whether it was sent Tumble or NoTumble (s034
// sent Tumble, s035 NoTumble, same print), so a short-edge flip is made by pmgr
// itself: the back pages are turned half round (core::page_fix). One-sided
// is still sent, so a queue default can't make a one-sided job two-sided.
std::pair<std::string, std::string> duplex_option(const PrinterFacts& f, const std::string& chosen) {
    const std::string mode = chosen.empty() ? chosen : std::string("long");
    const std::string want = mode == "long" ? "DuplexNoTumble" : mode == "short" ? "DuplexTumble" : "None";
    if (has(f.ppd_duplex, want)) return {"Duplex", want};
    return {"sides", mode == "long" ? "two-sided-long-edge" : mode == "short" ? "two-sided-short-edge" : "one-sided"};
}

}  // namespace pmgr::core
