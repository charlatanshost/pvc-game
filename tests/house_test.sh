#!/bin/bash
# The home designer's house (no GPU, no window): see tests/house_test.cpp. house.hpp includes SYCL's
# headers (vecmath.hpp), so it's built with icpx.
cd "$(dirname "$0")/.."
source /opt/intel/oneapi/setvars.sh >/dev/null 2>&1
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
icpx -fsycl -std=c++17 -O1 -o "$OUT/house_test" tests/house_test.cpp -ltbb && "$OUT/house_test" "$@"
