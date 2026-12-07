#!/usr/bin/env bash
# pmgr build. Deps (Ubuntu/Debian): libgtkmm-4.0-dev libspdlog-dev libcups2-dev libpoppler-glib-dev cmake g++.
set -e
cd "$(dirname "${BASH_SOURCE[0]}")"
cmake -B build
cmake --build build -- -j"$(nproc)"
echo ""
echo "Built: ./build/pmgr  and  ./build/pmgr_selftest"
echo "Smoke: ./build/pmgr_selftest"
