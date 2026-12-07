// pmgr_selftest -- the headless core harness.
//
// A seed is only trustworthy if its paradigms are EXERCISED, not just described
// (CANON: "a claim in the doc isn't a fact until a consumer exercises it"). This
// runs the GTK-free core with no display, so a future you can trust the pump and
// the mapping before wiring any widget on top:
//   * Recents  -- move-to-front + trim + the JSON round-trip with stale-prune;
//   * TextMap  -- forward(selection) -> inverse(map_range) round-trips byte-exact
//                 across single-line / multi-line / cross-paragraph / UTF-8, and
//                 chrome lines are never landed on.
//
//   cmake --build build --target pmgr_selftest && ./build/pmgr_selftest

#include "core/Document.hpp"
#include "core/Printers.hpp"
#include "core/Ruler.hpp"
#include "core/Placement.hpp"
#include "core/Drawers.hpp"
#include "core/Recents.hpp"
#include "core/Shortcuts.hpp"
#include "core/Stones.hpp"
#include "core/Undo.hpp"
#include "core/TextMap.hpp"
#include "core/TileText.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace core = pmgr::core;

namespace {
int g_pass = 0, g_fail = 0;
void check(const std::string& name, bool ok, const std::string& detail = "") {
    if (ok) { ++g_pass; std::cout << "  PASS  " << name; }
    else    { ++g_fail; std::cout << "  FAIL  " << name; }
    if (!detail.empty()) std::cout << "  (" << detail << ")";
    std::cout << "\n";
}

// The FORWARD mapping, mirroring what a viewer's selection() would do: a
// (al,ac)-(cl,cc) mark -> V byte endpoints -> codepoint range + quote. Returns
// the byte endpoints too, so the round-trip through map_range can be exact.
struct Fwd { int cp_start, cp_end, bstart, bend; std::string quote, V; };
Fwd forward(const std::vector<core::FlatLine>& flat, int al, int ac, int cl, int cc) {
    std::vector<int> off;
    std::string V = core::visible_text(flat, off);
    int bstart = off[static_cast<std::size_t>(al)] +
                 std::min(ac, static_cast<int>(flat[static_cast<std::size_t>(al)].text.size()));
    int bend   = off[static_cast<std::size_t>(cl)] +
                 std::min(cc, static_cast<int>(flat[static_cast<std::size_t>(cl)].text.size()));
    std::string quote = V.substr(static_cast<std::size_t>(bstart),
                                 static_cast<std::size_t>(bend - bstart));
    int cps = core::utf8_length(V.substr(0, static_cast<std::size_t>(bstart)));
    int cpe = cps + core::utf8_length(quote);
    return {cps, cpe, bstart, bend, quote, V};
}

// Assert map_range inverts forward(): endpoints mapped back through byte_off
// reproduce the forward byte endpoints and reconstruct the same quote.
void roundtrip(const std::vector<core::FlatLine>& flat,
               int al, int ac, int cl, int cc, const std::string& what) {
    Fwd f = forward(flat, al, ac, cl, cc);
    std::vector<int> off;
    (void)core::visible_text(flat, off);
    core::LineCol s, e;
    const bool ok = core::map_range(flat, f.cp_start, f.cp_end, s, e);
    check("textmap: " + what + " maps", ok);
    if (!ok) return;
    const int rb0 = off[static_cast<std::size_t>(s.line)] + s.col;
    const int rb1 = off[static_cast<std::size_t>(e.line)] + e.col;
    check("textmap: " + what + " round-trips byte-exact",
          rb0 == f.bstart && rb1 == f.bend,
          std::to_string(rb0) + "," + std::to_string(rb1) +
          " vs " + std::to_string(f.bstart) + "," + std::to_string(f.bend));
    check("textmap: " + what + " reconstructs quote",
          f.V.substr(static_cast<std::size_t>(rb0),
                     static_cast<std::size_t>(rb1 - rb0)) == f.quote);
}
}  // namespace

int main() {
    std::cout << "pmgr_selftest -- recents pump + textmap mapping\n";

    // ── Undo -- the one door, two pictures, gestures, merging (s046) ──────────
    {
        std::cout << "\n-- undo --\n";
        using core::Stones;
        using core::Stone;
        using Clock = core::StoneJournal::Clock;
        using SnapMap = std::vector<std::pair<std::string, Stone>>;
        const auto snap = [](const Stones& s) {
            SnapMap out;
            for (const auto& id : s.ids()) out.emplace_back(id, *s.get(id));
            return out;
        };
        const auto names = [](const Stones& s) {
            std::string out;
            for (const auto& id : s.ids()) out += s.get(id)->name + ",";
            return out;
        };
        // A fixture: three stones, LOADED (not a user choice -- not undoable).
        struct Fix {
            Stones s;
            core::StoneJournal j{s};
            std::vector<std::string> sel;
            Fix() {
                s.set_door([this] { return j.open(); });
                j.set_selection_source([this] { return sel; });
                Stones::Loading load(s);
                for (const char* n : {"Ruby", "Jade", "Onyx"}) {
                    const auto id = s.fresh_id();
                    s.put(id, Stone{n, 3, s.pos_after({})});
                }
            }
        };

        // THE GATE. Every verb the page offers, from a fresh fixture: nothing
        // written with the door shut; at least one step; undoing them all puts
        // the model back exactly; redoing them all reproduces the result.
        for (const auto& v : core::stones::verbs()) {
            Fix f;
            const auto first = f.s.ids().front();
            const auto before = snap(f.s);
            v.run(f.j, f.s, first);
            const auto after = snap(f.s);
            const auto steps = f.j.size();
            check("gate/" + v.name + ": through the one door", f.s.strays() == 0,
                  std::to_string(f.s.strays()) + " stray write(s)");
            check("gate/" + v.name + ": is a step", steps > 0 && !(after == before));
            for (std::size_t i = 0; i < steps; ++i) f.j.undo();
            check("gate/" + v.name + ": undo puts it back exactly", snap(f.s) == before);
            for (std::size_t i = 0; i < steps; ++i) f.j.redo();
            check("gate/" + v.name + ": redo reproduces it", snap(f.s) == after);
        }
        {   // ...and the gate bites: a write around the door is counted.
            Fix f;
            const auto id = f.s.ids().front();
            f.s.put(id, Stone{"sneaky", 3, 0.5});
            check("gate: a write around the door is a stray", f.s.strays() == 1);
        }

        {   // Delete comes back whole, in its place, under its id, selected.
            Fix f;
            const auto ids = f.s.ids();
            f.sel = {ids[1]};
            core::stones::remove(f.j, f.s, ids[1]);
            f.sel = {ids[2]};      // the UI selects the neighbour...
            f.j.reselect(f.sel);   // ...and tells the step
            check("delete: gone", names(f.s) == "Ruby,Onyx,", names(f.s));
            check("delete: the label names it", f.j.undo_label() == "Delete “Jade”", f.j.undo_label());
            const auto r = f.j.undo();
            check("delete: undo -- back in its place", names(f.s) == "Ruby,Jade,Onyx,", names(f.s));
            check("delete: undo -- the same id", f.s.ids()[1] == ids[1]);
            check("delete: undo hands back its selection", r.selection == std::vector<std::string>{ids[1]});
            const auto r2 = f.j.redo();
            check("delete: redo -- gone again, the neighbour selected",
                  names(f.s) == "Ruby,Onyx," && r2.selection == std::vector<std::string>{ids[2]});
        }

        {   // Created records: undo removes, redo brings back the same id.
            Fix f;
            const auto first = f.s.ids()[0];
            const auto made = core::stones::add(f.j, f.s, "Opal", first);
            check("add: just after the one given", names(f.s) == "Ruby,Opal,Jade,Onyx,", names(f.s));
            f.j.undo();
            check("add: undone", !f.s.get(made));
            f.j.redo();
            check("add: redone, same id, same place", f.s.get(made) && names(f.s) == "Ruby,Opal,Jade,Onyx,");
        }

        {   // A no-op is not a step.
            Fix f;
            const auto id = f.s.ids()[0];
            core::stones::rename(f.j, f.s, id, "Ruby");
            core::stones::remove(f.j, f.s, "nope");
            core::stones::move_up(f.j, f.s, id);   // already first
            check("no-op: nothing kept", f.j.size() == 0 && !f.j.can_undo());
        }

        {   // Merging: arrows on the slider fold into one step inside the window.
            Fix f;
            const auto id = f.s.ids()[0];
            const auto t0 = Clock::now();
            core::stones::resize(f.j, f.s, id, 4);
            f.j.run("Size", {id}, [&] { auto v = *f.s.get(id); v.size = 5; f.s.put(id, v); }, "size:" + id,
                    t0 + std::chrono::milliseconds(400));
            f.j.run("Size", {id}, [&] { auto v = *f.s.get(id); v.size = 6; f.s.put(id, v); }, "size:" + id,
                    t0 + std::chrono::milliseconds(800));
            check("merge: three presses, one step", f.j.size() == 1, std::to_string(f.j.size()));
            f.j.run("Size", {id}, [&] { auto v = *f.s.get(id); v.size = 7; f.s.put(id, v); }, "size:" + id,
                    t0 + std::chrono::seconds(10));
            check("merge: after the window, a new step", f.j.size() == 2);
            f.j.undo();
            f.j.undo();
            check("merge: two undos, back to the start", f.s.get(id)->size == 3);
            // Another stone's key never merges into this one's step.
            Fix g;
            const auto a = g.s.ids()[0], b = g.s.ids()[1];
            core::stones::resize(g.j, g.s, a, 5);
            core::stones::resize(g.j, g.s, b, 5);
            check("merge: a different key is a different step", g.j.size() == 2);
            // Nor into a step that was undone.
            core::stones::resize(g.j, g.s, b, 6);
            g.j.undo();
            core::stones::resize(g.j, g.s, b, 7);
            check("merge: never into an undone step", g.j.size() == 2 && g.j.can_undo() && !g.j.can_redo());
            // Back to where it started inside the window: the step goes away.
            Fix h;
            const auto c = h.s.ids()[0];
            core::stones::resize(h.j, h.s, c, 4);
            core::stones::resize(h.j, h.s, c, 3);
            check("merge: there and back again is no step", h.j.size() == 0);
        }

        {   // A gesture is one step, however many writes the drag made.
            Fix f;
            const auto id = f.s.ids()[0];
            core::stones::drag_begin(f.j, f.s, id);
            for (int n = 4; n <= 9; ++n) core::stones::drag_to(f.j, f.s, id, n);
            check("gesture: open while dragging", f.j.in_gesture() && f.j.size() == 0);
            core::stones::drag_end(f.j);
            check("gesture: a six-write drag is one step", f.j.size() == 1 && f.s.get(id)->size == 9);
            f.j.undo();
            check("gesture: one undo, back to the start", f.s.get(id)->size == 3);
            // Escape mid-drag: back, and nothing kept.
            core::stones::drag_begin(f.j, f.s, id);
            core::stones::drag_to(f.j, f.s, id, 7);
            f.j.cancel();
            check("gesture: cancel puts it back and keeps nothing",
                  f.s.get(id)->size == 3 && !f.j.in_gesture() && f.j.can_redo());
            // Ctrl+Z mid-drag: the drag becomes a step, then is undone.
            core::stones::drag_begin(f.j, f.s, id);
            core::stones::drag_to(f.j, f.s, id, 2);
            f.j.undo();
            check("gesture: undo mid-drag closes the drag, then undoes it",
                  !f.j.in_gesture() && f.s.get(id)->size == 3 && f.j.can_redo());
            check("gesture: no stray writes", f.s.strays() == 0);
        }

        {   // A new step forgets the redo branch; Move keeps both stones in one step.
            Fix f;
            const auto ids = f.s.ids();
            core::stones::move_down(f.j, f.s, ids[0]);
            check("move: one step for both stones", f.j.size() == 1 && names(f.s) == "Jade,Ruby,Onyx,", names(f.s));
            f.j.undo();
            check("move: undone", names(f.s) == "Ruby,Jade,Onyx,");
            core::stones::rename(f.j, f.s, ids[2], "Coal");
            check("redo branch: a new step forgets it", !f.j.can_redo() && f.j.size() == 1);
        }

        {   // The cap: the oldest step falls off; the newest still undoes.
            Fix f;
            const auto id = f.s.ids()[0];
            for (std::size_t i = 0; i < core::StoneJournal::kMax + 20; ++i)
                core::stones::rename(f.j, f.s, id, "n" + std::to_string(i));
            check("cap: kMax steps kept", f.j.size() == core::StoneJournal::kMax);
            f.j.undo();
            check("cap: the newest still undoes", f.s.get(id)->name == "n" + std::to_string(core::StoneJournal::kMax + 18));
        }

        {   // on_change: the UI hears every journal change (labels, greying).
            Fix f;
            int heard = 0;
            f.j.set_on_change([&] { ++heard; });
            core::stones::rename(f.j, f.s, f.s.ids()[0], "X");
            f.j.undo();
            f.j.redo();
            f.j.clear();
            check("on_change: step, undo, redo, clear -- four", heard == 4, std::to_string(heard));
        }
    }

    // ── Drawers: at most one open, the scrim iff one is open ─────────────────
    {
        std::cout << "[drawers]\n";
        using Side = core::Drawers::Side;
        core::Drawers d;
        check("drawers: start closed, no scrim", d.open() == Side::None && !d.scrim());
        check("drawers: close when closed changes nothing", !d.close());
        check("drawers: toggle left opens it", d.toggle(Side::Left) && d.is_open(Side::Left) && d.scrim());
        check("drawers: toggle right closes left, opens right",
              d.toggle(Side::Right) && d.is_open(Side::Right) && !d.is_open(Side::Left));
        check("drawers: show the open one changes nothing", !d.show(Side::Right));
        check("drawers: toggle the open one closes it", d.toggle(Side::Right) && !d.scrim());
        d.show(Side::Left);
        check("drawers: close closes whichever is open", d.close() && d.open() == Side::None);
        check("drawers: None is never 'open'", !d.is_open(Side::None));
        // The keys the drawers advertise are wired: both toggles in the registry.
        int wired = 0;
        for (const auto& r : core::shortcut_registry())
            if (r.action == "win.toggle-left-drawer" || r.action == "win.toggle-right-drawer") ++wired;
        check("drawers: both toggles have a registered key", wired == 2);
    }

    // ── s002: printer facts (core/Printers) -- an ET-8550-shaped fixture ──────
    {
        check("media: letter parses to 8.5 x 11 in",
              [] { auto m = core::parse_pwg_media("na_letter_8.5x11in");
                   return m && m->w == 21590 && m->h == 27940 && m->label == "Letter"; }());
        check("media: A4 in mm",
              [] { auto m = core::parse_pwg_media("iso_a4_210x297mm");
                   return m && m->w == 21000 && m->h == 29700 && m->label == "A4"; }());
        check("media: Super B is 13 x 19 in",
              [] { auto m = core::parse_pwg_media("na_super-b_13x19in");
                   return m && m->w == 33020 && m->h == 48260 && m->label == "Super B"; }());
        check("media: landscape names come back portrait",
              [] { auto m = core::parse_pwg_media("na_5x7_7x5in"); return m && m->w < m->h; }());
        check("media: an unknown class gets its size as the label",
              [] { auto m = core::parse_pwg_media("custom_jacket_19x13in"); return m && m->label == "19 x 13 in"; }());
        check("media: custom_min / custom_max are ranges, not sizes",
              !core::parse_pwg_media("custom_min_3.5x5in") && !core::parse_pwg_media("custom_max_13x47.24in"));
        check("media: junk gives nothing",
              !core::parse_pwg_media("letter") && !core::parse_pwg_media("na_x_8.5x11ft") &&
              !core::parse_pwg_media("na_x_axbin"));

        core::Attrs a;
        a.values["printer-name"] = {"ET-8550"};
        a.values["printer-make-and-model"] = {"EPSON ET-8550 Series"};
        a.values["printer-state"] = {"idle"};
        a.values["printer-is-accepting-jobs"] = {"true"};
        a.values["media-supported"] = {"na_letter_8.5x11in", "iso_a4_210x297mm", "na_super-b_13x19in",
                                       "custom_min_3.5x5in", "custom_max_13x47.24in"};
        a.values["media-default"] = {"na_letter_8.5x11in"};
        a.values["media-top-margin-supported"] = {"0", "300"};
        a.values["media-bottom-margin-supported"] = {"0", "300"};
        a.values["media-left-margin-supported"] = {"0", "300"};
        a.values["media-right-margin-supported"] = {"0", "300"};
        a.values["print-scaling-supported"] = {"auto", "auto-fit", "fill", "fit", "none"};
        a.values["print-scaling-default"] = {"auto"};
        auto col = [](int w, int h, int m) {
            std::map<std::string, std::string> c;
            c["media-size.x-dimension"] = std::to_string(w);
            c["media-size.y-dimension"] = std::to_string(h);
            for (const char* k : {"media-top-margin", "media-bottom-margin", "media-left-margin", "media-right-margin"})
                c[k] = std::to_string(m);
            return c;
        };
        a.media_cols = {col(21590, 27940, 300), col(21590, 27940, 0), col(21000, 29700, 300),
                        col(33020, 48260, 300), col(33020, 48260, 0),
                        col(10160, 15240, 0),     // 4 x 6 borderless only, not in media-supported
                        col(0, 0, 300)};          // a custom range: skipped
        auto f = core::facts_from(a);
        check("facts: name, model, state", f.name == "ET-8550" && f.make_model == "EPSON ET-8550 Series" &&
                                           f.state == "idle" && f.accepting);
        check("facts: custom ranges are not sizes; extra col sizes are added",
              f.media.size() == 4, std::to_string(f.media.size()));
        check("facts: printer order kept", f.media.size() == 4 && f.media[0].label == "Letter" &&
                                           f.media[2].label == "Super B" && f.media[3].label == "4 x 6 in");
        check("facts: borderless printer", f.borderless);
        const auto* sb = f.find_media("na_super-b_13x19in");
        check("facts: Super B borderless with 3 mm bordered margins",
              sb && sb->borderless && sb->margins == core::Margins{300, 300, 300, 300});
        check("facts: A4 has no borderless entry", f.find_media("iso_a4_210x297mm") &&
                                                   !f.find_media("iso_a4_210x297mm")->borderless);
        check("facts: printable area of letter is 8.264 x 10.764 in",
              f.media[0].printable_w() == 21590 - 600 && core::fmt_in(f.media[0].printable_w()) == "8.264 in");
        check("facts: CUPS default scaling is auto, and none is offered",
              !f.scaling_off_by_default() && f.can_turn_scaling_off());

        core::Attrs bare;   // no media-col-database: margins fall back to the printer-wide smallest non-zero
        bare.values["media-supported"] = {"na_letter_8.5x11in"};
        bare.values["media-top-margin-supported"] = {"423"};
        bare.values["media-bottom-margin-supported"] = {"423"};
        bare.values["media-left-margin-supported"] = {"0", "318"};
        bare.values["media-right-margin-supported"] = {"318"};
        auto g = core::facts_from(bare);
        check("facts: without media-col, the printer-wide margins apply",
              g.media.size() == 1 && g.media[0].margins == core::Margins{423, 423, 318, 318} && !g.borderless);

        core::Attrs ppd;   // a PPD queue: CUPS names the borderless variant separately
        ppd.values["media-supported"] = {"na_letter_8.5x11in", "oe_letter-borderless_8.5x11in",
                                         "oe_super-b-borderless_13x19in"};
        auto h = core::facts_from(ppd);
        check("facts: a borderless variant is the same sheet, marked borderless",
              h.media.size() == 2 && h.media[0].label == "Letter" && h.media[0].borderless &&
              h.media[1].borderless && h.media[1].w == 33020);

        // ── s003: the ruler sheet ───────────────────────────────────────────
        auto within = [](const core::RulerLayout& L) {
            const double e = 1e-6;
            for (const auto& l : L.lines)
                for (double x : {l.x1, l.x2})
                    if (x < L.area_x - e || x > L.area_x + L.area_w + e) return false;
            for (const auto& l : L.lines)
                for (double y : {l.y1, l.y2})
                    if (y < L.area_y - e || y > L.area_y + L.area_h + e) return false;
            for (const auto& t : L.texts)
                if (t.x < L.area_x || t.x > L.area_x + L.area_w || t.y < L.area_y || t.y > L.area_y + L.area_h)
                    return false;
            return true;
        };
        {
            core::RulerRequest rq;
            rq.sheet = *f.find_media("na_letter_8.5x11in");
            rq.printer = "ET-8550";
            auto L = core::ruler_layout(rq);
            check("ruler: letter sheet is 612 x 792 pt", L.sheet_w == 612 && L.sheet_h == 792);
            check("ruler: letter gets the concept's 8 in line", L.inches_h == 8, std::to_string(L.inches_h));
            check("ruler: the top line is exactly 8 x 72 pt long",
                  !L.lines.empty() && L.lines[0].x2 - L.lines[0].x1 == 8 * 72.0);
            check("ruler: a vertical ruler of at least 8 in fits", L.inches_v >= 8, std::to_string(L.inches_v));
            check("ruler: 1/8 in ticks on the top ruler (8 x 8 + 1)",
                  std::count_if(L.lines.begin(), L.lines.end(), [&](const core::RulerLine& l) {
                      return l.y1 == L.ruler_h_y && l.x1 == l.x2; }) == 65);
            check("ruler: bordered -- every mark and word inside the printable area", within(L));
            auto clear_corners = [](const core::RulerLayout& R) {
                // nothing but the marks themselves inside the 1/2 in + arm squares at the corners
                const double c = 36 + 14 + 0.5;
                for (const auto& l : R.lines) {
                    if (l.width == 0.35 && (l.x1 == 36 || l.x1 == R.sheet_w - 36) && (l.y1 == 36 || l.y1 == R.sheet_h - 36))
                        continue;
                    for (auto [x, y] : {std::pair{l.x1, l.y1}, std::pair{l.x2, l.y2}}) {
                        const bool cx = x < c || x > R.sheet_w - c, cy = y < c || y > R.sheet_h - c;
                        if (cx && cy && y > 36 - 1 && y < R.sheet_h - 36 + 1) return false;
                    }
                }
                for (const auto& t : R.texts) {
                    const bool cx = t.x < c || t.x > R.sheet_w - c, cy = t.y > 30 && (t.y < c || t.y > R.sheet_h - c);
                    if (cx && cy) return false;
                }
                return true;
            };
            check("ruler: nothing drawn over the corner marks", clear_corners(L));
            check("ruler: the metric ruler is whole centimetres", L.mm_h % 10 == 0 && L.mm_h >= 200);

            rq.sheet = *f.find_media("na_super-b_13x19in");
            auto S = core::ruler_layout(rq);
            check("ruler: Super B gets a 12 in line", S.inches_h == 12, std::to_string(S.inches_h));
            rq.borderless = true;
            auto B = core::ruler_layout(rq);
            check("ruler: borderless -- the printable area is the whole sheet",
                  B.area_x == 0 && B.area_w == B.sheet_w && within(B));
            check("ruler: borderless -- all four corner marks (8 lines)",
                  std::count_if(B.lines.begin(), B.lines.end(), [&](const core::RulerLine& l) {
                      return l.width == 0.35 && (std::abs(l.x1 - 36) < 1e-6 || std::abs(l.x1 - (B.sheet_w - 36)) < 1e-6) &&
                             (std::abs(l.y1 - 36) < 1e-6 || std::abs(l.y1 - (B.sheet_h - 36)) < 1e-6); }) == 8);
        }
        {
            auto has = [](const std::vector<std::pair<std::string, std::string>>& o, const std::string& k,
                          const std::string& v) {
                return std::find(o.begin(), o.end(), std::make_pair(k, v)) != o.end();
            };
            const auto* letter = f.find_media("na_letter_8.5x11in");
            auto o1 = core::job_options(*letter, false);
            check("job: scaling off and fit-to-page off, always",
                  has(o1, "print-scaling", "none") && has(o1, "fit-to-page", "false"));
            check("job: bordered sends the sheet's media name", has(o1, "media", "na_letter_8.5x11in"));
            auto o2 = core::job_options(h.media[0], true);
            check("job: borderless on a PPD queue uses its borderless name",
                  has(o2, "media", "oe_letter-borderless_8.5x11in") && has(o2, "print-scaling", "none"));
            auto o3 = core::job_options(*letter, true);
            check("job: borderless on an IPP queue sends media-col with zero margins",
                  o3.size() == 3 && o3[2].first == "media-col" &&
                  o3[2].second.find("x-dimension=21590") != std::string::npos &&
                  o3[2].second.find("media-left-margin=0") != std::string::npos);
        }

        // ── s004: placement ─────────────────────────────────────────────────
        {
            using core::HAnchor; using core::VAnchor;
            const double SW = 936, SH = 1368;                  // Super B
            const core::Rect area{8.5, 8.5, SW - 17, SH - 17};
            core::Placement c;                                 // centred, 100%
            auto r = core::place(612, 792, SW, SH, area, c);   // a Letter page on Super B
            check("place: centred Letter on Super B -- 2.25 in each side, 4.25 in top and bottom",
                  r.left == 162 && r.right == 162 && r.top == 288 && r.bottom == 288 && r.on_sheet && r.in_area);
            check("place: 100% means the page's own size", r.content.w == 612 && r.content.h == 792);
            core::Placement tl{HAnchor::Left, VAnchor::Top, 36, 72, 1.0};
            r = core::place(612, 792, SW, SH, area, tl);
            check("place: from the top-left -- 1/2 in from the left, 1 in from the top",
                  r.content.x == 36 && r.content.y == 72 && r.right == SW - 36 - 612);
            core::Placement br{HAnchor::Right, VAnchor::Bottom, 18, 18, 1.0};
            r = core::place(612, 792, SW, SH, area, br);
            check("place: from the bottom-right edge", r.right == 18 && r.bottom == 18 &&
                                                      r.content.x == SW - 18 - 612);
            core::Placement half{HAnchor::Centre, VAnchor::Centre, 0, 0, 0.5};
            r = core::place(612, 792, SW, SH, area, half);
            check("place: 50% halves the page and stays centred",
                  r.content.w == 306 && r.content.h == 396 && r.left == r.right && r.top == r.bottom);
            r = core::place(SW, SH, SW, SH, area, c);
            check("place: a sheet-sized page is on the sheet but outside a bordered area",
                  r.on_sheet && !r.in_area);
            r = core::place(SW, SH, SW, SH, core::Rect{0, 0, SW, SH}, c);
            check("place: ... and inside a borderless one", r.on_sheet && r.in_area);
            core::Placement off{HAnchor::Left, VAnchor::Top, -10, 0, 1.0};
            r = core::place(612, 792, SW, SH, area, off);
            check("place: off the left edge is caught", !r.on_sheet && r.left == -10);
            r = core::place(1000, 792, 612, 792, core::Rect{0, 0, 612, 792}, c);
            check("place: wider than the sheet is caught", !r.on_sheet && r.left < 0 && r.right < 0);
        }

        check("fmt: inches and mm", core::fmt_in(21590) == "8.5 in" && core::fmt_mm(21590) == "215.9 mm" &&
                                    core::fmt_size(33020, 48260) == "13 x 19 in (330.2 x 482.6 mm)");
    }

    std::cout << "-----------------------------------------------\n";

    // -- Recents: list ops + JSON round-trip with prune -----------------------
    {
        std::vector<std::string> l;
        core::recents_add(l, "/a");
        core::recents_add(l, "/b");
        core::recents_add(l, "/c");
        check("recents: newest first", l.size() == 3 && l.front() == "/c");
        core::recents_add(l, "/a");
        check("recents: re-add moves to front (no dup)",
              l.size() == 3 && l.front() == "/a");
        core::recents_add(l, "/x/");
        check("recents: trailing slash normalised",
              std::find(l.begin(), l.end(), "/x") != l.end() &&
              std::find(l.begin(), l.end(), "/x/") == l.end());
        std::vector<std::string> cap;
        for (int i = 0; i < 20; ++i)
            core::recents_add(cap, "/p" + std::to_string(i), 8);
        check("recents: trim to max (8)", cap.size() == 8 && cap.front() == "/p19");

        const std::string base =
            (std::filesystem::temp_directory_path() / "pmgr_selftest_recents").string();
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        const std::string live = base + "/live";
        std::filesystem::create_directories(live, ec);
        const std::string file = base + "/recent.json";

        std::vector<std::string> to_save = {live, base + "/GONE"};
        check("recents: save ok", core::save_recents(file, to_save));
        auto loaded = core::load_recents(file);
        check("recents: load prunes the missing path",
              loaded.size() == 1 && loaded.front() == live);
        check("recents: missing file -> empty",
              core::load_recents(base + "/nope.json").empty());
    }

    // -- s002: the document-lifecycle stone ------------------------------------
    std::cout << "\n-- document lifecycle (s002) --\n";
    {
        // The shared naming rule (menu, Recent page, welcome page).
        const auto lab = core::recents_labels({"/home/s/notes.txt", "/home/s/work/notes.txt", "/home/s/plan.txt"});
        check("recents labels: unique names stay bare", lab.size() == 3 && lab[2] == "plan.txt", lab.size() == 3 ? lab[2] : "");
        check("recents labels: a clash gets its parent folder",
              lab[0] == "notes.txt  (s)" && lab[1] == "notes.txt  (work)", lab[0] + " | " + lab[1]);
        check("recents labels: trailing slash still names it",
              core::recents_labels({"/x/Proj/"}).front() == "Proj");
        check("recents labels: no entries, no labels", core::recents_labels({}).empty());

        core::DocState d;
        check("title: closed -> just the app", core::window_title("pmgr", d) == "pmgr");
        d.open = true;
        check("title: untitled", core::window_title("pmgr", d) == "Untitled \u2014 pmgr", core::window_title("pmgr", d));
        d.path = "/home/s/notes.txt";
        check("title: the file's stem", core::window_title("pmgr", d) == "notes \u2014 pmgr", core::window_title("pmgr", d));
        d.dirty = true;
        check("title: a dot while unsaved", core::window_title("pmgr", d) == "\u2022 notes \u2014 pmgr", core::window_title("pmgr", d));
        d.path = "/home/s/.bashrc";
        check("title: a dotfile is named, not blank", core::doc_display_name(d) == ".bashrc", core::doc_display_name(d));

        check("utf8: ascii + accents + emoji", core::valid_utf8("plain caf\u00e9 \U0001F600"));
        check("utf8: a lone continuation byte is refused", !core::valid_utf8(std::string("a\x80" "b")));
        check("utf8: an overlong NUL is refused", !core::valid_utf8(std::string("\xC0\x80")));
        check("utf8: a surrogate is refused", !core::valid_utf8(std::string("\xED\xA0\x80")));
        check("utf8: a cut-off sequence is refused", !core::valid_utf8(std::string("ok\xE2\x82")));

        const auto base = std::filesystem::temp_directory_path() / "pmgr_selftest_doc";
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
        std::filesystem::create_directories(base, ec);
        const std::string f = (base / "a.txt").string();
        const std::string body = "line one\nl\u00EFne two\n";
        std::string why, back;
        check("doc io: write", core::write_text_file(f, body, why), why);
        check("doc io: no .tmp left behind", !std::filesystem::exists(f + ".tmp"));
        check("doc io: read round-trips byte-exact", core::read_text_file(f, back, why) && back == body, why);
        check("doc io: overwrite replaces", core::write_text_file(f, "x", why) && core::read_text_file(f, back, why) && back == "x");
        check("doc io: a missing file says so", !core::read_text_file((base / "nope.txt").string(), back, why) && !why.empty(), why);
        check("doc io: a folder is refused", !core::read_text_file(base.string(), back, why), why);
        { std::ofstream bin(base / "b.bin", std::ios::binary); bin << std::string("\xFF\xFE\x00\x01", 4); }
        check("doc io: binary is refused, not shown", !core::read_text_file((base / "b.bin").string(), back, why), why);
        check("doc io: an unwritable folder fails cleanly",
              !core::write_text_file((base / "no_such_dir" / "c.txt").string(), "x", why), why);
        std::filesystem::remove_all(base, ec);

        // The commands that need a document: Close is one, and each with a key
        // is a wired registry row, so greying it greys the key too.
        const auto& da = core::doc_actions();
        check("doc actions: close is a document command",
              std::find(da.begin(), da.end(), "close") != da.end());
        int keyed = 0;
        for (const auto& r : core::shortcut_registry())
            for (const auto& a : da)
                if (r.action == "win." + a && !r.accels.empty()) ++keyed;
        check("doc actions: save, save-as, close all have keys", keyed == 3, std::to_string(keyed));
        bool ctrl_w = false;
        for (const auto& r : core::shortcut_registry())
            if (r.action == "win.close") ctrl_w = std::find(r.accels.begin(), r.accels.end(), "<Ctrl>w") != r.accels.end();
        check("doc actions: Close is Ctrl+W", ctrl_w);
    }

    // -- TextMap: forward/inverse round-trip ----------------------------------
    {
        // A scene as a viewer flattens it:
        //   0 "The Cellar"     title  (non-prose)
        //   1 ""               gap    (non-prose)
        //   2 "She opened the" prose, para_start   <- para 1, wrap 1
        //   3 "old iron door." prose               <- para 1, wrap 2
        //   4 "Caf\u00e9 dust." prose, para_start  <- para 2 (UTF-8: é)
        std::vector<core::FlatLine> flat = {
            {"The Cellar",     false, false},
            {"",               false, false},
            {"She opened the", true,  true },
            {"old iron door.", true,  false},
            {"Caf\xC3\xA9 dust.", true, true },
        };
        roundtrip(flat, 2, 0, 2, 14, "single line");
        roundtrip(flat, 2, 4, 3, 8,  "multi-line (soft wrap)");
        roundtrip(flat, 2, 0, 4, 10, "cross-paragraph");
        roundtrip(flat, 4, 0, 4, 6,  "UTF-8 span (accented)");

        // Chrome is never landed on: a range covering all prose starts on line 2.
        std::vector<int> off;
        (void)core::visible_text(flat, off);
        core::LineCol s, e;
        core::map_range(flat, 0, 3, s, e);
        check("textmap: start snaps to prose, never chrome", s.line == 2);

        // Degenerate / empty inputs fail cleanly.
        check("textmap: empty range rejected", !core::map_range(flat, 5, 5, s, e));
        std::vector<core::FlatLine> no_prose = {{"Title", false, false}};
        check("textmap: no prose -> false", !core::map_range(no_prose, 0, 3, s, e));
    }
    // -- Shortcuts: the registry paradigm, exercised ---------------------------
    // A seed's claim isn't a fact until a consumer exercises it. The registry's
    // whole promise is that a key and its advertised row can't drift, because
    // both read one list -- so the guard that matters is pure and lives here:
    // no two chords may collide. (App wires from this same list; ShortcutsDialog
    // renders from it.)
    {
        namespace sc = pmgr::core;

        check("shortcuts: format_accel renders modifiers + key",
              sc::format_accel("<Ctrl><Shift>n") == "Ctrl+Shift+N",
              sc::format_accel("<Ctrl><Shift>n"));
        check("shortcuts: format_accel maps a named key to its glyph",
              sc::format_accel("<Ctrl>question") == "Ctrl+?",
              sc::format_accel("<Ctrl>question"));

        {
            sc::ShortcutSpec derived; derived.accels = {"<Ctrl>question", "<Ctrl>slash"};
            check("shortcuts: display_keys derives + joins accels",
                  derived.display_keys() == "Ctrl+?  /  Ctrl+/",
                  derived.display_keys());
            sc::ShortcutSpec doc; doc.keys = "Click a recent";
            check("shortcuts: display_keys prefers an explicit key string",
                  doc.display_keys() == "Click a recent");
        }

        check("shortcuts: registry is populated",
              !sc::shortcut_registry().empty(),
              std::to_string(sc::shortcut_registry().size()) + " specs");
        check("shortcuts: registry is accel-collision-free",
              sc::find_accel_collisions().empty(),
              sc::find_accel_collisions().empty()
                  ? "clean" : sc::find_accel_collisions().front());

        // Sections authored A-Z + contiguous: the dialog walks linearly and
        // starts a heading on change, so a stray out-of-order row would split a
        // section into two headings.
        {
            std::vector<std::string> secs;
            for (const auto& r : sc::shortcut_registry())
                if (secs.empty() || secs.back() != r.section) secs.push_back(r.section);
            std::vector<std::string> sorted = secs;
            std::sort(sorted.begin(), sorted.end());
            check("shortcuts: sections are contiguous and A-Z ordered", secs == sorted);
        }

        // The doc-only half of the paradigm: a gesture row documents without
        // binding (no accels), but must still show keys.
        {
            bool ok = true, saw_doc_only = false;
            for (const auto& r : sc::shortcut_registry())
                if (r.action.empty()) {
                    saw_doc_only = true;
                    if (!r.accels.empty() || r.keys.empty()) ok = false;
                }
            check("shortcuts: a doc-only row binds nothing but still displays keys",
                  ok && saw_doc_only);
        }
    }


    // ── The quick-settings-tile stone: the app side of what the tile sends ──
    // The SAME cases tools/test_extension_lib.mjs runs against lib.js, so the
    // shell's cleaning and the app's can't drift apart unnoticed.
    {
        namespace tile = core::tile;
        using W = tile::Where;
        check("tile: CRLF -> LF, trailing blanks off, ends trimmed",
              tile::cleaned("  One.  \r\nTwo. \t\r\n") == "One.\nTwo.");
        check("tile: blank runs squeezed to one blank line",
              tile::cleaned("A.\n\n\n\nB.") == "A.\n\nB.");
        check("tile: blanks inside a line are kept",
              tile::cleaned("a  b\tc") == "a  b\tc");
        check("tile: lone CR is a line break",
              tile::cleaned("a\rb") == "a\nb");
        {
            auto r = tile::request("   ", W::Line);
            check("tile: empty line -> nothing, no error", r.text.empty() && r.error.empty());
        }
        check("tile: empty clipboard / selection -> its own error",
              tile::request("", W::Clipboard).error == "The clipboard has no text." &&
              tile::request("\n", W::Selection).error == "Nothing is selected.");
        check("tile: text -> cleaned text",
              tile::request(" The ball was thrown by Sam. ").text == "The ball was thrown by Sam.");
        {
            auto over = tile::request(std::string(tile::kMaxChars + 1, 'x'));
            check("tile: too long -> error, nothing taken", over.text.empty() && !over.error.empty());
            check("tile: exactly the cap is fine",
                  tile::request(std::string(tile::kMaxChars, 'x')).text.size() == tile::kMaxChars);
        }
        check("tile: the cap counts characters, not bytes",
              tile::codepoints("\xc3\xa9t\xc3\xa9") == 3);   // "été"
    }

    std::cout << "-----------------------------------------------\n";
    std::cout << g_pass << " pass / " << g_fail << " fail\n";
    return g_fail == 0 ? 0 : 1;
}
