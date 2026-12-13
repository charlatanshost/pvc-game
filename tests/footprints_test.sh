#!/bin/bash
# Footprints in the snow (no GPU, no window): see tests/footprints_test.cpp.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
g++ -std=c++17 -O1 -Wall -o "$OUT/footprints_test" tests/footprints_test.cpp && "$OUT/footprints_test" "$@"
