#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
OUT_BIN="${SCRIPT_DIR}/lock_music_pause"
TEST_BIN="${SCRIPT_DIR}/test_sync"

echo "Compiling macOS native binary..."
clang++ -std=c++17 -O2 -Wall -Wextra -fobjc-arc \
    "${SCRIPT_DIR}/mac_main.mm" \
    -framework Foundation \
    -framework AppKit \
    -framework ApplicationServices \
    -o "${OUT_BIN}"

echo "Compiling and running C++ unit tests..."
clang++ -std=c++17 -O2 -Wall -Wextra "${SCRIPT_DIR}/test_sync.cpp" -o "${TEST_BIN}"
"${TEST_BIN}"
rm -f "${TEST_BIN}"

echo "Build complete: ${OUT_BIN}"
