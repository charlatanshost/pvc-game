// GPU-drawn UI: HUD, menus, the character customizer.
//
// Immediate mode: every frame the host describes the UI as a list of
// rectangles and text runs (UiList), and widgets (sliders, buttons, swatches)
// read the mouse while they are being added. One kernel then draws the whole
// list over the finished frame, one work-item per pixel of the UI's bounding
// box, so the cost is independent of how many widgets there are.
#pragma once
#include "vecmath.hpp"
#include <algorithm>
#include <new>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

// ---- 5x7 bitmap font ---------------------------------------------------------
struct Glyph { char c; uint8_t rows[7]; };
static constexpr Glyph kFont[] = {
    {'0', {14, 17, 19, 21, 25, 17, 14}}, {'1', {4, 12, 4, 4, 4, 4, 14}},   {'2', {14, 17, 1, 2, 4, 8, 31}},
    {'3', {30, 1, 1, 14, 1, 1, 30}},     {'4', {2, 6, 10, 18, 31, 2, 2}},  {'5', {31, 16, 30, 1, 1, 17, 14}},
    {'6', {6, 8, 16, 30, 17, 17, 14}},   {'7', {31, 1, 2, 4, 8, 8, 8}},    {'8', {14, 17, 17, 14, 17, 17, 14}},
    {'9', {14, 17, 17, 15, 1, 2, 12}},   {'A', {14, 17, 17, 31, 17, 17, 17}}, {'B', {30, 17, 17, 30, 17, 17, 30}},
    {'C', {14, 17, 16, 16, 16, 17, 14}}, {'D', {30, 17, 17, 17, 17, 17, 30}}, {'E', {31, 16, 16, 30, 16, 16, 31}},
    {'F', {31, 16, 16, 30, 16, 16, 16}}, {'G', {14, 17, 16, 23, 17, 17, 15}}, {'H', {17, 17, 17, 31, 17, 17, 17}},
    {'I', {14, 4, 4, 4, 4, 4, 14}},      {'K', {17, 18, 20, 24, 20, 18, 17}}, {'L', {16, 16, 16, 16, 16, 16, 31}},
    {'M', {17, 27, 21, 21, 17, 17, 17}}, {'N', {17, 25, 21, 19, 17, 17, 17}}, {'O', {14, 17, 17, 17, 17, 17, 14}},
    {'P', {30, 17, 17, 30, 16, 16, 16}}, {'R', {30, 17, 17, 30, 20, 18, 17}}, {'S', {15, 16, 16, 14, 1, 1, 30}},
    {'T', {31, 4, 4, 4, 4, 4, 4}},       {'U', {17, 17, 17, 17, 17, 17, 14}}, {'V', {17, 17, 17, 17, 17, 10, 4}},
    {'W', {17, 17, 17, 21, 21, 21, 10}}, {'Y', {17, 17, 10, 4, 4, 4, 4}},    {'/', {1, 1, 2, 4, 8, 16, 16}},
    {':', {0, 12, 12, 0, 12, 12, 0}},    {'.', {0, 0, 0, 0, 0, 12, 12}},     {'-', {0, 0, 0, 31, 0, 0, 0}},
    {'J', {7, 2, 2, 2, 2, 18, 12}},     {'Q', {14, 17, 17, 17, 21, 18, 13}}, {'X', {17, 17, 10, 4, 10, 17, 17}},
    {'Z', {31, 1, 2, 4, 8, 16, 31}},    {'!', {4, 4, 4, 4, 4, 0, 4}},        {'=', {0, 0, 31, 0, 31, 0, 0}},
    {'[', {14, 8, 8, 8, 8, 8, 14}},     {']', {14, 2, 2, 2, 2, 2, 14}},      {'+', {0, 4, 4, 31, 4, 4, 0}}, {'>', {8, 4, 2, 1, 2, 4, 8}}, {'<', {2, 4, 8, 16, 8, 4, 2}},
    {',', {0, 0, 0, 0, 12, 4, 8}},      {'?', {14, 17, 1, 2, 4, 0, 4}},      {'\'', {12, 4, 8, 0, 0, 0, 0}},
};


// Font as 128 x 7 rows (bit 4 = leftmost pixel), built once on the host and captured by value.
struct FontTable { uint8_t rows[128][7]; };
static inline FontTable makeFontTable() {
  FontTable f; memset(&f, 0, sizeof f);
  for (const Glyph &g : kFont) memcpy(f.rows[(int)g.c], g.rows, 7);
  for (int c = 'a'; c <= 'z'; ++c) memcpy(f.rows[c], f.rows[c - 32], 7);  // capitals only: lowercase text shows as capitals
  return f;
}

// ---- draw list -----------------------------------------------------------------
struct UiRect { int x, y, w, h; uint32_t rgb; int alpha; int _p0, _p1; };  // alpha 0..255
struct UiText { int x, y, scale; uint32_t rgb; char s[80]; };
struct UiList {
  static constexpr int kMaxRects = 320, kMaxTexts = 128;
  int nRects = 0, nTexts = 0;
  int x0 = 1 << 30, y0 = 1 << 30, x1 = 0, y1 = 0;  // bounding box of everything
  UiRect rects[kMaxRects];
  UiText texts[kMaxTexts];
  void grow(int x, int y, int w, int h) { x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x + w); y1 = std::max(y1, y + h); }
  void rect(int x, int y, int w, int h, uint32_t rgb, int alpha = 255) {
    if (nRects >= kMaxRects || w <= 0 || h <= 0) return;
    rects[nRects++] = {x, y, w, h, rgb, alpha, 0, 0};
    grow(x, y, w, h);
  }
  void text(int x, int y, int scale, const char *s, uint32_t rgb = 0xffffff) {
    if (nTexts >= kMaxTexts) return;
    UiText &t = texts[nTexts++];
    t.x = x; t.y = y; t.scale = scale; t.rgb = rgb;
    snprintf(t.s, sizeof t.s, "%s", s);
    grow(x, y, int(strlen(t.s)) * 6 * scale, 7 * scale);
  }
  static int textWidth(const char *s, int scale) { return int(strlen(s)) * 6 * scale - scale; }
};

static inline uint32_t packRGB(V3 c) {  // linear color -> display RGB8 (same gamma as the frame)
  auto ch = [](float v) { return uint32_t(std::sqrt(std::min(std::max(v, 0.f), 1.f)) * 255.f + 0.5f); };
  return ch(c.x) << 16 | ch(c.y) << 8 | ch(c.z);
}

// Draws `list` (already in device memory) over the image.
static inline sycl::event drawUi(sycl::queue &q, uint32_t *img, int w, int h, const UiList *list, const UiList &hostCopy,
                                 const FontTable &font) {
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
    for (int i = 0; i < L.nRects; ++i) {
      const UiRect &R = L.rects[i];
      if (px < R.x || py < R.y || px >= R.x + R.w || py >= R.y + R.h) continue;
      float a = R.alpha * (1.f / 255.f);
      r += (float((R.rgb >> 16) & 255) - r) * a; g += (float((R.rgb >> 8) & 255) - g) * a; b += (float(R.rgb & 255) - b) * a;
      touched = true;
    }
    for (int i = 0; i < L.nTexts; ++i) {
      const UiText &T = L.texts[i];
      int lx = px - T.x, ly = py - T.y;
      if (lx < 0 || ly < 0 || ly >= 7 * T.scale) continue;
      int col = lx / (6 * T.scale);
      if (col >= int(sizeof(T.s)) - 1) continue;
      bool inside = true;
      for (int k = 0; k <= col && inside; ++k) inside = T.s[k] != 0;  // within the string?
      if (!inside) continue;
      int gx = (lx % (6 * T.scale)) / T.scale, gy = ly / T.scale;
      unsigned char c = (unsigned char)T.s[col];
      if (gx < 5 && c < 128 && ((font.rows[c][gy] >> (4 - gx)) & 1)) {
        r = float((T.rgb >> 16) & 255); g = float((T.rgb >> 8) & 255); b = float(T.rgb & 255);
        touched = true;
      }
    }
    if (touched) img[idx] = uint32_t(r) << 16 | uint32_t(g) << 8 | uint32_t(b);
  });
}

// Device-side home for draw lists. Host lists live in a ring so each async
// upload's source stays valid until the queue has run it. The ring is pinned (USM host)
// memory: a copy from ordinary memory blocks the CPU until the queue reaches it, which
// was behind the whole frame's render (FINDINGS "The HUD upload blocked the CPU").
class UiRenderer {
 public:
  explicit UiRenderer(sycl::queue &q) : q_(q), font_(makeFontTable()) {
    dev_ = sycl::malloc_device<UiList>(kRing, q_);
    ring_ = sycl::malloc_host<UiList>(kRing, q_);
    for (int k = 0; k < kRing; ++k) new (ring_ + k) UiList{};
  }
  ~UiRenderer() { q_.wait(); sycl::free(dev_, q_); sycl::free(ring_, q_); }
  UiList &begin() { slot_ = (slot_ + 1) % kRing; ring_[slot_] = UiList{}; return ring_[slot_]; }
  sycl::event draw(uint32_t *img, int w, int h) {
    q_.memcpy(dev_ + slot_, &ring_[slot_], sizeof(UiList));
    return drawUi(q_, img, w, h, dev_ + slot_, ring_[slot_], font_);
  }
 private:
  static constexpr int kRing = 4;
  sycl::queue &q_;
  FontTable font_;
  UiList *dev_;
  UiList *ring_;
  int slot_ = 0;
};

// ---- immediate-mode widgets (host) ------------------------------------------
struct UiMouse {
  int x = 0, y = 0;
  bool down = false, pressed = false;  // pressed: went down this frame
};

class UiBuilder {
 public:
  UiBuilder(UiList &list, const UiMouse &m, int &activeId, int unit) : L(list), m_(m), active_(activeId), u(unit) {}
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
    float t = (v - lo) / (hi - lo);
    L.rect(x, y + h / 2 - u / 2, w, u, 0x5a6270);                       // track
    L.rect(x, y + h / 2 - u / 2, int(w * t), u, 0x6fa8ff);              // filled part
    int kx = x + int(w * t) - u * 2;
    L.rect(kx, y, u * 4, h, active_ == id || hover(x, y, w, h) ? 0xffffff : 0xd8dde6);  // knob
    return changed;
  }
  bool button(int id, int x, int y, int w, int h, const char *label, bool selected = false) {
    bool hot = hover(x, y, w, h);
    L.rect(x, y, w, h, selected ? 0x3f7fe0 : hot ? 0x59606c : 0x3a404a, 235);
    if (selected) { L.rect(x, y + h - u / 2 - 1, w, u / 2 + 1, 0x9fc4ff); }
    int tw = UiList::textWidth(label, u);
    L.text(x + (w - tw) / 2, y + (h - 7 * u) / 2, u, label);
    bool clicked = m_.pressed && hot;
    if (clicked) active_ = id;
    return clicked;
  }
  bool swatch(int id, int x, int y, int s, uint32_t rgb, bool selected) {
    bool hot = hover(x, y, s, s);
    if (selected || hot) L.rect(x - u / 2 - 1, y - u / 2 - 1, s + u + 2, s + u + 2, selected ? 0xffffff : 0xa0a8b4);
    L.rect(x, y, s, s, rgb);
    bool clicked = m_.pressed && hot;
    if (clicked) active_ = id;
    return clicked;
  }
  void label(int x, int y, const char *s, uint32_t rgb = 0xe8ecf2) { L.text(x, y, u, s, rgb); }

 private:
  const UiMouse &m_;
  int &active_;
};
