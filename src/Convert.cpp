#include "Convert.hpp"
#include "Log.hpp"

#include <cairomm/context.h>
#include <cairomm/surface.h>
#include <gio/gio.h>
#include <glibmm/fileutils.h>
#include <glibmm/miscutils.h>
#include <glibmm/spawn.h>
#include <pango/pangocairo.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace pmgr::convert {

namespace {

std::string lower_ext(const std::string& path) {
    std::string e = std::filesystem::path(path).extension().string();
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return std::tolower(c); });
    return e;
}

std::string office_program() {
    for (const char* p : {"soffice", "libreoffice"}) {
        const std::string found = Glib::find_program_in_path(p);
        if (!found.empty()) return found;
    }
    return {};
}

}  // namespace

Kind kind_of(const std::string& path) {
    const std::string e = lower_ext(path);
    if (e == ".pdf") return Kind::Pdf;
    if (e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".tif" || e == ".tiff") return Kind::Image;
    if (e == ".txt" || e == ".text" || e == ".md") return Kind::Text;
    if (e == ".rtf" || e == ".odt" || e == ".doc" || e == ".docx") return Kind::Office;
    // No telling extension: ask GIO what the bytes look like.
    gboolean uncertain = FALSE;
    std::string head;
    {
        std::ifstream in(path, std::ios::binary);
        char buf[4096];
        in.read(buf, sizeof buf);
        head.assign(buf, static_cast<std::size_t>(in.gcount()));
    }
    gchar* ct = g_content_type_guess(path.c_str(), reinterpret_cast<const guchar*>(head.data()), head.size(),
                                     &uncertain);
    Kind k = Kind::Unknown;
    if (g_content_type_is_a(ct, "application/pdf")) k = Kind::Pdf;
    else if (g_content_type_is_a(ct, "image/*") || g_str_has_prefix(ct, "image/")) k = Kind::Image;
    else if (g_content_type_is_a(ct, "application/rtf") || g_content_type_is_a(ct, "text/rtf") ||
             g_content_type_is_a(ct, "application/vnd.oasis.opendocument.text"))
        k = Kind::Office;
    else if (g_content_type_is_a(ct, "text/plain")) k = Kind::Text;
    g_free(ct);
    return k;
}

std::string text_to_pdf(const std::string& in, const std::string& out) {
    std::ifstream f(in, std::ios::binary);
    if (!f) return "cannot read the file";
    std::stringstream ss;
    ss << f.rdbuf();
    std::string text = ss.str();
    if (!g_utf8_validate(text.data(), static_cast<gssize>(text.size()), nullptr)) {
        // Not UTF-8: take it as Latin-1, which every byte is.
        gchar* u = g_convert(text.data(), static_cast<gssize>(text.size()), "UTF-8", "ISO-8859-1", nullptr, nullptr,
                             nullptr);
        if (!u) return "the text is not in a readable encoding";
        text = u;
        g_free(u);
    }
    std::replace(text.begin(), text.end(), '\f', '\n');

    constexpr double W = 612, H = 792, M = 72;   // Letter, 1 in margins
    try {
        auto surface = Cairo::PdfSurface::create(out, W, H);
        auto cr = Cairo::Context::create(surface);
        PangoLayout* layout = pango_cairo_create_layout(cr->cobj());
        PangoFontDescription* font = pango_font_description_from_string("Sans 11");
        pango_layout_set_font_description(layout, font);
        pango_font_description_free(font);
        pango_layout_set_width(layout, static_cast<int>((W - 2 * M) * PANGO_SCALE));
        pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
        pango_layout_set_text(layout, text.c_str(), -1);

        // Walk the lines, starting a new page when the next one would cross the bottom margin.
        PangoLayoutIter* it = pango_layout_get_iter(layout);
        double page_top = 0;          // layout y (points) at the top of this page
        bool any = false;
        do {
            PangoLayoutLine* line = pango_layout_iter_get_line_readonly(it);
            PangoRectangle logical;
            pango_layout_iter_get_line_extents(it, nullptr, &logical);
            const double y = logical.y / double(PANGO_SCALE), h = logical.height / double(PANGO_SCALE);
            if (y + h - page_top > H - 2 * M && any) {
                cr->show_page();
                page_top = y;
            }
            const double baseline = pango_layout_iter_get_baseline(it) / double(PANGO_SCALE);
            cr->set_source_rgb(0, 0, 0);
            cr->move_to(M + logical.x / double(PANGO_SCALE), M + baseline - page_top);
            pango_cairo_show_layout_line(cr->cobj(), line);
            any = true;
        } while (pango_layout_iter_next_line(it));
        pango_layout_iter_free(it);
        g_object_unref(layout);
        cr->show_page();
        surface->finish();
        return {};
    } catch (const std::exception& e) {
        return e.what();
    }
}

bool have_office() { return !office_program().empty(); }

std::string office_to_pdf(const std::string& in, const std::string& out) {
    const std::string prog = office_program();
    if (prog.empty())
        return "printing RTF and ODT needs LibreOffice (sudo dnf install libreoffice-writer)";
    // soffice names its output after the input, in --outdir; a private
    // directory keeps two conversions from meeting, and a private profile
    // keeps a running LibreOffice from swallowing the request.
    std::string dir;
    {
        GError* gerr = nullptr;
        gchar* d = g_dir_make_tmp("pmgr-convert-XXXXXX", &gerr);
        if (!d) {
            std::string why = gerr ? gerr->message : "no temporary folder";
            if (gerr) g_error_free(gerr);
            return why;
        }
        dir = d;
        g_free(d);
    }
    const std::string profile = "file://" + Glib::build_filename(dir, "profile");
    std::vector<std::string> argv{prog, "-env:UserInstallation=" + profile, "--headless", "--norestore",
                                  "--convert-to", "pdf", "--outdir", dir, in};
    std::string out_s, err_s;
    int status = 0;
    try {
        Glib::spawn_sync("", argv, Glib::SpawnFlags::DEFAULT, {}, &out_s, &err_s, &status);
    } catch (const Glib::Error& e) {
        std::filesystem::remove_all(dir);
        return e.what();
    }
    const auto made = std::filesystem::path(dir) / (std::filesystem::path(in).stem().string() + ".pdf");
    std::error_code ec;
    if (!std::filesystem::exists(made, ec)) {
        std::filesystem::remove_all(dir, ec);
        if (auto lg = log::get(log::Area::Io)) lg->warn("soffice: {} {}", out_s, err_s);
        return "LibreOffice could not convert it";
    }
    std::filesystem::copy_file(made, out, std::filesystem::copy_options::overwrite_existing, ec);
    std::filesystem::remove_all(dir);
    return ec ? ec.message() : std::string{};
}

}  // namespace pmgr::convert
