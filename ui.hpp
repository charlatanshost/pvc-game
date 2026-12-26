// GPU-drawn UI: HUD, menus, the character customizer.
//
// Immediate mode: every frame the host describes the UI as a list of
// rectangles and text runs (UiList), and widgets (sliders, buttons, swatches)
// read the mouse while they are being added. One kernel then draws the whole
// list over the finished frame, one work-item per pixel of the UI's bounding
// box, so the cost is independent of how many widgets there are.
//
// Text: Noto Sans (regular and bold), anti-aliased, from an atlas baked offline
// for each UI scale (tools/make_ui_font.py -> assets/ui_font.bin). The host lays
// each run out (pen position per character); the kernel finds the character
// under a pixel by binary search and reads its coverage, with a soft shadow.
// Rectangles: sharp and flat by default (bars, ticks); optionally rounded, with
// a vertical gradient, a border and a soft edge (panels and their shadows).
#pragma once
#include "vecmath.hpp"
#include "uitext.hpp"
#include <algorithm>
#include <climits>
#include <cctype>
#include <cmath>
#include <new>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <unistd.h>

// Icons in the font (char codes): a heart, a bullet, an arrow, a star, a check, up/down triangles, a heart outline
#define UI_HEART "\x01"
#define UI_BULLET "\x02"
#define UI_ARROW "\x03"
#define UI_STAR "\x04"
#define UI_CHECK "\x05"
#define UI_UP "\x06"
#define UI_DOWN "\x07"
#define UI_HEART_O "\x08"

// ---- the font ------------------------------------------------------------------
struct UiGlyph { int16_t ax, ay, w, h, ox, oy; float adv; };  // atlas spot; ink size; ink top-left from the pen on the baseline
struct UiFace { int em, base, lineH; UiGlyph g[128]; };       // base: the baseline below the text's y
struct UiFont {
  static constexpr int kStyles = 2, kScales = 6;
  UiFace face[kStyles][kScales];
  int atlasW = 0, atlasH = 0;
  std::vector<uint8_t> atlas;
  bool ok = false;
  const UiFace &f(int style, int scale) const { return face[std::clamp(style, 0, kStyles - 1)][std::clamp(scale, 1, kScales) - 1]; }
  bool load(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return false;
    char magic[4]; uint32_t hd[5];
    bool good = fread(magic, 1, 4, fp) == 4 && !memcmp(magic, "PVCF", 4) && fread(hd, 4, 5, fp) == 5 && hd[0] == 1 && hd[1] == kStyles && hd[2] == kScales;
    for (int s = 0; good && s < kStyles; ++s)
      for (int k = 0; good && k < kScales; ++k) {
        UiFace &fc = face[s][k];
        int32_t m[3];
        good = fread(m, 4, 3, fp) == 3;
        fc.em = m[0]; fc.base = m[1]; fc.lineH = m[2];
        for (int c = 0; good && c < 128; ++c) {
          int16_t v[6]; float a;
          good = fread(v, 2, 6, fp) == 6 && fread(&a, 4, 1, fp) == 1;
          fc.g[c] = {v[0], v[1], v[2], v[3], v[4], v[5], a};
        }
      }
    if (good) {
      atlasW = int(hd[3]); atlasH = int(hd[4]);
      atlas.resize(size_t(atlasW) * size_t(atlasH));
      good = fread(atlas.data(), 1, atlas.size(), fp) == atlas.size();
    }
    fclose(fp);
    return ok = good;
  }
  // Pen positions of each character (and the run's width): what the kernel reads
  int layout(const char *s, int scale, int style, int16_t *gx, int maxN) const {
    const UiFace &fc = f(style, scale);
    float pen = 0.f;
    int n = 0;
    for (; s[n] && n < maxN; ++n) {
      if (gx) gx[n] = int16_t(std::lround(pen));
      const unsigned char c = (unsigned char)s[n];
      pen += c < 128 ? fc.g[c].adv : fc.g['?'].adv;
    }
    return int(std::lround(pen));
  }
};
// The font, loaded once: assets/ui_font.bin here, else beside the program
static inline const UiFont &uiFont() {
  static UiFont font = [] {
    UiFont f{};
    if (f.load("assets/ui_font.bin")) return f;
    char exe[4096];
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n > 0) {
      exe[n] = 0;
      std::string p(exe);
      p = p.substr(0, p.find_last_of('/') + 1) + "assets/ui_font.bin";
      if (f.load(p.c_str())) return f;
    }
    fprintf(stderr, "ui: assets/ui_font.bin missing (python3 -I tools/make_ui_font.py makes it): text will not show\n");
    for (auto &st : f.face) for (UiFace &fc : st) { fc.em = 9; fc.base = 7; fc.lineH = 12; for (UiGlyph &g : fc.g) g = {0, 0, 0, 0, 0, 0, 6.f}; }
    return f;
  }();
  return font;
}

// ---- the look --------------------------------------------------------------------
namespace uicol {
constexpr uint32_t kText = 0xe8ecf2, kMuted = 0x8d96a6, kDim = 0x6a7282, kGold = 0xf2c45a, kCyan = 0x5fd0e8, kGood = 0x8ce070,
                   kBad = 0xff9a7a, kPink = 0xff9ac0, kBlue = 0xa8c8ff, kHint = 0xc8ffe0;
constexpr uint32_t kPanelTop = 0x202838, kPanelBot = 0x121620, kPanelEdge = 0x4a5670, kRule = 0x3a4458, kSelect = 0x2c4a66;
}  // namespace uicol

// ---- draw list -----------------------------------------------------------------
// rgb2: the bottom's color (a gradient); radius: rounded corners; soft: a soft edge that wide
// (shadows); border: an edge that wide in brgb at balpha
struct UiRect { int x, y, w, h; uint32_t rgb, rgb2; int alpha, radius, soft, border; uint32_t brgb; int balpha;
                int img; };  // img: a picture (UiRenderer::setImages slot + 1) in place of the color, 0 none
struct UiText {
  static constexpr int kMaxChars = 96;
  int x, y, scale, style, n, w;  // style 0 regular, 1 bold; n chars; w the run's width
  int after;                     // the rects added before it (drawn in the order added: a later panel covers it)
  uint32_t rgb; int shadow;
  int16_t gx[kMaxChars];
  char s[kMaxChars];
};
struct UiList {
  static constexpr int kMaxRects = 640, kMaxTexts = 256;
  // Tiles: the draw kernel visits only what overlaps a pixel's tile (binned on the host, in the order
  // added; UiRenderer::draw). Entries: a rect's index, or a text's with kTextBit.
  static constexpr int kTile = 32, kMaxTiles = 8192, kMaxBin = 49152, kTextBit = 1 << 30;
  int nRects = 0, nTexts = 0;
  int tilesX = 0, tilesY = 0, nBin = 0;  // nBin 0: not binned (each pixel visits everything)
  int x0 = 1 << 30, y0 = 1 << 30, x1 = 0, y1 = 0;  // bounding box of everything
  int u = 2;  // the UI unit (panel corners and shadows scale with it)
  UiRect rects[kMaxRects];
  UiText texts[kMaxTexts];
  int binStart[kMaxTiles + 1];
  int binItem[kMaxBin];
  void grow(int x, int y, int w, int h) { x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x + w); y1 = std::max(y1, y + h); }
  // a flat, sharp rectangle (bars, ticks, marks)
  void rect(int x, int y, int w, int h, uint32_t rgb, int alpha = 255) {
    if (nRects >= kMaxRects || w <= 0 || h <= 0) return;
    rects[nRects++] = {x, y, w, h, rgb, rgb, alpha, 0, 0, 0, 0, 0};
    grow(x, y, w, h);
  }
  // rounded, with a gradient top to bottom and an optional border
  void round(int x, int y, int w, int h, int radius, uint32_t top, uint32_t bot, int alpha = 255, int border = 0, uint32_t brgb = 0, int balpha = 0) {
    if (nRects >= kMaxRects || w <= 0 || h <= 0) return;
    rects[nRects++] = {x, y, w, h, top, bot, alpha, std::min(radius, std::min(w, h) / 2), 0, border, brgb, balpha};
    grow(x, y, w, h);
  }
  // a picture from the image atlas (UiRenderer::setImages), rounded (radius w/2: a disc)
  void image(int x, int y, int w, int h, int radius, int slot, int alpha = 255) {
    if (nRects >= kMaxRects || w <= 0 || h <= 0 || slot < 0) return;
    rects[nRects++] = {x, y, w, h, 0, 0, alpha, std::min(radius, std::min(w, h) / 2), 0, 0, 0, 0, slot + 1};
    grow(x, y, w, h);
  }
  // a soft shadow under a box
  void shadow(int x, int y, int w, int h, int radius, int soft, int alpha) {
    if (nRects >= kMaxRects || w <= 0 || h <= 0) return;
    rects[nRects++] = {x, y, w, h, 0, 0, alpha, radius, soft, 0, 0, 0};
    grow(x - soft, y - soft, w + 2 * soft, h + 2 * soft);
  }
  // the standard panel: a soft shadow, a dark gradient, a fine light edge (alpha: how see-through)
  void panel(int x, int y, int w, int h, int alpha = 215, uint32_t top = uicol::kPanelTop, uint32_t bot = uicol::kPanelBot) {
    const int r = std::max(3, 2 * u);
    shadow(x, y + u, w, h, r, 3 * u, alpha * 3 / 5);
    round(x, y, w, h, r, top, bot, alpha, std::max(1, u / 2), uicol::kPanelEdge, std::min(255, alpha));
  }
  // Room for n rects now, filled in later (something drawn under what's laid out after it); returns the first
  int reserve(int n) { const int at = nRects; for (int k = 0; k < n; ++k) rect(0, 0, 1, 1, 0, 0); return at; }
  void panelAt(int at, int x, int y, int w, int h, int alpha = 215) {  // a panel into two reserved rects
    if (at + 2 > nRects) return;
    const int keep = nRects;
    nRects = at; panel(x, y, w, h, alpha); nRects = keep;
  }
  // a pill-shaped tag behind a word (colored, see-through)
  void pill(int x, int y, int w, int h, uint32_t rgb, int alpha = 90) { round(x, y, w, h, h / 2, rgb, rgb, alpha); }
  // a hairline across a panel
  void rule(int x, int y, int w) { rect(x, y, w, std::max(1, u / 2), uicol::kRule, 200); }
  int text(int x, int y, int scale, const char *s, uint32_t rgb = 0xffffff, int style = 0, bool shadow = true) {
    if (nTexts >= kMaxTexts || !s || !*s) return 0;
    UiText &t = texts[nTexts++];
    t.x = x; t.y = y; t.scale = std::clamp(scale, 1, UiFont::kScales); t.style = style; t.rgb = rgb; t.shadow = shadow ? 1 : 0; t.after = nRects;
    snprintf(t.s, sizeof t.s, "%s", s);
    t.w = uiFont().layout(t.s, t.scale, style, t.gx, UiText::kMaxChars);
    t.n = int(strlen(t.s));
    const UiFace &fc = uiFont().f(style, t.scale);
    grow(x - 1, y - fc.em / 4, t.w + 2 + t.scale, fc.lineH + fc.em / 4 + t.scale);
    return t.w;
  }
  int bold(int x, int y, int scale, const char *s, uint32_t rgb = 0xffffff) { return text(x, y, scale, s, rgb, 1); }
  static int textWidth(const char *s, int scale, int style = 0) { return uiFont().layout(s, std::clamp(scale, 1, UiFont::kScales), style, nullptr, INT_MAX); }
  // keycaps in the keys the player presses (main.cpp sets it: the rebound keys, settings Controls; not in menus)
  static inline std::string (*keyLabel)(const char *) = nullptr;
  static std::string keyShown(const char *k) { return keyLabel ? keyLabel(k) : std::string(k); }
  // a key on the keyboard: a little light cap with its name; returns its width
  int keycap(int x, int y, const char *key0) {
    const std::string ks = keyShown(key0); const char *key = ks.c_str();
    const int tw = textWidth(key, u, 1), w = std::max(tw + 3 * u, 8 * u), h = 9 * u;
    round(x, y - u, w, h, std::max(2, u), 0xf0f3f8, 0xb4bcc8, 235, std::max(1, u / 2), 0x2a3040, 200);
    rect(x + u, y - u + h - std::max(1, u / 2) - 1, w - 2 * u, std::max(1, u / 2), 0x8a92a0, 200);
    text(x + (w - tw) / 2, y, u, key, 0x1a2030, 1, false);
    return w;
  }
  // "KEY  what it does": a keycap, then the words; returns the width
  int hint(int x, int y, const char *key, const char *what, uint32_t rgb = uicol::kText) {
    const int kw = keycap(x, y, key);
    return kw + 2 * u + text(x + kw + 2 * u, y, u, what, rgb);
  }
  static int hintWidth(int u, const char *key0, const char *what) {
    const std::string ks = keyShown(key0); const char *key = ks.c_str();
    return std::max(textWidth(key, u, 1) + 3 * u, 8 * u) + 2 * u + textWidth(what, u);
  }
};

// Word wrap to a width in pixels (the first line maxW - first wide)
static inline std::vector<std::string> wrapPx(const std::string &text, int maxW, int scale, int first = 0, int style = 0) {
  std::vector<std::string> out;
  std::string cur, word;
  int lim = maxW - std::min(first, maxW / 2);
  for (size_t k = 0; k <= text.size(); ++k) {
    const char c = k < text.size() ? text[k] : ' ';
    if (c != ' ') { word += c; continue; }
    if (word.empty()) continue;
    const std::string t = cur.empty() ? word : cur + " " + word;
    if (!cur.empty() && UiList::textWidth(t.c_str(), scale, style) > lim) { out.push_back(cur); cur = word; lim = maxW; }
    else cur = t;
    word.clear();
  }
  if (!cur.empty()) out.push_back(cur);
  return out;
}

static inline uint32_t packRGB(V3 c) {  // linear color -> display RGB8 (same gamma as the frame)
  auto ch = [](float v) { return uint32_t(std::sqrt(std::min(std::max(v, 0.f), 1.f)) * 255.f + 0.5f); };
  return ch(c.x) << 16 | ch(c.y) << 8 | ch(c.z);
}

// Draws `list` (already in device memory) over the image.
static inline sycl::event drawUi(sycl::queue &q, uint32_t *img, int w, int h, const UiList *list, const UiList &hostCopy,
                                 const UiFace *faces, const uint8_t *atlas, int atlasW, const uint32_t *images = nullptr, int imgN = 0) {
  int x0 = std::max(hostCopy.x0, 0), y0 = std::max(hostCopy.y0, 0);
  int x1 = std::min(hostCopy.x1, w), y1 = std::min(hostCopy.y1, h);
  if (x1 <= x0 || y1 <= y0) return q.ext_oneapi_submit_barrier();
  int bw = x1 - x0, bh = y1 - y0;
  sycl::nd_range<2> r{{size_t((bh + 7) / 8 * 8), size_t((bw + 31) / 32 * 32)}, {8, 32}};
  return q.parallel_for(r, [=](sycl::nd_item<2> it) {
    int py = y0 + int(it.get_global_id(0)), px = x0 + int(it.get_global_id(1));
    if (px >= x1 || py >= y1) return;
    const UiList &L = *list;
    size_t idx = size_t(py) * w + px;
    uint32_t p = img[idx];
    float r = float((p >> 16) & 255), g = float((p >> 8) & 255), b = float(p & 255);
    bool touched = false;
    const float fx = float(px) + 0.5f, fy = float(py) + 0.5f;
    auto drawRect = [&](const UiRect &R) {
      const int s = R.soft;
      if (px < R.x - s || py < R.y - s || px >= R.x + R.w + s || py >= R.y + R.h + s) return;
      float a = R.alpha * (1.f / 255.f);
      uint32_t c = R.rgb;
      if (R.radius == 0 && s == 0 && R.border == 0 && R.rgb == R.rgb2 && R.img == 0) {  // flat and sharp: the common case
        r += (float((c >> 16) & 255) - r) * a; g += (float((c >> 8) & 255) - g) * a; b += (float(c & 255) - b) * a;
        touched = true;
        return;
      }
      // rounded box: distance from its edge (negative inside)
      const float hx = R.w * 0.5f, hy = R.h * 0.5f, rad = float(R.radius);
      const float qx = sycl::fabs(fx - (R.x + hx)) - (hx - rad), qy = sycl::fabs(fy - (R.y + hy)) - (hy - rad);
      const float ox = sycl::fmax(qx, 0.f), oy = sycl::fmax(qy, 0.f);
      const float d = sycl::sqrt(ox * ox + oy * oy) + sycl::fmin(sycl::fmax(qx, qy), 0.f) - rad;
      float cov;
      if (s > 0) { const float t = sycl::clamp((d + s) / (2.f * s), 0.f, 1.f); cov = 1.f - t * t * (3.f - 2.f * t); }
      else cov = sycl::clamp(0.5f - d, 0.f, 1.f);
      if (cov <= 0.f) return;
      const float t = sycl::clamp((fy - R.y) / float(R.h), 0.f, 1.f);
      float cr = float((c >> 16) & 255), cg = float((c >> 8) & 255), cb = float(c & 255);
      if (R.rgb2 != R.rgb) {
        const uint32_t c2 = R.rgb2;
        cr += (float((c2 >> 16) & 255) - cr) * t; cg += (float((c2 >> 8) & 255) - cg) * t; cb += (float(c2 & 255) - cb) * t;
      }
      if (R.img > 0 && images) {  // the picture, bilinear (square images, imgN on a side)
        const uint32_t *im = images + size_t(R.img - 1) * size_t(imgN) * size_t(imgN);
        const float u = sycl::clamp((fx - R.x) / float(R.w) * imgN - 0.5f, 0.f, imgN - 1.001f);
        const float v = sycl::clamp((fy - R.y) / float(R.h) * imgN - 0.5f, 0.f, imgN - 1.001f);
        const int iu = int(u), iv = int(v); const float tu = u - iu, tv = v - iv;
        auto ch = [&](int k, int sh) { return float((im[size_t(iv + k / 2) * imgN + iu + k % 2] >> sh) & 255); };
        auto bil = [&](int sh) { return (ch(0, sh) * (1 - tu) + ch(1, sh) * tu) * (1 - tv) + (ch(2, sh) * (1 - tu) + ch(3, sh) * tu) * tv; };
        cr = bil(16); cg = bil(8); cb = bil(0);
      }
      if (R.border > 0) {  // the edge band
        const float e = sycl::clamp(d + float(R.border) + 0.5f, 0.f, 1.f);
        const uint32_t c3 = R.brgb;
        cr += (float((c3 >> 16) & 255) - cr) * e; cg += (float((c3 >> 8) & 255) - cg) * e; cb += (float(c3 & 255) - cb) * e;
        a += (R.balpha * (1.f / 255.f) - a) * e;
      }
      a *= cov;
      r += (cr - r) * a; g += (cg - g) * a; b += (cb - b) * a;
      touched = true;
    };
    auto drawText = [&](const UiText &T) {
      const UiFace &F = faces[T.style * UiFont::kScales + (T.scale - 1)];
      const int so = T.shadow ? sycl::max(1, T.scale / 2) : 0;  // shadow offset (down and right)
      const int lx = px - T.x, ly = py - T.y;
      if (lx < -2 || lx > T.w + 2 + so || ly < -F.em / 4 || ly > F.lineH + so) return;
      // coverage of the run at (x, y) from the text's origin: the character under it and its neighbors
      auto cover = [&](int x, int yb) -> float {  // (yb: from the baseline)
        int lo = 0, hi = T.n - 1;
        while (lo < hi) { const int m = (lo + hi + 1) >> 1; if (T.gx[m] <= x) lo = m; else hi = m - 1; }
        float best = 0.f;
        for (int k = sycl::max(lo - 1, 0); k <= sycl::min(lo + 1, T.n - 1); ++k) {
          const unsigned char ch = (unsigned char)T.s[k];
          if (ch >= 128) continue;
          const UiGlyph &G = F.g[ch];
          const int gx = x - T.gx[k] - G.ox, gy = yb - G.oy;
          if (gx < 0 || gy < 0 || gx >= G.w || gy >= G.h) continue;
          best = sycl::fmax(best, atlas[size_t(G.ay + gy) * size_t(atlasW) + size_t(G.ax + gx)] * (1.f / 255.f));
        }
        return best;
      };
      if (so) {
        const float cs = cover(lx - so, ly - so - F.base) * 0.6f;
        if (cs > 0.f) { r -= r * cs; g -= g * cs; b -= b * cs; touched = true; }
      }
      const float cv = cover(lx, ly - F.base);
      if (cv > 0.f) {
        r += (float((T.rgb >> 16) & 255) - r) * cv; g += (float((T.rgb >> 8) & 255) - g) * cv; b += (float(T.rgb & 255) - b) * cv;
        touched = true;
      }
    };
    if (L.nBin > 0) {  // what overlaps this pixel's tile, in the order added
      const int t = (py / UiList::kTile) * L.tilesX + px / UiList::kTile;
      for (int e = L.binStart[t]; e < L.binStart[t + 1]; ++e) {
        const int it = L.binItem[e];
        if (it & UiList::kTextBit) drawText(L.texts[it & ~UiList::kTextBit]);
        else drawRect(L.rects[it]);
      }
    } else {
      for (int ri = 0, ti = 0; ri < L.nRects || ti < L.nTexts;) {  // in the order added
        if (ti < L.nTexts && (ri >= L.nRects || L.texts[ti].after <= ri)) drawText(L.texts[ti++]);
        else drawRect(L.rects[ri++]);
      }
    }
    if (touched) img[idx] = uint32_t(r + 0.5f) << 16 | uint32_t(g + 0.5f) << 8 | uint32_t(b + 0.5f);
  });
}

// Device-side home for draw lists. Host lists live in a ring so each async
// upload's source stays valid until the queue has run it. The ring is pinned (USM host)
// memory: a copy from ordinary memory blocks the CPU until the queue reaches it, which
// was behind the whole frame's render (FINDINGS "The HUD upload blocked the CPU").
// Only the used part of each list is copied (the counts, then the rects and texts in use).
class UiRenderer {
 public:
  explicit UiRenderer(sycl::queue &q) : q_(q) {
    dev_ = sycl::malloc_device<UiList>(kRing, q_);
    ring_ = sycl::malloc_host<UiList>(kRing, q_);
    for (int k = 0; k < kRing; ++k) new (ring_ + k) UiList{};
    const UiFont &f = uiFont();
    faces_ = sycl::malloc_device<UiFace>(UiFont::kStyles * UiFont::kScales, q_);
    q_.memcpy(faces_, &f.face[0][0], sizeof(UiFace) * UiFont::kStyles * UiFont::kScales);
    atlasW_ = std::max(f.atlasW, 1);
    atlas_ = sycl::malloc_device<uint8_t>(std::max<size_t>(f.atlas.size(), 1), q_);
    if (!f.atlas.empty()) q_.memcpy(atlas_, f.atlas.data(), f.atlas.size());
    q_.wait();
  }
  ~UiRenderer() { q_.wait(); sycl::free(dev_, q_); sycl::free(ring_, q_); sycl::free(faces_, q_); sycl::free(atlas_, q_); }
  UiList &begin(int unit = 2) {
    slot_ = (slot_ + 1) % kRing;
    UiList &L = ring_[slot_];
    L.nRects = L.nTexts = L.nBin = 0; L.x0 = L.y0 = 1 << 30; L.x1 = L.y1 = 0; L.u = unit;
    return L;
  }
  sycl::event draw(uint32_t *img, int w, int h) {
    UiList &L = ring_[slot_];
    UiList *D = dev_ + slot_;
    bin(L, w, h);
    q_.memcpy(D, &L, offsetof(UiList, rects));
    if (L.nRects) q_.memcpy(D->rects, L.rects, sizeof(UiRect) * size_t(L.nRects));
    if (L.nTexts) q_.memcpy(D->texts, L.texts, sizeof(UiText) * size_t(L.nTexts));
    if (L.nBin) {
      q_.memcpy(D->binStart, L.binStart, sizeof(int) * size_t(L.tilesX * L.tilesY + 1));
      q_.memcpy(D->binItem, L.binItem, sizeof(int) * size_t(L.nBin));
    }
    return drawUi(q_, img, w, h, D, L, faces_, atlas_, atlasW_, images_, imgN_);
  }
  // Sorts what's in the list into tiles (in the order added). Too many entries, or too large a
  // screen: nBin stays 0 and every pixel visits everything.
  static void bin(UiList &L, int w, int h) {
    L.nBin = 0;
    static const bool off = getenv("PVC_UI_NOBIN") != nullptr;  // (test: every pixel visits everything)
    if (off) return;
    L.tilesX = (w + UiList::kTile - 1) / UiList::kTile; L.tilesY = (h + UiList::kTile - 1) / UiList::kTile;
    const int nt = L.tilesX * L.tilesY;
    if (nt > UiList::kMaxTiles || nt <= 0) return;
    // the items in order, each with the tiles it covers
    struct Span { int item, tx0, ty0, tx1, ty1; };
    static thread_local std::vector<Span> sp;
    sp.clear();
    const UiFont &font = uiFont();
    auto add = [&](int item, int x0, int y0, int x1, int y1) {  // (pixels, x1 y1 exclusive)
      x0 = std::max(x0, 0); y0 = std::max(y0, 0); x1 = std::min(x1, w); y1 = std::min(y1, h);
      if (x1 <= x0 || y1 <= y0) return;
      sp.push_back({item, x0 / UiList::kTile, y0 / UiList::kTile, (x1 - 1) / UiList::kTile, (y1 - 1) / UiList::kTile});
    };
    for (int ri = 0, ti = 0; ri < L.nRects || ti < L.nTexts;) {
      if (ti < L.nTexts && (ri >= L.nRects || L.texts[ti].after <= ri)) {
        const UiText &T = L.texts[ti];
        const UiFace &F = font.f(T.style, T.scale);
        const int so = T.shadow ? std::max(1, T.scale / 2) : 0;
        add(ti | UiList::kTextBit, T.x - 2, T.y - F.em / 4, T.x + T.w + 3 + so, T.y + F.lineH + so + 1);
        ++ti;
      } else {
        const UiRect &R = L.rects[ri];
        add(ri, R.x - R.soft, R.y - R.soft, R.x + R.w + R.soft, R.y + R.h + R.soft);
        ++ri;
      }
    }
    std::fill(L.binStart, L.binStart + nt + 1, 0);
    long total = 0;
    for (const Span &s : sp) {
      total += long(s.tx1 - s.tx0 + 1) * (s.ty1 - s.ty0 + 1);
      for (int ty = s.ty0; ty <= s.ty1; ++ty) for (int tx = s.tx0; tx <= s.tx1; ++tx) ++L.binStart[ty * L.tilesX + tx + 1];
    }
    if (total == 0 || total > UiList::kMaxBin) return;
    for (int t = 0; t < nt; ++t) L.binStart[t + 1] += L.binStart[t];
    static thread_local std::vector<int> at;
    at.assign(L.binStart, L.binStart + nt);
    for (const Span &s : sp)
      for (int ty = s.ty0; ty <= s.ty1; ++ty) for (int tx = s.tx0; tx <= s.tx1; ++tx) L.binItem[at[size_t(ty * L.tilesX + tx)]++] = s.item;
    L.nBin = int(total);
  }
 private:
  static constexpr int kRing = 4;
  sycl::queue &q_;
  UiList *dev_;
  UiList *ring_;
  UiFace *faces_;
  uint8_t *atlas_;
  int atlasW_ = 1;
  const uint32_t *images_ = nullptr; int imgN_ = 0;
 public:
  // Pictures UiList::image draws: square RGB8 images, n on a side, one after another (device memory)
  void setImages(const uint32_t *images, int n) { images_ = images; imgN_ = n; }
 private:
  int slot_ = 0;
};

// ---- immediate-mode widgets (host) ------------------------------------------
struct UiMouse {
  int x = 0, y = 0;
  bool down = false, pressed = false;  // pressed: went down this frame
};

class UiBuilder {
 public:
  UiBuilder(UiList &list, const UiMouse &m, int &activeId, int unit) : L(list), u(unit), m_(m), active_(activeId) { L.u = unit; }
  UiList &L;
  const int u;  // UI pixel unit (font pixel size)

  bool hover(int x, int y, int w, int h) const { return m_.x >= x && m_.y >= y && m_.x < x + w && m_.y < y + h; }

  // Horizontal slider; returns true while changing. Drag anywhere along the bar.
  bool slider(int id, int x, int y, int w, int h, float &v, float lo, float hi) {
    bool changed = false;
    if (m_.pressed && hover(x, y, w, h)) active_ = id;
    if (active_ == id && m_.down) {
      float t = std::min(std::max(float(m_.x - x) / float(w), 0.f), 1.f);
      float nv = lo + (hi - lo) * t;
      changed = nv != v; v = nv;
    }
    const float t = std::clamp((v - lo) / (hi - lo), 0.f, 1.f);
    const int th = std::max(3, u + u / 2), ty = y + h / 2 - th / 2;
    L.round(x, ty, w, th, th / 2, 0x3a4252, 0x4a5466);                        // track
    L.round(x, ty, std::max(th, int(w * t)), th, th / 2, 0x7ab4ff, 0x4f86e0);  // filled part
    const bool hot = active_ == id || hover(x, y, w, h);
    const int kd = std::max(8, h - u), kx = x + int(w * t) - kd / 2, ky = y + h / 2 - kd / 2;
    L.shadow(kx, ky + u / 2, kd, kd, kd / 2, u, 120);
    L.round(kx, ky, kd, kd, kd / 2, hot ? 0xffffff : 0xf0f3f8, hot ? 0xdfe6f2 : 0xc4ccd8, 255, std::max(1, u / 2), 0x2a3040, 160);  // knob
    return changed;
  }
  bool button(int id, int x, int y, int w, int h, const char *label, bool selected = false) {
    const bool hot = hover(x, y, w, h);
    const int r = std::max(2, u + u / 2);
    if (selected) L.round(x, y, w, h, r, 0x4f8ff0, 0x2f63c0, 240, std::max(1, u / 2), 0x9fc4ff, 230);
    else L.round(x, y, w, h, r, hot ? 0x4a5468 : 0x343c4c, hot ? 0x394254 : 0x262c38, 235, std::max(1, u / 2), hot ? 0x7a88a4 : 0x4a5670, 200);
    const int tw = UiList::textWidth(label, u, 1);
    L.text(x + (w - tw) / 2, y + (h - 7 * u) / 2, u, label, selected ? 0xffffff : 0xe0e6f0, 1);
    bool clicked = m_.pressed && hot;
    if (clicked) active_ = id;
    return clicked;
  }
  bool swatch(int id, int x, int y, int s, uint32_t rgb, bool selected) {
    bool hot = hover(x, y, s, s);
    const int r = std::max(2, s / 4);
    if (selected || hot) L.round(x - u / 2 - 1, y - u / 2 - 1, s + u + 2, s + u + 2, r + u / 2, selected ? 0xffffff : 0xa0a8b4, selected ? 0xffffff : 0xa0a8b4);
    L.round(x, y, s, s, r, rgb, rgb, 255, 1, 0x000000, 90);
    bool clicked = m_.pressed && hot;
    if (clicked) active_ = id;
    return clicked;
  }
  void label(int x, int y, const char *s, uint32_t rgb = 0xe8ecf2) { L.text(x, y, u, uiSentence(s).c_str(), rgb); }

 private:
  const UiMouse &m_;
  int &active_;
};
