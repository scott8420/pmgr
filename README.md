# pmgr

A small print manager whose one job is to put exactly what the layout says onto
paper, at 100%, every time.

Linux printing has several layers (the app, the GTK print dialog, CUPS filters,
the driver or firmware), and any of them can quietly scale a job to fit. pmgr
states exact size at every layer (`print-scaling=none`, no fit-to-page anywhere)
and then calibrates only the true mechanical error that is left, per printer and
paper.

## Status

**s000: seeded from Cairn and renamed.** This tree is the Cairn seed (C++23,
gtkmm 4) as it stood at Cairn s002, renamed to pmgr in one pass: the binary
`pmgr`, the app ID `io.github.scott8420.Pmgr`, the `pmgr` namespace, the
`pmgr_core` / `pmgr_selftest` targets, the resources, the desktop entry, D-Bus
service and the quick-settings tile (`pmgr-tile@scott8420.github.io`). Comments
that say where a piece came from still name Cairn. No print code yet. The
concept, the plan and the seed's own docs live outside the repo in the
workspace `docs/`.

**s001: the look and the icon.** pmgr is a utility, so it wears the Rouster
look (dark, teal). `PMGR_LOOK=0 ./build/pmgr` shows the plain shell. The icon is
a printer.

## First-pass features (from the concept)

- **Exact printing:** PDFs at 100%, `print-scaling=none` always set.
- **Printer facts:** real printable area, hardware margins, media sizes and
  borderless options from CUPS/IPP.
- **Calibration sheet:** print a ruler / registration sheet, enter the
  measurements, store scale, offset and skew per printer and paper.
- **Presets:** named settings per printer and paper.
- **Dust-jacket check:** confirm a jacket (trim, spine, flaps) fits the sheet.

## Build & run

```
./build.sh
./build/pmgr_selftest     # the GTK-free core
./build/pmgr              # the app
```

Deps (Fedora): `gtkmm4.0-devel spdlog-devel cmake gcc-c++`.
Deps (Ubuntu/Debian): `libgtkmm-4.0-dev libspdlog-dev cmake g++`.
