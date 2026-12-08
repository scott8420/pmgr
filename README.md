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

**s002: the Printers page.** Every CUPS queue and what it can really do:
state, whether it shrinks pages by default, hardware margins, borderless, and
every sheet size with its printable area.

**s003: the ruler test.** One click prints rulers of known length at 100%
(or saves the PDF), so a steel rule shows whether anything still scales.

**s004: the print preview.** Open a PDF or an image (or `pmgr FILE`), see it
on the sheet to true proportions, place it centred or measured from an edge,
page through it, and print the composed sheet at 100%.

**s005: the dust-jacket check.** Will the jacket fit the sheet, and what is
the thickest spine that would? The Cairn demo pages are gone; the sidebar is
Printers, Preview, Dust jacket. (s053: the Dust jacket page was removed;
custom sizes and presets do that job.)

**s006: presets.** Save the printer, sheet, placement and scale under a name
("Super B jacket stock") and get them back in one pick.

**s007: text, RTF and ODT.** Plain text is laid out as Letter pages; RTF,
ODT, DOC and DOCX convert through LibreOffice if it is installed. Clear
unloads the file.

**s008: print feedback and the window colour.** Every print shows its CUPS
job live (waiting, printing, done, stopped, failed, with the reason) and can
be cancelled; menu Window colour... picks a Rouster tint or any colour.

**s009: calibration.** Type what the ruler test measured; pmgr stores the
printer's own scale per printer and sheet and undoes it on every print.

**s010: millimetre rulers.** The ruler test is all millimetres (200 mm
across, 230 mm down on Letter), and calibration takes mm.

**s011: print quality.** Preview picks the quality (High by default, the
printer's best) and sends it per job; a Use calibration switch prints a job
uncorrected when wanted. Both are kept in presets.

**s012: resolution in dpi.** The choices come from the queue's PPD with
their real dpi (600 dpi (High) on a Brother); each printer gets a Resolution
and a Use calibration default on the Printers page.

## First-pass features (from the concept)

- **Exact printing:** PDFs at 100%, `print-scaling=none` always set.
- **Printer facts:** real printable area, hardware margins, media sizes and
  borderless options from CUPS/IPP.
- **Calibration sheet:** print a ruler / registration sheet, enter the
  measurements, store scale, offset and skew per printer and paper.
- **Presets:** named settings per printer and paper.

## Build & run

```
./build.sh
./build/pmgr_selftest     # the GTK-free core
./build/pmgr_pdftest      # s018: the calibration as it lands in the sent PDF
./build/pmgr              # the app
```

Deps (Fedora): `gtkmm4.0-devel spdlog-devel cups-devel poppler-glib-devel cmake gcc-c++`.
Deps (Ubuntu/Debian): `libgtkmm-4.0-dev libspdlog-dev libcups2-dev libpoppler-glib-dev cmake g++`.
