#include "RulerPdf.hpp"

#include <cairomm/context.h>
#include <cairomm/surface.h>

namespace pmgr::ruler {

std::string write_pdf(const core::RulerLayout& L, const std::string& path, const core::Calibration* cal) {
    try {
        auto surface = Cairo::PdfSurface::create(path, L.sheet_w, L.sheet_h);
        auto cr = Cairo::Context::create(surface);
        if (cal && !cal->identity()) {   // send (p - o) / s so the paper gets p
            cr->scale(1 / cal->sx, 1 / cal->sy);
            cr->translate(-cal->ox, -cal->oy);
        }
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
        cr->show_page();
        surface->finish();
        if (surface->get_status() != CAIRO_STATUS_SUCCESS)
            return cairo_status_to_string(static_cast<cairo_status_t>(surface->get_status()));
        return {};
    } catch (const std::exception& e) {
        return e.what();
    }
}

}  // namespace pmgr::ruler
