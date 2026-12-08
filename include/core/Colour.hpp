#pragma once
// core/Colour.hpp -- the window colour as data (s008). No GTK.
//
// The look paints each window with a tint: a soft accent glow over a dark
// three-stop gradient (resources/look.css, window.look.tint-<name>). Scott can
// pick one of the twelve Rouster tints, or any colour of his own; a custom
// colour becomes a generated rule for window.look.tint-custom whose dark
// stops share the colour's hue. The choice lives in ~/.config/pmgr/settings.json.

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pmgr::core::colour {

struct Rgb {
    int r = 0, g = 0, b = 0;   // 0..255
    bool operator==(const Rgb&) const = default;
};

// "#rrggbb" or "rrggbb" (any case); "#rgb" too. nullopt when it is not a colour.
std::optional<Rgb> parse_hex(std::string_view s);
std::string to_hex(Rgb c);   // "#rrggbb", lower case

// One tint: the accent glow and the three gradient stops, as look.css has them.
struct Tint {
    std::string name;
    Rgb accent;
    Rgb a, b, c;   // 0%, 55%, 100%
};

// The twelve built-in tints, in look.css order (matches core::look::tints()).
const std::vector<Tint>& builtin();
const Tint* find(std::string_view name);

// A tint made from any colour: the accent is the colour itself, the stops are
// dark shades of its hue (the same lightness the built-ins use).
Tint derive(Rgb accent);

// The CSS rule for window.look.tint-custom painted with derive(accent).
std::string custom_css(Rgb accent);

// What is saved: the tint name ("teal", ... or "custom") and the custom colour.
struct Settings {
    std::string tint = "teal";
    std::string custom = "#2dd4bf";   // kept even while a built-in is chosen
    int brightness = 0;   // s055 (Scott: "how dark the window looks"): -50 darker .. +50 lighter
    bool operator==(const Settings&) const = default;
};

// The window class for a Settings ("tint-teal", "tint-custom"); an unknown
// name or a bad custom colour falls back to teal.
std::string css_class(const Settings& s);

// s055: the chosen tint (built-in or custom) with its background stops made
// lighter or darker by s.brightness, as a rule for window.look.<class>.shade
// (more specific than look.css's, so it wins). The glow is left alone.
Tint shaded(const Tint& t, int brightness);
std::string tint_css(const Settings& s);

std::string encode(const Settings& s);
Settings decode(const std::string& text);   // anything unreadable: defaults
Settings load(const std::string& file);
bool save(const std::string& file, const Settings& s);

}  // namespace pmgr::core::colour
