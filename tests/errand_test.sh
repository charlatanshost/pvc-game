#!/bin/bash
# Errand and village-memory logic (no GPU, no window): see tests/errand_test.cpp.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
g++ -std=c++17 -O1 -Wall -o "$OUT/errand_test" tests/errand_test.cpp && "$OUT/errand_test" "$@"
