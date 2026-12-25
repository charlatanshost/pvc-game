#!/usr/bin/env python3
"""Build the wardrobe catalogue of every MakeHuman item the game can put on a person.

Scans the system assets and every asset pack fetched by tools/get_makehuman.sh, sorts each item
into a slot (hair, beard, top, shoes, hat, ...), marks the unusual ones (horns, wings, weapons,
costumes: villagers wear those only rarely) and a sex hint (for villagers), and writes
third_party/makehuman_assets/catalog.txt, one item a line, tab-separated:

  slot  name  label  path  sex  unusual  license  author  triangles

path: the item's file without extension (.mhclo; a skin's .mhmat), relative to the system assets'
root (third_party/makehuman_assets/system/). sex: -1 any, 0 men's, 1 women's. unusual: 0 everyday, 1 rare on villagers (horns, wings,
costumes, odd skins: worn untinted), 2 the player's only (firearms, underwear, nude skins). triangles: the mesh's (villagers wear only the lighter
ones: wardrobe.hpp). Read by wardrobe.hpp.
"""
import glob
import json
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "third_party", "makehuman_assets")
SYSTEM = os.path.join(ROOT, "system")
PACKS = os.path.join(ROOT, "packs")
OUT = os.path.join(ROOT, "catalog.txt")

UNUSUAL = re.compile(
    r"hero|wizard|devil|demon|horn|(?<!pony)tail|wing|ninja|cyborg|scifi|galactic|spider|mars_suit|racing|diver|"
    r"wetsuit|triathlon|ayanami|tsuno|bodysuit|goddess|ballet|figure_skating|kalistick|claw|sceptre|sword|"
    r"dagger|gun|akm|l1a1|m1911|wooden_bow|short_bow|hammer|ivy|lucoa|quetzal|plague|gas_mask|3d_glasses|doc_ock|goggle|"
    r"covid|cosplay|green_hair|tattoo|genital|bunny|catgirl|helmet|armor|armour|warrior|pith|quixote|crown|"
    r"tiara|witch|pirate|santa|clown|zombie|alien|robot|evening_gown|cocktail|qipao|qipoa|flapper|"
    r"latex|fishnet|corset|fairy|dragon|butterfly|moth|bone|houndoom|minotaur|faun|tigra|monk_robe|mycenaean|"
    r"viking_tunic|scuba|stethoscope|head_mirror|headset|microphone|guitar|tennis_racket|suitcase|emt_|toon|"
    r"bag_on_head|antler|maga|deathnote|skull|xmas|"
    r"swim|bandeau|tactical|skinsuit|disco|m1951|kill_bill|gogo|stiletto|cycling|semitransparent|micro|visor",
    re.I)
# skins that aren't an everyday person's (fur, aliens, a painted suit): worn untinted, and by villagers rarely
ODD_SKIN = re.compile(r"baboon|fur|leopard|manhattan|elf|ork|walker|suit|grey_skinned|uniform_skin|flag|alien|zombie|tigra|"
                      r"tattoo|genital", re.I)
# never given to villagers (still the player's to choose): firearms, nude skins and underwear on their own,
# slogans, a texture-layout test skin
PLAYER_ONLY = re.compile(r"genital|akm|l1a1|m1911|cl_gun|maga|annotated|deathnote", re.I)
FEMALE = re.compile(r"female|_f_|^f_|ladies|lady|wom[ae]n|girl|heroine|(?:^|_)bra(?:_|$)|bikini|panty|dress|gown|"
                    r"skirt|qipao|qipoa|camisole|blouse|heel|pump|maryjane|ballet|bodice|halter|romper|swimsuit|"
                    r"crop|tube_|_tube|lingerie|stocking|garter|baby_doll|sarong|kimono", re.I)
MALE = re.compile(r"(?<!fe)male|_m_|^m_|\bman\b|_men_|tie_and_jacket|dinner_jacket|bowtie|trunks|beard|moustache|mustache", re.I)


def slot_of(pack, name, cat, typ):
    n = name.lower()
    if typ == "skin":
        return "skin"
    if pack.startswith("mask"):
        return "mask"
    if cat == "Hair":
        return "hair"
    if cat == "Eyebrows":
        return "brows"
    if cat == "Eyelashes":
        return "lashes"
    if cat == "Facialhair":
        return "beard"
    if cat.startswith("Shoes"):
        return "shoes"
    if cat == "Gloves":
        return "gloves"
    if cat == "Nails":
        return "nails"
    if cat == "Bodyparts" or (re.search(r"horn|(?:^|_)tail(?:_|$)|wing", n) and "helmet" not in n):
        return "body"
    if cat.startswith("Hat"):
        return "hat"
    if cat == "Accessory":
        if re.search(r"glass|goggle|frames", n):
            return "glasses"
        if re.search(r"mask|mouth_protection", n):
            return "mask"
        return "extra"
    if cat.startswith("Weapon"):
        return "carry" if not re.search(r"purse|handbag|bag", n) else "extra"
    if cat.startswith("Shirt"):
        return "top"
    if cat in ("Pants", "Skirt"):
        return "under" if "trunks" in n else "bottom"
    if cat == "Underwear" or pack.startswith("underwear"):
        return "under"
    if cat.startswith("Gown"):
        return "extra" if "apron" in n else "outfit"
    if cat.startswith("Uniform"):
        if re.search(r"pants|trousers", n):
            return "bottom"
        if re.search(r"jacket|vest|tunic", n):
            return "top"
        return "outfit"
    if cat.startswith("Unsorted"):
        if "trunks" in n:
            return "under"
        if "scuba" in n:
            return "extra"
        return "outfit"
    return None


def system_slot(kind, name):
    if kind != "clothes":
        return kind
    if name.startswith("fedora"):
        return "hat"
    if name.startswith("shoes"):
        return "shoes"
    return "outfit"


def tris_of(path):
    """Triangles in an item's mesh (its .mhclo's obj_file; a skin: 0)."""
    mh = os.path.join(SYSTEM, path + ".mhclo")
    if not os.path.exists(mh):
        return 0
    obj = None
    with open(mh, encoding="utf-8", errors="replace") as fh:
        for line in fh:
            if line.startswith("obj_file"):
                obj = line.split(None, 1)[1].strip()
    n = 0
    try:
        with open(os.path.join(os.path.dirname(mh), obj or ""), encoding="utf-8", errors="replace") as fh:
            for line in fh:
                if line.startswith("f "):
                    n += len(line.split()) - 3
    except OSError:
        pass
    return n


# Hair: most styles in the packs are women's but say nothing of it in their names (bobs, braids, buns, long
# hair). Only these suit men too (short, afros, messy, side-parted, curly or shaggy); any other hair is women's.
# (Looked over by their thumbnails: villagers with a beard were getting updos.)
HAIR_ANYONE = {"afro01", "elvs_micky_afro", "short01", "short02", "short03", "short04", "cortu_short_messy_hair",
               "elvs_short_side_do", "elvs_grump_hair", "elvs_maxwell_hair", "culturalibre_hair_02", "culturalibre_hair_05",
               "culturalibre_hair_13", "culturalibre_hair_14", "sonntag78_junglebook_hair", "o4saken_curly01",
               "punkduck_alpha7_curly", "cortu_shaggy_green_hair"}
# Women's things whose names don't say so (tops, trousers, made-up skins), and hair that isn't everyday hair
WOMENS = {"toigo_keyhole_tank_top", "elvs_lara_tank1", "punkduck_off-shoulder_long-sleeve_top", "punkduck_spaghetti_strap_tank_top",
          "punkduck_retro_top", "punkduck_v_neck_top", "mindfront_cardigan_long_open_front", "elvs_gored_elephant_pants",
          "elvs_jeans_bootcut", "toigo_light_skin_with_makeup", "toigo_light_skin_with_natural_makeup", "nyloseth_zoeyskin",
          "flower-angel_red_head_skin"}
ODD_HAIR = {"culturalibre_hair_11", "culturalibre_hair_12"}  # (a skull, a blue sculpt: costume pieces)


def sex_of(name, slot=""):
    if name in WOMENS or (slot == "hair" and name not in HAIR_ANYONE and not MALE.search(name)):
        return 1
    if FEMALE.search(name):
        return 1
    if MALE.search(name):
        return 0
    return -1


def main():
    if not os.path.isdir(SYSTEM):
        sys.exit("no MakeHuman assets: run tools/get_makehuman.sh")
    items = []  # (slot, name, path, license, author, pack)
    # the system assets (CC0, by the MakeHuman team)
    for kind in ("hair", "eyebrows", "eyelashes", "clothes"):
        for f in sorted(glob.glob(os.path.join(SYSTEM, kind, "*", "*.mhclo"))):
            name = os.path.splitext(os.path.basename(f))[0]
            slot = {"eyebrows": "brows", "eyelashes": "lashes"}.get(kind, system_slot(kind, name))
            items.append((slot, name, os.path.relpath(f[:-6], SYSTEM), "CC0", "MakeHuman", ""))
    for f in sorted(glob.glob(os.path.join(SYSTEM, "skins", "*", "*.mhmat"))):
        name = os.path.basename(os.path.dirname(f))
        if "special_suit" in name or name == "toon01":
            continue
        items.append(("skin", name, os.path.relpath(f[:-6], SYSTEM), "CC0", "MakeHuman", ""))
    # the packs: each item's metadata from its pack's index, its file found by its folder
    for pd in sorted(glob.glob(os.path.join(PACKS, "*"))):
        pack = os.path.basename(pd)
        index = {}
        for j in glob.glob(os.path.join(pd, "packs", "*.json")):
            try:
                index.update(json.load(open(j, encoding="utf-8", errors="replace")))
            except ValueError:
                pass
        files = glob.glob(os.path.join(pd, "**", "*.mhclo"), recursive=True)
        files += [f for f in glob.glob(os.path.join(pd, "skins", "*", "*.mhmat"))]
        for f in sorted(files):
            name = os.path.basename(os.path.dirname(f))
            meta = index.get(name)
            if not isinstance(meta, dict):
                continue
            lic = str(meta.get("license", "")).upper().replace("-", "")
            if lic not in ("CC0", "CCBY"):
                continue
            typ = "skin" if f.endswith(".mhmat") else str(meta.get("type", "clothes"))
            if typ == "skin" and f.endswith(".mhmat") and os.path.splitext(os.path.basename(f))[0] != name and \
                    os.path.exists(os.path.join(os.path.dirname(f), name + ".mhmat")):
                continue  # (a skin folder's other materials: its own one only)
            slot = slot_of(pack, name, str(meta.get("category", "")), typ)
            if not slot:
                continue
            items.append((slot, name, os.path.relpath(os.path.splitext(f)[0], SYSTEM), "CC0" if lic == "CC0" else "CC-BY",
                          str(meta.get("author", "")).strip(), pack))
    # shape targets (animal heads and ears, noses, cheeks...): moves of the body's own vertices, a strength each.
    # Left out: the ones named for trademarked characters
    TARGET_SLOT = {"animal04": "shape_body", "ears01": "shape_ears", "nose01": "shape_nose", "cheek01": "shape_cheeks",
                   "arms01": "shape_arms", "hands01": "shape_hands"}
    for pd in sorted(glob.glob(os.path.join(PACKS, "*"))):
        pack = os.path.basename(pd)
        index = {}
        for j in glob.glob(os.path.join(pd, "packs", "*.json")):
            try:
                index.update(json.load(open(j, encoding="utf-8", errors="replace")))
            except ValueError:
                pass
        for f in sorted(glob.glob(os.path.join(pd, "targets", "*", "*.target"))):
            name = os.path.splitext(os.path.basename(f))[0]
            meta = index.get(name)
            if pack.startswith(("faceunits", "visemes")) or not isinstance(meta, dict) or re.search(r"pikachu|vulpix|care_bear", name):
                continue
            lic = str(meta.get("license", "")).upper().replace("-", "")
            if lic not in ("CC0", "CCBY"):
                continue
            slot = TARGET_SLOT.get(pack)
            if not slot:  # (the animal packs 01-03: by what the target moves)
                slot = ("shape_ears" if "ears" in name else "shape_nose" if "nose" in name else
                        "shape_mouth" if "mouth" in name else "shape_head")
            items.append((slot, name, os.path.relpath(os.path.splitext(f)[0], SYSTEM), "CC0" if lic == "CC0" else "CC-BY",
                          str(meta.get("author", "")).strip(), pack))
    # labels: the name without its author's prefix (a first word many items share), in the game's letters
    firsts = {}
    for _, name, _, _, _, pack in items:
        if pack and "_" in name:
            firsts[name.split("_")[0].lower()] = firsts.get(name.split("_")[0].lower(), 0) + 1
    seen, rows = set(), []
    for slot, name, path, lic, author, pack in items:
        if (slot, name) in seen:
            continue
        seen.add((slot, name))
        words = re.split(r"[_\-\s]+", name)
        if pack and len(words) > 1 and (firsts.get(words[0].lower(), 0) >= 2 or
                                        re.sub(r"\W", "", author.lower()).startswith(words[0].lower())):
            words = words[1:]
        label = re.sub(r"[^A-Z0-9 ]", "", " ".join(words).upper())
        label = re.sub(r"\s+", " ", label).strip() or name.upper()[:20]
        if slot.startswith("shape_"):  # (version marks and Spanish doubles: "PERRO DOG HEAD V2" -> "DOG HEAD")
            label = re.sub(r"\s*V\d+\b|\b(PERRO|VACA) ", "", label.replace("HEADV", "HEAD V")).strip()
        unusual = 1 if slot in ("body", "carry", "mask") or UNUSUAL.search(name) or (slot == "skin" and ODD_SKIN.search(name)) else 0
        if slot.startswith("shape_"):
            unusual = 2 if slot == "shape_body" else 1 if pack.startswith("animal") else 0  # (a four-legged body: the player's choice only)
        if slot == "under" or PLAYER_ONLY.search(name):
            unusual = 2
        if name in ODD_HAIR:
            unusual = 1
        rows.append((slot, name, label, path, sex_of(name, slot), unusual, lic, author, tris_of(path)))
    order = ["hair", "brows", "lashes", "beard", "top", "bottom", "outfit", "shoes", "hat", "glasses", "mask",
             "gloves", "nails", "body", "carry", "extra", "under", "skin", "shape_head", "shape_ears", "shape_nose",
             "shape_mouth", "shape_cheeks", "shape_body", "shape_arms", "shape_hands"]
    rows.sort(key=lambda r: (order.index(r[0]), r[2]))
    with open(OUT, "w", encoding="utf-8") as fh:
        fh.write("# slot\tname\tlabel\tpath\tsex\tunusual\tlicense\tauthor\ttriangles (tools/makehuman_catalog.py)\n")
        for r in rows:
            fh.write("\t".join(str(x) for x in r) + "\n")
    counts = {}
    for r in rows:
        counts[r[0]] = counts.get(r[0], 0) + 1
    print(f"catalog.txt: {len(rows)} items: " + ", ".join(f"{s} {counts.get(s, 0)}" for s in order))


if __name__ == "__main__":
    main()
