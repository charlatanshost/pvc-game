// The wardrobe catalogue: every MakeHuman item a person can wear or have (third_party/makehuman_assets/
// catalog.txt, written by tools/makehuman_catalog.py from the system assets and all the asset packs).
// A character (CharacterParams::wear) holds one item per slot, as its index in the slot + 1 (0: the
// basic choice, the character's own style, or nothing); saves hold the items' names.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

enum WearSlot { kWHair, kWBrows, kWLashes, kWBeard, kWTop, kWBottom, kWOutfit, kWShoes, kWHat, kWGlasses, kWMask, kWGloves,
                kWNails, kWBody, kWCarry, kWExtra, kWUnder, kWSkin, kWHorns, kWWings, kWTail, kNumWear };
static const char *kWearKey[kNumWear] = {"hair", "brows", "lashes", "beard", "top", "bottom", "outfit", "shoes", "hat",
                                         "glasses", "mask", "gloves", "nails", "body", "carry", "extra", "under", "skin",
                                         "horns", "wings", "tail"};
static const char *kWearName[kNumWear] = {"HAIR", "BROWS", "LASHES", "BEARD", "TOP", "BOTTOM", "OUTFIT", "SHOES", "HAT",
                                          "GLASSES", "MASK", "GLOVES", "NAILS", "BODY", "CARRY", "EXTRA", "UNDER", "SKIN",
                                          "HORNS", "WINGS", "TAIL"};
// The catalogue's "body" items each in a slot of their own kind, so horns, wings and a tail can be worn together
// (the catalogue lists them all as "body"; a body item that's none of these stays there)
inline int bodyPartSlot(const std::string &name) {
  if (name.find("horn") != std::string::npos) return kWHorns;
  if (name.find("wing") != std::string::npos) return kWWings;
  if (name.find("tail") != std::string::npos) return kWTail;
  return kWBody;
}
// What a worn or carried item is good for (the player's: Village::gear, main.cpp's USE key). By its catalogue name.
enum ItemUse { kUseNone, kUseHammer, kUseMusic, kUseMagic, kUseRacket, kUseBag, kUseCook, kUseHealer, kUseDive, kUseFish,
               kUseGather, kUseBow, kUseMelee, kUseMagicHat, kNumUse };
// what each does, shown under its row in the customizer (empty: nothing yet)
static const char *kUseWhat[kNumUse] = {"", "BUILDS AND HELPS FASTER - I: HAMMER AWAY", "I: PLAY MUSIC - VILLAGERS DANCE", "SPELLS COST LESS - I: YOUR SPELLS",
                                        "TENNIS: TALK TO A FRIEND, PLAY TENNIS", "A BIGGER BAG: 12 OF EACH", "AN EXTRA DISH EVERY OTHER COOK",
                                        "I: TEND THE SICK - NO HERBS NEEDED", "DIVE IN THE LAKE: C DOWN, E SEARCHES THE BED", "FISH BITE SOONER", "PICKS TWO NOW AND THEN",
                                        "I: SHOOT DEER AND RABBITS - MEAT AND HIDES", "I: DRIVES WOLVES OFF; HUNTS UP CLOSE",
                                        "ONE MORE SPELL A DAY"};
inline int itemUse(int slot, const std::string &n) {
  auto has = [&](const char *k) { return n.find(k) != std::string::npos; };
  switch (slot) {
    case kWCarry:
      if (has("war_hammer")) return kUseMelee;
      if (has("hammer")) return kUseHammer;
      if (has("guitar") || has("microphone")) return kUseMusic;
      if (has("sceptre") || has("scepter")) return kUseMagic;
      if (has("racket")) return kUseRacket;
      if (has("suitcase")) return kUseBag;
      if (has("bow")) return kUseBow;
      if (has("sword") || has("dagger") || has("claws") || has("kalistick") || has("weapon")) return kUseMelee;
      return kUseNone;
    case kWExtra:
      if (has("bag") || has("purse")) return kUseBag;
      if (has("apron")) return kUseCook;
      if (has("stethoscope") || has("head_mirror")) return kUseHealer;
      if (has("scuba")) return kUseDive;
      return kUseNone;
    case kWHat:
      if (has("fishing")) return kUseFish;
      if (has("chef")) return kUseCook;
      if (has("wizard") || has("witch")) return kUseMagicHat;
      return kUseNone;
    case kWGlasses: return has("goggles") && !has("covid") ? kUseDive : kUseNone;
    case kWGloves: return has("claws") ? kUseMelee : has("gloves_long") || has("gloves_medium") || has("gloves_short") ? kUseGather : kUseNone;
    case kWMask: return has("plague") ? kUseHealer : kUseNone;
    default: return kUseNone;
  }
}
inline bool rigidWear(int s) { return s == kWBody || s == kWHorns || s == kWWings || s == kWTail; }  // (one piece: human.hpp attachRigid)
// Shape targets from the packs (an animal's head or ears, a nose, cheeks, a whole animal body...): moves of the
// body's own vertices, each at a strength (CharacterParams::shape, shapeAmt). In the catalogue as "shape_<key>"
enum ShapeSlot { kSHead, kSEars, kSNose, kSMouth, kSCheeks, kSBody, kSArms, kSHands, kNumShape };
static const char *kShapeKey[kNumShape] = {"head", "ears", "nose", "mouth", "cheeks", "body", "arms", "hands"};
static const char *kShapeName[kNumShape] = {"HEAD", "EARS", "NOSE", "MOUTH", "CHEEKS", "BODY", "ARMS", "HANDS"};

struct WearItem {
  std::string name, label, path;  // path: under the system assets' root, no extension (.mhclo; a skin's .mhmat)
  int sex = -1;                   // -1 anyone's, 0 men's, 1 women's
  int unusual = 0;                // 0 everyday, 1 rare on villagers (horns, wings, costumes, odd skins), 2 the player's only
  int tris = 0;                   // its mesh's triangles (a body is about 40k)
};
// Villagers wear only items lighter than this: a few are very dense (a pair of sandals at 90k triangles, more
// than the body), and every drawn villager's triangles are traced (FINDINGS: 0.5 ms more at the market)
constexpr int kVillagerMaxTris = 20000;

struct Wardrobe {
  std::vector<WearItem> slot[kNumWear + kNumShape];  // (a shape slot s at kNumWear + s)
  bool loaded = false;
  void load(const char *path) {
    loaded = true;
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[2048];
    while (fgets(line, sizeof line, f)) {
      if (line[0] == '#') continue;
      std::vector<std::string> col;
      for (char *p = line, *t; (t = strsep(&p, "\t\n"));) col.emplace_back(t);
      if (col.size() < 6) continue;
      int s = -1;
      for (int k = 0; k < kNumWear; ++k) if (col[0] == kWearKey[k]) s = k;
      for (int k = 0; k < kNumShape; ++k) if (col[0] == std::string("shape_") + kShapeKey[k]) s = kNumWear + k;
      if (s < 0) continue;
      if (s == kWBody) s = bodyPartSlot(col[1]);
      WearItem it; it.name = col[1]; it.label = col[2]; it.path = col[3];
      it.sex = atoi(col[4].c_str()); it.unusual = atoi(col[5].c_str()); it.tris = col.size() > 8 ? atoi(col[8].c_str()) : 0;
      slot[s].push_back(std::move(it));
    }
    fclose(f);
  }
  int count(int s) const { return int(slot[s].size()); }
  const WearItem *item(int s, int v) const { return v >= 1 && v <= count(s) ? &slot[s][size_t(v - 1)] : nullptr; }
  int find(int s, const std::string &name) const {  // as a wear value (0: none such)
    for (int i = 0; i < count(s); ++i) if (slot[s][size_t(i)].name == name) return i + 1;
    return 0;
  }
};

// The catalogue, read on first use (empty without the MakeHuman assets: every slot then has only the basic choice)
inline const Wardrobe &wardrobe() {
  static Wardrobe w;
  if (!w.loaded) w.load(getenv("PVC_CATALOG") ? getenv("PVC_CATALOG") : "third_party/makehuman_assets/catalog.txt");
  return w;
}
