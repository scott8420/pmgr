#pragma once
// core/Registration.hpp -- s029: centring and back-up, Quire's method.
//
// Scott: "we might want to adds quires duplex calibrations in it too." Quire
// (s009) keeps, per press, where each side's image lands on the paper and
// corrects it by JOGGING: look at the sheet, move that side's image toward
// where it belongs a tenth of a millimetre a click, print, look again. pmgr
// does the same, per printer + sheet:
//
//   front   a shift for every front (one-sided jobs too): the engine's own
//           centring.
//   back    a shift for every back, kept for each flip edge (long / short),
//           because the two ways of turning a sheet put the back in two
//           different places. Plus whether that flip lands the back upside
//           down (Quire's DuplexBack): Turned pre-rotates the back's art half
//           a turn about the sheet's centre, which cancels the machine.
//
// Convention (Quire's): the side face-up and reading upright, +dx toward the
// RIGHT edge, +dy toward the TOP. Millimetres, a tenth at a time.
//
// The sheet (registration_sheet) is Quire's instrument made for a sheet as
// fed: hairlines through the paper's true centre (the crease), a crosshair,
// and two 10 mm scales set an inch off it, the across scale below and the
// down scale to the right; the back is the front mirrored (x -> W - x) so
// every mark sits behind its twin. Fold across the width and read where the
// crease crosses the across scale; fold across the height for down. Nothing
// on it is pre-compensated unless it is printed as a check. No GTK.

#include "core/Ruler.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pmgr::core {

struct SideShift {
    double dx_mm = 0, dy_mm = 0;   // +right, +up, on that side face-up
    bool zero() const;
    bool operator==(const SideShift&) const = default;
};

enum class BackTurn { Unknown, Aligned, Turned };   // never checked / same way up / upside down

// s032: one set of moves for one test-sheet design (Scott: "the test page is
// either for portrait or a landscape design. both are valid but needs to be
// different from the start"). Readings are in that design's own upright
// frame: + right / + up as the art reads.
struct Design {
    SideShift front;
    SideShift back_long, back_short;
    BackTurn turn_long = BackTurn::Unknown, turn_short = BackTurn::Unknown;
    bool operator==(const Design&) const = default;

    // `edge` is "long" or "short" (Preview's Sides); anything else -> long.
    SideShift& back(const std::string& edge) { return edge == "short" ? back_short : back_long; }
    const SideShift& back(const std::string& edge) const { return edge == "short" ? back_short : back_long; }
    BackTurn& turn(const std::string& edge) { return edge == "short" ? turn_short : turn_long; }
    BackTurn turn(const std::string& edge) const { return edge == "short" ? turn_short : turn_long; }
    bool identity() const;   // nothing to move or turn
};

// Per printer + sheet. The Design part itself is the portrait design (as
// saved before s032); `land` is the landscape one.
struct Registration : Design {
    std::string printer;   // CUPS queue
    std::string media;     // PWG sheet
    Design land;
    bool operator==(const Registration&) const = default;

    Design& design(bool landscape) { return landscape ? land : static_cast<Design&>(*this); }
    const Design& design(bool landscape) const { return landscape ? land : static_cast<const Design&>(*this); }
    bool identity() const { return Design::identity() && land.identity(); }
};

// What one page needs, in points on the paper (y DOWN, as Cairo draws):
// sent = C^-1( T( p + (dx, dy) ) ), T the half turn when `turn`.
struct PageFix {
    double dx_pt = 0, dy_pt = 0;
    bool turn = false;
    bool none() const { return dx_pt == 0 && dy_pt == 0 && !turn; }
};

// The fix for a front (back = false) or back page; duplex "" means one-sided
// (every page is a front). Null registration -> none. `landscape` picks the
// landscape design, whose moves are turned onto the paper as fed (s032).
PageFix page_fix(const Registration* r, const std::string& duplex, bool back, bool landscape = false);

// s032: whether the back's frame is the front's mirrored left-right (it is
// turned over an edge that runs up the art) or top-bottom (over one that runs
// across it). Portrait art + long edge and landscape art + short edge turn
// like a book: left-right, heads line up.
bool flips_like_book(const std::string& edge, bool landscape);

// Quire's jog: move a side by (dx, dy) mm and snap to a tenth so repeated
// clicks never gather float dust.
void jog(SideShift& s, double dx_mm, double dy_mm);

// s030: a typed offset: "1.5", "+1.50", "-0.4", "\u22120.4", "0.25 mm"; "" or
// anything else is nullopt. Kept to hundredths, exactly as typed.
std::optional<double> parse_signed_mm(std::string_view text);

// "1.50 mm right, 0.30 mm down", or "centred".
std::string describe(const SideShift& s);
const char* turn_words(BackTurn t);

// The test sheet, front or back. `stamp` lines go on it in bold (how it was
// sent, corrected or not).
// s032: `landscape` lays it out for landscape art (the layout's frame is the
// sheet turned; RulerLayout::turned set, so the writer turns it onto the
// paper as pmgr turns landscape art), and `edge` says how the back is turned
// over, which decides which way its marks mirror to sit behind their twins.
RulerLayout registration_sheet(const MediaSize& sheet, bool borderless, bool back,
                               const std::vector<std::string>& stamp, bool landscape = false,
                               const std::string& edge = "long");
inline constexpr int kRegScaleMm = 10;           // s030: each way of zero, in half mm
inline constexpr double kRegScaleOffset = 72.0;   // an inch off the crosshair

// The list, keyed by printer + media; registration.json beside calibration.json.
void registrations_put(std::vector<Registration>& list, const Registration& r);
const Registration* registrations_find(const std::vector<Registration>& list, const std::string& printer,
                                       const std::string& media);
std::string encode_registrations(const std::vector<Registration>& list);
std::vector<Registration> decode_registrations(const std::string& text);   // tolerant
std::vector<Registration> load_registrations(const std::string& file);
bool save_registrations(const std::string& file, const std::vector<Registration>& list);

}  // namespace pmgr::core
