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
    for (const auto& p : list) {
        nlohmann::json sizes = nlohmann::json::array();
        for (const auto& z : p.saved_sizes) sizes.push_back({{"name", z.name}, {"w", z.w}, {"h", z.h}});
        arr.push_back({{"printer", p.printer}, {"level", p.level}, {"use_calibration", p.use_calibration}, {"ruler_with_cal", p.ruler_with_cal},
                       {"sides", p.sides}, {"reg_land", p.reg_land}, {"reg_edge", p.reg_edge}, {"use_alignment", p.use_alignment}, {"source", p.source}, {"one_sided", p.one_sided}, {"custom_w", p.custom_w}, {"custom_h", p.custom_h}, {"custom_inches", p.custom_inches},
                       {"sheet", p.sheet}, {"borderless", p.borderless}, {"ruler_sheet", p.ruler_sheet},
                       {"ruler_borderless", p.ruler_borderless}, {"saved_sizes", sizes}});
    }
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
        if (e.contains("source") && e["source"].is_string()) p.source = e["source"];
        if (e.contains("one_sided") && e["one_sided"].is_boolean()) p.one_sided = e["one_sided"];
        if (e.contains("custom_w") && e["custom_w"].is_number_integer()) p.custom_w = e["custom_w"];
        if (e.contains("custom_h") && e["custom_h"].is_number_integer()) p.custom_h = e["custom_h"];
        if (e.contains("custom_inches") && e["custom_inches"].is_boolean()) p.custom_inches = e["custom_inches"];
        if (e.contains("sheet") && e["sheet"].is_string()) p.sheet = e["sheet"];
        if (e.contains("borderless") && e["borderless"].is_boolean()) p.borderless = e["borderless"];
        if (e.contains("ruler_sheet") && e["ruler_sheet"].is_string()) p.ruler_sheet = e["ruler_sheet"];
        if (e.contains("ruler_borderless") && e["ruler_borderless"].is_boolean()) p.ruler_borderless = e["ruler_borderless"];
        if (e.contains("saved_sizes") && e["saved_sizes"].is_array())
            for (const auto& z : e["saved_sizes"]) {
                if (!z.is_object() || !z.contains("w") || !z.contains("h") || !z["w"].is_number_integer() ||
                    !z["h"].is_number_integer())
                    continue;
                SavedSize sz;
                if (z.contains("name") && z["name"].is_string()) sz.name = z["name"];
                sz.w = z["w"];
                sz.h = z["h"];
                if (sz.w > 0 && sz.h > 0) p.saved_sizes.push_back(sz);
            }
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
