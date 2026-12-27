#!/bin/bash
# Fetch two CC0 VRM avatars (VRoid Studio's sample models Vita and Sendagaya Shino, from
# github.com/madjin/vrm-samples) into assets/characters/vroid/ (not in git: ~30 MB). They show VRM loading:
# their humanoid bones, expressions and no clips of their own (they move with the Knight's, by role).
# Each file's own licence (its VRM meta) is checked to be CC0 before it's kept.
set -e
cd "$(dirname "$0")/.."
D=assets/characters/vroid; mkdir -p "$D"
REV=e16eb187100149a315ad92c3c9968f1d5baa6c7d
for n in Vita Sendagaya_Shino; do
  [ -f "$D/$n.vrm" ] && continue
  T=$(mktemp -d)
  curl -fL -o "$T/$n.vrm" "https://raw.githubusercontent.com/madjin/vrm-samples/$REV/vroid/beta/$n.vrm"
  lic=$(python3 -I -c 'import json,struct,sys
b=open(sys.argv[1],"rb").read(); n=struct.unpack("<I",b[12:16])[0]
print(json.loads(b[20:20+n]).get("extensions",{}).get("VRM",{}).get("meta",{}).get("licenseName",""))' "$T/$n.vrm")
  if [ "$lic" = "CC0" ]; then mv "$T/$n.vrm" "$D/$n.vrm"; echo "$D/$n.vrm (licence $lic)"; else echo "$n.vrm: licence \"$lic\", not CC0: not kept"; fi
  rm -rf "$T"
done
