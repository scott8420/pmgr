// pdftest.cpp -- s018: checks the calibration in the PDF pmgr actually sends.
// Scott's numbers: across 199 mm at the 200 mark, down 218.25 mm at the 220
// mark. The correction must be true / measured: 200 / 199 = 1.005025 across,
// 220 / 218.25 = 1.008018 down. The ruler PDF is written with it, its page
// stream is inflated, and the long top and left lines are measured in the
// PDF itself. Headless (Cairo + zlib, no display).

#include "RulerPdf.hpp"
#include "core/Calibration.hpp"
#include "core/Printers.hpp"
#include "core/Ruler.hpp"

#include <zlib.h>

#include <cmath>
#include <cstdio>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

using namespace pmgr;

namespace {

int g_fail = 0, g_pass = 0;
void check(const std::string& what, bool ok, const std::string& detail = "") {
    std::printf("  %s  %s%s%s\n", ok ? "PASS" : "FAIL", what.c_str(), detail.empty() ? "" : "  -- ", detail.c_str());
    (ok ? g_pass : g_fail)++;
}

std::string inflate(const std::string& in) {
    z_stream z{};
    if (inflateInit(&z) != Z_OK) return {};
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(in.data()));
    z.avail_in = static_cast<uInt>(in.size());
    std::string out;
    char buf[65536];
    int rc;
    do {
        z.next_out = reinterpret_cast<Bytef*>(buf);
        z.avail_out = sizeof buf;
        rc = inflate(&z, Z_NO_FLUSH);
        out.append(buf, sizeof buf - z.avail_out);
    } while (rc == Z_OK);
    inflateEnd(&z);
    return rc == Z_STREAM_END ? out : std::string{};
}

// Every stroked segment "q a b c d e f cm x1 y1 m x2 y2 l S Q" (Cairo's
// form), mapped through its cm, in points. The page's own flip does not
// change lengths.
struct Seg { double x1, y1, x2, y2; };
std::vector<Seg> segments(const std::string& pdf) {
    std::vector<Seg> out;
    for (std::size_t at = 0; (at = pdf.find("stream", at)) != std::string::npos;) {
        std::size_t start = pdf.find('\n', at) + 1;
        std::size_t end = pdf.find("endstream", start);
        if (end == std::string::npos) break;
        const std::string body = inflate(pdf.substr(start, end - start));
        at = end + 9;
        std::istringstream in(body);
        std::vector<std::string> tok;
        for (std::string t; in >> t;) tok.push_back(t);
        double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
        for (std::size_t i = 0; i < tok.size(); ++i) {
            if (tok[i] == "q") { a = d = 1; b = c = e = f = 0; }
            if (tok[i] == "cm" && i >= 6) {
                a = std::stod(tok[i - 6]); b = std::stod(tok[i - 5]); c = std::stod(tok[i - 4]);
                d = std::stod(tok[i - 3]); e = std::stod(tok[i - 2]); f = std::stod(tok[i - 1]);
            }
            if (tok[i] == "l" && i >= 5 && tok[i - 3] == "m") {
                const double x1 = std::stod(tok[i - 5]), y1 = std::stod(tok[i - 4]);
                const double x2 = std::stod(tok[i - 2]), y2 = std::stod(tok[i - 1]);
                out.push_back({a * x1 + c * y1 + e, b * x1 + d * y1 + f, a * x2 + c * y2 + e, b * x2 + d * y2 + f});
            }
        }
    }
    return out;
}

}  // namespace

int main() {
    core::RulerRequest req;
    req.sheet = *core::parse_pwg_media("na_letter_8.5x11in");
    req.printer = "Brother";
    req.when = "test";
    const auto L = core::ruler_layout(req);
    std::string err;
    core::AxisMeasure across{200 * core::kPtPerMm, L.ruler_h_x, *core::parse_mm("199"), {}};
    core::AxisMeasure down{220 * core::kPtPerMm, L.ruler_v_y, *core::parse_mm("218.25"), {}};
    const auto cal = core::calibrate("Brother", "na_letter_8.5x11in", false, L.sheet_w, L.sheet_h, across, down, err);
    check("Scott's numbers calibrate", err.empty(), err);

    char f[64];
    std::snprintf(f, sizeof f, "%.6f / %.6f", 1 / cal.sx, 1 / cal.sy);
    check("correction is 200 / 199 = 1.005025 across, 220 / 218.25 = 1.008018 down",
          std::string(f) == "1.005025 / 1.008018", f);
    check("correction is true / measured, to the last bit",
          std::fabs(1 / cal.sx - 200.0 / 199.0) < 1e-15 && std::fabs(1 / cal.sy - 220.0 / 218.25) < 1e-15);
    check("the card says so", core::describe(cal).find("x1.005025 across and x1.008018 down") != std::string::npos,
          core::describe(cal));

    const std::string path = "/tmp/pmgr-pdftest-ruler.pdf";
    const auto werr = ruler::write_pdf(L, path, &cal);
    check("ruler PDF written with the calibration", werr.empty(), werr);
    std::ifstream file(path, std::ios::binary);
    const std::string pdf((std::istreambuf_iterator<char>(file)), {});
    const auto segs = segments(pdf);
    Seg top{}, left{};
    double top_len = 0, left_len = 0;
    for (const auto& s : segs) {
        const double dx = std::fabs(s.x2 - s.x1), dy = std::fabs(s.y2 - s.y1);
        if (dy < 1e-6 && dx > top_len) { top_len = dx; top = s; }
        if (dx < 1e-6 && dy > left_len) { left_len = dy; left = s; }
    }
    // Cairo keeps path points on a 1/256 pt grid (0.0014 mm per end), so a
    // line can land up to ~0.003 mm off; one 600 dpi dot is 0.042 mm.
    const double top_mm = top_len / core::kPtPerMm, left_mm = left_len / core::kPtPerMm;
    const double want_top = L.mm_h * 200.0 / 199.0, want_left = L.mm_v * 220.0 / 218.25;
    char d1[96], d2[96];
    std::snprintf(d1, sizeof d1, "%.4f mm in the PDF, want %.4f", top_mm, want_top);
    std::snprintf(d2, sizeof d2, "%.4f mm in the PDF, want %.4f", left_mm, want_left);
    check("PDF: top line is drawn x1.005025 (200 / 199)", std::fabs(top_mm - want_top) < 3e-3, d1);
    check("PDF: left line is drawn x1.008018 (220 / 218.25)", std::fabs(left_mm - want_left) < 3e-3, d2);
    std::snprintf(d1, sizeof d1, "%.4f / %.4f mm", top_mm * cal.sx, left_mm * cal.sy);
    check("PDF: the printer's shrink brings the lines back to 200 and 230 mm",
          std::fabs(top_mm * cal.sx - L.mm_h) < 3e-3 && std::fabs(left_mm * cal.sy - L.mm_v) < 3e-3, d1);
    std::remove(path.c_str());

    // s020: the ruler printed with the box unticked is not corrected at all:
    // its lines are exactly 200 and 230 mm in the PDF.
    {
        const auto werr2 = ruler::write_pdf(L, path, nullptr);
        std::ifstream f2(path, std::ios::binary);
        const std::string raw((std::istreambuf_iterator<char>(f2)), {});
        double th = 0, lv = 0;
        for (const auto& sg : segments(raw)) {
            const double dx = std::fabs(sg.x2 - sg.x1), dy = std::fabs(sg.y2 - sg.y1);
            if (dy < 1e-6) th = std::max(th, dx);
            if (dx < 1e-6) lv = std::max(lv, dy);
        }
        char d3[96];
        std::snprintf(d3, sizeof d3, "%.4f / %.4f mm", th / core::kPtPerMm, lv / core::kPtPerMm);
        check("PDF: uncalibrated ruler is exactly 200 / 230 mm",
              werr2.empty() && std::fabs(th / core::kPtPerMm - L.mm_h) < 3e-3 && std::fabs(lv / core::kPtPerMm - L.mm_v) < 3e-3, d3);
        std::remove(path.c_str());
    }
    // s020: the stamp is on the sheet.
    {
        auto r2 = req;
        r2.stamp = {"This sheet: 600 dpi (High), calibration OFF. Measure this one for Save."};
        const auto L2 = core::ruler_layout(r2);
        bool found = false;
        for (const auto& t : L2.texts) found = found || t.text == r2.stamp[0];
        check("ruler sheet carries its stamp", found);
    }

    std::printf("-----------------------------------------------\n%d pass / %d fail\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
