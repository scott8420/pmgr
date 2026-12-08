#include "core/PrinterPrefs.hpp"
#include "json.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>

namespace pmgr::core {

void prefs_put(std::vector<PrinterPref>& list, const PrinterPref& p) {
    for (auto& have : list)
        if (have.printer == p.printer) { have = p; return; }
    list.push_back(p);
}

const PrinterPref* prefs_find(const std::vector<PrinterPref>& list, const std::string& printer) {
    for (const auto& p : list)
        if (p.printer == printer) return &p;
    return nullptr;
}

std::string encode_prefs(const std::vector<PrinterPref>& list) {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& p : list) arr.push_back({{"printer", p.printer}, {"level", p.level}, {"use_calibration", p.use_calibration}, {"ruler_with_cal", p.ruler_with_cal},
                       {"sides", p.sides}, {"reg_land", p.reg_land}, {"reg_edge", p.reg_edge}, {"use_alignment", p.use_alignment}});
    return nlohmann::json{{"printers", arr}}.dump(2);
}

std::vector<PrinterPref> decode_prefs(const std::string& text) {
    std::vector<PrinterPref> out;
    const auto j = nlohmann::json::parse(text, nullptr, /*allow_exceptions=*/false);
    if (!j.is_object() || !j.contains("printers") || !j["printers"].is_array()) return out;
    for (const auto& e : j["printers"]) {
        if (!e.is_object() || !e.contains("printer") || !e["printer"].is_string()) continue;
        PrinterPref p;
        p.printer = e["printer"];
        if (p.printer.empty()) continue;
        if (e.contains("level") && e["level"].is_string()) p.level = e["level"];
        if (e.contains("use_calibration") && e["use_calibration"].is_boolean()) p.use_calibration = e["use_calibration"];
        if (e.contains("ruler_with_cal") && e["ruler_with_cal"].is_boolean()) p.ruler_with_cal = e["ruler_with_cal"];
        auto edge_or_none = [](const nlohmann::json& v) {
            const std::string s = v.is_string() ? v.get<std::string>() : std::string{};
            return s == "long" || s == "short" ? s : std::string{};
        };
        if (e.contains("sides")) p.sides = edge_or_none(e["sides"]);
        if (e.contains("reg_land") && e["reg_land"].is_boolean()) p.reg_land = e["reg_land"];
        if (e.contains("reg_edge")) p.reg_edge = edge_or_none(e["reg_edge"]);
        if (e.contains("use_alignment") && e["use_alignment"].is_boolean()) p.use_alignment = e["use_alignment"];
        prefs_put(out, p);
    }
    return out;
}

std::vector<PrinterPref> load_prefs(const std::string& file) {
    std::ifstream in(file);
    if (!in) return {};
    std::stringstream ss;
    ss << in.rdbuf();
    return decode_prefs(ss.str());
}

bool save_prefs(const std::string& file, const std::vector<PrinterPref>& list) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(file).parent_path(), ec);
    const std::string tmp = file + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out) return false;
        out << encode_prefs(list) << "\n";
        if (!out) return false;
    }
    std::filesystem::rename(tmp, file, ec);
    return !ec;
}

}  // namespace pmgr::core
