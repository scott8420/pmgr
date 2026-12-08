#pragma once
// core/Calibration.hpp -- s009: correcting what the printer itself does.
//
// Scott's Brother (a driverless queue with no scale options) printed the ruler
// test's 200 mm line at 197 mm with print-scaling=none: the shrink is in the
// printer, past anything CUPS can turn off. So pmgr measures it and undoes it.
//
// The model, per axis, in PDF points measured from the sheet's top-left:
//     printed = s * sent + o
// s comes from a ruler line's measured length over its true length. o comes
// from an optional measured distance (paper edge to the line's start); without
// one, the printer is assumed to scale about the sheet's centre, which is what
// fit-to-printable-area firmware does. pmgr then sends (p - o) / s, so the
// paper gets p. Stored per printer + sheet + borderless. No GTK.

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pmgr::core {

struct Calibration {
    std::string printer;          // CUPS queue name
    std::string media;            // PWG sheet name
    bool borderless = false;
    // s014: the resolution level it was measured at ("high", "600dpi"; "" for
    // a printer without levels, and for calibrations saved before s014). The
    // Brother shrinks 1.5% across at 300 dpi and not at 600, so a correction
    // only holds at the resolution it was measured at.
    std::string level;
    double sx = 1, sy = 1;        // printed / true
    double ox = 0, oy = 0;        // points; printed = s * sent + o
    // s015: what was typed, kept to show back (mm, as entered; 0 = not entered).
    double measured_across_mm = 0, measured_down_mm = 0;
    // s017: the ruler mark each was measured to (0 = the whole line).
    double measured_across_to_mm = 0, measured_down_to_mm = 0;
    bool operator==(const Calibration&) const = default;

    bool identity() const;        // within a hair of no correction at all
    // What to send so the paper gets (x, y).
    double send_x(double x) const { return (x - ox) / sx; }
    double send_y(double y) const { return (y - oy) / sy; }
};

// One axis of a measurement: the line's true length and where it starts
// (points), and what the steel rule said (mm). `measured_start_mm` is the
// paper edge to the line's start; leave it empty to assume centre scaling.
struct AxisMeasure {
    double true_len_pt = 0;
    double true_start_pt = 0;
    double measured_len_mm = 0;
    std::optional<double> measured_start_mm;
};

// The scale must land within 10% of true, else the number was misread.
inline constexpr double kMaxCalibrationError = 0.10;

// Builds the calibration from a measurement of an *uncorrected* ruler print.
// Empty `error` on success; else one sentence saying which number is off.
Calibration calibrate(const std::string& printer, const std::string& media, bool borderless, double sheet_w_pt,
                      double sheet_h_pt, const AxisMeasure& across, const AxisMeasure& down, std::string& error);

// A ruler printed *with* calibration `c` measured as `residual` (from
// calibrate() on that print): the calibration that also removes the residual.
Calibration refine(const Calibration& c, const Calibration& residual);

// s010: millimetres only (Scott: mm is more accurate). "197", "199.75",
// "199,75", "197 mm" -> the number exactly as typed, no rounding (s015: "true
// mm with 2 decimal places"); anything else, other units included, is nullopt.
std::optional<double> parse_mm(std::string_view text);

// One line for people, to three decimals of a percent (0.01 mm on 200 mm is 0.005%).
std::string describe(const Calibration& c);

// s016: a number exactly as stored, shortest form that reads back the same
// ("199.75", "223.375"): no %.2f rounding on the way to the screen.
std::string exact(double v);
// s022: a measured length as Scott writes it: exact, and never fewer than
// two decimals (218.30, 199.00), so a typed zero is not dropped.
std::string exact_mm(double v);

// The list, keyed by printer + media + borderless + level (s014).
void calibrations_put(std::vector<Calibration>& list, const Calibration& c);
void calibrations_remove(std::vector<Calibration>& list, const std::string& printer, const std::string& media,
                         bool borderless, const std::string& level = {});
const Calibration* calibrations_find(const std::vector<Calibration>& list, const std::string& printer,
                                     const std::string& media, bool borderless, const std::string& level = {});

std::string encode_calibrations(const std::vector<Calibration>& list);
std::vector<Calibration> decode_calibrations(const std::string& text);
std::vector<Calibration> load_calibrations(const std::string& file);
bool save_calibrations(const std::string& file, const std::vector<Calibration>& list);

}  // namespace pmgr::core
