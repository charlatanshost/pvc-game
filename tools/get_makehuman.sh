#!/bin/bash
# Fetch MakeHuman's assets (CC0) for the MakeHuman bodies (PVC_HUMAN=1, human.hpp) and pack them.
#   third_party/makehuman2/        the base mesh, shape targets, skeleton and weights (data/ of
#                                  github.com/makehumancommunity/makehuman2, sparse, ~60 MB)
#   third_party/makehuman_assets/  the "MakeHuman system assets" pack: clothes, shoes, hair,
#                                  eyebrows, eyelashes, eyes, skins, teeth (~270 MB zip)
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
python3 tools/makehuman_pack.py
python3 tools/makehuman_clean.py
