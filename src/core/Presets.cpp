#include "core/Presets.hpp"
#include "json.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace pmgr::core {

void presets_put(std::vector<Preset>& list, const Preset& p) {
    for (auto& have : list)
        if (have.name == p.name) { have = p; return; }
    list.push_back(p);
}

void presets_remove(std::vector<Preset>& list, const std::string& name) {
    std::erase_if(list, [&](const Preset& p) { return p.name == name; });
}

const Preset* presets_find(const std::vector<Preset>& list, const std::string& name) {
    for (const auto& p : list)
        if (p.name == name) return &p;
    return nullptr;
}

// ── The pump: encode and decode, side by side ──────────────────────────────
std::string encode_presets(const std::vector<Preset>& list) {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& p : list)
        arr.push_back({{"name", p.name}, {"printer", p.printer}, {"media", p.media},
                       {"borderless", p.borderless}, {"across", p.across}, {"across_in", p.across_in},
                       {"down", p.down}, {"down_in", p.down_in}, {"scale_pct", p.scale_pct},
                       {"quality", p.quality}, {"use_calibration", p.use_calibration}, {"crop_marks", p.crop_marks}, {"landscape", p.landscape}, {"duplex", p.duplex}, {"use_alignment", p.use_alignment}, {"source", p.source}, {"custom_unit", p.custom_unit}});
    return nlohmann::json{{"presets", arr}}.dump(2);
}

std::vector<Preset> decode_presets(const std::string& text) {
    std::vector<Preset> out;
    const auto j = nlohmann::json::parse(text, nullptr, /*allow_exceptions=*/false);
    if (!j.is_object() || !j.contains("presets") || !j["presets"].is_array()) return out;
    for (const auto& e : j["presets"]) {
        if (!e.is_object()) continue;
        Preset p;
        auto str = [&](const char* k, std::string& v) { if (e.contains(k) && e[k].is_string()) v = e[k]; };
        auto num = [&](const char* k, double& v) { if (e.contains(k) && e[k].is_number()) v = e[k]; };
        auto pick = [&](const char* k, int& v) {
            if (e.contains(k) && e[k].is_number_integer()) v = std::clamp(e[k].get<int>(), 0, 2);
        };
        str("name", p.name);
        if (p.name.empty()) continue;
        str("printer", p.printer);
        str("media", p.media);
        if (e.contains("borderless") && e["borderless"].is_boolean()) p.borderless = e["borderless"];
        pick("across", p.across);
        num("across_in", p.across_in);
        pick("down", p.down);
        num("down_in", p.down_in);
        num("scale_pct", p.scale_pct);
        if (p.scale_pct <= 0) p.scale_pct = 100;
        str("quality", p.quality);
        if (e.contains("use_calibration") && e["use_calibration"].is_boolean()) p.use_calibration = e["use_calibration"];
        if (e.contains("crop_marks") && e["crop_marks"].is_boolean()) p.crop_marks = e["crop_marks"];
        if (e.contains("landscape") && e["landscape"].is_boolean()) p.landscape = e["landscape"];
        str("duplex", p.duplex);
        if (p.duplex != "long" && p.duplex != "short") p.duplex.clear();
        if (e.contains("use_alignment") && e["use_alignment"].is_boolean()) p.use_alignment = e["use_alignment"];
        str("source", p.source);
        if (e.contains("custom_unit") && e["custom_unit"].is_number_integer())
            p.custom_unit = std::clamp(e["custom_unit"].get<int>(), -1, 1);
        presets_put(out, p);
    }
    return out;
}

std::vector<Preset> load_presets(const std::string& file) {
    std::ifstream in(file);
    if (!in) return {};
    std::stringstream ss;
    ss << in.rdbuf();
    return decode_presets(ss.str());
}

bool save_presets(const std::string& file, const std::vector<Preset>& list) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(file).parent_path(), ec);
    const std::string tmp = file + ".tmp";   // write beside, then rename: never half a file
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out) return false;
        out << encode_presets(list) << "\n";
        if (!out) return false;
    }
    std::filesystem::rename(tmp, file, ec);
    return !ec;
}

}  // namespace pmgr::core
