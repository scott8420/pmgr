// pmgr_selftest -- the headless core harness.
//
// Everything GTK-free is exercised here with no display (CANON: "a claim in
// the doc isn't a fact until a consumer exercises it"):
//   * Printers  -- IPP attributes -> facts (an ET-8550-shaped fixture);
//   * Ruler     -- the rulers are the length they claim, inside the area;
//   * job options -- scaling off, always;
//   * Placement -- centred / from an edge / scale, on and off the sheet;
//   * Jacket    -- the CONCEPT.md table;
//   * Recents and the shortcut registry (from the Cairn seed).
//
//   cmake --build build --target pmgr_selftest && ./build/pmgr_selftest

#include "core/Jacket.hpp"
#include "core/Placement.hpp"
#include "core/Presets.hpp"
#include "core/Colour.hpp"
#include "core/Calibration.hpp"
#include "core/Look.hpp"
#include "core/Printers.hpp"
#include "core/Recents.hpp"
#include "core/Ruler.hpp"
#include "core/Shortcuts.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace core = pmgr::core;

namespace {
int g_pass = 0, g_fail = 0;
void check(const std::string& name, bool ok, const std::string& detail = "") {
    if (ok) { ++g_pass; std::cout << "  PASS  " << name; }
    else    { ++g_fail; std::cout << "  FAIL  " << name; }
    if (!detail.empty()) std::cout << "  (" << detail << ")";
    std::cout << "\n";
}
}  // namespace

int main() {
    std::cout << "pmgr_selftest\n";

    // ── s002: printer facts (core/Printers) -- an ET-8550-shaped fixture ──────
    {
        check("media: letter parses to 8.5 x 11 in",
              [] { auto m = core::parse_pwg_media("na_letter_8.5x11in");
                   return m && m->w == 21590 && m->h == 27940 && m->label == "Letter"; }());
        check("media: A4 in mm",
              [] { auto m = core::parse_pwg_media("iso_a4_210x297mm");
                   return m && m->w == 21000 && m->h == 29700 && m->label == "A4"; }());
        check("media: Super B is 13 x 19 in",
              [] { auto m = core::parse_pwg_media("na_super-b_13x19in");
                   return m && m->w == 33020 && m->h == 48260 && m->label == "Super B"; }());
        check("media: landscape names come back portrait",
              [] { auto m = core::parse_pwg_media("na_5x7_7x5in"); return m && m->w < m->h; }());
        check("media: an unknown class gets its size as the label",
              [] { auto m = core::parse_pwg_media("custom_jacket_19x13in"); return m && m->label == "19 x 13 in"; }());
        check("media: custom_min / custom_max are ranges, not sizes",
              !core::parse_pwg_media("custom_min_3.5x5in") && !core::parse_pwg_media("custom_max_13x47.24in"));
        check("media: junk gives nothing",
              !core::parse_pwg_media("letter") && !core::parse_pwg_media("na_x_8.5x11ft") &&
              !core::parse_pwg_media("na_x_axbin"));

        core::Attrs a;
        a.values["printer-name"] = {"ET-8550"};
        a.values["printer-make-and-model"] = {"EPSON ET-8550 Series"};
        a.values["printer-state"] = {"idle"};
        a.values["printer-is-accepting-jobs"] = {"true"};
        a.values["media-supported"] = {"na_letter_8.5x11in", "iso_a4_210x297mm", "na_super-b_13x19in",
                                       "custom_min_3.5x5in", "custom_max_13x47.24in"};
        a.values["media-default"] = {"na_letter_8.5x11in"};
        a.values["media-top-margin-supported"] = {"0", "300"};
        a.values["media-bottom-margin-supported"] = {"0", "300"};
        a.values["media-left-margin-supported"] = {"0", "300"};
        a.values["media-right-margin-supported"] = {"0", "300"};
        a.values["print-scaling-supported"] = {"auto", "auto-fit", "fill", "fit", "none"};
        a.values["print-scaling-default"] = {"auto"};
        auto col = [](int w, int h, int m) {
            std::map<std::string, std::string> c;
            c["media-size.x-dimension"] = std::to_string(w);
            c["media-size.y-dimension"] = std::to_string(h);
            for (const char* k : {"media-top-margin", "media-bottom-margin", "media-left-margin", "media-right-margin"})
                c[k] = std::to_string(m);
            return c;
        };
        a.media_cols = {col(21590, 27940, 300), col(21590, 27940, 0), col(21000, 29700, 300),
                        col(33020, 48260, 300), col(33020, 48260, 0),
                        col(10160, 15240, 0),     // 4 x 6 borderless only, not in media-supported
                        col(0, 0, 300)};          // a custom range: skipped
        auto f = core::facts_from(a);
        check("facts: name, model, state", f.name == "ET-8550" && f.make_model == "EPSON ET-8550 Series" &&
                                           f.state == "idle" && f.accepting);
        check("facts: custom ranges are not sizes; extra col sizes are added",
              f.media.size() == 4, std::to_string(f.media.size()));
        check("facts: printer order kept", f.media.size() == 4 && f.media[0].label == "Letter" &&
                                           f.media[2].label == "Super B" && f.media[3].label == "4 x 6 in");
        check("facts: borderless printer", f.borderless);
        const auto* sb = f.find_media("na_super-b_13x19in");
        check("facts: Super B borderless with 3 mm bordered margins",
              sb && sb->borderless && sb->margins == core::Margins{300, 300, 300, 300});
        check("facts: A4 has no borderless entry", f.find_media("iso_a4_210x297mm") &&
                                                   !f.find_media("iso_a4_210x297mm")->borderless);
        check("facts: printable area of letter is 8.264 x 10.764 in",
              f.media[0].printable_w() == 21590 - 600 && core::fmt_in(f.media[0].printable_w()) == "8.264 in");
        check("facts: CUPS default scaling is auto, and none is offered",
              !f.scaling_off_by_default() && f.can_turn_scaling_off());

        core::Attrs bare;   // no media-col-database: margins fall back to the printer-wide smallest non-zero
        bare.values["media-supported"] = {"na_letter_8.5x11in"};
        bare.values["media-top-margin-supported"] = {"423"};
        bare.values["media-bottom-margin-supported"] = {"423"};
        bare.values["media-left-margin-supported"] = {"0", "318"};
        bare.values["media-right-margin-supported"] = {"318"};
        auto g = core::facts_from(bare);
        check("facts: without media-col, the printer-wide margins apply",
              g.media.size() == 1 && g.media[0].margins == core::Margins{423, 423, 318, 318} && !g.borderless);

        core::Attrs ppd;   // a PPD queue: CUPS names the borderless variant separately
        ppd.values["media-supported"] = {"na_letter_8.5x11in", "oe_letter-borderless_8.5x11in",
                                         "oe_super-b-borderless_13x19in"};
        auto h = core::facts_from(ppd);
        check("facts: a borderless variant is the same sheet, marked borderless",
              h.media.size() == 2 && h.media[0].label == "Letter" && h.media[0].borderless &&
              h.media[1].borderless && h.media[1].w == 33020);

        // ── s003: the ruler sheet ───────────────────────────────────────────
        auto within = [](const core::RulerLayout& L) {
            const double e = 1e-6;
            for (const auto& l : L.lines)
                for (double x : {l.x1, l.x2})
                    if (x < L.area_x - e || x > L.area_x + L.area_w + e) return false;
            for (const auto& l : L.lines)
                for (double y : {l.y1, l.y2})
                    if (y < L.area_y - e || y > L.area_y + L.area_h + e) return false;
            for (const auto& t : L.texts)
                if (t.x < L.area_x || t.x > L.area_x + L.area_w || t.y < L.area_y || t.y > L.area_y + L.area_h)
                    return false;
            return true;
        };
        {
            core::RulerRequest rq;
            rq.sheet = *f.find_media("na_letter_8.5x11in");
            rq.printer = "ET-8550";
            auto L = core::ruler_layout(rq);
            check("ruler: letter sheet is 612 x 792 pt", L.sheet_w == 612 && L.sheet_h == 792);
            check("ruler: letter gets the concept's 8 in line", L.inches_h == 8, std::to_string(L.inches_h));
            check("ruler: the top line is exactly 8 x 72 pt long",
                  !L.lines.empty() && L.lines[0].x2 - L.lines[0].x1 == 8 * 72.0);
            check("ruler: a vertical ruler of at least 8 in fits", L.inches_v >= 8, std::to_string(L.inches_v));
            check("ruler: 1/8 in ticks on the top ruler (8 x 8 + 1)",
                  std::count_if(L.lines.begin(), L.lines.end(), [&](const core::RulerLine& l) {
                      return l.y1 == L.ruler_h_y && l.x1 == l.x2; }) == 65);
            check("ruler: bordered -- every mark and word inside the printable area", within(L));
            auto clear_corners = [](const core::RulerLayout& R) {
                // nothing but the marks themselves inside the 1/2 in + arm squares at the corners
                const double c = 36 + 14 + 0.5;
                for (const auto& l : R.lines) {
                    if (l.width == 0.35 && (l.x1 == 36 || l.x1 == R.sheet_w - 36) && (l.y1 == 36 || l.y1 == R.sheet_h - 36))
                        continue;
                    for (auto [x, y] : {std::pair{l.x1, l.y1}, std::pair{l.x2, l.y2}}) {
                        const bool cx = x < c || x > R.sheet_w - c, cy = y < c || y > R.sheet_h - c;
                        if (cx && cy && y > 36 - 1 && y < R.sheet_h - 36 + 1) return false;
                    }
                }
                for (const auto& t : R.texts) {
                    const bool cx = t.x < c || t.x > R.sheet_w - c, cy = t.y > 30 && (t.y < c || t.y > R.sheet_h - c);
                    if (cx && cy) return false;
                }
                return true;
            };
            check("ruler: nothing drawn over the corner marks", clear_corners(L));
            check("ruler: the metric ruler is whole centimetres", L.mm_h % 10 == 0 && L.mm_h >= 200);

            rq.sheet = *f.find_media("na_super-b_13x19in");
            auto S = core::ruler_layout(rq);
            check("ruler: Super B gets a 12 in line", S.inches_h == 12, std::to_string(S.inches_h));
            rq.borderless = true;
            auto B = core::ruler_layout(rq);
            check("ruler: borderless -- the printable area is the whole sheet",
                  B.area_x == 0 && B.area_w == B.sheet_w && within(B));
            check("ruler: borderless -- all four corner marks (8 lines)",
                  std::count_if(B.lines.begin(), B.lines.end(), [&](const core::RulerLine& l) {
                      return l.width == 0.35 && (std::abs(l.x1 - 36) < 1e-6 || std::abs(l.x1 - (B.sheet_w - 36)) < 1e-6) &&
                             (std::abs(l.y1 - 36) < 1e-6 || std::abs(l.y1 - (B.sheet_h - 36)) < 1e-6); }) == 8);
        }
        {
            auto has = [](const std::vector<std::pair<std::string, std::string>>& o, const std::string& k,
                          const std::string& v) {
                return std::find(o.begin(), o.end(), std::make_pair(k, v)) != o.end();
            };
            const auto* letter = f.find_media("na_letter_8.5x11in");
            auto o1 = core::job_options(*letter, false);
            check("job: scaling off and fit-to-page off, always",
                  has(o1, "print-scaling", "none") && has(o1, "fit-to-page", "false"));
            check("job: bordered sends the sheet's media name", has(o1, "media", "na_letter_8.5x11in"));
            auto o2 = core::job_options(h.media[0], true);
            check("job: borderless on a PPD queue uses its borderless name",
                  has(o2, "media", "oe_letter-borderless_8.5x11in") && has(o2, "print-scaling", "none"));
            auto o3 = core::job_options(*letter, true);
            check("job: borderless on an IPP queue sends media-col with zero margins",
                  o3.size() == 3 && o3[2].first == "media-col" &&
                  o3[2].second.find("x-dimension=21590") != std::string::npos &&
                  o3[2].second.find("media-left-margin=0") != std::string::npos);
        }

        // ── s004: placement ─────────────────────────────────────────────────
        {
            using core::HAnchor; using core::VAnchor;
            const double SW = 936, SH = 1368;                  // Super B
            const core::Rect area{8.5, 8.5, SW - 17, SH - 17};
            core::Placement c;                                 // centred, 100%
            auto r = core::place(612, 792, SW, SH, area, c);   // a Letter page on Super B
            check("place: centred Letter on Super B -- 2.25 in each side, 4.25 in top and bottom",
                  r.left == 162 && r.right == 162 && r.top == 288 && r.bottom == 288 && r.on_sheet && r.in_area);
            check("place: 100% means the page's own size", r.content.w == 612 && r.content.h == 792);
            core::Placement tl{HAnchor::Left, VAnchor::Top, 36, 72, 1.0};
            r = core::place(612, 792, SW, SH, area, tl);
            check("place: from the top-left -- 1/2 in from the left, 1 in from the top",
                  r.content.x == 36 && r.content.y == 72 && r.right == SW - 36 - 612);
            core::Placement br{HAnchor::Right, VAnchor::Bottom, 18, 18, 1.0};
            r = core::place(612, 792, SW, SH, area, br);
            check("place: from the bottom-right edge", r.right == 18 && r.bottom == 18 &&
                                                      r.content.x == SW - 18 - 612);
            core::Placement half{HAnchor::Centre, VAnchor::Centre, 0, 0, 0.5};
            r = core::place(612, 792, SW, SH, area, half);
            check("place: 50% halves the page and stays centred",
                  r.content.w == 306 && r.content.h == 396 && r.left == r.right && r.top == r.bottom);
            r = core::place(SW, SH, SW, SH, area, c);
            check("place: a sheet-sized page is on the sheet but outside a bordered area",
                  r.on_sheet && !r.in_area);
            r = core::place(SW, SH, SW, SH, core::Rect{0, 0, SW, SH}, c);
            check("place: ... and inside a borderless one", r.on_sheet && r.in_area);
            core::Placement off{HAnchor::Left, VAnchor::Top, -10, 0, 1.0};
            r = core::place(612, 792, SW, SH, area, off);
            check("place: off the left edge is caught", !r.on_sheet && r.left == -10);
            r = core::place(1000, 792, 612, 792, core::Rect{0, 0, 612, 792}, c);
            check("place: wider than the sheet is caught", !r.on_sheet && r.left < 0 && r.right < 0);
        }

        // ── s005: the dust-jacket check (CONCEPT.md's table) ────────────────
        {
            auto near = [](double a, double b) { return std::abs(a - b) < 1e-9; };
            core::JacketSpec s;                                // 5.5 x 8.5 boards, 3 in flaps, 1/4 in wrap
            s.spine = 1.0;
            check("jacket: width = 2 boards + spine + 2 flaps + wrap", near(core::jacket_width(s), 18.25));
            auto f = core::fit_jacket(s, 13, 19);              // Super B, borderless
            check("jacket: 1 in spine with 3 in flaps fits Super B", f.fits && near(f.spare_long, 0.75));
            check("jacket: 3 in flaps -> largest spine 1.75 in (CONCEPT table)", near(f.max_spine, 1.75));
            s.flap = 2.5;
            f = core::fit_jacket(s, 19, 13);                   // either orientation
            check("jacket: 2.5 in flaps -> largest spine 2.75 in (CONCEPT table)", near(f.max_spine, 2.75));
            s.flap = 3; s.spine = 2.0;
            f = core::fit_jacket(s, 13, 19);
            check("jacket: a 2 in spine with 3 in flaps does not fit", !f.fits && near(f.spare_long, -0.25));
            check("jacket: ... unless the flaps come down to 2.875 in", near(f.max_flap, 2.875));
            check("jacket: the 13 in side easily covers 8.5 in boards", near(f.spare_short, 4.5));
            f = core::fit_jacket(s, 13 - 0.236, 19 - 0.236);   // bordered: 3 mm margins
            check("jacket: bordered margins cost spine", f.max_spine < 1.75 - 0.2);
        }

        check("fmt: inches and mm", core::fmt_in(21590) == "8.5 in" && core::fmt_mm(21590) == "215.9 mm" &&
                                    core::fmt_size(33020, 48260) == "13 x 19 in (330.2 x 482.6 mm)");
    }

    // ── s006: presets ────────────────────────────────────────────────────────
    {
        std::vector<core::Preset> l;
        core::Preset jacket{"Super B jacket stock", "ET8550", "na_super-b_13x19in", true, 1, 0.5, 1, 0.5, 100};
        core::Preset letter{"Letter, 1 in from top-left", "Brother", "na_letter_8.5x11in", false, 0, 1, 0, 1, 100};
        core::presets_put(l, jacket);
        core::presets_put(l, letter);
        check("presets: put appends in order", l.size() == 2 && l[0].name == jacket.name);
        auto j2 = jacket; j2.scale_pct = 99.5;
        core::presets_put(l, j2);
        check("presets: same name replaces in place", l.size() == 2 && l[0].scale_pct == 99.5);
        check("presets: round-trip through JSON is exact", core::decode_presets(core::encode_presets(l)) == l);
        check("presets: find by name", core::presets_find(l, "Brother") == nullptr &&
                                       core::presets_find(l, letter.name) && core::presets_find(l, letter.name)->down_in == 1);
        core::presets_remove(l, jacket.name);
        check("presets: remove", l.size() == 1 && l[0].name == letter.name);
        check("presets: garbage decodes to nothing, no throw",
              core::decode_presets("{nope").empty() && core::decode_presets("[]").empty());
        auto d = core::decode_presets(R"({"presets":[{"name":"x","across":7,"scale_pct":-3},{"media":"no name"}]})");
        check("presets: bad fields fall back; nameless entries dropped",
              d.size() == 1 && d[0].across == 2 && d[0].scale_pct == 100 && d[0].down == 1);
        const auto file = (std::filesystem::temp_directory_path() / "pmgr_selftest_presets" / "presets.json").string();
        std::filesystem::remove_all(std::filesystem::path(file).parent_path());
        check("presets: first run loads empty", core::load_presets(file).empty());
        check("presets: save then load", core::save_presets(file, l) && core::load_presets(file) == l);
        std::filesystem::remove_all(std::filesystem::path(file).parent_path());
    }

    // ── s008: window colour ──────────────────────────────────────────────────
    {
        namespace col = core::colour;
        check("colour: hex parses #rrggbb, rrggbb, #rgb",
              col::parse_hex("#2DD4bf") == col::Rgb{45, 212, 191} && col::parse_hex("ff0000") == col::Rgb{255, 0, 0} &&
              col::parse_hex("#0f8") == col::Rgb{0, 255, 136});
        check("colour: junk is not a colour", !col::parse_hex("") && !col::parse_hex("#12345") && !col::parse_hex("#ggg000"));
        check("colour: to_hex round-trips", col::to_hex({45, 212, 191}) == "#2dd4bf");
        bool same = col::builtin().size() == core::look::tints().size();
        for (std::size_t i = 0; same && i < col::builtin().size(); ++i) same = col::builtin()[i].name == core::look::tints()[i];
        check("colour: built-in tints match the look's tint list", same);
        const auto d = col::derive({45, 212, 191});
        auto lum = [](col::Rgb c) { return (c.r + c.g + c.b) / 3; };
        check("colour: derived stops are dark, middle stop lightest",
              lum(d.a) < 70 && lum(d.b) < 80 && lum(d.c) < 50 && lum(d.b) > lum(d.a) && lum(d.a) > lum(d.c));
        const auto g = col::derive({128, 128, 128});
        check("colour: a grey stays grey", g.a.r == g.a.g && g.a.g == g.a.b);
        const auto css = col::custom_css({45, 212, 191});
        check("colour: custom css is one window.look.tint-custom rule",
              core::look::css_tints(css) == std::vector<std::string>{"custom"} && css.find("rgba(45,212,191,0.50)") != std::string::npos &&
              !core::look::css_comment_has_double_hyphen(css));
        col::Settings st{"custom", "#ff8800"};
        check("colour: settings round-trip", col::decode(col::encode(st)) == st);
        check("colour: class for custom / built-in / unknown",
              col::css_class(st) == "tint-custom" && col::css_class({"rose", "#000000"}) == "tint-rose" &&
              col::css_class({"plaid", "#000000"}) == "tint-teal");
        const auto bad = col::decode(R"({"tint":"plaid","custom":"nope"})");
        check("colour: bad settings fall back to teal", bad == col::Settings{} && col::decode("{oops") == col::Settings{});
        const auto file = (std::filesystem::temp_directory_path() / "pmgr_selftest_colour" / "settings.json").string();
        std::filesystem::remove_all(std::filesystem::path(file).parent_path());
        check("colour: first run is teal", col::load(file) == col::Settings{});
        check("colour: save then load", col::save(file, st) && col::load(file) == st);
        std::filesystem::remove_all(std::filesystem::path(file).parent_path());
    }

    // ── s009: calibration ────────────────────────────────────────────────────
    {
        auto near = [](double a, double b, double tol = 1e-6) { return std::abs(a - b) < tol; };
        const double pt_mm = 72.0 / 25.4;
        const double W = 612, H = 792;   // Letter
        check("calibration: lengths parse in mm, in, cm, bare",
              near(*core::parse_length_mm("197", "mm"), 197) && near(*core::parse_length_mm("197 mm", "in"), 197) &&
              near(*core::parse_length_mm("7.75in", "mm"), 196.85) && near(*core::parse_length_mm(" 8 \"", "mm"), 203.2) &&
              near(*core::parse_length_mm("19,7 cm", "mm"), 197) && near(*core::parse_length_mm("8", "in"), 203.2));
        check("calibration: junk is not a length",
              !core::parse_length_mm("", "mm") && !core::parse_length_mm("abc", "mm") &&
              !core::parse_length_mm("12 ft", "mm") && !core::parse_length_mm("1.2.3", "mm"));
        // Scott's Brother: the 200 mm line came out 197 mm.
        std::string err;
        core::AxisMeasure across{200 * pt_mm, 50, 197, {}};
        core::AxisMeasure down{8 * 72.0, 60, 8 * 25.4, {}};
        auto c = core::calibrate("Brother", "na_letter_8.5x11in", false, W, H, across, down, err);
        check("calibration: 197 of 200 mm is 98.5% across", err.empty() && near(c.sx, 0.985) && near(c.sy, 1));
        check("calibration: no edge measurement -> scaled about the centre",
              near(c.ox, W / 2 * 0.015) && near(c.oy, 0) && near(c.send_x(W / 2), W / 2));
        // The point of it: what pmgr sends, the printer turns back into the truth.
        auto printer_x = [&](double sent) { return c.sx * sent + c.ox; };
        check("calibration: printer(send(p)) == p", near(printer_x(c.send_x(36)), 36) && near(printer_x(c.send_x(500)), 500));
        // With the edge measured: the line's start was 50 pt, measured at 17.0 mm.
        core::AxisMeasure across2 = across;
        across2.measured_start_mm = 17.0;
        auto c2 = core::calibrate("Brother", "na_letter_8.5x11in", false, W, H, across2, down, err);
        check("calibration: edge measurement sets the shift", err.empty() && near(c2.ox, 17.0 * pt_mm - 0.985 * 50));
        core::AxisMeasure wild = across;
        wild.measured_len_mm = 150;
        core::calibrate("Brother", "x", false, W, H, wild, down, err);
        check("calibration: more than 10% off is refused", !err.empty());
        core::AxisMeasure none = across;
        none.measured_len_mm = 0;
        core::calibrate("Brother", "x", false, W, H, none, down, err);
        check("calibration: a missing number is refused", !err.empty());
        // Refine: a printer that shrinks 98.5% and shifts 2 pt; the first
        // calibration assumed centre scaling. Print corrected, measure, refine.
        const double sp = 0.985, op = 2.0;
        auto print_corrected = [&](double q) { return sp * c.send_x(q) + op; };   // what the paper gets
        const double q0 = 50, q1 = 50 + 200 * pt_mm;
        core::AxisMeasure res_across{q1 - q0, q0, (print_corrected(q1) - print_corrected(q0)) / pt_mm,
                                     print_corrected(q0) / pt_mm};
        core::AxisMeasure res_down{8 * 72.0, 60, 8 * 25.4, 60 / pt_mm};
        auto r = core::calibrate("Brother", "na_letter_8.5x11in", false, W, H, res_across, res_down, err);
        auto c3 = core::refine(c, r);
        check("calibration: refine converges on the printer's true scale and shift",
              err.empty() && near(c3.sx, sp, 1e-9) && near(c3.ox, op, 1e-9) && near(c3.sy, 1) && near(c3.oy, 0, 1e-9));
        std::vector<core::Calibration> l;
        core::calibrations_put(l, c);
        core::calibrations_put(l, c2);   // same key: replaces
        auto bl = c;
        bl.borderless = true;
        core::calibrations_put(l, bl);
        check("calibration: keyed by printer + sheet + borderless", l.size() == 2 && l[0] == c2 &&
              core::calibrations_find(l, "Brother", "na_letter_8.5x11in", true) &&
              !core::calibrations_find(l, "Brother", "iso_a4_210x297mm", false));
        check("calibration: round-trip through JSON", core::decode_calibrations(core::encode_calibrations(l)) == l);
        check("calibration: a broken file decodes to nothing; mad scales dropped",
              core::decode_calibrations("{x").empty() &&
              core::decode_calibrations(R"({"calibrations":[{"printer":"a","media":"b","sx":0.5}]})").empty());
        core::calibrations_remove(l, "Brother", "na_letter_8.5x11in", true);
        check("calibration: reset removes just that one", l.size() == 1 && !l[0].borderless);
        const auto file = (std::filesystem::temp_directory_path() / "pmgr_selftest_cal" / "calibration.json").string();
        std::filesystem::remove_all(std::filesystem::path(file).parent_path());
        check("calibration: save then load", core::load_calibrations(file).empty() &&
                                             core::save_calibrations(file, l) && core::load_calibrations(file) == l);
        std::filesystem::remove_all(std::filesystem::path(file).parent_path());
        check("calibration: describe says the printer's scale", core::describe(c).find("98.50%") != std::string::npos);
    }

    // -- Recents: list ops + JSON round-trip with prune -----------------------
    {
        std::vector<std::string> l;
        core::recents_add(l, "/a");
        core::recents_add(l, "/b");
        core::recents_add(l, "/c");
        check("recents: newest first", l.size() == 3 && l.front() == "/c");
        core::recents_add(l, "/a");
        check("recents: re-add moves to front (no dup)",
              l.size() == 3 && l.front() == "/a");
        core::recents_add(l, "/x/");
        check("recents: trailing slash normalised",
              std::find(l.begin(), l.end(), "/x") != l.end() &&
              std::find(l.begin(), l.end(), "/x/") == l.end());
        std::vector<std::string> cap;
        for (int i = 0; i < 20; ++i)
            core::recents_add(cap, "/p" + std::to_string(i), 8);
        check("recents: trim to max (8)", cap.size() == 8 && cap.front() == "/p19");

        const std::string base =
            (std::filesystem::temp_directory_path() / "pmgr_selftest_recents").string();
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        const std::string live = base + "/live";
        std::filesystem::create_directories(live, ec);
        const std::string file = base + "/recent.json";

        std::vector<std::string> to_save = {live, base + "/GONE"};
        check("recents: save ok", core::save_recents(file, to_save));
        auto loaded = core::load_recents(file);
        check("recents: load prunes the missing path",
              loaded.size() == 1 && loaded.front() == live);
        check("recents: missing file -> empty",
              core::load_recents(base + "/nope.json").empty());
    }

    // -- Shortcuts: the registry paradigm, exercised ---------------------------
    // A seed's claim isn't a fact until a consumer exercises it. The registry's
    // whole promise is that a key and its advertised row can't drift, because
    // both read one list -- so the guard that matters is pure and lives here:
    // no two chords may collide. (App wires from this same list; ShortcutsDialog
    // renders from it.)
    {
        namespace sc = pmgr::core;

        check("shortcuts: format_accel renders modifiers + key",
              sc::format_accel("<Ctrl><Shift>n") == "Ctrl+Shift+N",
              sc::format_accel("<Ctrl><Shift>n"));
        check("shortcuts: format_accel maps a named key to its glyph",
              sc::format_accel("<Ctrl>question") == "Ctrl+?",
              sc::format_accel("<Ctrl>question"));

        {
            sc::ShortcutSpec derived; derived.accels = {"<Ctrl>question", "<Ctrl>slash"};
            check("shortcuts: display_keys derives + joins accels",
                  derived.display_keys() == "Ctrl+?  /  Ctrl+/",
                  derived.display_keys());
            sc::ShortcutSpec doc; doc.keys = "Click a recent";
            check("shortcuts: display_keys prefers an explicit key string",
                  doc.display_keys() == "Click a recent");
        }

        check("shortcuts: registry is populated",
              !sc::shortcut_registry().empty(),
              std::to_string(sc::shortcut_registry().size()) + " specs");
        check("shortcuts: registry is accel-collision-free",
              sc::find_accel_collisions().empty(),
              sc::find_accel_collisions().empty()
                  ? "clean" : sc::find_accel_collisions().front());

        // Sections authored A-Z + contiguous: the dialog walks linearly and
        // starts a heading on change, so a stray out-of-order row would split a
        // section into two headings.
        {
            std::vector<std::string> secs;
            for (const auto& r : sc::shortcut_registry())
                if (secs.empty() || secs.back() != r.section) secs.push_back(r.section);
            std::vector<std::string> sorted = secs;
            std::sort(sorted.begin(), sorted.end());
            check("shortcuts: sections are contiguous and A-Z ordered", secs == sorted);
        }

        // The doc-only half of the paradigm: a gesture row documents without
        // binding (no accels), but must still show keys.
        {
            bool ok = true, saw_doc_only = false;
            for (const auto& r : sc::shortcut_registry())
                if (r.action.empty()) {
                    saw_doc_only = true;
                    if (!r.accels.empty() || r.keys.empty()) ok = false;
                }
            check("shortcuts: a doc-only row binds nothing but still displays keys",
                  ok && saw_doc_only);
        }
    }


    std::cout << "-----------------------------------------------\n";
    std::cout << g_pass << " pass / " << g_fail << " fail\n";
    return g_fail == 0 ? 0 : 1;
}
