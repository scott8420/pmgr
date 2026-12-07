#pragma once
// RulerPdf.hpp -- s003: draw a core::RulerLayout into a PDF the exact size of
// the sheet (Cairo's PDF surface, which gtkmm already brings in). The PDF is
// what pmgr sends; it is also what "Save PDF..." writes, so the same sheet
// can go through `lp -o print-scaling=none` by hand.

#include "core/Calibration.hpp"
#include "core/Ruler.hpp"

#include <string>

namespace pmgr::ruler {

// Returns "" on success, else what went wrong.
// With `cal`, the sheet is drawn corrected (s009), to check a calibration.
std::string write_pdf(const core::RulerLayout& layout, const std::string& path,
                      const core::Calibration* cal = nullptr);

}  // namespace pmgr::ruler
