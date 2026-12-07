#pragma once
// CalibrationFile.hpp -- s009: where the calibrations live, and the lookup the
// pages share. The Printers page writes the file (Ruler test card); the
// Preview page reads it for every print, so a change applies at once.

#include "core/Calibration.hpp"

#include <glibmm/miscutils.h>

#include <filesystem>
#include <optional>
#include <string>

namespace pmgr {

inline std::string calibration_file() {
    return (std::filesystem::path(Glib::get_user_config_dir()) / "pmgr" / "calibration.json").string();
}

inline std::optional<core::Calibration> find_calibration(const std::string& printer, const std::string& media,
                                                         bool borderless) {
    const auto all = core::load_calibrations(calibration_file());
    if (const auto* c = core::calibrations_find(all, printer, media, borderless)) return *c;
    return std::nullopt;
}

}  // namespace pmgr
