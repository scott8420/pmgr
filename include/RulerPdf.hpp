#pragma once
// RulerPdf.hpp -- s003: draw a core::RulerLayout into a PDF the exact size of
// the sheet (Cairo's PDF surface, which gtkmm already brings in). The PDF is
// what pmgr sends; it is also what "Save PDF..." writes, so the same sheet
// can go through `lp -o print-scaling=none` by hand.

#include "core/Calibration.hpp"
#include "core/Registration.hpp"
#include "core/Ruler.hpp"

#include <string>
#include <vector>

namespace pmgr::ruler {

// Returns "" on success, else what went wrong.
// With `cal`, the sheet is drawn corrected (s009), to check a calibration.
std::string write_pdf(const core::RulerLayout& layout, const std::string& path,
                      const core::Calibration* cal = nullptr);

// s021: the sheet rendered by pmgr as PWG raster (8-bit grey) at the given
// resolution, for a printer that should only place dots.
std::string write_pwg(const core::RulerLayout& layout, const std::string& pwg_media, int dpi_x, int dpi_y,
                      const std::string& path, const core::Calibration* cal = nullptr);

// s029: several sheets (the centring sheet's front and back), each shown
// through its own correction (Correction.hpp): `fixes[i]` for page i, none
// past the end. Same one-form, one-matrix rule as write_pdf.
std::string write_pages(const std::vector<core::RulerLayout>& pages, const std::string& path,
                        const core::Calibration* cal = nullptr, const std::vector<core::PageFix>& fixes = {});

}  // namespace pmgr::ruler
