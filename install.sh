#!/usr/bin/env bash
# ─────────────────────────────────────────────────────────────────────────────
# install.sh -- install pmgr for this user: the app, its desktop entry and
# D-Bus service, and the quick-settings tile. No root; all under ~/.local.
# (Fowler's shape.)
#
#   ~/.local/lib/pmgr/pmgr   the binary
#   ~/.local/bin/pmgr         a link to it, for the command line
#   ~/.local/share/...         desktop entry, D-Bus service, icons (install-desktop.sh)
#   ~/.local/share/gnome-shell/extensions/pmgr-tile@...   the tile (install-extension.sh)
#
# Builds first (./build.sh is incremental). Re-run after pulling changes.
# Safe while pmgr runs: the binary is replaced, not overwritten; quit and
# reopen pmgr to use the new one. A new tile needs a log out / in.
#
# ./install.sh --release  build an optimised copy in build-release/, install that
# ./install.sh --uninstall  takes all of it out. Recents stay
# (~/.local/share/pmgr).
# ─────────────────────────────────────────────────────────────────────────────
set -e
cd "$(dirname "${BASH_SOURCE[0]}")"

# --release (see above) may go anywhere on the line: note it, drop it from the
# options the rest of this script reads.
RELEASE=0
BUILD_TREE=build
rel_args=()
for a in "$@"; do
    if [ "$a" = --release ]; then RELEASE=1; BUILD_TREE=build-release; else rel_args+=("$a"); fi
done
set -- ${rel_args[@]+"${rel_args[@]}"}

# A build-release/ made in another folder (the project moved) makes CMake refuse.
# It is only a build folder: start it fresh.
if [ "$RELEASE" = 1 ] && [ -f build-release/CMakeCache.txt ]; then
    was="$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' build-release/CMakeCache.txt)"
    if [ "$(realpath -m "$was")" != "$(realpath .)" ]; then
        echo "build-release/ was made for $was -- starting it fresh"
        rm -rf build-release
    fi
fi

LIB="$HOME/.local/lib/pmgr"
BIN="$HOME/.local/bin"

if [ "${1:-}" = "--uninstall" ]; then
    ./install-desktop.sh --uninstall
    rm -f "$BIN/pmgr"
    rm -rf "$LIB"
    echo ""
    echo "pmgr uninstalled. Kept: ~/.local/share/pmgr (recents)."
    exit 0
fi

if [ "$RELEASE" = 1 ]; then
    [ "${SKIP_DEPS:-0}" = 1 ] || ./build.sh --deps
    cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
    cmake --build build-release --target pmgr -j"$(nproc)"
else
    ./build.sh
fi
[ -f $BUILD_TREE/pmgr ] || { echo "Missing $BUILD_TREE/pmgr after the build." >&2; exit 1; }

mkdir -p "$LIB" "$BIN"
# Copy beside, then rename: a running pmgr keeps its old file, nothing is
# half-written ("Text file busy" never happens).
install -m 755 $BUILD_TREE/pmgr "$LIB/.pmgr.new" && mv -f "$LIB/.pmgr.new" "$LIB/pmgr"
ln -sfn "$LIB/pmgr" "$BIN/pmgr"
echo "Installed: $LIB/pmgr, linked from $BIN/pmgr"
case ":$PATH:" in *":$BIN:"*) ;; *) echo "Note: $BIN is not on your PATH -- the app grid doesn't need it." ;; esac
echo ""

APP_EXEC="$LIB/pmgr" ./install-desktop.sh
