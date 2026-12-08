#include "core/Colour.hpp"
#include "json.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace pmgr::core::colour {

namespace {

int hexval(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

Rgb hex(const char* s) { return *parse_hex(s); }

struct Hsl { double h, s, l; };   // h in degrees, s and l 0..1

Hsl to_hsl(Rgb c) {
    const double r = c.r / 255.0, g = c.g / 255.0, b = c.b / 255.0;
    const double mx = std::max({r, g, b}), mn = std::min({r, g, b});
    const double l = (mx + mn) / 2;
    if (mx == mn) return {0, 0, l};
    const double d = mx - mn;
    const double s = l > 0.5 ? d / (2 - mx - mn) : d / (mx + mn);
    double h;
    if (mx == r) h = std::fmod((g - b) / d + 6, 6.0);
    else if (mx == g) h = (b - r) / d + 2;
    else h = (r - g) / d + 4;
    return {h * 60, s, l};
}

Rgb from_hsl(Hsl x) {
    const double c = (1 - std::fabs(2 * x.l - 1)) * x.s;
    const double hp = x.h / 60;
    const double xx = c * (1 - std::fabs(std::fmod(hp, 2.0) - 1));
    double r = 0, g = 0, b = 0;
    if (hp < 1) { r = c; g = xx; }
    else if (hp < 2) { r = xx; g = c; }
    else if (hp < 3) { g = c; b = xx; }
    else if (hp < 4) { g = xx; b = c; }
    else if (hp < 5) { r = xx; b = c; }
    else { r = c; b = xx; }
    const double m = x.l - c / 2;
    auto ch = [&](double v) { return std::clamp(static_cast<int>(std::lround((v + m) * 255)), 0, 255); };
    return {ch(r), ch(g), ch(b)};
}

std::string rgb_args(Rgb c) {
    return std::to_string(c.r) + "," + std::to_string(c.g) + "," + std::to_string(c.b);
}

}  // namespace

std::optional<Rgb> parse_hex(std::string_view s) {
    while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
    while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
    if (!s.empty() && s.front() == '#') s.remove_prefix(1);
    int v[6];
    if (s.size() == 3) {
        for (int i = 0; i < 3; ++i) if ((v[i] = hexval(s[i])) < 0) return std::nullopt;
        return Rgb{v[0] * 17, v[1] * 17, v[2] * 17};
    }
    if (s.size() != 6) return std::nullopt;
    for (int i = 0; i < 6; ++i) if ((v[i] = hexval(s[i])) < 0) return std::nullopt;
    return Rgb{v[0] * 16 + v[1], v[2] * 16 + v[3], v[4] * 16 + v[5]};
}

std::string to_hex(Rgb c) {
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x", std::clamp(c.r, 0, 255), std::clamp(c.g, 0, 255),
                  std::clamp(c.b, 0, 255));
    return buf;
}

const std::vector<Tint>& builtin() {
    // Copied from resources/look.css; the selftest checks the names match.
    static const std::vector<Tint> t = {
        {"magenta", {232, 76, 166}, hex("#3a1d6e"), hex("#5b1f6b"), hex("#2a1446")},
        {"green",   {74, 222, 128}, hex("#0f3d2e"), hex("#14532d"), hex("#0b2a1f")},
        {"orange",  {251, 146, 60}, hex("#4a2511"), hex("#6b2f12"), hex("#2e160b")},
        {"sky",     {56, 189, 248}, hex("#0c2f4a"), hex("#0e4a6e"), hex("#0a2236")},
        {"rose",    {251, 113, 133}, hex("#4a1525"), hex("#6b1d35"), hex("#2e0d17")},
        {"amber",   {251, 191, 36}, hex("#4a3510"), hex("#6b4a12"), hex("#2e210b")},
        {"violet",  {167, 139, 250}, hex("#2a1d5e"), hex("#3b2a7a"), hex("#1a1240")},
        {"lime",    {163, 230, 53}, hex("#22330d"), hex("#34501a"), hex("#16220a")},
        {"teal",    {45, 212, 191}, hex("#10394a"), hex("#134e5e"), hex("#0c2734")},
        {"indigo",  {99, 140, 255}, hex("#1e2659"), hex("#2b2f7a"), hex("#151a40")},
        {"slate",   {148, 163, 184}, hex("#1e293b"), hex("#334155"), hex("#0f172a")},
        {"emerald", {52, 211, 153}, hex("#0b3b2e"), hex("#065f46"), hex("#062a20")},
    };
    return t;
}

const Tint* find(std::string_view name) {
    for (const auto& t : builtin())
        if (t.name == name) return &t;
    return nullptr;
}

Tint derive(Rgb accent) {
    const Hsl h = to_hsl(accent);
    const double s = std::min(h.s, 0.65);   // a grey stays grey; a loud colour is calmed
    return {"custom", accent, from_hsl({h.h, s, 0.18}), from_hsl({h.h, s, 0.23}), from_hsl({h.h, s, 0.12})};
}

std::string custom_css(Rgb accent) {
    const Tint t = derive(accent);
    return "window.look.tint-custom {\n"
           "  background-image: radial-gradient(circle at 75% 15%, rgba(" + rgb_args(t.accent) +
           ",0.50), transparent 55%),\n"
           "                    linear-gradient(160deg, " + to_hex(t.a) + " 0%, " + to_hex(t.b) + " 55%, " +
           to_hex(t.c) + " 100%);\n}\n";
}

Tint shaded(const Tint& t, int brightness) {
    brightness = std::clamp(brightness, -50, 50);
    if (brightness == 0) return t;
    const double d = brightness / 50.0 * 0.15;   // +50: 15 points of lightness up; -50: down (floor 2%)
    auto move = [d](Rgb c) {
        Hsl h = to_hsl(c);
        h.l = std::clamp(h.l + d, 0.02, 0.60);
        return from_hsl(h);
    };
    Tint o = t;
    o.a = move(t.a);
    o.b = move(t.b);
    o.c = move(t.c);
    return o;
}

std::string tint_css(const Settings& s) {
    const std::string cls = css_class(s);
    const Tint base = cls == "tint-custom" ? derive(*parse_hex(s.custom)) : *find(cls.substr(5));
    const Tint t = shaded(base, s.brightness);
    return "window.look." + cls + ".shade {\n"
           "  background-image: radial-gradient(circle at 75% 15%, rgba(" + rgb_args(t.accent) +
           ",0.50), transparent 55%),\n"
           "                    linear-gradient(160deg, " + to_hex(t.a) + " 0%, " + to_hex(t.b) + " 55%, " +
           to_hex(t.c) + " 100%);\n}\n";
}

std::string css_class(const Settings& s) {
    if (s.tint == "custom" && parse_hex(s.custom)) return "tint-custom";
    if (find(s.tint)) return "tint-" + s.tint;
    return "tint-teal";
}

std::string encode(const Settings& s) {
    return nlohmann::json{{"tint", s.tint}, {"custom", s.custom}, {"brightness", s.brightness}}.dump(2);
}

Settings decode(const std::string& text) {
    Settings s;
    const auto j = nlohmann::json::parse(text, nullptr, /*allow_exceptions=*/false);
    if (!j.is_object()) return s;
    if (j.contains("tint") && j["tint"].is_string()) {
        const std::string t = j["tint"];
        if (t == "custom" || find(t)) s.tint = t;
    }
    if (j.contains("custom") && j["custom"].is_string())
        if (auto c = parse_hex(j["custom"].get<std::string>())) s.custom = to_hex(*c);
    if (j.contains("brightness") && j["brightness"].is_number_integer())
        s.brightness = std::clamp(j["brightness"].get<int>(), -50, 50);
    return s;
}

Settings load(const std::string& file) {
    std::ifstream in(file);
    if (!in) return {};
    std::stringstream ss;
    ss << in.rdbuf();
    return decode(ss.str());
}

bool save(const std::string& file, const Settings& s) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(file).parent_path(), ec);
    const std::string tmp = file + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out) return false;
        out << encode(s) << "\n";
        if (!out) return false;
    }
    std::filesystem::rename(tmp, file, ec);
    return !ec;
}

}  // namespace pmgr::core::colour
