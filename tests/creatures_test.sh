#!/bin/bash
# The animals' behaviour (no GPU, no window): see tests/creatures_test.cpp.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
g++ -std=c++17 -O1 -Wall -o "$OUT/creatures_test" tests/creatures_test.cpp && "$OUT/creatures_test" "$@"
