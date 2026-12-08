#include "core/Calibration.hpp"
#include "json.hpp"

#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace pmgr::core {

namespace {

constexpr double kPtPerMm = 72.0 / 25.4;

// One axis: s and o from a measurement. Returns false with `why` when off.
bool axis(const AxisMeasure& m, double sheet_pt, const char* name, double& s, double& o, std::string& why) {
    if (m.true_len_pt <= 0 || m.measured_len_mm <= 0) {
        why = std::string("Enter the measured ") + name + " line.";
        return false;
    }
    // s016: measured mm over true mm, divided once. The ruler's lengths are
    // whole millimetres; converting them through points leaves float dust
    // (200 mm came back as 199.99999999999997), so a length that is a whole
    // mm to within a nanometre is taken as that whole mm. The measured value
    // is used exactly as typed.
    double true_mm = m.true_len_pt / kPtPerMm;
    if (std::fabs(true_mm - std::round(true_mm)) < 1e-6) true_mm = std::round(true_mm);
    s = m.measured_len_mm / true_mm;
    if (std::fabs(s - 1) > kMaxCalibrationError) {
        char buf[200];
        std::snprintf(buf, sizeof buf,
                      "The %s line measured %.1f mm, %.1f%% of its true %.1f mm: more than 10%% off, so check "
                      "which line you measured.",
                      name, m.measured_len_mm, s * 100, m.true_len_pt / kPtPerMm);
        why = buf;
        return false;
    }
    if (m.measured_start_mm) {
        o = *m.measured_start_mm * kPtPerMm - s * m.true_start_pt;
        if (std::fabs(o) > 36) {   // half an inch of shift is a misread, not a printer
            why = std::string("The ") + name + " line's distance from the edge is more than half an inch off; measure it again.";
            return false;
        }
    } else {
        o = sheet_pt / 2 * (1 - s);   // scaled about the centre
    }
    return true;
}

}  // namespace

bool Calibration::identity() const {
    return std::fabs(sx - 1) < 1e-6 && std::fabs(sy - 1) < 1e-6 && std::fabs(ox) < 1e-3 && std::fabs(oy) < 1e-3;
}

Calibration calibrate(const std::string& printer, const std::string& media, bool borderless, double sheet_w_pt,
                      double sheet_h_pt, const AxisMeasure& across, const AxisMeasure& down, std::string& error) {
    Calibration c{printer, media, borderless};
    error.clear();
    if (!axis(across, sheet_w_pt, "across", c.sx, c.ox, error)) return {printer, media, borderless};
    if (!axis(down, sheet_h_pt, "down", c.sy, c.oy, error)) return {printer, media, borderless};
    return c;
}

Calibration refine(const Calibration& c, const Calibration& r) {
    // Sent q -> C(q) = (q - o) / s -> printer S. Measured R(q) = r q + t.
    // S = R o C^-1, so the new correction is S^-1 = C o R^-1:
    //   s' = r s,  o' = t + o r.
    Calibration out = c;
    out.sx = r.sx * c.sx;
    out.sy = r.sy * c.sy;
    out.ox = r.ox + c.ox * r.sx;
    out.oy = r.oy + c.oy * r.sy;
    return out;
}

std::optional<double> parse_mm(std::string_view t) {
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.front()))) t.remove_prefix(1);
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) t.remove_suffix(1);
    std::string num;
    std::size_t i = 0;
    for (; i < t.size() && (std::isdigit(static_cast<unsigned char>(t[i])) || t[i] == '.' || t[i] == ','); ++i)
        num += t[i] == ',' ? '.' : t[i];
    if (num.empty()) return std::nullopt;
    double v = 0;
    auto [p, ec] = std::from_chars(num.data(), num.data() + num.size(), v);
    if (ec != std::errc() || p != num.data() + num.size() || v <= 0) return std::nullopt;
    std::string unit;
    for (; i < t.size(); ++i)
        if (!std::isspace(static_cast<unsigned char>(t[i]))) unit += static_cast<char>(std::tolower(static_cast<unsigned char>(t[i])));
    if (!unit.empty() && unit != "mm") return std::nullopt;
    return v;
}

std::string exact(double v) {
    char buf[64];
    auto [p, ec] = std::to_chars(buf, buf + sizeof buf, v);   // shortest round-trip form
    return ec == std::errc() ? std::string(buf, p) : std::string("?");
}

std::string exact_mm(double v) {
    std::string s = exact(v);
    if (s.find_first_of("eE") != std::string::npos) return s;
    const auto dot = s.find('.');
    if (dot == std::string::npos) return s + ".00";
    while (s.size() - dot - 1 < 2) s += '0';
    return s;
}

std::string describe(const Calibration& c) {
    // s016: the factors in full (Scott: "why measure if you don't use it
    // specifically?"). These are the numbers the PDF is drawn with.
    // Six decimals of a factor is 0.0002 mm on a 200 mm line, finer than the
    // 0.01 mm typed; the PDF is drawn with the full double.
    // s018 (Scott: "200 / 199 = 1.005025, 220 / 218.25 = 1.008018"): show
    // the correction pmgr applies, true / measured, not the printer's ratio.
    char buf[200];
    std::snprintf(buf, sizeof buf, "pmgr enlarges every print by x%.6f across and x%.6f down (true mm / measured mm)",
                  1 / c.sx, 1 / c.sy);
    return buf;
}

void calibrations_put(std::vector<Calibration>& list, const Calibration& c) {
    for (auto& have : list)
        if (have.printer == c.printer && have.media == c.media && have.borderless == c.borderless && have.level == c.level) {
            have = c;
            return;
        }
    list.push_back(c);
}

void calibrations_remove(std::vector<Calibration>& list, const std::string& printer, const std::string& media,
                         bool borderless, const std::string& level) {
    std::erase_if(list, [&](const Calibration& c) {
        return c.printer == printer && c.media == media && c.borderless == borderless && c.level == level;
    });
}

const Calibration* calibrations_find(const std::vector<Calibration>& list, const std::string& printer,
                                     const std::string& media, bool borderless, const std::string& level) {
    for (const auto& c : list)
        if (c.printer == printer && c.media == media && c.borderless == borderless && c.level == level) return &c;
    return nullptr;
}

std::string encode_calibrations(const std::vector<Calibration>& list) {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& c : list)
        arr.push_back({{"printer", c.printer}, {"media", c.media}, {"borderless", c.borderless},
                       {"level", c.level}, {"measured_across_mm", c.measured_across_mm},
                       {"measured_down_mm", c.measured_down_mm}, {"measured_across_to_mm", c.measured_across_to_mm},
                       {"measured_down_to_mm", c.measured_down_to_mm}, {"sx", c.sx}, {"sy", c.sy}, {"ox_pt", c.ox}, {"oy_pt", c.oy}});
    return nlohmann::json{{"calibrations", arr}}.dump(2);
}

std::vector<Calibration> decode_calibrations(const std::string& text) {
    std::vector<Calibration> out;
    const auto j = nlohmann::json::parse(text, nullptr, /*allow_exceptions=*/false);
    if (!j.is_object() || !j.contains("calibrations") || !j["calibrations"].is_array()) return out;
    for (const auto& e : j["calibrations"]) {
        if (!e.is_object()) continue;
        Calibration c;
        auto str = [&](const char* k, std::string& v) { if (e.contains(k) && e[k].is_string()) v = e[k]; };
        auto num = [&](const char* k, double& v) { if (e.contains(k) && e[k].is_number()) v = e[k]; };
        str("printer", c.printer);
        str("media", c.media);
        if (c.printer.empty() || c.media.empty()) continue;
        if (e.contains("borderless") && e["borderless"].is_boolean()) c.borderless = e["borderless"];
        str("level", c.level);
        num("measured_across_mm", c.measured_across_mm);
        num("measured_down_mm", c.measured_down_mm);
        num("measured_across_to_mm", c.measured_across_to_mm);
        num("measured_down_to_mm", c.measured_down_to_mm);
        num("sx", c.sx);
        num("sy", c.sy);
        num("ox_pt", c.ox);
        num("oy_pt", c.oy);
        // A scale outside the sane band is a broken file, not a printer.
        if (std::fabs(c.sx - 1) > kMaxCalibrationError * 2 || std::fabs(c.sy - 1) > kMaxCalibrationError * 2) continue;
        calibrations_put(out, c);
    }
    return out;
}

std::vector<Calibration> load_calibrations(const std::string& file) {
    std::ifstream in(file);
    if (!in) return {};
    std::stringstream ss;
    ss << in.rdbuf();
    return decode_calibrations(ss.str());
}

bool save_calibrations(const std::string& file, const std::vector<Calibration>& list) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(file).parent_path(), ec);
    const std::string tmp = file + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out) return false;
        out << encode_calibrations(list) << "\n";
        if (!out) return false;
    }
    std::filesystem::rename(tmp, file, ec);
    return !ec;
}

}  // namespace pmgr::core
