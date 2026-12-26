#!/bin/bash
# Rigged glTF characters (gltfchar.hpp; no GPU, no window): the test models in assets/characters
# load, their clips are found, they stand as tall as asked with their feet on the ground, and the
# walk moves their legs without carrying them off (tests/gltfchar_test.cpp).
cd "$(dirname "$0")/.."
source /opt/intel/oneapi/setvars.sh >/dev/null 2>&1
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
icpx -fsycl -std=c++17 -O1 -I"$PWD/third_party/stb" -I"$PWD/third_party/cgltf" -o "$OUT/gltfchar_test" tests/gltfchar_test.cpp -ltbb && "$OUT/gltfchar_test" "$@"
