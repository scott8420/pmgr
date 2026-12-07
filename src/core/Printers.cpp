#include "core/Printers.hpp"

#include <algorithm>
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
    return f;
}

std::string fmt_in(int hmm) { return trim_number(hmm / double(kHmmPerInch), 3) + " in"; }
std::string fmt_mm(int hmm) { return trim_number(hmm / 100.0, 1) + " mm"; }

std::string fmt_size(int w, int h) {
    return trim_number(w / double(kHmmPerInch), 3) + " x " + trim_number(h / double(kHmmPerInch), 3) + " in (" +
           trim_number(w / 100.0, 1) + " x " + trim_number(h / 100.0, 1) + " mm)";
}

}  // namespace pmgr::core
