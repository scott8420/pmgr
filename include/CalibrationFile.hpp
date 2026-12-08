#pragma once
// CalibrationFile.hpp -- s009: where the calibrations live, and the lookup the
// pages share. The Printers page writes the file (Ruler test card); the
// Preview page reads it for every print, so a change applies at once.

#include "core/Calibration.hpp"
#include "core/PrinterPrefs.hpp"
#include "core/Registration.hpp"
#include "core/Printers.hpp"
#include "core/Ruler.hpp"

#include <glibmm/miscutils.h>

#include <filesystem>
#include <optional>
#include <string>

namespace pmgr {

inline std::string calibration_file() {
    return (std::filesystem::path(Glib::get_user_config_dir()) / "pmgr" / "calibration.json").string();
}

inline std::optional<core::Calibration> find_calibration(const std::string& printer, const std::string& media,
                                                         bool borderless, const std::string& level) {
    const auto all = core::load_calibrations(calibration_file());
    if (const auto* c = core::calibrations_find(all, printer, media, borderless, level)) return *c;
    return std::nullopt;
}

// s029: centring and back-up (Quire's method), per printer + sheet.
inline std::string registration_file() {
    return (std::filesystem::path(Glib::get_user_config_dir()) / "pmgr" / "registration.json").string();
}

inline std::optional<core::Registration> find_registration(const std::string& printer, const std::string& media) {
    const auto all = core::load_registrations(registration_file());
    if (const auto* r = core::registrations_find(all, printer, media)) return *r;
    return std::nullopt;
}

// s012: pmgr's per-printer defaults (printers.json beside calibration.json).
inline std::string prefs_file() {
    return (std::filesystem::path(Glib::get_user_config_dir()) / "pmgr" / "printers.json").string();
}

// The level a printer prints at unless told otherwise: the one picked on the
// Printers page if it still exists, else the best the printer offers. Null
// when the printer offers no levels.
// s040: pmgr's default paper source for this printer (Printers page);
// nothing = the queue's own default, and pmgr sends no source.
inline std::optional<core::PaperSource> default_source(const core::PrinterFacts& f) {
    const auto pref = core::prefs_find(core::load_prefs(prefs_file()), f.name);
    if (!pref || pref->source.empty()) return std::nullopt;
    const auto list = core::paper_sources(f);
    if (const auto* s = core::find_source(list, pref->source)) return *s;
    return std::nullopt;
}

// s042 (Scott: "This epson is not a duplex"): two-sided only where the queue
// offers it AND Scott hasn't said the printer can't (its PPD still lists
// Duplex choices).
inline bool prints_two_sided(const core::PrinterFacts& f) {
    if (!core::can_duplex(f)) return false;
    const auto pref = core::prefs_find(core::load_prefs(prefs_file()), f.name);
    return !(pref && pref->one_sided);
}

inline const core::Level* default_level(const core::PrinterFacts& f) {
    const auto prefs = core::load_prefs(prefs_file());
    if (const auto* p = core::prefs_find(prefs, f.name); p && !p->level.empty())
        if (const auto* l = core::find_level(f, p->level)) return l;
    return core::best_level(f);
}

inline core::PrinterPref printer_pref(const std::string& printer) {
    const auto prefs = core::load_prefs(prefs_file());
    if (const auto* p = core::prefs_find(prefs, printer)) return *p;
    return {printer};
}

inline bool save_printer_pref(const core::PrinterPref& p) {
    auto prefs = core::load_prefs(prefs_file());
    core::prefs_put(prefs, p);
    return core::save_prefs(prefs_file(), prefs);
}

}  // namespace pmgr
