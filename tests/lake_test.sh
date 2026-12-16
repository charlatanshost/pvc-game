#!/bin/bash
# The fisher's ways across the water (no GPU, no window): see tests/lake_test.cpp.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
g++ -std=c++17 -O1 -Wall -o "$OUT/lake_test" tests/lake_test.cpp && "$OUT/lake_test" "$@"
