#!/bin/bash
# The customizer's sliders on a MakeHuman body (no GPU, no window): each slider's two ends, how far the
# body's vertices move (tests/body_test.cpp). Needs the MakeHuman data (tools/get_makehuman.sh).
cd "$(dirname "$0")/.."
source /opt/intel/oneapi/setvars.sh >/dev/null 2>&1
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
# every sliderRow(id, "NAME", c.field, lo, hi) in the customizer, as a table
python3 - customizer.hpp > "$OUT/sliders.inc" <<'PY'
import re, sys
for m in re.finditer(r'sliderRow\(\d+,\s*(?:[^,]*\?\s*)?"([^"]+)"(?:\s*:\s*"[^"]+")?,\s*c\.(\w+),\s*([-\d.]+)f,\s*([-\d.]+)f\)', open(sys.argv[1]).read()):
    print('{"%s", &CharacterParams::%s, %sf, %sf},' % m.groups())
PY
icpx -fsycl -std=c++17 -O1 -I"$OUT" -I"$PWD/third_party/stb" -I"$PWD/third_party/cgltf" -o "$OUT/body_test" tests/body_test.cpp -ltbb && "$OUT/body_test" "$@"
