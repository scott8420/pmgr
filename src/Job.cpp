#include "Job.hpp"
#include "Correction.hpp"

#include <cairomm/surface.h>
#include <gdk/gdk.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib.h>
#include <poppler.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>

namespace pmgr {

namespace {

class PdfJob : public Job {
public:
    PdfJob(PopplerDocument* doc, std::string path) : m_doc(doc) { m_path = std::move(path); }
    ~PdfJob() override { g_object_unref(m_doc); }

    int pages() const override { return poppler_document_get_n_pages(m_doc); }
    void page_size(int i, double& w, double& h) const override {
        PopplerPage* p = poppler_document_get_page(m_doc, i);
        poppler_page_get_size(p, &w, &h);
        g_object_unref(p);
    }
    void draw(const Cairo::RefPtr<Cairo::Context>& cr, int i) const override {
        PopplerPage* p = poppler_document_get_page(m_doc, i);
        // render_for_printing: the page as it prints (annotations as printed, no UI-only bits)
        poppler_page_render_for_printing(p, cr->cobj());
        g_object_unref(p);
    }

private:
    PopplerDocument* m_doc;
};

class ImageJob : public Job {
public:
    ImageJob(GdkPixbuf* pb, double ppi, std::string path) : m_pb(pb), m_ppi(ppi) { m_path = std::move(path); }
    ~ImageJob() override { g_object_unref(m_pb); }

    int pages() const override { return 1; }
    void page_size(int, double& w, double& h) const override {
        w = gdk_pixbuf_get_width(m_pb) * 72.0 / m_ppi;
        h = gdk_pixbuf_get_height(m_pb) * 72.0 / m_ppi;
    }
    void draw(const Cairo::RefPtr<Cairo::Context>& cr, int) const override {
        cr->save();
        cr->scale(72.0 / m_ppi, 72.0 / m_ppi);
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        gdk_cairo_set_source_pixbuf(cr->cobj(), m_pb, 0, 0);
        G_GNUC_END_IGNORE_DEPRECATIONS
        cr->paint();
        cr->restore();
    }

private:
    GdkPixbuf* m_pb;
    double m_ppi;
};

// The image's own resolution, when its file says (PNG pHYs, JPEG JFIF, TIFF).
double image_ppi(GdkPixbuf* pb) {
    for (const char* key : {"x-dpi", "x-resolution"})
        if (const char* v = gdk_pixbuf_get_option(pb, key)) {
            const double d = std::atof(v);
            if (d >= 30 && d <= 4800) return d;
        }
    return 300.0;
}

}  // namespace

std::string Job::name() const { return std::filesystem::path(m_path).filename().string(); }

std::unique_ptr<Job> Job::open(const std::string& path, std::string& error) {
    GError* err = nullptr;
    gchar* uri = g_filename_to_uri(path.c_str(), nullptr, &err);
    if (!uri) {
        error = err ? err->message : "not a file path";
        if (err) g_error_free(err);
        return nullptr;
    }
    PopplerDocument* doc = poppler_document_new_from_file(uri, nullptr, &err);
    g_free(uri);
    if (doc) return std::make_unique<PdfJob>(doc, path);
    if (err) { g_error_free(err); err = nullptr; }

    GdkPixbuf* pb = gdk_pixbuf_new_from_file(path.c_str(), &err);
    if (pb) {
        // Honour EXIF orientation, so a portrait photo previews portrait.
        GdkPixbuf* turned = gdk_pixbuf_apply_embedded_orientation(pb);
        const double ppi = image_ppi(pb);
        g_object_unref(pb);
        return std::make_unique<ImageJob>(turned, ppi, path);
    }
    error = "pmgr reads PDF and image files (PNG, JPEG, TIFF) so far";
    if (err) g_error_free(err);
    return nullptr;
}

namespace {
// s025: the trim marks, black hairlines, in sheet (true-size) points.
void draw_crop_marks(const Cairo::RefPtr<Cairo::Context>& cr, const core::Rect& trim) {
    cr->save();
    cr->set_source_rgb(0, 0, 0);
    cr->set_line_width(core::kCropMarkWidth);
    cr->set_line_cap(Cairo::Context::LineCap::BUTT);
    for (const auto& m : core::crop_marks(trim)) {
        cr->move_to(m.x1, m.y1);
        cr->line_to(m.x2, m.y2);
    }
    cr->stroke();
    cr->restore();
}
}  // namespace

std::string compose_pdf(const Job& job, double sw, double sh, const core::Rect& area,
                        const core::Placement& placement, const std::string& out, const core::Calibration* cal,
                        const core::PageFix& front, const core::PageFix& back, bool two_sided) {
    try {
        auto surface = Cairo::PdfSurface::create(out, sw, sh);
        auto cr = Cairo::Context::create(surface);
        // s025: in landscape the art is placed on the sheet turned (width =
        // the portrait height) and turned onto the portrait page here.
        const bool land = placement.landscape;
        const double lw = land ? sh : sw, lh = land ? sw : sh;
        const core::Rect larea = land ? core::to_landscape(area, sh) : area;
        const Cairo::Matrix turn(0, -1, 1, 0, 0, sh);   // (X, Y) -> (Y, sh - X)
        for (int i = 0; i < job.pages(); ++i) {
            double w = 0, h = 0;
            job.page_size(i, w, h);
            const auto p = core::place(w, h, lw, lh, larea, placement);
            cr->save();
            cr->rectangle(0, 0, sw, sh);   // nothing past the sheet's edge
            cr->clip();
            const core::PageFix& fix = two_sided && i % 2 == 1 ? back : front;
            if (needs_correction(cal, fix)) {
                // s022: the placed page is drawn at true size into a form, and
                // the form is shown through one matrix, "1/sx 0 0 1/sy tx ty cm"
                // (send (p - o) / s so the paper gets p).
                auto form = Cairo::RecordingSurface::create(Cairo::Rectangle{-0.2 * sw, -0.2 * sh, 1.4 * sw, 1.4 * sh});
                {
                    auto fc = Cairo::Context::create(form);
                    if (land) fc->transform(turn);
                    // s023: cut to the printable area on paper (true-size
                    // space, inside the form), so the matrix moves art and
                    // edge together and the edge lands on the paper's edge
                    // of the printable area. Never shrink to fit.
                    fc->rectangle(larea.x, larea.y, larea.w, larea.h);
                    fc->clip();
                    if (placement.crop_marks) draw_crop_marks(fc, p.content);
                    fc->translate(p.content.x, p.content.y);
                    fc->scale(placement.scale, placement.scale);
                    job.draw(fc, i);
                }
                apply_correction(cr, cal, fix, sw, sh);   // s029: + centring, + the back's turn
                cr->set_source(form, 0, 0);
                cr->paint();
            } else {
                if (land) cr->transform(turn);
                cr->rectangle(larea.x, larea.y, larea.w, larea.h);   // s023: what the printer can print, no more
                cr->clip();
                if (placement.crop_marks) draw_crop_marks(cr, p.content);
                cr->translate(p.content.x, p.content.y);
                cr->scale(placement.scale, placement.scale);
                job.draw(cr, i);
            }
            cr->restore();
            cr->show_page();
        }
        surface->finish();
        return {};
    } catch (const std::exception& e) {
        return e.what();
    }
}

}  // namespace pmgr
