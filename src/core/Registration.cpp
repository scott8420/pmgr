#include "core/Registration.hpp"
#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace pmgr::core {

bool SideShift::zero() const { return std::abs(dx_mm) < 1e-9 && std::abs(dy_mm) < 1e-9; }

bool Design::identity() const {
    return front.zero() && back_long.zero() && back_short.zero() && turn_long != BackTurn::Turned &&
           turn_short != BackTurn::Turned;
}

PageFix page_fix(const Registration* r, const std::string& duplex, bool back, bool landscape) {
    PageFix f;
    // s036: the queue is always sent a long-edge flip, so pmgr turns the back
    // of a short-edge job half round itself (on top of any turn measured on
    // the centring sheet: the two together cancel).
    const bool host_turn = back && duplex == "short";
    f.turn = host_turn;
    if (!r) return f;
    const Design& d = r->design(landscape);
    const bool is_back = back && (duplex == "long" || duplex == "short");
    const SideShift& s = is_back ? d.back(duplex) : d.front;
    if (!landscape) {
        f.dx_pt = s.dx_mm * kPtPerMm;
        f.dy_pt = -s.dy_mm * kPtPerMm;   // +up on paper is -y where Cairo draws
    } else {
        // The art's frame is the paper turned, (X, Y) -> (Y, h - X): the art's
        // right is the paper's up and the art's up its left.
        f.dx_pt = -s.dy_mm * kPtPerMm;
        f.dy_pt = -s.dx_mm * kPtPerMm;
    }
    f.turn = host_turn != (is_back && d.turn(duplex) == BackTurn::Turned);
    return f;
}

bool flips_like_book(const std::string& edge, bool landscape) { return (edge != "short") != landscape; }

void jog(SideShift& s, double dx_mm, double dy_mm) {
    s.dx_mm = std::round((s.dx_mm + dx_mm) * 100.0) / 100.0;   // s030: hundredths, as typed
    s.dy_mm = std::round((s.dy_mm + dy_mm) * 100.0) / 100.0;
    if (s.dx_mm == 0) s.dx_mm = 0;   // no "-0.0"
    if (s.dy_mm == 0) s.dy_mm = 0;
}

std::string describe(const SideShift& s) {
    if (s.zero()) return "centred";
    char b[96];
    std::string out;
    if (std::abs(s.dx_mm) >= 1e-9) {
        std::snprintf(b, sizeof b, "%.2f mm %s", std::abs(s.dx_mm), s.dx_mm > 0 ? "right" : "left");
        out = b;
    }
    if (std::abs(s.dy_mm) >= 1e-9) {
        std::snprintf(b, sizeof b, "%.2f mm %s", std::abs(s.dy_mm), s.dy_mm > 0 ? "up" : "down");
        out += (out.empty() ? "" : ", ") + std::string(b);
    }
    return out;
}

std::optional<double> parse_signed_mm(std::string_view t) {
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.front()))) t.remove_prefix(1);
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) t.remove_suffix(1);
    if (t.size() >= 2 && t.substr(t.size() - 2) == "mm") {
        t.remove_suffix(2);
        while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) t.remove_suffix(1);
    }
    double sign = 1;
    if (t.starts_with("\u2212")) { sign = -1; t.remove_prefix(3); }
    else if (t.starts_with("-")) { sign = -1; t.remove_prefix(1); }
    else if (t.starts_with("+")) { t.remove_prefix(1); }
    if (t.empty()) return std::nullopt;
    std::string n;
    for (char c : t) {
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '.') n += c;
        else if (c == ',') n += '.';
        else return std::nullopt;
    }
    double v = 0;
    auto [p, ec] = std::from_chars(n.data(), n.data() + n.size(), v);
    if (ec != std::errc() || p != n.data() + n.size()) return std::nullopt;
    v = std::round(sign * v * 100.0) / 100.0;
    return v == 0 ? 0.0 : v;
}

const char* turn_words(BackTurn t) {
    switch (t) {
        case BackTurn::Aligned: return "same way up";
        case BackTurn::Turned:  return "upside down (pmgr turns the back)";
        case BackTurn::Unknown: break;
    }
    return "not checked";
}

// ── The sheet ───────────────────────────────────────────────────────────────
// s030 (Scott: "for duplexing the mm gauges to determine drift needs to be
// present"): every scale is a numbered gauge, -10 to +10 mm, one tick per
// whole millimetre (s035, Scott: "mm 1 mm each tick"), + toward the side's own right and top, so the number the
// crease crosses IS the move to type. One pair at the centre, one gauge near
// each end of each crease (drift across the page shows as the readings
// differing), and two length gauges of stated size (Quire's: if they don't
// measure true the print was scaled and nothing else on the sheet counts).
RulerLayout registration_sheet(const MediaSize& paper, bool borderless, bool back,
                               const std::vector<std::string>& stamp, bool landscape, const std::string& edge) {
    RulerLayout L;
    // s032: the landscape design is laid out on the sheet turned (frame left =
    // paper bottom, frame top = paper left; core::to_landscape's mapping).
    MediaSize sheet = paper;
    if (landscape) {
        sheet.w = paper.h;
        sheet.h = paper.w;
        sheet.margins = {paper.margins.left, paper.margins.right, paper.margins.bottom, paper.margins.top};
        L.turned = true;
    }
    L.sheet_w = hmm_to_pt(sheet.w);
    L.sheet_h = hmm_to_pt(sheet.h);
    const Margins m = borderless ? Margins{} : sheet.margins;
    L.area_x = hmm_to_pt(m.left);
    L.area_y = hmm_to_pt(m.top);
    L.area_w = L.sheet_w - hmm_to_pt(m.left) - hmm_to_pt(m.right);
    L.area_h = L.sheet_h - hmm_to_pt(m.top) - hmm_to_pt(m.bottom);
    const double W = L.sheet_w, H = L.sheet_h, cx = W / 2, cy = H / 2;
    const double top = L.area_y + 6, bottom = L.area_y + L.area_h - 6;
    const double left = L.area_x + 6, right = L.area_x + L.area_w - 6;
    const double mm = kPtPerMm;

    // Lines are drawn as the front; the back mirrors them so each mark is
    // behind its twin: left-right when the sheet turns over like a book,
    // top-bottom when it turns over like a calendar (s032). Words are placed
    // in the side's own frame (never mirrored).
    const bool mx = back && flips_like_book(edge, landscape), my = back && !mx;
    auto X = [&](double x) { return mx ? W - x : x; };
    auto Y = [&](double y) { return my ? H - y : y; };
    auto line = [&](double x1, double y1, double x2, double y2, double w) {
        L.lines.push_back({X(x1), Y(y1), X(x2), Y(y2), w});
    };
    auto text = [&](double x, double y, double size, const std::string& t, bool centre = true, bool bold = false) {
        L.texts.push_back({x, y, size, t, centre, bold});
    };
    auto num = [](int v) { return v == 0 ? std::string("0") : (v > 0 ? "+" : "−") + std::to_string(std::abs(v)); };

    // The length gauges own the bottom edge and the outer side edge.
    const double gauge_y = bottom - 8;                     // across gauge
    const double gauge_x = right - 8;                      // down gauge (front frame; the left on the back)
    // The crease guides, stopping short of the gauges.
    line(cx, top, cx, gauge_y - 22, 0.35);
    line(left, cy, gauge_x - 22, cy, 0.35);
    const double arm = 3 * mm;
    line(cx - arm, cy, cx + arm, cy, 0.5);
    line(cx, cy - arm, cx, cy + arm, 0.5);

    // A ± gauge: zero at (x0, y0) in the front frame, one tick per mm (s035),
    // numbered every 5 mm, + toward the side's own right (across) or top (down).
    auto tick_len = [](int v) { return v == 0 ? 14.0 : v % 5 == 0 ? 10.0 : 6.0; };
    auto across_gauge = [&](double x0, double y0, const char* name) {
        const double span = kRegScaleMm * mm;
        line(x0 - span, y0, x0 + span, y0, 0.4);
        for (int v = -kRegScaleMm; v <= kRegScaleMm; ++v) {
            const double x = x0 + v * mm, t = tick_len(v);
            line(x, y0 - t / 2, x, y0 + t / 2, 0.35);
        }
        const double c = X(x0), yy = Y(y0);   // in the side's own frame, + to its right
        for (int v = -kRegScaleMm; v <= kRegScaleMm; v += 5) text(c + v * mm, yy + 14, 5.5, num(v));
        text(c + span + 6, yy + 2, 6, std::string(name) + "  (+ right)", false);   // clear of the crease
    };
    auto down_gauge = [&](double x0, double y0, const char* name, bool words_right) {
        const double span = kRegScaleMm * mm;
        line(x0, y0 - span, x0, y0 + span, 0.4);
        for (int v = -kRegScaleMm; v <= kRegScaleMm; ++v) {
            const double y = y0 + v * mm, t = tick_len(v);
            line(x0 - t / 2, y, x0 + t / 2, y, 0.35);
        }
        const double c = X(x0), yy = Y(y0);
        const bool r = mx ? !words_right : words_right;
        for (int v = -kRegScaleMm; v <= kRegScaleMm; v += 5)
            text(r ? c + 9 : c - 24, yy - v * mm + 2, 5.5, num(v), false);   // + up
        if (r) text(c + 9, yy + span + 9, 6, std::string(name) + " (+ up)", false);
        else   text(c - 60, yy + span + 9, 6, std::string(name) + " (+ up)", false);
    };
    // Centre pair, an inch off the crosshair (Quire), and one near each end of
    // each crease, named as the side sees itself (a mirror swaps the ends).
    across_gauge(cx, cy + kRegScaleOffset, "ACROSS, centre");
    down_gauge(cx + kRegScaleOffset, cy, "DOWN, centre", true);
    across_gauge(cx, top + 190, my ? "ACROSS, bottom" : "ACROSS, top");
    across_gauge(cx, gauge_y - 60, my ? "ACROSS, top" : "ACROSS, bottom");
    down_gauge(left + 40, cy, mx ? "DOWN, right" : "DOWN, left", true);
    down_gauge(gauge_x - 34, cy, mx ? "DOWN, left" : "DOWN, right", false);

    // The length gauges: whole 10 mm, a cap at each end, the length beside.
    {
        const int len_x = std::max(10, int(std::floor((gauge_x - 20 - left - 20) / mm / 10)) * 10);
        const double x0 = cx - len_x * mm / 2, x1 = cx + len_x * mm / 2;
        line(x0, gauge_y, x1, gauge_y, 0.4);
        line(x0, gauge_y - 6, x0, gauge_y + 6, 0.4);
        line(x1, gauge_y - 6, x1, gauge_y + 6, 0.4);
        text(X(cx) + (mx ? -40 : 40), my ? Y(gauge_y) + 14 : Y(gauge_y) - 5, 6.5,
             std::to_string(len_x) + " mm exactly, cap to cap");
        const int len_y = std::max(10, int(std::floor((gauge_y - 20 - top - 10) / mm / 10)) * 10);
        const double y0 = top + 10, y1 = y0 + len_y * mm;
        line(gauge_x, y0, gauge_x, y1, 0.4);
        line(gauge_x - 6, y0, gauge_x + 6, y0, 0.4);
        line(gauge_x - 6, y1, gauge_x + 6, y1, 0.4);
        text(X(gauge_x) + (mx ? 9 : -9), std::max(Y(y0), Y(y1)) + 10, 6.5, std::to_string(len_y) + " mm", true);
    }

    // HEAD: where the art's top is on this side (s032), so a back that comes
    // out the wrong way round says so at a glance.
    text(mx ? cx - 62 : cx + 10, my ? top + 40 : top + 12, 9, "▲ HEAD", false, true);

    // The words, in the quarter the creases leave clear: the upper left on
    // the front, its mirror on the back (upper right, or lower left).
    const double col_l = mx ? cx + 14 : left + 4;
    double ty = my ? H - top - 175 : top + 14;
    auto say = [&](const std::string& s, double size = 7.5, bool bold = false) {
        L.texts.push_back({col_l, ty, size, s, false, bold});
        ty += size + 4;
    };
    const std::string design = landscape ? " (landscape design)" : " (portrait design)";
    say((back ? "pmgr centring and back-up: BACK" : "pmgr centring and back-up: FRONT") + design, 10, true);
    for (const auto& s : stamp) say(s, 7, true);
    ty += 3;
    say("First lay a rule on the two length gauges: if they");
    say("don't measure what they say, the print was scaled");
    say("and nothing else here counts.");
    ty += 3;
    if (!back) {
        say("Fold in half across the WIDTH and crease, then");
        say("across the HEIGHT. The creases are the paper's");
        say("centre. Read the number each crease crosses on");
        say("each gauge, + right / + up: that number is the");
        say("move. Type the CENTRE readings into pmgr");
        say("(Front: across, down) and print the corrected");
        say("sheet. Top / bottom / left / right differing from");
        say("the centre is drift across the page.");
    } else {
        say("Read this side with HEAD at the top, against the");
        say("same creases, and type the centre readings into");
        say("pmgr as Back: across, down (for this flip).");
        say("Front and back differing is the back-up error.");
        ty += 3;
        say(flips_like_book(edge, landscape) ? "Turn the sheet over like a book page: HEAD should"
                                              : "Turn the sheet over like a calendar: HEAD should");
        say("be at the top on both sides. If it is at the foot");
        say("here, set Back side lands: Upside down.");
    }
    return L;
}

// ── The list ────────────────────────────────────────────────────────────────
void registrations_put(std::vector<Registration>& list, const Registration& r) {
    for (auto& e : list)
        if (e.printer == r.printer && e.media == r.media) { e = r; return; }
    list.push_back(r);
}

const Registration* registrations_find(const std::vector<Registration>& list, const std::string& printer,
                                       const std::string& media) {
    for (const auto& e : list)
        if (e.printer == printer && e.media == media) return &e;
    return nullptr;
}

namespace {
const char* turn_wire(BackTurn t) {
    return t == BackTurn::Aligned ? "aligned" : t == BackTurn::Turned ? "turned" : "unknown";
}
BackTurn turn_from(const nlohmann::json& e, const char* k) {
    if (!e.contains(k) || !e[k].is_string()) return BackTurn::Unknown;
    const std::string s = e[k];
    return s == "aligned" ? BackTurn::Aligned : s == "turned" ? BackTurn::Turned : BackTurn::Unknown;
}
nlohmann::json shift_json(const SideShift& s) { return {{"dx_mm", s.dx_mm}, {"dy_mm", s.dy_mm}}; }
SideShift shift_from(const nlohmann::json& e, const char* k) {
    SideShift s;
    if (!e.contains(k) || !e[k].is_object()) return s;
    const auto& o = e[k];
    if (o.contains("dx_mm") && o["dx_mm"].is_number()) s.dx_mm = o["dx_mm"];
    if (o.contains("dy_mm") && o["dy_mm"].is_number()) s.dy_mm = o["dy_mm"];
    return s;
}
}  // namespace

// One design's fields; the portrait design sits at the top level of each
// entry (as before s032), the landscape one under "landscape".
static void design_to(nlohmann::json& j, const Design& d) {
    j["front"] = shift_json(d.front);
    j["back_long"] = shift_json(d.back_long);
    j["back_short"] = shift_json(d.back_short);
    j["turn_long"] = turn_wire(d.turn_long);
    j["turn_short"] = turn_wire(d.turn_short);
}
static Design design_from(const nlohmann::json& e) {
    Design d;
    d.front = shift_from(e, "front");
    d.back_long = shift_from(e, "back_long");
    d.back_short = shift_from(e, "back_short");
    d.turn_long = turn_from(e, "turn_long");
    d.turn_short = turn_from(e, "turn_short");
    return d;
}

std::string encode_registrations(const std::vector<Registration>& list) {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& r : list) {
        nlohmann::json e{{"printer", r.printer}, {"media", r.media}};
        design_to(e, r);
        nlohmann::json land = nlohmann::json::object();
        design_to(land, r.land);
        e["landscape"] = land;
        arr.push_back(e);
    }
    return nlohmann::json{{"registrations", arr}}.dump(2);
}

std::vector<Registration> decode_registrations(const std::string& text) {
    std::vector<Registration> out;
    const auto j = nlohmann::json::parse(text, nullptr, /*allow_exceptions=*/false);
    if (!j.is_object() || !j.contains("registrations") || !j["registrations"].is_array()) return out;
    for (const auto& e : j["registrations"]) {
        if (!e.is_object() || !e.contains("printer") || !e["printer"].is_string()) continue;
        Registration r;
        r.printer = e["printer"];
        if (e.contains("media") && e["media"].is_string()) r.media = e["media"];
        static_cast<Design&>(r) = design_from(e);
        if (e.contains("landscape") && e["landscape"].is_object()) r.land = design_from(e["landscape"]);
        registrations_put(out, r);
    }
    return out;
}

std::vector<Registration> load_registrations(const std::string& file) {
    std::ifstream in(file);
    if (!in) return {};
    std::stringstream ss;
    ss << in.rdbuf();
    return decode_registrations(ss.str());
}

bool save_registrations(const std::string& file, const std::vector<Registration>& list) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(file).parent_path(), ec);
    const std::string tmp = file + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out) return false;
        out << encode_registrations(list) << "\n";
        if (!out) return false;
    }
    std::filesystem::rename(tmp, file, ec);
    return !ec;
}

}  // namespace pmgr::core
