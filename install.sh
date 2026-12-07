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
# ./install.sh --uninstall  takes all of it out. Recents stay
# (~/.local/share/pmgr).
# ─────────────────────────────────────────────────────────────────────────────
set -e
cd "$(dirname "${BASH_SOURCE[0]}")"

LIB="$HOME/.local/lib/pmgr"
BIN="$HOME/.local/bin"

if [ "${1:-}" = "--uninstall" ]; then
    ./install-extension.sh --uninstall
    ./install-desktop.sh --uninstall
    rm -f "$BIN/pmgr"
    rm -rf "$LIB"
    echo ""
    echo "pmgr uninstalled. Kept: ~/.local/share/pmgr (recents)."
    exit 0
fi

./build.sh
[ -f build/pmgr ] || { echo "Missing build/pmgr after the build." >&2; exit 1; }

mkdir -p "$LIB" "$BIN"
# Copy beside, then rename: a running pmgr keeps its old file, nothing is
# half-written ("Text file busy" never happens).
install -m 755 build/pmgr "$LIB/.pmgr.new" && mv -f "$LIB/.pmgr.new" "$LIB/pmgr"
ln -sfn "$LIB/pmgr" "$BIN/pmgr"
echo "Installed: $LIB/pmgr, linked from $BIN/pmgr"
case ":$PATH:" in *":$BIN:"*) ;; *) echo "Note: $BIN is not on your PATH -- the tile and app grid don't need it." ;; esac
echo ""

APP_EXEC="$LIB/pmgr" ./install-desktop.sh
echo ""
./install-extension.sh
