// Character customizer panel: sliders for proportions, hair style buttons,
// color swatches per body part, and Random / Save / Done buttons.
#pragma once
#include "character.hpp"
#include "ui.hpp"
#include <cctype>

// What the wardrobe tab does in the game (main.cpp fills it from errand.hpp Village): the CLOTHES tab
// shows the clothes you own instead of every style; at your wardrobe at home (canChange) a click
// wears one, a dye swatch dyes what you wear in the chosen slot, a SEW button makes a new garment.
struct WardrobeItem { int slot, style; V3 color; };
struct WardrobeView {
  bool on = false, canChange = false;
  std::vector<WardrobeItem> items;
  int worn[4] = {-1, -1, -1, -1};
  V3 dye[8]; bool dyeHave[8] = {};
  int sewCost[4][5] = {}; bool sewHave[4][5] = {};  // (cost -1: can't be sewn)
  std::string dyeTip[8];                            // each dye's name and what it's made from (shown on hover)
  const char *sewWhat = "";                         // what sewing takes, said (when no dye is hovered)
  int slot = 0;                                     // the slot DYE and SEW work on (kept by the caller)
  int *youAge = nullptr, *elders = nullptr;         // growing old (game options; null: not shown): you age, the old pass on
  const std::vector<std::string> *bodies = nullptr; // the bodies to choose from, by name ([0] your own, MakeHuman; null: no row)
  int body = 0;                                     // the one you have
  std::vector<std::string> paints;                  // a rigged model's paints (its biggest materials; empty: MakeHuman)
};
struct CustomizerResult {
  bool randomize = false, save = false, done = false;
  int wearSlot = -1, wearItem = -1;  // wear item (an index into WardrobeView::items; -1: none, bare feet or no hat)
  int dye = -1, sewStyle = -1;       // dye what's worn in WardrobeView::slot; sew that style for it
  int body = -1;                     // a body chosen (an index into WardrobeView::bodies)
};

// Palettes (linear colors).
static const V3 kSkinTones[] = {{0.98f, 0.80f, 0.68f}, {0.95f, 0.75f, 0.62f}, {0.88f, 0.64f, 0.50f}, {0.80f, 0.56f, 0.42f},
                                {0.66f, 0.44f, 0.30f}, {0.58f, 0.38f, 0.25f}, {0.45f, 0.28f, 0.17f}, {0.36f, 0.22f, 0.14f},
                                {0.26f, 0.15f, 0.09f}, {0.18f, 0.11f, 0.07f}};
static const V3 kHairColors[] = {{0.03f, 0.03f, 0.03f}, {0.12f, 0.07f, 0.04f}, {0.25f, 0.15f, 0.08f}, {0.50f, 0.32f, 0.14f},
                                 {0.85f, 0.70f, 0.40f}, {0.60f, 0.15f, 0.08f}, {0.75f, 0.75f, 0.78f}, {0.25f, 0.45f, 0.90f},
                                 {0.85f, 0.30f, 0.60f}, {0.30f, 0.75f, 0.35f}};
static const V3 kClothColors[] = {{0.85f, 0.85f, 0.85f}, {0.30f, 0.30f, 0.32f}, {0.03f, 0.03f, 0.04f}, {0.75f, 0.12f, 0.10f},
                                  {0.90f, 0.45f, 0.08f}, {0.90f, 0.78f, 0.15f}, {0.15f, 0.55f, 0.20f}, {0.15f, 0.35f, 0.75f},
                                  {0.07f, 0.10f, 0.30f}, {0.45f, 0.18f, 0.60f}};
static const V3 kEyeColors[] = {{0.04f, 0.04f, 0.05f}, {0.20f, 0.10f, 0.04f}, {0.35f, 0.20f, 0.08f}, {0.10f, 0.30f, 0.60f},
                                {0.30f, 0.55f, 0.75f}, {0.15f, 0.40f, 0.20f}, {0.45f, 0.45f, 0.50f}, {0.55f, 0.40f, 0.10f},
                                {0.50f, 0.10f, 0.10f}, {0.70f, 0.70f, 0.75f}};

inline bool sameColor(V3 a, V3 b) { return std::fabs(a.x - b.x) + std::fabs(a.y - b.y) + std::fabs(a.z - b.z) < 0.01f; }

// (shown in kTabOrder; the numbers stay as they were: kTabFace is the head, kTabFigure the torso, kTabHair the looks,
// kTabWear the clothes tab's MORE page: every catalogue piece of clothing)
enum CustomizerTab { kTabBody, kTabFace, kTabHair, kTabClothes, kTabWear, kTabShape, kTabFigure, kTabEyes, kTabMouth, kTabArms, kTabLegs, kNumTabs };
inline bool customizerFaceTab(int t) { return t == kTabFace || t == kTabEyes || t == kTabMouth || t == kTabHair; }  // (the camera on the face)

// Lays out and runs the panel. `tab` is the open tab (kept by the caller).
// Returns which buttons were clicked.
inline CustomizerResult customizerPanel(UiBuilder &ui, CharacterParams &c, const char *status, int &tab, WardrobeView *wd = nullptr) {
  CustomizerResult r;
  const int u = ui.u;
  const int x0 = 12, y0 = 12, pw = 200 * u;
  int row = 13 * u;
  const int labelW = 51 * u, ctrlX = x0 + 6 * u + labelW, ctrlW = pw - labelW - 12 * u;
  int y = 0;
  auto sliderRow = [&](int id, const char *name, float &v, float lo, float hi) {
    ui.label(x0 + 6 * u, y + 3 * u, name);
    ui.slider(id, ctrlX, y + 2 * u, ctrlW, 9 * u, v, lo, hi);
    y += row;
  };
  // a row (or rows) of buttons choosing one of n options, as many per row as fit
  auto choiceRow = [&](int id, const char *name, const char *const *opts, int n, int &v) {
    ui.label(x0 + 6 * u, y + 3 * u, name);
    int maxW = 0;
    for (int k = 0; k < n; ++k) maxW = std::max(maxW, UiList::textWidth(opts[k], u));
    const int gap = 2 * u;
    int perRow = std::max(1, std::min(n, (ctrlW + gap) / (maxW + 4 * u + gap)));
    int bw = (ctrlW - (perRow - 1) * gap) / perRow;
    for (int k = 0; k < n; ++k) {
      int col = k % perRow;
      if (k > 0 && col == 0) y += row - u;
      if (ui.button(id + k, ctrlX + col * (bw + gap), y + u, bw, 11 * u, opts[k], v == k)) v = k;
    }
    y += row;
  };
  auto colorRow = [&](int id, const char *name, int part, const V3 *pal) {
    ui.label(x0 + 6 * u, y + 3 * u, name);
    int sz = 9 * u, gap = (ctrlW - 10 * sz) / 9;
    for (int k = 0; k < 10; ++k)
      if (ui.swatch(id + k, ctrlX + k * (sz + gap), y + 2 * u, sz, packRGB(pal[k]), sameColor(c.colors[part], pal[k]))) c.colors[part] = pal[k];
    y += row;
  };
  static const char *kHairNames[kNumHair] = {"NONE", "SHORT", "LONG", "BUN", "PONY", "AFRO", "MOHAWK", "BUZZ"};
  static const char *kFaceNames[kNumFace] = {"NONE", "STACHE", "BEARD", "GOATEE"};
  static const char *kHatNames[kNumHat] = {"NONE", "BEANIE", "CAP", "STRAW"};
  static const char *kGlassNames[kNumGlasses] = {"NONE", "ROUND", "SHADES"};
  static const char *kTopNames[kNumTop] = {"TEE", "LONG", "TANK", "HOODIE", "JACKET"};
  static const char *kBottomNames[kNumBottom] = {"PANTS", "SHORTS", "SKIRT", "DRESS"};
  static const char *kShoeNames[kNumShoe] = {"SNEAKER", "BOOTS", "BARE"};
  static const char *kTabNames[kNumTabs] = {"BODY", "HEAD", "LOOKS", "CLOTHES", "CLOTHES", "FEATURES", "TORSO", "EYES", "NOSE+LIP", "ARMS", "LEGS"};
  static const int kTabOrder[] = {kTabBody, kTabFace, kTabEyes, kTabMouth, kTabFigure, kTabArms, kTabLegs, kTabHair, kTabClothes, kTabShape};
  const int nTabs = int(sizeof kTabOrder / sizeof kTabOrder[0]);
  const Wardrobe &W = wardrobe();
  // a catalogue slot (wardrobe.hpp) as a row: < its item > (the name: back to the basic choice, or none). Only
  // with a catalogue (tools/get_makehuman.sh); the items show on MakeHuman people
  auto wearRow = [&](int s, const char *name, bool basic) {
    const int n = W.count(s);
    if (!n) return;
    const int bw = 11 * u, gap = 2 * u, nw = ctrlW - 2 * (bw + gap), id = 1100 + 3 * s;
    int &v = c.wear[s];
    ui.label(x0 + 6 * u, y + 3 * u, name);
    if (ui.button(id, ctrlX, y + u, bw, 10 * u, "<")) v = (v + n) % (n + 1);
    const WearItem *it = W.item(s, v);
    std::string lb = it ? it->label : basic ? "BASIC" : "NONE";
    while (lb.size() > 1 && UiList::textWidth(lb.c_str(), u) > nw - 4 * u) lb.pop_back();
    if (ui.button(id + 1, ctrlX + bw + gap, y + u, nw, 10 * u, lb.c_str(), v != 0)) v = 0;
    if (ui.button(id + 2, ctrlX + bw + gap + nw + gap, y + u, bw, 10 * u, ">")) v = (v + 1) % (n + 1);
    y += row;
    if (const WearItem *w = W.item(s, v); w && *kUseWhat[itemUse(s, w->name)]) {  // what it's good for
      ui.label(ctrlX, y + u, kUseWhat[itemUse(s, w->name)], 0x9fc4ff);
      y += row - 3 * u;
    }
  };
  // the clothes tab's two pages: your clothes (or the basic ones), and MORE: the catalogue's
  auto clothesPages = [&]() {
    if (!W.count(kWTop)) return;
    const int gap = 2 * u, bw = (pw - 12 * u - gap) / 2;
    if (ui.button(970, x0 + 6 * u, y, bw, 11 * u, wd && wd->on ? "YOUR CLOTHES" : "BASIC", tab == kTabClothes)) tab = kTabClothes;
    if (ui.button(971, x0 + 6 * u + bw + gap, y, bw, 11 * u, "MORE CLOTHES", tab == kTabWear)) tab = kTabWear;
    y += row + u;
  };
  static const char *kBodyNames[kNumBodyTypes] = {"SLIM", "AVERAGE", "FIT", "CURVY", "HEAVY", "STOCKY"};
  static const char *kMoleNames[kNumMole] = {"NONE", "CHEEK", "LIP", "CHIN"};

  auto layout = [&]() {
    y = y0 + 3 * u;
    ui.L.bold(x0 + 6 * u, y + 2 * u, u + 1, "Character", uicol::kGold);
    y += row;
    {  // tabs, three rows of four: the body by area, then looks, clothes, wear and features
      const int per = 4, tw = (pw - 12 * u - (per - 1) * 2 * u) / per;
      for (int i = 0; i < nTabs; ++i) {
        const int k = kTabOrder[i];
        if (i > 0 && i % per == 0) y += 12 * u;
        const bool on = tab == k || (k == kTabClothes && tab == kTabWear);
        if (ui.button(400 + k, x0 + 6 * u + (i % per) * (tw + 2 * u), y, tw, 11 * u, kTabNames[k], on) && !on) tab = k;
      }
      y += row + u;
    }
    if (tab == kTabBody) {
      row = 12 * u;  // (a long tab: a little tighter)
      const bool model = wd && wd->body > 0;  // a rigged model as your body: its own shape
      if (wd && wd->bodies && wd->bodies->size() > 1) {  // < body > : yours (MakeHuman) or a model from the characters folder
        const int n = int(wd->bodies->size()), bw = 11 * u, gap = 2 * u, nw = ctrlW - 2 * (bw + gap);
        ui.label(x0 + 6 * u, y + 3 * u, "BODY");
        if (ui.button(1500, ctrlX, y + u, bw, 10 * u, "<")) r.body = (wd->body + n - 1) % n;
        std::string lb = (*wd->bodies)[size_t(std::min(std::max(wd->body, 0), n - 1))];
        for (char &ch : lb) ch = char(std::toupper((unsigned char)ch));
        while (lb.size() > 1 && UiList::textWidth(lb.c_str(), u) > nw - 4 * u) lb.pop_back();
        if (ui.button(1501, ctrlX + bw + gap, y + u, nw, 10 * u, lb.c_str(), wd->body > 0)) r.body = 0;
        if (ui.button(1502, ctrlX + bw + gap + nw + gap, y + u, bw, 10 * u, ">")) r.body = (wd->body + 1) % n;
        y += row;
      }
      if (model) {  // its paints: each a row of colors (the one chosen again: as made)
        for (size_t k = 0; k < wd->paints.size() && k < size_t(CharacterParams::kTints); ++k) {
          ui.label(x0 + 6 * u, y + 3 * u, wd->paints[k].c_str());  // (the caller's, kept: labels are drawn later)
          V3 &t = c.modelTint[k];
          const int sz = 9 * u, sg = (ctrlW - 10 * sz) / 9;
          for (int j = 0; j < 10; ++j) {
            const bool on = t.x >= 0.f && sameColor(t, kClothColors[j]);
            if (ui.swatch(1510 + 10 * int(k) + j, ctrlX + j * (sz + sg), y + 2 * u, sz, packRGB(kClothColors[j]), on)) t = on ? V3{-1, -1, -1} : kClothColors[j];
          }
          y += row;
        }
        if (!wd->paints.empty()) {
          bool any = false;
          for (const V3 &t : c.modelTint) any |= t.x >= 0.f;
          if (ui.button(1560, ctrlX, y + u, ctrlW, 10 * u, "AS MADE", !any) && any) for (V3 &t : c.modelTint) t = V3{-1, -1, -1};
          y += row;
        }
        ui.label(x0 + 6 * u, y + 2 * u, "THE OTHER TABS: YOUR MAKEHUMAN BODY", 0x9fc4ff);
        y += row - 2 * u;
      }
      if (!model) {  // quick picks: a body type sets the shape sliders below
        const int bt = bodyTypeOf(c), gap = 2 * u, bw = (ctrlW - 2 * gap) / 3;  // (three a row: the names are long)
        ui.label(x0 + 6 * u, y + 3 * u, "TYPE");
        for (int k = 0; k < kNumBodyTypes; ++k) {
          if (k == 3) y += row - u;
          if (ui.button(180 + k, ctrlX + (k % 3) * (bw + gap), y + u, bw, 11 * u, kBodyNames[k], bt == k)) applyBodyType(c, k);
        }
        y += row;
      }
      sliderRow(20, "SEX M-F", c.sex, 0.f, 1.f);
      sliderRow(21, "AGE", c.age, 18.f, 85.f);
      if (wd && wd->youAge) { static const char *kNoYes[2] = {"NO", "YES"}; choiceRow(170, "YOU AGE", kNoYes, 2, *wd->youAge); }
      if (wd && wd->elders) { static const char *kElders[2] = {"LIVE ON", "PASS ON"}; choiceRow(175, "ELDERS", kElders, 2, *wd->elders); }
      sliderRow(1, "HEIGHT", c.height, 1.3f, 2.15f);
      if (!model) {
        sliderRow(2, "BUILD", c.build, 0.75f, 1.35f);
        sliderRow(19, "WEIGHT", c.weight, 0.f, 1.f);
        sliderRow(22, "MUSCLE", c.muscle, 0.f, 1.f);
      }
    } else if (tab == kTabFigure) {  // the torso: shoulders, chest or bust, back, waist and belly
      row = 12 * u;
      sliderRow(3, "SHOULDER", c.shoulders, 0.65f, 1.38f);
      sliderRow(26, "TORSO", c.torso, 0.82f, 1.18f);
      sliderRow(50, "V TAPER", c.vshape, -1.5f, 1.5f);
      sliderRow(61, "BACK", c.back, -1.5f, 1.5f);
      sliderRow(23, c.sex > 0.35f ? "BUST" : "CHEST", c.chest, 0.6f, 1.6f);
      if (c.sex > 0.35f) {  // (the bust's own: MakeHuman's breasts come with a female body)
        sliderRow(51, "LIFT", c.bustLift, 0.f, 1.f);
        sliderRow(52, "SPACING", c.bustSpacing, -1.5f, 1.5f);
        sliderRow(53, "SET HIGH", c.bustHeight, -1.5f, 1.5f);
        sliderRow(54, "SHAPE", c.bustShape, -1.5f, 1.5f);
        sliderRow(55, "FULL ABOVE", c.bustFull, -1.5f, 1.5f);
      }
      sliderRow(56, "PECTORALS", c.pecs, -1.5f, 1.5f);
      sliderRow(24, "WAIST", c.waist, 0.62f, 1.38f);
      sliderRow(5, "BELLY", c.belly, 0.f, 1.5f);
    } else if (tab == kTabArms) {
      sliderRow(6, "LENGTH", c.armLength, 0.78f, 1.22f);
      sliderRow(58, "UPPER ARMS", c.upperArms, 0.55f, 1.45f);
      sliderRow(62, "FOREARMS", c.forearms, -1.5f, 1.5f);
      sliderRow(29, "HANDS", c.hands, 0.7f, 1.3f);
      sliderRow(63, "FINGERS", c.fingers, -1.5f, 1.5f);
    } else if (tab == kTabLegs) {
      sliderRow(7, "LENGTH", c.legLength, 0.78f, 1.22f);
      sliderRow(4, "HIPS", c.hips, 0.55f, 1.45f);
      sliderRow(57, "SEAT", c.seat, 0.55f, 1.45f);
      sliderRow(25, "THIGHS", c.thighs, 0.55f, 1.45f);
      sliderRow(60, "KNEES", c.knees, -1.5f, 1.5f);
      sliderRow(59, "CALVES", c.calves, 0.55f, 1.45f);
      sliderRow(64, "ANKLES", c.ankles, -1.5f, 1.5f);
      sliderRow(30, "FEET", c.feet, 0.7f, 1.3f);
    } else if (tab == kTabFace) {  // the head: its size and shape, forehead, cheeks, jaw, chin, ears, neck
      row = 12 * u;
      sliderRow(8, "SIZE", c.headSize, 0.65f, 1.38f);
      sliderRow(65, "SHAPE", c.headShape, -1.5f, 1.5f);
      sliderRow(34, "FOREHEAD", c.forehead, 0.79f, 1.21f);
      sliderRow(35, "CHEEKBONES", c.cheeks, 0.1f, 1.9f);
      sliderRow(66, "CHEEKS", c.cheekFull, -1.5f, 1.5f);
      sliderRow(17, "JAW", c.jaw, 0.55f, 1.45f);
      sliderRow(18, "CHIN", c.chin, 0.25f, 1.75f);
      sliderRow(67, "CHIN LENGTH", c.chinHeight, -1.5f, 1.5f);
      sliderRow(14, "EARS", c.earSize, 0.3f, 2.2f);
      sliderRow(68, "EARS OUT", c.earsOut, -1.5f, 1.5f);
      sliderRow(69, "EAR TIPS", c.earPoint, 0.f, 1.f);
      sliderRow(27, "NECK", c.neck, 0.55f, 1.45f);
      sliderRow(28, "NECK LENGTH", c.neckLength, 0.55f, 1.45f);
      choiceRow(100, "BEARD", kFaceNames, kNumFace, c.facialHair);
      wearRow(kWBeard, "  MORE", true);
    } else if (tab == kTabEyes) {
      sliderRow(10, "SIZE", c.eyeSize, 0.55f, 1.6f);
      sliderRow(11, "SPACING", c.eyeSpacing, 0.7f, 1.3f);
      sliderRow(70, "HEIGHT", c.eyeHeight, -1.5f, 1.5f);
      sliderRow(31, "TILT", c.eyeTilt, -1.5f, 1.5f);
      sliderRow(32, "LIDS", c.eyeOpen, 0.5f, 1.6f);
      sliderRow(71, "BAGS", c.eyeBags, -1.5f, 1.5f);
      colorRow(220, "COLOR", kPartEyes, kEyeColors);
      sliderRow(12, "BROWS", c.brows, 0.f, 1.8f);
      sliderRow(33, "BROW ARC", c.browArch, 0.f, 2.6f);
      sliderRow(72, "BROW HEIGHT", c.browHeight, -1.5f, 1.5f);
      wearRow(kWBrows, "BROW STYLE", true);
      wearRow(kWLashes, "LASHES", true);
    } else if (tab == kTabMouth) {
      sliderRow(13, "NOSE", c.noseSize, 0.3f, 2.2f);
      sliderRow(36, "BRIDGE", c.noseBridge, -1.5f, 1.5f);
      sliderRow(37, "WIDTH", c.noseWidth, 0.5f, 1.52f);
      sliderRow(38, "TIP", c.noseTip, -1.5f, 1.5f);
      sliderRow(73, "NOSTRILS", c.nostrils, -1.5f, 1.5f);
      sliderRow(15, "MOUTH", c.mouthWidth, 0.48f, 1.52f);
      sliderRow(39, "LIPS", c.lips, 0.3f, 2.05f);
      sliderRow(74, "CUPID BOW", c.cupidBow, -1.5f, 1.5f);
      sliderRow(16, "SMILE", c.smile, -1.1f, 1.6f);
    } else if (tab == kTabHair) {  // (looks: skin, then hair and the rest)
      colorRow(200, "SKIN", kPartSkin, kSkinTones);
      wearRow(kWSkin, "  MORE", true);
      sliderRow(40, "FRECKLES", c.freckles, 0.f, 1.f);
      sliderRow(41, "BLUSH", c.blush, 0.f, 1.f);
      choiceRow(190, "MARK", kMoleNames, kNumMole, c.mole);
      choiceRow(110, "HAIR", kHairNames, kNumHair, c.hairStyle);
      wearRow(kWHair, "  MORE", true);
      colorRow(240, "HAIR COL", kPartHair, kHairColors);
      if (!(wd && wd->on)) choiceRow(120, "HAT", kHatNames, kNumHat, c.hat);  // (in the game: a hat is clothes, from the wardrobe)
      choiceRow(130, "GLASSES", kGlassNames, kNumGlasses, c.glasses);
      wearRow(kWGlasses, "  MORE", true);
      wearRow(kWNails, "NAILS", false);
      colorRow(260, "ACCENT", kPartAccent, kClothColors);
    } else if (tab == kTabShape) {  // horns, wings and a tail; the packs' shape targets (wardrobe.hpp ShapeSlot): < its name >, and how strong
      row = 12 * u;
      if (!W.count(kNumWear + kSEars)) { ui.label(x0 + 6 * u, y + 3 * u, "NO CATALOGUE: RUN TOOLS/GET_MAKEHUMAN.SH", 0x8a8a8a); y += row; }
      wearRow(kWHorns, "HORNS", false);
      wearRow(kWWings, "WINGS", false);
      wearRow(kWTail, "TAIL", false);
      wearRow(kWBody, "BODY", false);
      const int bw = 11 * u, gap = 2 * u, nw = ctrlW - 2 * (bw + gap);
      for (int s = 0; s < kNumShape; ++s) {
        const int n = W.count(kNumWear + s), id = 1000 + 4 * s;
        int &v = c.shape[s];
        const int was = v;
        ui.label(x0 + 6 * u, y + 3 * u, kShapeName[s]);
        if (ui.button(id, ctrlX, y + u, bw, 10 * u, "<") && n) v = (v + n) % (n + 1);
        const WearItem *it = W.item(kNumWear + s, v);
        std::string lb = it ? it->label : "NONE";
        while (lb.size() > 1 && UiList::textWidth(lb.c_str(), u) > nw - 4 * u) lb.pop_back();
        if (ui.button(id + 1, ctrlX + bw + gap, y + u, nw, 10 * u, lb.c_str(), v != 0)) v = 0;
        if (ui.button(id + 2, ctrlX + bw + gap + nw + gap, y + u, bw, 10 * u, ">") && n) v = (v + 1) % (n + 1);
        if (v && !was) c.shapeAmt[s] = 1.f;  // (a new pick: at full strength)
        y += row;
        if (v) sliderRow(id + 3, "  AMOUNT", c.shapeAmt[s], 0.f, 1.f);
      }
    } else if (tab == kTabWear) {  // clothes, MORE: every piece of clothing in the catalogue, a slot a row
      clothesPages();
      row = 12 * u;
      if (!W.count(kWTop)) { ui.label(x0 + 6 * u, y + 3 * u, "NO CATALOGUE: RUN TOOLS/GET_MAKEHUMAN.SH", 0x8a8a8a); y += row; }
      wearRow(kWTop, "TOP", true);
      wearRow(kWBottom, "BOTTOM", true);
      wearRow(kWOutfit, "OUTFIT", false);
      wearRow(kWShoes, "SHOES", true);
      wearRow(kWHat, "HAT", true);
      wearRow(kWMask, "MASK", false);
      wearRow(kWGloves, "GLOVES", false);
      wearRow(kWCarry, "CARRY", false);
      wearRow(kWExtra, "EXTRA", false);
      wearRow(kWUnder, "UNDER", false);
      static const char *kColorsOpts[2] = {"YOUR COLORS", "AS MADE"};
      choiceRow(960, "COLORS", kColorsOpts, 2, c.asMade);
      if ((c.hat == kHatNone && c.wear[kWHat]) || (c.shoes == kShoeBare && c.wear[kWShoes])) {  // (they're how a worn hat or shoes look)
        ui.label(x0 + 6 * u, y + 3 * u, c.hat == kHatNone && c.wear[kWHat] ? "SHOWN WHEN A HAT IS ON" : "SHOWN WHEN SHOES ARE ON", 0x8a8a8a);
        y += row;
      }
    } else if (wd && wd->on) {  // the clothes you own
      clothesPages();
      static const char *const *kSlotStyles[4] = {kTopNames, kBottomNames, kShoeNames, kHatNames};
      static const char *kSlotNames[4] = {"TOP", "BOTTOM", "SHOES", "HAT"};
      ui.label(x0 + 6 * u, y + 3 * u, wd->canChange ? "YOUR CLOTHES" : "YOUR CLOTHES - CHANGE AT YOUR WARDROBE", 0x9fc4ff);
      y += row;
      const int gap = 2 * u, perRow = 3, bw = (ctrlW - (perRow - 1) * gap) / perRow;
      for (int sl = 0; sl < 4; ++sl) {
        ui.label(x0 + 6 * u, y + 3 * u, kSlotNames[sl]);
        int k = 0;
        auto add = [&](int item, const char *name, V3 col, bool chip) {
          const int cx = ctrlX + (k % perRow) * (bw + gap);
          if (k > 0 && k % perRow == 0) y += row - u;
          const bool sel = wd->worn[sl] == item;
          if (ui.button(600 + sl * 32 + k, cx, y + u, bw, 11 * u, name, sel) && wd->canChange) { r.wearSlot = sl; r.wearItem = item; }
          if (chip) ui.L.rect(cx + u, y + u + 11 * u - 3 * u, bw - 2 * u, 2 * u, packRGB(col));  // its color, along the bottom
          ++k;
        };
        if (sl == 2) add(-1, "BARE", V3{0, 0, 0}, false);
        if (sl == 3) add(-1, "NONE", V3{0, 0, 0}, false);
        for (size_t i = 0; i < wd->items.size(); ++i)
          if (wd->items[i].slot == sl) add(int(i), kSlotStyles[sl][wd->items[i].style], wd->items[i].color, true);
        y += row;
      }
      if (wd->canChange) {
        y += u;
        ui.label(x0 + 6 * u, y + 3 * u, "DYE AND SEW FOR", 0x9fc4ff);
        y += row - 2 * u;
        {  // which slot (across the whole panel: the names are long)
          const int tw = (pw - 12 * u - 3 * gap) / 4;
          for (int sl = 0; sl < 4; ++sl)
            if (ui.button(740 + sl, x0 + 6 * u + sl * (tw + gap), y + u, tw, 11 * u, kSlotNames[sl], wd->slot == sl)) wd->slot = sl;
          y += row;
        }
        ui.label(x0 + 6 * u, y + 3 * u, "DYE");
        const char *tip = wd->sewWhat;
        {
          const int sz = 9 * u, sg = (ctrlW - 8 * sz) / 7;
          for (int d = 0; d < 8; ++d) {
            if (ui.hover(ctrlX + d * (sz + sg), y + 2 * u, sz, sz)) tip = wd->dyeTip[d].c_str();
            const V3 col = wd->dyeHave[d] ? wd->dye[d] : wd->dye[d] * 0.3f + V3{0.12f, 0.12f, 0.14f};
            if (ui.swatch(760 + d, ctrlX + d * (sz + sg), y + 2 * u, sz, packRGB(col), false) && wd->dyeHave[d]) r.dye = d;
          }
          y += row;
        }
        ui.label(x0 + 6 * u, y + 3 * u, "SEW");
        {
          int k = 0;
          const int sw = (ctrlW - gap) / 2;  // two a row: a name and what it takes
          for (int st = 0; st < 5; ++st) {
            const int n = wd->sewCost[wd->slot][st];
            if (n < 0) continue;
            if (k > 0 && k % 2 == 0) y += row - u;
            char lb[24];
            snprintf(lb, sizeof lb, "%s  %d", kSlotStyles[wd->slot][st], n);
            const int cx = ctrlX + (k % 2) * (sw + gap);
            if (ui.button(780 + st, cx, y + u, sw, 11 * u, lb, false) && wd->sewHave[wd->slot][st]) r.sewStyle = st;
            if (!wd->sewHave[wd->slot][st]) ui.L.rect(cx, y + u, sw, 11 * u, 0x14171c, 150);  // (not the makings: dimmed)
            ++k;
          }
          if (!k) ui.label(ctrlX, y + 3 * u, "SHOES ARE A COBBLER'S WORK", 0x8a8a8a);
          y += row;
        }
        ui.label(x0 + 6 * u, y + 3 * u, tip, 0xb8c0cc);
        y += row;
      }
    } else {
      clothesPages();
      choiceRow(140, "TOP", kTopNames, kNumTop, c.top);
      colorRow(280, "COLOR", kPartShirt, kClothColors);
      choiceRow(150, "BOTTOM", kBottomNames, kNumBottom, c.bottom);
      colorRow(300, "COLOR", kPartPants, kClothColors);
      choiceRow(160, "SHOES", kShoeNames, kNumShoe, c.shoes);
      colorRow(320, "COLOR", kPartShoes, kClothColors);
    }
    y += row / 3;
    int bw3 = (pw - 12 * u - 2 * 4 * u) / 3;
    if (ui.button(500, x0 + 6 * u, y, bw3, 11 * u, "RANDOM")) r.randomize = true;
    if (ui.button(501, x0 + 6 * u + (bw3 + 4 * u), y, bw3, 11 * u, "SAVE")) r.save = true;
    if (ui.button(502, x0 + 6 * u + 2 * (bw3 + 4 * u), y, bw3, 11 * u, "DONE")) r.done = true;
    y += row + u;
    ui.label(x0 + 6 * u, y, status, 0xb8c0cc);
    y += 10 * u;
  };
  // background first (drawn under everything), sized once the open tab is laid out
  const int bg = ui.L.reserve(2);  // (the panel: its shadow and itself)
  layout();
  ui.L.panelAt(bg, x0, y0, pw, y - y0, 225);
  return r;
}
