#pragma once
// Job.hpp -- s004: the content to print, as pages that know their own size
// and can draw themselves onto any Cairo context. PDFs through poppler-glib;
// PNG / JPEG / TIFF through GdkPixbuf (one page, sized at the image's own
// resolution when it has one, else 300 ppi). Everything else (text, RTF, ODT)
// is converted to PDF first, later (CONCEPT.md, requirement 1).
//
// compose_pdf() is the "printers are dumb hardware" step: one sheet-sized
// page per content page, each placed by core::place, written to a PDF that
// goes to CUPS with scaling off.

#include "core/Calibration.hpp"
#include "core/Placement.hpp"
#include "core/Registration.hpp"

#include <cairomm/context.h>

#include <memory>
#include <string>

namespace pmgr {

class Job {
public:
    // Returns null and sets `error` when the file can't be read.
    static std::unique_ptr<Job> open(const std::string& path, std::string& error);
    virtual ~Job() = default;

    virtual int pages() const = 0;
    virtual void page_size(int i, double& w, double& h) const = 0;   // points
    virtual void draw(const Cairo::RefPtr<Cairo::Context>& cr, int i) const = 0;   // at 1:1 points

    const std::string& path() const { return m_path; }
    std::string name() const;   // the file's base name

protected:
    std::string m_path;
};

// One sheet-sized page per content page, placed. Returns "" or the error.
// With `cal` (s009), each page is drawn corrected for the printer's own scale
// and shift, so the paper gets the placement the preview shows.
std::string compose_pdf(const Job& job, double sheet_w, double sheet_h, const core::Rect& area,
                        const core::Placement& placement, const std::string& out,
                        const core::Calibration* cal = nullptr, const core::PageFix& front = {},
                        const core::PageFix& back = {}, bool two_sided = false);
// s029: `front` / `back` are the centring (and, for a back, the half turn) of
// each side; with `two_sided`, pages 2, 4, ... are backs.

}  // namespace pmgr
