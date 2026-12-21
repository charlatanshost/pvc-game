#!/bin/bash
# Fetch MakeHuman's assets (CC0) for the MakeHuman bodies (PVC_HUMAN=1, human.hpp) and pack them.
#   third_party/makehuman2/        the base mesh, shape targets, skeleton and weights (data/ of
#                                  github.com/makehumancommunity/makehuman2, sparse, ~60 MB)
#   third_party/makehuman_assets/  the "MakeHuman system assets" pack: clothes, shoes, hair,
#                                  eyebrows, eyelashes, eyes, skins, teeth (~270 MB zip)
#   third_party/makehuman_assets/packs/<pack>/  every asset pack from the asset site (63 packs, about 3 GB to
#                                  fetch, 3.5 GB unpacked): clothes, hair, hats, shoes, beards, body parts, skins,
#                                  poses, face units and visemes; CC0 and CC-BY (the authors used: CREDITS.md)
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
# every asset pack on the site (pack name, then its path there); each unpacked into $P/<name>, the zip then deleted
while read -r p url; do
  [ -z "$p" ] || [ -d "$P/$p" ] && continue
  mkdir -p "$P/$p"
  curl -fL -o "$P/$p.zip" "$B/$url"
  unzip -q -o "$P/$p.zip" -d "$P/$p" && rm -f "$P/$p.zip"
done <<'PACKS'
  animal01 asset_packs/animal01/animal01_cc0.zip
  animal02 asset_packs/animal02/animal02_ccby.zip
  animal03 asset_packs/animal03/animal03_ccby.zip
  animal04 asset_packs/animal04/animal04_ccby.zip
  arms01 asset_packs/arms01/arms01_cc0.zip
  bodyparts01 asset_packs/bodyparts01/bodyparts01_cc0.zip
  bodyparts02 asset_packs/bodyparts02/bodyparts02_cc-by.zip
  bodyparts03 asset_packs/bodyparts03/bodyparts03_cc-by.zip
  bodyparts04 asset_packs/bodyparts04/bodyparts04_cc0.zip
  bodyparts05 asset_packs/bodyparts05/bodyparts05_cc0.zip
  bodyparts06 asset_packs/bodyparts06/bodyparts06_cc-by.zip
  cheek01 asset_packs/cheek01/cheek01_cc0.zip
  dress01 asset_packs/dress01/dress01_cc0.zip
  dress02 asset_packs/dress02/dress02_cc-by.zip
  dress03 asset_packs/dress03/dress03_cc-by.zip
  ears01 asset_packs/ears01/ears01_cc0.zip
  equipment01 asset_packs/equipment01/equipment01_cc0.zip
  equipment02 asset_packs/equipment02/equipment02_cc-by.zip
  equipment03 asset_packs/equipment03/equipment03_cc-by.zip
  eyebrows01 asset_packs/eyebrows01/eyebrows01_cc0.zip
  eyelashes01 asset_packs/eyelashes01/eyelashes01_cc0.zip
  faceunits01 functional/faceunits01.zip
  glasses01 asset_packs/glasses01/glasses01_cc0.zip
  glasses02 asset_packs/glasses02/glasses02_ccby.zip
  gloves01 asset_packs/gloves01/gloves01_cc0.zip
  hair01 asset_packs/hair01/hair01_cc0.zip
  hair02 asset_packs/hair02/hair02_ccby.zip
  hair03 asset_packs/hair03/hair03_ccby.zip
  hands01 asset_packs/hands01/hands01_cc0.zip
  hats01 asset_packs/hats01/hats01_cc0.zip
  hats02 asset_packs/hats02/hats02_cc0.zip
  hats03 asset_packs/hats03/hats03_cc-by.zip
  hats04 asset_packs/hats04/hats04_cc-by.zip
  masks01 asset_packs/masks01/masks01_cc0.zip
  masks02 asset_packs/masks02/masks02_ccby.zip
  nose01 asset_packs/nose01/nose01_cc0.zip
  pants01 asset_packs/pants01/pants01_cc0.zip
  pants02 asset_packs/pants02/pants02_ccby.zip
  pants03 asset_packs/pants03/pants03_ccby.zip
  poses01 asset_packs/poses01/poses01_cc0.zip
  poses02 asset_packs/poses02/poses02_cc0.zip
  shirts01 asset_packs/shirts01/shirts01_cc0.zip
  shirts02 asset_packs/shirts02/shirts02_ccby.zip
  shirts03 asset_packs/shirts03/shirts03_ccby.zip
  shoes01 asset_packs/shoes01/shoes01_cc0.zip
  shoes02 asset_packs/shoes02/shoes02_ccby.zip
  shoes03 asset_packs/shoes03/shoes03_ccby.zip
  skins01 asset_packs/skins01/skins01_cc0.zip
  skins02 asset_packs/skins02/skins02_cc0.zip
  skins03 asset_packs/skins03/skins03_cc0.zip
  skirts01 asset_packs/skirts01/skirts01_cc0.zip
  skirts02 asset_packs/skirts02/skirts02_cc-by.zip
  suits01 asset_packs/suits01/suits01_cc0.zip
  suits02 asset_packs/suits02/suits02_cc0.zip
  suits03 asset_packs/suits03/suits03_cc-by.zip
  system_clothes_materials01 asset_packs/system_clothes_materials01/system_clothes_materials01_cc0.zip
  system_hair_materials01 asset_packs/system_hair_materials01/system_hair_materials01_cc0.zip
  underwear01 asset_packs/underwear01/underwear01_cc0.zip
  underwear02 asset_packs/underwear02/underwear02_cc0.zip
  underwear03 asset_packs/underwear03/underwear03_cc-by.zip
  underwear04 asset_packs/underwear04/underwear04_cc0.zip
  visemes01 functional/visemes01.zip
  visemes02 functional/visemes02.zip
PACKS
python3 tools/makehuman_pack.py
python3 tools/makehuman_clean.py
python3 tools/makehuman_catalog.py   # the wardrobe catalogue (wardrobe.hpp)
