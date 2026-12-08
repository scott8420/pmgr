// pdftest.cpp -- s018: checks the calibration in the PDF pmgr actually sends.
// Scott's numbers: across 199 mm at the 200 mark, down 218.25 mm at the 220
// mark. The correction must be true / measured: 200 / 199 = 1.005025 across,
// 220 / 218.25 = 1.008018 down. The ruler PDF is written with it, its page
// stream is inflated, and the long top and left lines are measured in the
// PDF itself. Headless (Cairo + zlib, no display).

#include "RulerPdf.hpp"
#include "core/Calibration.hpp"
#include "core/Printers.hpp"
#include "core/Registration.hpp"
#include "core/Ruler.hpp"

#include <cups/raster.h>
#include <fcntl.h>
#include <unistd.h>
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

// s022: the page's one calibration matrix, the "a b c d e f cm" that shows
// the form ("/xN Do"). Empty when the page draws directly.
std::vector<double> form_cm(const std::string& pdf) {
    for (std::size_t at = 0; (at = pdf.find("stream", at)) != std::string::npos;) {
        std::size_t start = pdf.find('\n', at) + 1;
        std::size_t end = pdf.find("endstream", start);
        if (end == std::string::npos) break;
        const std::string body = inflate(pdf.substr(start, end - start));
        at = end + 9;
        std::istringstream in(body);
        std::vector<std::string> tok;
        for (std::string t; in >> t;) tok.push_back(t);
        for (std::size_t i = 6; i + 1 < tok.size(); ++i)
            if (tok[i] == "cm") {
                std::size_t j = i + 1;
                while (j < tok.size() && tok[j] != "Do" && tok[j] != "cm" && tok[j] != "Q") ++j;
                if (j < tok.size() && tok[j] == "Do") {
                    std::vector<double> m;
                    for (std::size_t k = i - 6; k < i; ++k) m.push_back(std::stod(tok[k]));
                    std::printf("        page stream: %s %s %s %s %s %s cm ... Do\n", tok[i - 6].c_str(),
                                tok[i - 5].c_str(), tok[i - 4].c_str(), tok[i - 3].c_str(), tok[i - 2].c_str(),
                                tok[i - 1].c_str());
                    return m;
                }
            }
    }
    return {};
}

// s029: every "a b c d e f cm ... Do" in the file, page by page.
std::vector<std::vector<double>> all_form_cms(const std::string& pdf) {
    std::vector<std::vector<double>> out;
    for (std::size_t at = 0; (at = pdf.find("stream", at)) != std::string::npos;) {
        std::size_t start = pdf.find('\n', at) + 1;
        std::size_t end = pdf.find("endstream", start);
        if (end == std::string::npos) break;
        const std::string body = inflate(pdf.substr(start, end - start));
        at = end + 9;
        std::istringstream in(body);
        std::vector<std::string> tok;
        for (std::string t; in >> t;) tok.push_back(t);
        for (std::size_t i = 6; i + 1 < tok.size(); ++i)
            if (tok[i] == "cm") {
                std::size_t j = i + 1;
                while (j < tok.size() && tok[j] != "Do" && tok[j] != "cm" && tok[j] != "Q") ++j;
                if (j < tok.size() && tok[j] == "Do") {
                    std::vector<double> m;
                    for (std::size_t k = i - 6; k < i; ++k) m.push_back(std::stod(tok[k]));
                    std::printf("        page stream: %s %s %s %s %s %s cm ... Do\n", tok[i - 6].c_str(),
                                tok[i - 5].c_str(), tok[i - 4].c_str(), tok[i - 3].c_str(), tok[i - 2].c_str(),
                                tok[i - 1].c_str());
                    out.push_back(m);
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
    core::AxisMeasure down{220 * core::kPtPerMm, L.ruler_v_y, *core::parse_mm("218.30"), {}};
    const auto cal = core::calibrate("Brother", "na_letter_8.5x11in", false, L.sheet_w, L.sheet_h, across, down, err);
    check("Scott's numbers calibrate", err.empty(), err);

    char f[64];
    std::snprintf(f, sizeof f, "%.6f / %.6f", 1 / cal.sx, 1 / cal.sy);
    check("correction is 200 / 199 = 1.005025 across, 220 / 218.30 = 1.007787 down",
          std::string(f) == "1.005025 / 1.007787", f);
    check("correction is true / measured, to the last bit",
          std::fabs(1 / cal.sx - 200.0 / 199.0) < 1e-15 && std::fabs(1 / cal.sy - 220.0 / 218.30) < 1e-15);
    check("the card says so", core::describe(cal).find("x1.005025 across and x1.007787 down") != std::string::npos,
          core::describe(cal));

    const std::string path = "/tmp/pmgr-pdftest-ruler.pdf";
    const auto werr = ruler::write_pdf(L, path, &cal);
    check("ruler PDF written with the calibration", werr.empty(), werr);
    std::ifstream file(path, std::ios::binary);
    const std::string pdf((std::istreambuf_iterator<char>(file)), {});
    // s022: one matrix on the page, the sheet at true size in the form.
    const auto m = form_cm(pdf);
    char dm[128];
    std::snprintf(dm, sizeof dm, "%zu numbers", m.size());
    check("PDF: the calibration is one cm on the page", m.size() == 6, dm);
    if (m.size() == 6) {
        std::snprintf(dm, sizeof dm, "cm %.6f %.0f %.0f %.6f, card %.6f / %.6f", m[0], m[1], m[2], m[3], 1 / cal.sx,
                      1 / cal.sy);
        check("PDF: that cm is exactly the card's factors (1.005025 across, 1.007787 down), no skew",
              std::fabs(m[0] - 1 / cal.sx) < 5e-7 && std::fabs(m[3] - 1 / cal.sy) < 5e-7 && m[1] == 0 && m[2] == 0, dm);
    }
    Seg top{}, left{};
    double top_len = 0, left_len = 0;
    for (const auto& s : segments(pdf)) {
        const double dx = std::fabs(s.x2 - s.x1), dy = std::fabs(s.y2 - s.y1);
        if (dy < 1e-6 && dx > top_len) { top_len = dx; top = s; }
        if (dx < 1e-6 && dy > left_len) { left_len = dy; left = s; }
    }
    const double top_mm = top_len / core::kPtPerMm, left_mm = left_len / core::kPtPerMm;
    char d1[96];
    std::snprintf(d1, sizeof d1, "%.4f / %.4f mm", top_mm, left_mm);
    check("PDF: under the cm the sheet is drawn at true size (200 / 230 mm)",
          std::fabs(top_mm - L.mm_h) < 3e-3 && std::fabs(left_mm - L.mm_v) < 3e-3, d1);
    if (m.size() == 6) {
        std::snprintf(d1, sizeof d1, "%.4f / %.4f mm on paper", top_mm * m[0] * cal.sx, left_mm * m[3] * cal.sy);
        check("PDF: cm x the printer's shrink gives 200 and 230 mm",
              std::fabs(top_mm * m[0] * cal.sx - L.mm_h) < 3e-3 && std::fabs(left_mm * m[3] * cal.sy - L.mm_v) < 3e-3, d1);
    }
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

    // s021: the raster sheet is the whole Letter page at 600 dpi, and its top
    // line is 200 mm of dots (4724 at 600 dpi, give or take one).
    {
        const std::string rp = "/tmp/pmgr-pdftest-ruler.pwg";
        const auto rerr = ruler::write_pwg(L, "na_letter_8.5x11in", 600, 600, rp);
        cups_page_header2_t h{};
        int fd = ::open(rp.c_str(), O_RDONLY);
        cups_raster_t* r = fd >= 0 ? cupsRasterOpen(fd, CUPS_RASTER_READ) : nullptr;
        bool head = r && cupsRasterReadHeader2(r, &h);
        long best = 0;
        std::vector<unsigned char> row(head ? h.cupsBytesPerLine : 0);
        for (unsigned y = 0; head && y < h.cupsHeight / 4; ++y) {
            cupsRasterReadPixels(r, row.data(), h.cupsBytesPerLine);
            long run = 0;
            for (unsigned x = 0; x < h.cupsWidth; ++x) {
                run = row[x] < 128 ? run + 1 : 0;
                best = std::max(best, run);
            }
        }
        if (r) cupsRasterClose(r);
        if (fd >= 0) ::close(fd);
        std::remove(rp.c_str());
        char d4[96];
        std::snprintf(d4, sizeof d4, "%ux%u px at %ux%u dpi, top line %ld px", h.cupsWidth, h.cupsHeight,
                      h.HWResolution[0], h.HWResolution[1], best);
        check("raster: Letter at 600 dpi, top line 200 mm of dots",
              rerr.empty() && head && h.cupsWidth == 5100 && h.cupsHeight == 6600 && h.HWResolution[0] == 600 &&
                  std::labs(best - 4724) <= 2,
              d4);
    }

    {   // s029: centring and back-up through the same one matrix
        core::Registration r;
        r.printer = "Brother";
        r.media = "na_letter_8.5x11in";
        r.front = {1.5, 0.3};         // 1.5 mm right, 0.3 mm up
        r.back_long = {-0.4, 0};      // 0.4 mm left
        r.turn_long = core::BackTurn::Turned;
        const auto front = core::registration_sheet(req.sheet, false, false, {"test"});
        const auto back = core::registration_sheet(req.sheet, false, true, {"test"});
        const std::string rp = "/tmp/pmgr-pdftest-centring.pdf";
        const auto e = ruler::write_pages({front, back}, rp, &cal,
                                          {core::page_fix(&r, "long", false), core::page_fix(&r, "long", true)});
        std::ifstream rf(rp, std::ios::binary);
        const std::string rpdf((std::istreambuf_iterator<char>(rf)), {});
        const auto ms = all_form_cms(rpdf);
        check("centring sheet: two pages, one cm each", e.empty() && ms.size() == 2, e);
        if (ms.size() == 2) {
            const double W = L.sheet_w, H = L.sheet_h, mm = core::kPtPerMm;
            // printed = s * sent + o: where a mark at p lands on the paper.
            // s031: a plain struct, not std::pair<double, double>, whose
            // by-value ABI changed in GCC 10.1 and draws a psabi note on aarch64.
            struct Pt { double x, y; };
            auto land = [&](const std::vector<double>& m, double x, double y) -> Pt {
                const double sx_ = m[0] * x + m[2] * y + m[4], sy_ = m[1] * x + m[3] * y + m[5];
                return {cal.sx * sx_ + cal.ox, cal.sy * sy_ + cal.oy};
            };
            const auto [fx, fy] = land(ms[0], W / 2, H / 2);
            char d[160];
            std::snprintf(d, sizeof d, "front centre lands %+.4f, %+.4f mm off", (fx - W / 2) / mm, (H / 2 - fy) / mm);
            check("front: the paper gets the crosshair 1.5 mm right, 0.3 mm up",
                  std::fabs((fx - W / 2) / mm - 1.5) < 1e-3 && std::fabs((H / 2 - fy) / mm - 0.3) < 1e-3, d);
            check("front: no turn, the card's scale", std::fabs(ms[0][0] - 1 / cal.sx) < 1e-6 &&
                                                          std::fabs(ms[0][3] - 1 / cal.sy) < 1e-6);
            // The back is sent half a turn round (the printer turns it back),
            // so a mark at p is sent at the opposite point, shifted.
            const auto [bx, by] = land(ms[1], W / 2, H / 2);
            std::snprintf(d, sizeof d, "back centre sent to %.4f, %.4f (sheet centre %.4f, %.4f), a %.6f d %.6f", bx,
                          by, W / 2, H / 2, ms[1][0], ms[1][3]);
            check("back: turned half round, about the sheet's centre, moved 0.4 mm",
                  ms[1][0] < 0 && ms[1][3] < 0 && std::fabs(std::fabs(bx - W / 2) / mm - 0.4) < 1e-3 &&
                      std::fabs(by - H / 2) < 1e-2,
                  d);
        }
    }

    {   // s032: the landscape design goes out on the paper as fed, turned
        core::Registration r;
        r.land.front = {1.5, 0};   // 1.5 mm toward the landscape art's right = up the paper
        const auto LF = core::registration_sheet(req.sheet, false, false, {"test"}, true, "short");
        const std::string lp = "/tmp/pmgr-pdftest-landscape.pdf";
        const auto e = ruler::write_pages({LF}, lp, nullptr, {core::page_fix(&r, "short", false, true)});
        std::ifstream lf(lp, std::ios::binary);
        const std::string lpdf((std::istreambuf_iterator<char>(lf)), {});
        // The frame is the sheet turned (792 x 612); the page written is the paper as fed.
        const bool portrait_page = std::fabs(LF.sheet_w - 792) < 1e-6 && std::fabs(LF.sheet_h - 612) < 1e-6;
        const auto ms = all_form_cms(lpdf);
        check("landscape sheet: a Letter page as fed (612 x 792), one cm", e.empty() && portrait_page && ms.size() == 1, e);
        if (ms.size() == 1) {
            char d[120];
            std::snprintf(d, sizeof d, "cm moves %.4f, %.4f pt", ms[0][4], ms[0][5]);
            check("landscape sheet: the art's right is the paper's up (1.5 mm)",
                  std::fabs(ms[0][4]) < 1e-3 && std::fabs(ms[0][5] + 1.5 * core::kPtPerMm) < 1e-3, d);
        }
    }

    std::printf("-----------------------------------------------\n%d pass / %d fail\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
