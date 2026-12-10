// Post-processing on the final HDR image (window resolution), before tonemapping:
//   * bloom: a mip chain (13-tap downsample, tent upsample; Jimenez 2014, as in
//     CoD: AW), blended in at a low strength so only bright things visibly glow.
//     The first downsample uses Karis averaging so single bright pixels (path
//     tracing fireflies) don't bloom into blobs.
//   * auto exposure: the log-average luminance of a 1/8 resolution mip,
//     reduced on the GPU; the adapted exposure factor stays on the device
//     (no host round trip) and the display kernel reads it.
// Grading (saturation, vignette, night tint) happens in the display kernel,
// see gradeColor().
#pragma once
#include "staging.hpp"
#include <sycl/sycl.hpp>
#include <cmath>
#include "vecmath.hpp"

struct PostView {
  const V3 *bloom;  // half resolution (bw x bh), already normalized; null = no bloom
  int bw, bh;
  float bloomStrength;
  const float *autoExpo;  // device: exposure multiplier from auto exposure (null = 1)
};

class PostFX {
 public:
  static constexpr int kLevels = 6;
  float bloomStrength = 0.06f;
  float key = 0.16f;          // target: exposed log-average luminance
  float minF = 0.5f, maxF = 1.6f;  // auto exposure stays near the base (time of day) exposure

  PostFX(sycl::queue &q, int W, int H) : q_(q), W_(W), H_(H) {
    int w = W, h = H;
    for (int i = 0; i < kLevels; ++i) {
      w = std::max(1, (w + 1) / 2); h = std::max(1, (h + 1) / 2);
      lw_[i] = w; lh_[i] = h;
      down_[i] = sycl::malloc_device<V3>(size_t(w) * h, q);
      up_[i] = sycl::malloc_device<V3>(size_t(w) * h, q);
    }
    logSum_ = sycl::malloc_device<float>(1, q);
    expo_ = sycl::malloc_device<float>(1, q);
    float one = 1.f;
    q.memcpy(expo_, &one, sizeof(float)).wait();
  }
  ~PostFX() {
    q_.wait();
    for (int i = 0; i < kLevels; ++i) { sycl::free(down_[i], q_); sycl::free(up_[i], q_); }
    sycl::free(logSum_, q_); sycl::free(expo_, q_);
  }
  void resetExposure() { float one = 1.f; q_.memcpy(expo_, stage(&one, sizeof(float)), sizeof(float)); }

  // src: HDR image W x H. baseExpo: the scene's exposure (time of day); dt: seconds.
  PostView run(const V3 *src, float baseExpo, float night, float dt, bool bloom, bool autoExposure) {
    PostView v{nullptr, lw_[0], lh_[0], bloomStrength, autoExposure ? expo_ : nullptr};
    if (!bloom && !autoExposure) return v;
    // 1. downsample chain
    downsample(src, W_, H_, down_[0], lw_[0], lh_[0], true);
    for (int i = 1; i < kLevels; ++i) downsample(down_[i - 1], lw_[i - 1], lh_[i - 1], down_[i], lw_[i], lh_[i], false);
    // 2. auto exposure from level 2 (1/8 resolution)
    if (autoExposure) {
      const V3 *m = down_[2]; size_t n = size_t(lw_[2]) * lh_[2];
      float *ls = logSum_, *ex = expo_;
      q_.memset(ls, 0, sizeof(float));
      q_.parallel_for(sycl::range<1>(n), sycl::reduction(ls, sycl::plus<float>()), [=](sycl::id<1> i, auto &sum) {
        V3 c = m[i];
        sum += sycl::log(0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z + 1e-4f);
      });
      // night should stay dark: barely brighten it
      float k = key, lo = minF, hi = maxF + (1.15f - maxF) * night, rate = 1.f - std::exp(-dt * 1.5f), be = baseExpo;
      q_.single_task([=]() {
        float avg = sycl::exp(*ls / float(n));             // scene log-average luminance
        float target = sycl::clamp(k / (avg * be), lo, hi);  // factor on top of the base exposure
        float cur = *ex;
        // adapt in log space (perceptually even), a little faster toward darker scenes
        *ex = sycl::exp(sycl::log(cur) + (sycl::log(target) - sycl::log(cur)) * rate);
      });
    }
    if (!bloom) return v;
    // 3. upsample: up[i] = down[i] + tent(up[i+1])
    copy(down_[kLevels - 1], up_[kLevels - 1], size_t(lw_[kLevels - 1]) * lh_[kLevels - 1]);
    for (int i = kLevels - 2; i >= 0; --i) upsampleAdd(up_[i + 1], lw_[i + 1], lh_[i + 1], down_[i], up_[i], lw_[i], lh_[i]);
    v.bloom = up_[0];
    v.bloomStrength = bloomStrength / kLevels;  // each level contributes once
    return v;
  }
  float lastLogAvg() {  // for PVC_PROFILE prints
    float s; q_.memcpy(&s, logSum_, sizeof(float)).wait();
    return std::exp(s / float(size_t(lw_[2]) * lh_[2]));
  }
  float lastFactor() { float e; q_.memcpy(&e, expo_, sizeof(float)).wait(); return e; }

 private:
  static V3 fetch(const V3 *s, int w, int h, int x, int y) {
    x = sycl::clamp(x, 0, w - 1); y = sycl::clamp(y, 0, h - 1);
    return s[size_t(y) * w + x];
  }
  // 13-tap downsample (CoD: AW). Karis: weight each 2x2 group by 1/(1+luma).
  void downsample(const V3 *s, int sw, int sh, V3 *d, int dw, int dh, bool karis) {
    q_.parallel_for(sycl::range<2>(dh, dw), [=](sycl::id<2> id) {
      int y = int(id[0]), x = int(id[1]);
      int cx = 2 * x, cy = 2 * y;
      auto F = [&](int a, int b) { V3 c = fetch(s, sw, sh, cx + a, cy + b); return V3{sycl::fmin(c.x, 30.f), sycl::fmin(c.y, 30.f), sycl::fmin(c.z, 30.f)}; };
      V3 A = F(-1, -1), B = F(1, -1), C = F(-1, 1), D = F(1, 1);                     // inner 2x2
      V3 E = F(-2, -2), Fm = F(0, -2), G = F(2, -2), Hh = F(-2, 0), I = F(0, 0), J = F(2, 0);
      V3 K = F(-2, 2), L = F(0, 2), M = F(2, 2);
      // five 2x2 groups; Karis: weight each group by 1 / (1 + luma) and renormalize
      V3 g[5] = {(A + B + C + D) * 0.25f, (E + Fm + Hh + I) * 0.25f, (Fm + G + I + J) * 0.25f, (Hh + I + K + L) * 0.25f, (I + J + L + M) * 0.25f};
      const float base[5] = {0.5f, 0.125f, 0.125f, 0.125f, 0.125f};
      V3 o{0, 0, 0}; float ws = 0.f;
      for (int k = 0; k < 5; ++k) {
        float w = base[k] * (karis ? 1.f / (1.f + 0.2126f * g[k].x + 0.7152f * g[k].y + 0.0722f * g[k].z) : 1.f);
        o = o + g[k] * w; ws += w;
      }
      d[size_t(y) * dw + x] = o * (1.f / ws);
    });
  }
  void upsampleAdd(const V3 *s, int sw, int sh, const V3 *base, V3 *d, int dw, int dh) {
    q_.parallel_for(sycl::range<2>(dh, dw), [=](sycl::id<2> id) {
      int y = int(id[0]), x = int(id[1]);
      // tent 3x3 at the coarse texel under this one (half-texel offsets handled by nearest + tent)
      float fx = (x + 0.5f) * 0.5f - 0.5f, fy = (y + 0.5f) * 0.5f - 0.5f;
      int ix = int(sycl::floor(fx)), iy = int(sycl::floor(fy));
      float u = fx - ix, v = fy - iy;
      auto bil = [&](int ox, int oy) {
        V3 a = fetch(s, sw, sh, ix + ox, iy + oy), b = fetch(s, sw, sh, ix + ox + 1, iy + oy);
        V3 c = fetch(s, sw, sh, ix + ox, iy + oy + 1), e = fetch(s, sw, sh, ix + ox + 1, iy + oy + 1);
        return (a * (1 - u) + b * u) * (1 - v) + (c * (1 - u) + e * u) * v;
      };
      V3 t = bil(0, 0) * 0.25f + (bil(-1, 0) + bil(1, 0) + bil(0, -1) + bil(0, 1)) * 0.125f +
             (bil(-1, -1) + bil(1, -1) + bil(-1, 1) + bil(1, 1)) * 0.0625f;
      d[size_t(y) * dw + x] = base[size_t(y) * dw + x] + t;
    });
  }
  void copy(const V3 *s, V3 *d, size_t n) { q_.memcpy(d, s, sizeof(V3) * n); }

  sycl::queue &q_;
  int W_, H_;
  int lw_[kLevels], lh_[kLevels];
  V3 *down_[kLevels], *up_[kLevels];
  float *logSum_, *expo_;
};

// Bloom sample for window pixel (x, y): bilinear from the half-resolution result.
static inline V3 bloomAt(const PostView &pv, int x, int y) {
  float fx = (x + 0.5f) * 0.5f - 0.5f, fy = (y + 0.5f) * 0.5f - 0.5f;
  fx = sycl::clamp(fx, 0.f, pv.bw - 1.001f); fy = sycl::clamp(fy, 0.f, pv.bh - 1.001f);
  int ix = int(fx), iy = int(fy); float u = fx - ix, v = fy - iy;
  const V3 *s = pv.bloom + size_t(iy) * pv.bw + ix;
  return (s[0] * (1 - u) + s[1] * u) * (1 - v) + (s[pv.bw] * (1 - u) + s[pv.bw + 1] * u) * v;
}

// Color grading after the tonemapper (display-referred, 0..1):
// a little more saturation by day, a desaturated blue-shifted night (rod vision),
// and a soft vignette.
static inline V3 gradeColor(V3 c, int x, int y, int w, int h, float night) {
  float l = 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z;
  float sat = 1.1f - 0.45f * night * (1.f - sycl::clamp(l * 2.5f, 0.f, 1.f));  // dark night areas lose color
  c = V3{l, l, l} + (c - V3{l, l, l}) * sat;
  c = c + V3{-0.012f, 0.f, 0.03f} * (night * (1.f - l));  // moonlit blue in the shadows
  float dx = (x + 0.5f) / w - 0.5f, dy = (y + 0.5f) / h - 0.5f;
  float r2 = (dx * dx + dy * dy) * 2.f;  // 1 at the corners
  c = c * (1.f - 0.22f * r2 * r2);
  return V3{sycl::fmax(c.x, 0.f), sycl::fmax(c.y, 0.f), sycl::fmax(c.z, 0.f)};
}
