#include "core/Printers.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <utility>

// core/Printers.cpp -- Attrs -> PrinterFacts. No CUPS, no GTK: the selftest
// drives every line here with fixture Attrs.

namespace pmgr::core {

namespace {

const std::vector<std::string> kNone;

int to_int(std::string_view s) {
    int v = 0;
    std::from_chars(s.data(), s.data() + s.size(), v);
    return v;
}

std::vector<int> ints(const Attrs& a, const std::string& key) {
    std::vector<int> out;
    for (const auto& s : a.all(key)) out.push_back(to_int(s));
    return out;
}

bool has_zero(const std::vector<int>& v) {
    return std::find(v.begin(), v.end(), 0) != v.end();
}

std::string trim_number(double v, int decimals) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    std::string s(buf);
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s;
}

// Sizes match when they agree to within 1 mm (vendors round differently).
bool same_size(int w1, int h1, int w2, int h2) {
    return std::abs(w1 - w2) <= 100 && std::abs(h1 - h2) <= 100;
}

}  // namespace

const std::vector<std::string>& Attrs::all(const std::string& key) const {
    auto it = values.find(key);
    return it == values.end() ? kNone : it->second;
}

std::string Attrs::first(const std::string& key) const {
    const auto& v = all(key);
    return v.empty() ? std::string{} : v.front();
}

bool PrinterFacts::can_turn_scaling_off() const {
    return std::find(scaling_supported.begin(), scaling_supported.end(), "none") != scaling_supported.end();
}

const MediaSize* PrinterFacts::find_media(std::string_view pwg) const {
    for (const auto& m : media)
        if (m.pwg == pwg) return &m;
    return nullptr;
}

std::string media_label(std::string_view pwg) {
    static const std::pair<std::string_view, std::string_view> kNames[] = {
        {"na_letter_", "Letter"},          {"na_legal_", "Legal"},
        {"na_ledger_", "Tabloid"},         {"na_super-b_", "Super B"},
        {"na_arch-b_", "Arch B"},          {"na_executive_", "Executive"},
        {"na_invoice_", "Statement"},      {"na_govt-letter_", "8 x 10 in"},
        {"na_index-4x6_", "4 x 6 in"},     {"na_5x7_", "5 x 7 in"},
        {"na_index-5x8_", "5 x 8 in"},     {"na_number-10_", "#10 envelope"},
        {"oe_photo-l_", "Photo L"},        {"na_foolscap_", "Foolscap"},
        {"iso_a3_", "A3"},                 {"iso_a4_", "A4"},
        {"iso_a5_", "A5"},                 {"iso_a6_", "A6"},
        {"iso_b5_", "B5"},                 {"jis_b5_", "B5 (JIS)"},
        {"iso_dl_", "DL envelope"},        {"iso_c5_", "C5 envelope"},
        {"om_small-photo_", "Small photo"},
    };
    for (auto [prefix, name] : kNames)
        if (pwg.substr(0, prefix.size()) == prefix) return std::string(name);
    return {};
}

std::optional<MediaSize> parse_pwg_media(std::string_view pwg) {
    if (pwg.substr(0, 11) == "custom_min_" || pwg.substr(0, 11) == "custom_max_") return std::nullopt;
    const auto us = pwg.rfind('_');
    if (us == std::string_view::npos) return std::nullopt;
    std::string_view dims = pwg.substr(us + 1);   // "8.5x11in"
    double per_unit = 0;
    if (dims.size() > 2 && dims.substr(dims.size() - 2) == "in") per_unit = kHmmPerInch;
    else if (dims.size() > 2 && dims.substr(dims.size() - 2) == "mm") per_unit = 100;
    else return std::nullopt;
    dims.remove_suffix(2);
    const auto x = dims.find('x');
    if (x == std::string_view::npos) return std::nullopt;
    double w = 0, h = 0;
    auto r1 = std::from_chars(dims.data(), dims.data() + x, w);
    auto r2 = std::from_chars(dims.data() + x + 1, dims.data() + dims.size(), h);
    if (r1.ec != std::errc{} || r2.ec != std::errc{} || r1.ptr != dims.data() + x ||
        r2.ptr != dims.data() + dims.size() || w <= 0 || h <= 0)
        return std::nullopt;
    MediaSize m;
    m.pwg = std::string(pwg);
    m.w = static_cast<int>(std::lround(w * per_unit));
    m.h = static_cast<int>(std::lround(h * per_unit));
    if (m.w > m.h) std::swap(m.w, m.h);
    m.label = media_label(pwg);
    if (m.label.empty()) m.label = trim_number(w, 3) + " x " + trim_number(h, 3) + (per_unit == 100 ? " mm" : " in");
    return m;
}

PrinterFacts facts_from(const Attrs& a) {
    PrinterFacts f;
    f.name = a.first("printer-name");
    f.info = a.first("printer-info");
    f.make_model = a.first("printer-make-and-model");
    f.location = a.first("printer-location");
    f.uri = a.first("device-uri");
    if (f.uri.empty()) f.uri = a.first("printer-uri-supported");
    f.state = a.first("printer-state");
    f.state_message = a.first("printer-state-message");
    f.accepting = a.first("printer-is-accepting-jobs") != "false";

    f.margin_top = ints(a, "media-top-margin-supported");
    f.margin_bottom = ints(a, "media-bottom-margin-supported");
    f.margin_left = ints(a, "media-left-margin-supported");
    f.margin_right = ints(a, "media-right-margin-supported");
    f.borderless = !f.margin_top.empty() && has_zero(f.margin_top) && has_zero(f.margin_bottom) &&
                   has_zero(f.margin_left) && has_zero(f.margin_right);

    f.scaling_supported = a.all("print-scaling-supported");
    f.scaling_default = a.first("print-scaling-default");
    f.color_modes = a.all("print-color-mode-supported");
    f.sides = a.all("sides-supported");
    f.resolutions = a.all("printer-resolution-supported");
    for (const auto& q : a.all("print-quality-supported"))
        if (q == "draft" || q == "normal" || q == "high") f.qualities.push_back(q);
    f.quality_default = a.first("print-quality-default");
    f.resolution_default = a.first("printer-resolution-default");
    f.raster_resolutions = a.all("pwg-raster-document-resolution-supported");
    f.device_resolutions = a.all("device.printer-resolution-supported");
    f.device_resolution_default = a.first("device.printer-resolution-default");
    // s012: the PPD knows which dpi each quality means; IPP only names them.
    f.levels = ppd_levels(a.ppd, f.level_default);
    f.ppd_duplex = ppd_duplex_choices(a.ppd);
    f.ppd_slots = ppd_option_choices(a.ppd, "InputSlot", &f.ppd_slot_default);   // s040
    f.has_ppd = !a.ppd.empty();                                                   // s041
    f.ppd_opts = ppd_options(a.ppd);
    f.query_error = a.error;
    f.temporary = a.temporary;
    f.ipp_count = a.values.size();
    if (f.levels.empty()) {
        for (const auto& q : f.qualities) {
            Level l;
            l.key = l.ipp = q;
            l.name = q == "draft" ? "Draft" : q == "normal" ? "Normal" : "High";
            f.levels.push_back(l);
        }
        f.level_default = f.quality_default;
    }
    f.sources = a.all("media-source-supported");
    f.types = a.all("media-type-supported");
    f.media_default = a.first("media-default");

    // The sizes, in the printer's own order, from media-supported.
    for (const auto& name : a.all("media-supported"))
        if (auto m = parse_pwg_media(name)) {
            // CUPS lists a PPD's borderless variant as its own name
            // ("oe_letter-borderless_8.5x11in"): the same sheet, so one entry.
            const bool bl = name.find("borderless") != std::string::npos;
            MediaSize* same = nullptr;
            for (auto& have : f.media)
                if (same_size(have.w, have.h, m->w, m->h)) { same = &have; break; }
            if (!same) {
                m->borderless = bl;
                if (bl) m->borderless_pwg = m->pwg;
                f.media.push_back(*m);
            } else if (bl) {
                same->borderless = true;
                same->borderless_pwg = m->pwg;
            }
        }

    // Margins per size from media-col-database; sizes only it knows get added.
    struct Seen { bool bordered = false; Margins min; };
    std::vector<Seen> seen(f.media.size());
    for (const auto& col : a.media_cols) {
        auto get = [&](const char* k) { auto it = col.find(k); return it == col.end() ? std::string{} : it->second; };
        int w = to_int(get("media-size.x-dimension")), h = to_int(get("media-size.y-dimension"));
        if (w <= 0 || h <= 0) continue;                    // a range (custom sizes), not a size
        if (w > h) std::swap(w, h);
        Margins m{to_int(get("media-top-margin")), to_int(get("media-bottom-margin")),
                  to_int(get("media-left-margin")), to_int(get("media-right-margin"))};
        size_t i = 0;
        for (; i < f.media.size(); ++i)
            if (same_size(f.media[i].w, f.media[i].h, w, h)) break;
        if (i == f.media.size()) {
            MediaSize ms;
            ms.pwg = get("media-size-name");
            ms.w = w; ms.h = h;
            ms.label = ms.pwg.empty() ? std::string{} : media_label(ms.pwg);
            if (ms.label.empty()) ms.label = trim_number(w / double(kHmmPerInch), 3) + " x " + trim_number(h / double(kHmmPerInch), 3) + " in";
            f.media.push_back(ms);
            seen.emplace_back();
        }
        if (m.zero()) { f.media[i].borderless = true; continue; }
        auto& s = seen[i];
        if (!s.bordered) { s.min = m; s.bordered = true; }
        else {
            s.min.top = std::min(s.min.top, m.top);
            s.min.bottom = std::min(s.min.bottom, m.bottom);
            s.min.left = std::min(s.min.left, m.left);
            s.min.right = std::min(s.min.right, m.right);
        }
    }

    // A size no media-col entry described gets the printer-wide smallest
    // non-zero margins (what a bordered page of it will get).
    auto smallest_nonzero = [](const std::vector<int>& v) {
        int best = 0;
        for (int x : v) if (x > 0 && (best == 0 || x < best)) best = x;
        return best;
    };
    const Margins general{smallest_nonzero(f.margin_top), smallest_nonzero(f.margin_bottom),
                          smallest_nonzero(f.margin_left), smallest_nonzero(f.margin_right)};
    for (size_t i = 0; i < f.media.size(); ++i)
        f.media[i].margins = seen[i].bordered ? seen[i].min : general;
    f.general_margins = general;
    // s043: custom size limits, the PPD's first (what the queue will take).
    ppd_custom_limits(a.ppd, f.custom_min_w, f.custom_max_w, f.custom_min_h, f.custom_max_h);
    f.custom_ppd = f.takes_custom();
    for (const auto& col : a.media_cols) {   // IPP: a media-col entry whose size is a range
            auto get = [&](const char* k) { auto it = col.find(k); return it == col.end() ? std::string{} : it->second; };
            const std::string xs = get("media-size.x-dimension"), ys = get("media-size.y-dimension");
            const auto dx = xs.find('-', 1), dy = ys.find('-', 1);
            if (dx == std::string::npos || dy == std::string::npos) continue;
            if (get("media-top-margin") == "0" && get("media-bottom-margin") == "0" && get("media-left-margin") == "0" &&
                get("media-right-margin") == "0")
                f.custom_borderless = true;   // s046
            if (f.takes_custom()) continue;
            f.custom_min_w = to_int(xs.substr(0, dx));
            f.custom_max_w = to_int(xs.substr(dx + 1));
            f.custom_min_h = to_int(ys.substr(0, dy));
            f.custom_max_h = to_int(ys.substr(dy + 1));
            break;
        }
    return f;
}

std::string fmt_in(int hmm) { return trim_number(hmm / double(kHmmPerInch), 3) + " in"; }
std::string fmt_mm(int hmm) { return trim_number(hmm / 100.0, 1) + " mm"; }

std::string fmt_size(int w, int h) {
    return trim_number(w / double(kHmmPerInch), 3) + " x " + trim_number(h / double(kHmmPerInch), 3) + " in (" +
           trim_number(w / 100.0, 1) + " x " + trim_number(h / 100.0, 1) + " mm)";
}

// ── s011 / s012: quality and resolution ──────────────────────────────────────

namespace {

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

int dpi_of(std::string_view s) {   // "600dpi", "1200x600dpi" -> the larger
    int x = 0, y = 0;
    const std::string t(s);
    if (std::sscanf(t.c_str(), "%dx%d", &x, &y) == 2) return std::max(x, y);
    if (std::sscanf(t.c_str(), "%d", &x) == 1) return x;
    return 0;
}

}  // namespace

std::vector<std::string> ppd_duplex_choices(std::string_view ppd) {
    std::vector<std::string> out;
    std::size_t at = 0;
    while (at < ppd.size()) {
        std::size_t end = ppd.find('\n', at);
        if (end == std::string_view::npos) end = ppd.size();
        std::string_view line = ppd.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        constexpr std::string_view kHead = "*Duplex ";
        if (!line.starts_with(kHead)) continue;
        line.remove_prefix(kHead.size());
        const auto stop = line.find_first_of("/:");
        std::string choice(line.substr(0, stop));
        while (!choice.empty() && choice.back() == ' ') choice.pop_back();
        if (!choice.empty()) out.push_back(choice);
    }
    return out;
}

std::vector<std::pair<std::string, std::string>> ppd_option_choices(std::string_view ppd, std::string_view option,
                                                                    std::string* def) {
    std::vector<std::pair<std::string, std::string>> out;
    const std::string head = "*" + std::string(option) + " ";
    const std::string dhead = "*Default" + std::string(option) + ":";
    std::size_t at = 0;
    while (at < ppd.size()) {
        std::size_t end = ppd.find('\n', at);
        if (end == std::string_view::npos) end = ppd.size();
        std::string_view line = ppd.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        auto trim = [](std::string s) {
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(0, 1);
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
            return s;
        };
        if (def && line.starts_with(dhead)) { *def = trim(std::string(line.substr(dhead.size()))); continue; }
        if (!line.starts_with(head)) continue;
        line.remove_prefix(head.size());
        const auto colon = line.find(':');
        if (colon == std::string_view::npos) continue;
        std::string_view spec = line.substr(0, colon);
        const auto slash = spec.find('/');
        std::string choice = trim(std::string(spec.substr(0, slash)));
        std::string label = slash == std::string_view::npos ? choice : trim(std::string(spec.substr(slash + 1)));
        if (label.empty()) label = choice;
        if (!choice.empty()) out.emplace_back(choice, label);
    }
    return out;
}

std::vector<PpdOption> ppd_options(std::string_view ppd) {
    std::vector<PpdOption> out;
    std::size_t at = 0;
    PpdOption* open = nullptr;
    auto trim = [](std::string s) {
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(0, 1);
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
        return s;
    };
    while (at < ppd.size()) {
        std::size_t end = ppd.find('\n', at);
        if (end == std::string_view::npos) end = ppd.size();
        std::string_view line = ppd.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.starts_with("*OpenUI *")) {
            std::string_view spec = line.substr(9);
            const auto colon = spec.find(':');
            spec = spec.substr(0, colon);
            const auto slash = spec.find('/');
            PpdOption o;
            o.keyword = trim(std::string(spec.substr(0, slash)));
            o.label = slash == std::string_view::npos ? o.keyword : trim(std::string(spec.substr(slash + 1)));
            out.push_back(o);
            open = &out.back();
            continue;
        }
        if (line.starts_with("*CloseUI")) { open = nullptr; continue; }
        if (!open) continue;
        const std::string dhead = "*Default" + open->keyword + ":";
        if (line.starts_with(dhead)) { open->def = trim(std::string(line.substr(dhead.size()))); continue; }
        const std::string head = "*" + open->keyword + " ";
        if (!line.starts_with(head)) continue;
        std::string_view spec = line.substr(head.size());
        spec = spec.substr(0, std::min(spec.find('/'), spec.find(':')));
        if (auto c = trim(std::string(spec)); !c.empty()) open->choices.push_back(c);
    }
    return out;
}

void ppd_custom_limits(std::string_view ppd, int& min_w, int& max_w, int& min_h, int& max_h) {
    min_w = max_w = min_h = max_h = 0;
    if (ppd.find("*CustomPageSize True") == std::string_view::npos) return;
    std::size_t at = 0;
    while (at < ppd.size()) {
        std::size_t end = ppd.find('\n', at);
        if (end == std::string_view::npos) end = ppd.size();
        std::string line(ppd.substr(at, end - at));
        at = end + 1;
        int order = 0;
        double lo = 0, hi = 0;
        char unit[16] = {0};
        auto pts = [](double p) { return static_cast<int>(std::lround(p * 2540.0 / 72.0)); };
        if (std::sscanf(line.c_str(), "*ParamCustomPageSize Width: %d %15s %lf %lf", &order, unit, &lo, &hi) == 4) {
            min_w = pts(lo);
            max_w = pts(hi);
        } else if (std::sscanf(line.c_str(), "*ParamCustomPageSize Height: %d %15s %lf %lf", &order, unit, &lo, &hi) == 4) {
            min_h = pts(lo);
            max_h = pts(hi);
        }
    }
}

std::string mm2(int hmm) {
    char b[32];
    std::snprintf(b, sizeof b, "%d.%02d", hmm / 100, std::abs(hmm % 100));
    return b;
}

std::string in3(int hmm) {
    char b[32];
    std::snprintf(b, sizeof b, "%.3f", hmm / 2540.0);
    std::string s = b;
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s;
}

MediaSize make_custom(const PrinterFacts& f, int w_hmm, int h_hmm) {
    if (w_hmm > h_hmm) std::swap(w_hmm, h_hmm);
    MediaSize m;
    m.w = w_hmm;
    m.h = h_hmm;
    m.pwg = "custom_" + mm2(w_hmm) + "x" + mm2(h_hmm) + "mm";
    m.label = "Custom " + mm2(w_hmm) + " \u00d7 " + mm2(h_hmm) + " mm";
    m.margins = f.general_margins;
    m.custom = true;
    m.custom_ppd = f.custom_ppd;
    m.borderless = f.custom_borderless;   // s046: sent as media-col with zero margins
    if (!m.borderless) {   // s049: a printer that does borderless on its own sheets gets asked for it here too
        bool any = f.borderless;
        for (const auto& x : f.media) any = any || x.borderless;
        m.borderless = m.borderless_unlisted = any;
    }
    return m;
}

std::vector<MediaSize> test_sheets(const PrinterFacts& f, const std::vector<SavedSize>& saved, int last_w, int last_h) {
    std::vector<MediaSize> out = f.media;
    for (const auto& z : saved) {
        if (!custom_misfit(f, z.w, z.h).empty()) continue;
        auto m = make_custom(f, z.w, z.h);
        m.label = z.name;
        if (std::none_of(out.begin(), out.end(), [&](const MediaSize& x) { return x.pwg == m.pwg; })) out.push_back(m);
    }
    if (last_w > 0 && last_h > 0 && custom_misfit(f, last_w, last_h).empty()) {
        auto m = make_custom(f, last_w, last_h);
        if (std::none_of(out.begin(), out.end(), [&](const MediaSize& x) { return x.pwg == m.pwg; })) out.push_back(m);
    }
    return out;
}

int parse_len_hmm(std::string t, bool inches) {
    for (auto& c : t)
        if (c == ',') c = '.';
    double v = 0;
    char extra = 0;
    if (std::sscanf(t.c_str(), "%lf %c", &v, &extra) < 1 || v <= 0 ||
        (extra && extra != 'm' && extra != 'i' && extra != '"'))
        return 0;
    const bool in = extra == 'i' || extra == '"' || (!extra && inches);
    return static_cast<int>(std::lround(v * (in ? 2540.0 : 100.0)));
}

std::string custom_misfit(const PrinterFacts& f, int w_hmm, int h_hmm) {
    if (!f.takes_custom()) return f.name + " takes no custom sizes.";
    if (w_hmm <= 0 || h_hmm <= 0) return "Type the width and height in mm.";
    if (w_hmm > h_hmm) std::swap(w_hmm, h_hmm);
    if (w_hmm < f.custom_min_w || w_hmm > f.custom_max_w || h_hmm < f.custom_min_h || h_hmm > f.custom_max_h)
        return f.name + " takes custom sizes from " + mm2(f.custom_min_w) + " to " + mm2(f.custom_max_w) +
               " mm wide and " + mm2(f.custom_min_h) + " to " + mm2(f.custom_max_h) + " mm long.";
    return {};
}

std::optional<std::pair<int, int>> parse_custom_pwg(const std::string& pwg) {
    double w = 0, h = 0;
    if (!pwg.starts_with("custom_") || std::sscanf(pwg.c_str(), "custom_%lfx%lfmm", &w, &h) != 2 || w <= 0 || h <= 0)
        return std::nullopt;
    return std::pair<int, int>{static_cast<int>(std::lround(w * 100)), static_cast<int>(std::lround(h * 100))};
}

std::string source_label(const std::string& k) {
    std::string s = k;
    for (auto& c : s)
        if (c == '-') c = ' ';
    if (s == "by pass tray") s = "by-pass tray";
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

std::vector<PaperSource> paper_sources(const PrinterFacts& f) {
    std::vector<PaperSource> out;
    if (!f.ppd_slots.empty()) {
        for (const auto& [k, l] : f.ppd_slots) out.push_back({k, l, true});
        return out;
    }
    for (const auto& s : f.sources) out.push_back({s, source_label(s), false});
    return out;
}

const PaperSource* find_source(const std::vector<PaperSource>& list, const std::string& key) {
    for (const auto& s : list)
        if (s.key == key) return &s;
    return nullptr;
}

std::vector<Level> ppd_levels(std::string_view ppd, std::string& def) {
    std::vector<Level> quality, resolution;
    std::string def_quality, def_resolution;
    std::size_t at = 0;
    while (at < ppd.size()) {
        std::size_t end = ppd.find('\n', at);
        if (end == std::string_view::npos) end = ppd.size();
        std::string_view line = ppd.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        auto starts = [&](std::string_view p) { return line.substr(0, p.size()) == p; };
        auto after_colon = [&] {
            std::size_t c = line.find(':');
            std::string v(c == std::string_view::npos ? "" : line.substr(c + 1));
            while (!v.empty() && std::isspace(static_cast<unsigned char>(v.front()))) v.erase(0, 1);
            while (!v.empty() && std::isspace(static_cast<unsigned char>(v.back()))) v.pop_back();
            return v;
        };
        if (starts("*DefaultcupsPrintQuality:")) { def_quality = after_colon(); continue; }
        if (starts("*DefaultResolution:")) { def_resolution = after_colon(); continue; }
        for (const char* opt : {"*cupsPrintQuality ", "*Resolution "}) {
            if (!starts(opt)) continue;
            std::string_view rest = line.substr(std::string_view(opt).size());
            const std::size_t colon = rest.find(':');
            if (colon == std::string_view::npos) break;
            std::string_view head = rest.substr(0, colon);
            const std::size_t slash = head.find('/');
            Level l;
            l.ppd_choice = std::string(head.substr(0, slash));
            l.name = slash == std::string_view::npos ? l.ppd_choice : std::string(head.substr(slash + 1));
            if (l.ppd_choice.empty()) break;
            const std::string_view value = rest.substr(colon + 1);
            if (opt[1] == 'c') {
                l.ppd_option = "cupsPrintQuality";
                l.key = lower(l.ppd_choice);
                if (l.key == "draft" || l.key == "normal" || l.key == "high") l.ipp = l.key;
                const std::size_t hw = value.find("HWResolution");
                if (hw != std::string_view::npos) {
                    int x = 0, y = 0;
                    const std::string v(value.substr(hw));
                    if (std::sscanf(v.c_str(), "HWResolution [ %d %d", &x, &y) == 2 ||
                        std::sscanf(v.c_str(), "HWResolution[%d %d", &x, &y) == 2) {
                        l.dpi = std::max(x, y);
                        l.dpi_x = x;
                        l.dpi_y = y;
                    }
                }
                quality.push_back(l);
            } else {
                l.ppd_option = "Resolution";
                l.key = lower(l.ppd_choice);
                l.dpi = dpi_of(l.ppd_choice);
                int x = 0, y = 0;
                if (std::sscanf(l.ppd_choice.c_str(), "%dx%d", &x, &y) == 2) { l.dpi_x = x; l.dpi_y = y; }
                else l.dpi_x = l.dpi_y = l.dpi;
                resolution.push_back(l);
            }
            break;
        }
    }
    if (!quality.empty()) { def = lower(def_quality); return quality; }
    if (resolution.size() > 1) { def = lower(def_resolution); return resolution; }
    def.clear();
    return {};
}

const Level* best_level(const PrinterFacts& f) {
    const Level* best = nullptr;
    for (const auto& l : f.levels) {
        if (!best || l.dpi > best->dpi || (l.dpi == best->dpi && l.ipp == "high")) best = &l;
    }
    return best;
}

const Level* find_level(const PrinterFacts& f, std::string_view key) {
    for (const auto& l : f.levels)
        if (l.key == key) return &l;
    return nullptr;
}

std::string level_label(const Level& l) {
    std::string name = l.name;
    std::string dpi;
    if (l.dpi_x && l.dpi_y && l.dpi_x != l.dpi_y) dpi = std::to_string(l.dpi_x) + " x " + std::to_string(l.dpi_y) + " dpi";
    else if (l.dpi) dpi = std::to_string(l.dpi) + " dpi";
    if (l.ppd_option == "Resolution") return dpi.empty() ? name : dpi;
    if (name == l.key && !name.empty()) name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
    return dpi.empty() ? name : dpi + " (" + name + ")";
}

int max_dpi(const PrinterFacts& f) {
    int best = 0;
    auto scan = [&](const std::vector<std::string>& list) {
        for (const auto& r : list) {
            int d = dpi_of(r);
            if (r.find("dpcm") != std::string::npos) d = static_cast<int>(d * 2.54 + 0.5);
            best = std::max(best, d);
        }
    };
    scan(f.resolutions);
    scan(f.raster_resolutions);
    if (!f.resolution_default.empty()) scan({f.resolution_default});
    for (const auto& l : f.levels) best = std::max(best, l.dpi);
    return best;
}

}  // namespace pmgr::core
