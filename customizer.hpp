// Character customizer panel: sliders for proportions, hair style buttons,
// color swatches per body part, and Random / Save / Done buttons.
#pragma once
#include "character.hpp"
#include "ui.hpp"

struct CustomizerResult { bool randomize = false, save = false, done = false; };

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

enum CustomizerTab { kTabBody, kTabFace, kTabHair, kTabClothes, kNumTabs };

// Lays out and runs the panel. `tab` is the open tab (kept by the caller).
// Returns which buttons were clicked.
inline CustomizerResult customizerPanel(UiBuilder &ui, CharacterParams &c, const char *status, int &tab) {
  CustomizerResult r;
  const int u = ui.u;
  const int x0 = 12, y0 = 12, pw = 200 * u, row = 13 * u;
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
  static const char *kTabNames[kNumTabs] = {"BODY", "FACE", "HAIR", "CLOTHES"};

  auto layout = [&]() {
    y = y0 + 3 * u;
    ui.label(x0 + 6 * u, y + 3 * u, "CHARACTER", 0x9fc4ff);
    y += row;
    {  // tabs
      int tw = (pw - 12 * u - 3 * 2 * u) / kNumTabs;
      for (int k = 0; k < kNumTabs; ++k)
        if (ui.button(400 + k, x0 + 6 * u + k * (tw + 2 * u), y, tw, 11 * u, kTabNames[k], tab == k)) tab = k;
      y += row + u;
    }
    if (tab == kTabBody) {
      sliderRow(20, "SEX M-F", c.sex, 0.f, 1.f);
      sliderRow(21, "AGE", c.age, 18.f, 85.f);
      sliderRow(1, "HEIGHT", c.height, 1.45f, 2.05f);
      sliderRow(2, "BUILD", c.build, 0.75f, 1.35f);
      sliderRow(22, "MUSCLE", c.muscle, 0.f, 1.f);
      sliderRow(3, "SHOULDER", c.shoulders, 0.8f, 1.25f);
      sliderRow(23, "CHEST", c.chest, 0.6f, 1.6f);
      sliderRow(24, "WAIST", c.waist, 0.8f, 1.25f);
      sliderRow(5, "BELLY", c.belly, 0.f, 1.f);
      sliderRow(4, "HIPS", c.hips, 0.8f, 1.3f);
      sliderRow(25, "THIGHS", c.thighs, 0.8f, 1.3f);
      sliderRow(26, "TORSO", c.torso, 0.9f, 1.12f);
      sliderRow(6, "ARMS", c.armLength, 0.85f, 1.15f);
      sliderRow(7, "LEGS", c.legLength, 0.85f, 1.15f);
      sliderRow(27, "NECK", c.neck, 0.8f, 1.3f);
      sliderRow(28, "NECK LEN", c.neckLength, 0.75f, 1.3f);
      sliderRow(8, "HEAD", c.headSize, 0.8f, 1.25f);
      sliderRow(29, "HANDS", c.hands, 0.85f, 1.2f);
      sliderRow(30, "FEET", c.feet, 0.85f, 1.2f);
      colorRow(200, "SKIN", kPartSkin, kSkinTones);
    } else if (tab == kTabFace) {
      sliderRow(10, "EYES", c.eyeSize, 0.7f, 1.4f);
      sliderRow(11, "SPACING", c.eyeSpacing, 0.8f, 1.2f);
      sliderRow(31, "EYE TILT", c.eyeTilt, -1.f, 1.f);
      sliderRow(32, "LIDS", c.eyeOpen, 0.6f, 1.4f);
      sliderRow(12, "BROWS", c.brows, 0.f, 1.8f);
      sliderRow(33, "BROW ARC", c.browArch, 0.f, 2.f);
      sliderRow(34, "FOREHEAD", c.forehead, 0.88f, 1.15f);
      sliderRow(35, "CHEEKS", c.cheeks, 0.4f, 1.6f);
      sliderRow(13, "NOSE", c.noseSize, 0.5f, 1.8f);
      sliderRow(36, "BRIDGE", c.noseBridge, -1.f, 1.f);
      sliderRow(37, "NOSE W", c.noseWidth, 0.7f, 1.5f);
      sliderRow(38, "NOSE TIP", c.noseTip, -1.f, 1.f);
      sliderRow(14, "EARS", c.earSize, 0.5f, 1.8f);
      sliderRow(15, "MOUTH", c.mouthWidth, 0.7f, 1.35f);
      sliderRow(39, "LIPS", c.lips, 0.6f, 1.7f);
      sliderRow(16, "SMILE", c.smile, -1.f, 1.f);
      sliderRow(17, "JAW", c.jaw, 0.8f, 1.3f);
      sliderRow(18, "CHIN", c.chin, 0.6f, 1.5f);
      colorRow(220, "EYES", kPartEyes, kEyeColors);
      choiceRow(100, "BEARD", kFaceNames, kNumFace, c.facialHair);
    } else if (tab == kTabHair) {
      choiceRow(110, "STYLE", kHairNames, kNumHair, c.hairStyle);
      colorRow(240, "COLOR", kPartHair, kHairColors);
      choiceRow(120, "HAT", kHatNames, kNumHat, c.hat);
      choiceRow(130, "GLASSES", kGlassNames, kNumGlasses, c.glasses);
      colorRow(260, "ACCENT", kPartAccent, kClothColors);
    } else {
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
  ui.L.rect(x0, y0, pw, 1, 0x14171c, 0);
  int bg = ui.L.nRects - 1;
  layout();
  ui.L.rects[bg] = {x0, y0, pw, y - y0, 0x14171c, 210, 0, 0};
  ui.L.grow(x0, y0, pw, y - y0);
  return r;
}
