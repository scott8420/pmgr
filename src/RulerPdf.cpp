#include "RulerPdf.hpp"
#include "Correction.hpp"

#include <cairomm/context.h>
#include <cairomm/surface.h>

#include <cups/cups.h>
#include <cups/raster.h>

#include <fcntl.h>
#include <unistd.h>

#include <vector>

namespace pmgr::ruler {

namespace {

// The sheet's lines and words, at true size.
void draw_true(const Cairo::RefPtr<Cairo::Context>& cr, const core::RulerLayout& L) {
    cr->set_source_rgb(0, 0, 0);
    cr->set_line_cap(Cairo::Context::LineCap::BUTT);
    for (const auto& l : L.lines) {
        cr->set_line_width(l.width);
        cr->move_to(l.x1, l.y1);
        cr->line_to(l.x2, l.y2);
        cr->stroke();
    }
    for (const auto& t : L.texts) {
        cr->select_font_face("Sans", Cairo::ToyFontFace::Slant::NORMAL,
                             t.bold ? Cairo::ToyFontFace::Weight::BOLD : Cairo::ToyFontFace::Weight::NORMAL);
        cr->set_font_size(t.size);
        double x = t.x;
        if (t.centre) {
            Cairo::TextExtents e;
            cr->get_text_extents(t.text, e);
            x -= e.x_advance / 2;
        }
        cr->move_to(x, t.y);
        cr->show_text(t.text);
    }
}

// For the raster: the correction goes into the dots.
void draw(const Cairo::RefPtr<Cairo::Context>& cr, const core::RulerLayout& L, const core::Calibration* cal) {
    if (cal && !cal->identity()) {   // send (p - o) / s so the paper gets p
        cr->scale(1 / cal->sx, 1 / cal->sy);
        cr->translate(-cal->ox, -cal->oy);
    }
    draw_true(cr, L);
}

}  // namespace

std::string write_pdf(const core::RulerLayout& L, const std::string& path, const core::Calibration* cal) {
    try {
        auto surface = Cairo::PdfSurface::create(path, L.sheet_w, L.sheet_h);
        auto cr = Cairo::Context::create(surface);
        if (cal && !cal->identity()) {
            // s022 (Scott: "it's not just a matrix"): the sheet is drawn once,
            // at true size, into a form; the page shows that form through one
            // matrix, "1/sx 0 0 1/sy tx ty cm", and nothing else is scaled.
            auto form = Cairo::RecordingSurface::create(
                Cairo::Rectangle{-0.2 * L.sheet_w, -0.2 * L.sheet_h, 1.4 * L.sheet_w, 1.4 * L.sheet_h});
            draw_true(Cairo::Context::create(form), L);
            cr->scale(1 / cal->sx, 1 / cal->sy);
            cr->translate(-cal->ox, -cal->oy);
            cr->set_source(form, 0, 0);
            cr->paint();
        } else {
            draw_true(cr, L);
        }
        cr->show_page();
        surface->finish();
        if (surface->get_status() != CAIRO_STATUS_SUCCESS)
            return cairo_status_to_string(static_cast<cairo_status_t>(surface->get_status()));
        return {};
    } catch (const std::exception& e) {
        return e.what();
    }
}

std::string write_pages(const std::vector<core::RulerLayout>& pages, const std::string& path,
                        const core::Calibration* cal, const std::vector<core::PageFix>& fixes) {
    if (pages.empty()) return "nothing to draw";
    // The paper as fed; a turned (landscape) layout is drawn onto it turned.
    const auto& f = pages.front();
    const double W = f.turned ? f.sheet_h : f.sheet_w, H = f.turned ? f.sheet_w : f.sheet_h;
    auto draw_page = [&](const Cairo::RefPtr<Cairo::Context>& c, const core::RulerLayout& L) {
        if (L.turned) c->transform(Cairo::Matrix(0, -1, 1, 0, 0, H));   // (X, Y) -> (Y, H - X), as Job.cpp
        draw_true(c, L);
    };
    try {
        auto surface = Cairo::PdfSurface::create(path, W, H);
        auto cr = Cairo::Context::create(surface);
        for (std::size_t i = 0; i < pages.size(); ++i) {
            const core::PageFix fix = i < fixes.size() ? fixes[i] : core::PageFix{};
            cr->save();
            if (needs_correction(cal, fix)) {
                auto form = Cairo::RecordingSurface::create(Cairo::Rectangle{-0.2 * W, -0.2 * H, 1.4 * W, 1.4 * H});
                draw_page(Cairo::Context::create(form), pages[i]);
                apply_correction(cr, cal, fix, W, H);
                cr->set_source(form, 0, 0);
                cr->paint();
            } else {
                draw_page(cr, pages[i]);
            }
            cr->restore();
            cr->show_page();
        }
        surface->finish();
        if (surface->get_status() != CAIRO_STATUS_SUCCESS)
            return cairo_status_to_string(static_cast<cairo_status_t>(surface->get_status()));
        return {};
    } catch (const std::exception& e) {
        return e.what();
    }
}

// s021: the same sheet as dots. pmgr renders it (Cairo, grey, `dpi`) and
// writes PWG raster through libcups, so a printer that takes raster only
// places pixels and has nothing left to scale.
std::string write_pwg(const core::RulerLayout& L, const std::string& pwg_media, int dpi_x, int dpi_y,
                      const std::string& path, const core::Calibration* cal) {
    pwg_media_t* media = pwgMediaForPWG(pwg_media.c_str());
    if (!media) media = pwgMediaForSize(int(L.sheet_w / 72 * 2540 + 0.5), int(L.sheet_h / 72 * 2540 + 0.5));
    if (!media) return "unknown sheet size " + pwg_media;
    cups_page_header2_t h;
    if (!cupsRasterInitPWGHeader(&h, media, "sgray_8", dpi_x, dpi_y, "one-sided", nullptr))
        return std::string("raster header: ") + cupsLastErrorString();
    try {
        // Ink as alpha (A8), then 255 - alpha is the grey PWG wants.
        auto surface = Cairo::ImageSurface::create(Cairo::Surface::Format::A8, int(h.cupsWidth), int(h.cupsHeight));
        auto cr = Cairo::Context::create(surface);
        cr->scale(dpi_x / 72.0, dpi_y / 72.0);
        draw(cr, L, cal);
        surface->flush();
        const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (fd < 0) return "cannot write " + path;
        cups_raster_t* r = cupsRasterOpen(fd, CUPS_RASTER_WRITE_PWG);
        bool ok = r && cupsRasterWriteHeader2(r, &h);
        const unsigned char* data = surface->get_data();
        const int stride = surface->get_stride();
        std::vector<unsigned char> row(h.cupsBytesPerLine);
        for (unsigned y = 0; ok && y < h.cupsHeight; ++y) {
            const unsigned char* src = data + std::size_t(y) * stride;
            for (unsigned x = 0; x < h.cupsWidth; ++x) row[x] = static_cast<unsigned char>(255 - src[x]);
            ok = cupsRasterWritePixels(r, row.data(), h.cupsBytesPerLine) == h.cupsBytesPerLine;
        }
        if (r) cupsRasterClose(r);
        ::close(fd);
        return ok ? std::string{} : std::string("could not write the raster");
    } catch (const std::exception& e) {
        return e.what();
    }
}

}  // namespace pmgr::ruler
