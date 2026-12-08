cmake_minimum_required(VERSION 3.20)
project(pmgr VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTKMM REQUIRED gtkmm-4.0)
# s004: poppler-glib renders PDF pages for the preview and the composed sheet
# (Fedora: poppler-glib-devel; Ubuntu/Debian: libpoppler-glib-dev).
pkg_check_modules(POPPLER REQUIRED poppler-glib)
find_package(spdlog REQUIRED)
# s002: libcups (Fedora: cups-devel; Ubuntu/Debian: libcups2-dev) -- pmgr asks CUPS for its queues.
find_package(Cups REQUIRED)

# ── pmgr_core -- the GTK-free core (the model side of the one real seam) ──────
# No gtkmm on this library's link line, BY DESIGN: a stray UI include under
# core/ fails to compile, so the seam is enforced by the build graph and the
# core stays headless-testable. (docs/two-layer-seam.md.)
add_library(pmgr_core STATIC
    src/core/Recents.cpp
    # The SHORTCUT-REGISTRY paradigm: one list, two consumers (App wires accels
    # from it, ShortcutsDialog renders from it) so a key and its advertised row
    # can't drift. GTK-free, so it lives in core and the selftest guards it
    # headless -- a pure test proves no two chords collide.
    src/core/Shortcuts.cpp
    # The LOOK stone: page states, the tint list, the sidebar as data.
    # docs/the-look.md.
    src/core/Look.cpp
    # s002: what a printer really is -- IPP attributes -> facts. No CUPS here;
    # Cups.cpp (app side) flattens the IPP response into core::Attrs.
    src/core/Printers.cpp
    # s003: the ruler test sheet as geometry + the job options (scaling off).
    src/core/Ruler.cpp
    # s004: where the content lands on the sheet -- the preview and the
    # composed PDF both use it.
    src/core/Placement.cpp
    # s005: the dust-jacket check.
    src/core/Jacket.cpp
    # s006: named print settings and their JSON pump.
    src/core/Presets.cpp
    src/core/Colour.cpp
    src/core/Calibration.cpp
    src/core/Registration.cpp
    src/core/PrinterPrefs.cpp
)
target_include_directories(pmgr_core PUBLIC include)
# Vendored nlohmann/json (header-only, MIT), PRIVATE -- an implementation detail
# of the pump, no consumer inherits the include (CANON: surprise-free build).
target_include_directories(pmgr_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)

# ── Headless selftest -- exercises the core with no display ────────────────────
add_executable(pmgr_selftest src/selftest.cpp)
target_link_libraries(pmgr_selftest PRIVATE pmgr_core)

# s018: the calibration as it lands in the PDF pmgr sends (Cairo + zlib,
# still headless). Run it with the selftest.
pkg_check_modules(CAIROMM REQUIRED cairomm-1.16)
find_package(ZLIB REQUIRED)
add_executable(pmgr_pdftest src/pdftest.cpp src/RulerPdf.cpp)
target_include_directories(pmgr_pdftest PRIVATE include ${CAIROMM_INCLUDE_DIRS})
target_link_libraries(pmgr_pdftest PRIVATE pmgr_core ${CAIROMM_LIBRARIES} ZLIB::ZLIB Cups::Cups)
target_link_directories(pmgr_pdftest PRIVATE ${CAIROMM_LIBRARY_DIRS})

# ── App resources (gresource) -- the RESOURCE-PIPELINE paradigm ────────────────
# glib-compile-resources embeds resources/pmgr.gresource.xml into a C source;
# App::on_activate registers it and points the icon theme at the bundle so
# set_icon_name("pmgr-logo-symbolic") resolves out of the binary. The generated
# .c compiles as C (project enables C above) so pmgr_resources_get_resource()
# has C linkage, matching the extern "C" prototype in App.cpp. Adding an icon:
# drop the .svg in resources/icons/scalable/apps/, list it in the .xml, rebuild.
# (docs/resources-and-dialog-lifetime.md)
find_program(GLIB_COMPILE_RESOURCES glib-compile-resources REQUIRED)
set(PMGR_GRESOURCE_XML "${CMAKE_CURRENT_SOURCE_DIR}/resources/pmgr.gresource.xml")
set(PMGR_RESOURCES_C   "${CMAKE_CURRENT_BINARY_DIR}/pmgr-resources.c")
file(GLOB PMGR_RESOURCE_FILES
     "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/scalable/apps/*.svg"
     "${CMAKE_CURRENT_SOURCE_DIR}/resources/*.css")
add_custom_command(
    OUTPUT  "${PMGR_RESOURCES_C}"
    COMMAND "${GLIB_COMPILE_RESOURCES}"
            --target "${PMGR_RESOURCES_C}"
            --generate-source
            --c-name pmgr_resources
            pmgr.gresource.xml
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/resources"
    DEPENDS "${PMGR_GRESOURCE_XML}" ${PMGR_RESOURCE_FILES}
    COMMENT "Compiling gresource bundle (pmgr-resources.c)"
    VERBATIM)

# ── pmgr -- the GTK app ───────────────────────────────────────────────────────
# The Shell is a SPLIT CLASS across TUs by category (see the index in
# include/Shell.hpp); all parts compile into the one pmgr::Shell.
add_executable(pmgr
    ${PMGR_RESOURCES_C}
    src/main.cpp
    src/App.cpp
    # Follows the desktop's light/dark preference (GTK4 will not do it for us
    # and we do not link libadwaita). Needs no new dependency: the D-Bus and
    # GSettings calls are GIO, which gtkmm-4.0 already brings in.
    src/Appearance.cpp
    # The look: Rouster's skin (resources/look.css). pmgr is a utility, so
    # it wears it (Scott, 2026-12-07). docs/the-look.md.
    src/Look.cpp
    # s002: the printers -- CUPS queried off the UI thread, facts painted.
    src/Cups.cpp
    src/PrintersPage.cpp
    # s003: the ruler test sheet drawn into a sheet-sized PDF.
    src/RulerPdf.cpp
    # s004: the job (PDF / image pages), the composed sheet PDF, the preview.
    src/Job.cpp
    src/PreviewPage.cpp
    # s005: the dust-jacket check.
    src/JacketPage.cpp
    # s007: text / RTF / ODT -> PDF (Pango here; LibreOffice for the rest).
    src/Convert.cpp
    # s008: every print says what happened to it.
    src/JobStatus.cpp
    src/ColourWindow.cpp
    src/Shell.cpp
    src/Shell_zones.cpp
    src/Shell_bindings.cpp
    src/Shell_handlers.cpp
    src/Shell_helpers.cpp
    src/AboutWindow.cpp
    src/ShortcutsDialog.cpp
    src/Registry.cpp
    src/Log.cpp
)
target_include_directories(pmgr PRIVATE include ${GTKMM_INCLUDE_DIRS} ${POPPLER_INCLUDE_DIRS})
target_link_libraries(pmgr     PRIVATE ${GTKMM_LIBRARIES} ${POPPLER_LIBRARIES} pmgr_core spdlog::spdlog Cups::Cups)
target_link_directories(pmgr   PRIVATE ${GTKMM_LIBRARY_DIRS} ${POPPLER_LIBRARY_DIRS})
target_compile_options(pmgr    PRIVATE ${GTKMM_CFLAGS_OTHER})
# s026: the About window shows it.
target_compile_definitions(pmgr PRIVATE PMGR_VERSION="${PROJECT_VERSION}")
