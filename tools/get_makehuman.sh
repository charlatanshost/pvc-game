#!/bin/bash
# Fetch MakeHuman's assets (CC0) for the MakeHuman bodies (PVC_HUMAN=1, human.hpp) and pack them.
#   third_party/makehuman2/        the base mesh, shape targets, skeleton and weights (data/ of
#                                  github.com/makehumancommunity/makehuman2, sparse, ~60 MB)
#   third_party/makehuman_assets/  the "MakeHuman system assets" pack: clothes, shoes, hair,
#                                  eyebrows, eyelashes, eyes, skins, teeth (~270 MB zip)
#   third_party/makehuman_assets/packs/<pack>/  more packs from the asset site (~515 MB of zips): clothes,
#                                  hats, shoes, glasses, suits, skins, sitting poses (CC0), the ARKit-style
#                                  face units and visemes (CC0), and Hair 02 (CC-BY, Elvaerwyn: see CREDITS.md)
# Only MakeHuman's data is used (CC0: see their LICENSE files), none of its (AGPL) code.
set -e
cd "$(dirname "$0")/.."
if [ ! -d third_party/makehuman2/data ]; then
  git clone -q --depth 1 --filter=blob:none --sparse https://github.com/makehumancommunity/makehuman2.git third_party/makehuman2
  (cd third_party/makehuman2 && git sparse-checkout set data/base/hm08 data/target/hm08 data/rigs data/licenses data/eyes)
fi
if [ ! -d third_party/makehuman_assets/system/clothes ]; then
  mkdir -p third_party/makehuman_assets
  curl -fL -o third_party/makehuman_assets/system_assets.zip \
    https://files.makehumancommunity.org/asset_packs/makehuman_system_assets/makehuman_system_assets_cc0.zip
  unzip -q -o third_party/makehuman_assets/system_assets.zip -d third_party/makehuman_assets/system
fi
P=third_party/makehuman_assets/packs; B=https://files.makehumancommunity.org
for p in shirts01 pants01 skirts01 dress01 hats01 hats02 shoes01 glasses01 suits01 skins01 skins02 poses01 hair02 faceunits01 visemes01 visemes02; do
  [ -d $P/$p ] && continue
  case $p in
    hair02) url=$B/asset_packs/$p/${p}_ccby.zip ;;
    faceunits01|visemes0*) url=$B/functional/$p.zip ;;
    *) url=$B/asset_packs/$p/${p}_cc0.zip ;;
  esac
  mkdir -p $P/zip $P/$p
  curl -fL -o $P/zip/$p.zip "$url"
  unzip -q -o $P/zip/$p.zip -d $P/$p
done
python3 tools/makehuman_pack.py
python3 tools/makehuman_clean.py
