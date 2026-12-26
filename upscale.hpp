// Temporal upscaling (TAAU): path trace + denoise at a lower internal
// resolution, then reconstruct the window resolution over time.
//
// Each frame the camera rays are offset by a known sub-pixel jitter (Halton
// 2,3), so over a few frames the internal samples cover the output pixels'
// area much more densely than one frame could. Per output pixel (one
// work-item each):
//   current   gather the 3x3 internal samples around the pixel center, weighted
//             by their distance to it (they sit at pixel + jitter)
//   history   reproject the pixel's surface point (closest depth of the 3x3,
//             so edges follow the foreground) into the previous frame, and
//             sample the output-resolution history with a Catmull-Rom filter
//   clamp     clip the history to the color range of the current 3x3 samples:
//             whatever the history remembers that isn't there now is ghosting
//   blend     1/(frames seen) up to a cap, with inverse-luminance weights so a
//             single bright sample can't flicker
#pragma once
#include "denoise.hpp"
#include "scene.hpp"

static inline float halton(int i, int b) {
  float f = 1.f, r = 0.f;
  for (; i > 0; i /= b) { f /= b; r += f * (i % b); }
  return r;
}

class Upscaler {
 public:
  Upscaler(sycl::queue &q, int w, int h, int rw, int rh) : q_(q), w_(w), h_(h), rw_(rw), rh_(rh) {
    for (int k = 0; k < 2; ++k) hist_[k] = sycl::malloc_device<sycl::float4>(size_t(w) * h, q_);
    out = sycl::malloc_device<V3>(size_t(w) * h, q_);
  }
  ~Upscaler() { q_.wait(); for (auto *p : hist_) sycl::free(p, q_); sycl::free(out, q_); }

  // Sub-pixel offset for the next frame's camera rays, in [0,1) internal pixels.
  sycl::float2 nextJitter() {
    ++frame_;
    int i = (frame_ % 16) + 1;
    jitter_ = {halton(i, 2), halton(i, 3)};
    return jitter_;
  }

  // in: this frame's internal-resolution image (linear HDR), its G-buffer, both cameras.
  // inScale multiplies the input (1/spp for raw path tracer sums).
  sycl::event run(const V3 *in, float inScale, GBufferView g, const Camera &cam, const Camera &prevCam, bool reset, float maxHistory) {
    const int w = w_, h = h_, rw = rw_, rh = rh_;
    const float sx = float(rw) / w, sy = float(rh) / h;
    const float jx = jitter_.x(), jy = jitter_.y();
    const sycl::float4 *prev = hist_[cur_ ^ 1];
    sycl::float4 *hist = hist_[cur_];
    V3 *o = out;
    const V3 *pos = g.pos; const float *z = g.z;
    const Camera c = cam, pc = prevCam;
    const bool noHistory = reset || first_;
    const float vclip = this->vclip;
    first_ = false;
    sycl::nd_range<2> r{{size_t((h + 7) / 8 * 8), size_t((w + 31) / 32 * 32)}, {8, 32}};
    sycl::event e = q_.parallel_for(r, [=](sycl::nd_item<2> it) {
      int y = int(it.get_global_id(0)), x = int(it.get_global_id(1));
      if (x >= w || y >= h) return;
      // output pixel center, in internal pixel units (sample (i,j) sits at i+jx, j+jy)
      float cx = (x + 0.5f) * sx, cy = (y + 0.5f) * sy;
      int bx = int(sycl::floor(cx - jx)), by = int(sycl::floor(cy - jy));
      V3 sum{0, 0, 0}; float wsum = 0.f;
      V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
      V3 m1{0, 0, 0}, m2{0, 0, 0}; float mn = 0.f;  // the near samples' mean and spread (variance clipping)
      float zClose = 1e30f; int closest = -1;
      for (int dy = -1; dy <= 2; ++dy)
        for (int dx = -1; dx <= 2; ++dx) {
          int ix = sycl::clamp(bx + dx, 0, rw - 1), iy = sycl::clamp(by + dy, 0, rh - 1);
          size_t j = size_t(iy) * rw + ix;
          V3 v = in[j] * inScale;
          float ddx = ix + jx - cx, ddy = iy + jy - cy, d2 = ddx * ddx + ddy * ddy;
          float wt = sycl::exp(-2.29f * d2);  // ~Blackman-Harris, about 1 internal pixel wide
          float lum = 0.2126f * v.x + 0.7152f * v.y + 0.0722f * v.z;
          wt /= 1.f + lum;                                                  // inverse-luminance weight
          sum = sum + v * wt; wsum += wt;
          if (d2 < 2.25f) { lo = vmin(lo, v); hi = vmax(hi, v); m1 = m1 + v; m2 = m2 + mul(v, v); mn += 1.f; }  // clamp box: the near samples
          float zz = z[j];
          if (d2 < 2.25f && zz > 0.f && zz < zClose) { zClose = zz; closest = int(j); }
        }
      V3 curC = sum * (1.f / sycl::fmax(wsum, 1e-8f));
      if (vclip > 0.f && mn > 1.f) {  // variance clipping: the box shrunk to mean +- vclip spreads (inside the min/max), so a ghost
        const V3 mu = m1 * (1.f / mn);  // whose color lies between the near samples' extremes still gets cut
        const V3 va = vmax(V3{0, 0, 0}, m2 * (1.f / mn) - mul(mu, mu));
        const V3 sg{sycl::sqrt(va.x), sycl::sqrt(va.y), sycl::sqrt(va.z)};
        lo = vmax(lo, mu - sg * vclip); hi = vmin(hi, mu + sg * vclip);
        lo = vmin(lo, curC); hi = vmax(hi, curC);  // (the pixel's own color always allowed)
      }

      // ---- history
      sycl::float4 res{curC.x, curC.y, curC.z, 1.f};
      if (!noHistory) {
        // the point this pixel sees: closest surface nearby, or the sky direction
        V3 P;
        if (closest >= 0) {
          P = pos[closest];
          if (int who = g.who ? g.who[closest] : -1; who >= 0) P = g.prev ? g.prev[closest] : characterPrevPoint(who, P);  // moved with the body (its limbs too)
        }
        else P = c.pos + primaryDir(c, x + 0.5f, y + 0.5f, w, h) * 1e4f;
        float cp = sycl::cos(pc.pitch);
        V3 f{sycl::sin(pc.yaw) * cp, sycl::sin(pc.pitch), sycl::cos(pc.yaw) * cp};
        V3 rr = norm(cross(V3{0, 1, 0}, f)), up = cross(f, rr);
        V3 d = P - (closest >= 0 ? pc.pos : c.pos);
        float cf = dot(d, f);
        if (cf > 1e-3f) {
          float u = dot(d, rr) / cf * camFocal(pc), v = dot(d, up) / cf * camFocal(pc);
          float px = (u * h + w) * 0.5f - 0.5f, py = (h - v * h) * 0.5f - 0.5f;
          if (px > -0.5f && py > -0.5f && px < w - 0.5f && py < h - 0.5f) {
            // Catmull-Rom 4x4 (sharper than bilinear, so detail survives many reprojections)
            int x0 = int(sycl::floor(px)), y0 = int(sycl::floor(py));
            float tx = px - x0, ty = py - y0;
            auto cr = [](float t, float *wv) {
              float t2 = t * t, t3 = t2 * t;
              wv[0] = -0.5f * t3 + t2 - 0.5f * t; wv[1] = 1.5f * t3 - 2.5f * t2 + 1.f;
              wv[2] = -1.5f * t3 + 2.f * t2 + 0.5f * t; wv[3] = 0.5f * t3 - 0.5f * t2;
            };
            float wxs[4], wys[4]; cr(tx, wxs); cr(ty, wys);
            V3 hc{0, 0, 0}; float hl = 0.f, hw = 0.f;
            for (int k = 0; k < 4; ++k)
              for (int l = 0; l < 4; ++l) {
                int xx = sycl::clamp(x0 - 1 + l, 0, w - 1), yy = sycl::clamp(y0 - 1 + k, 0, h - 1);
                sycl::float4 hv = prev[size_t(yy) * w + xx];
                float wt = wxs[l] * wys[k];
                hc = hc + V3{hv.x(), hv.y(), hv.z()} * wt; hl += hv.w() * wt; hw += wt;
              }
            hc = hc * (1.f / hw); hl /= hw;
            hc = vmax(V3{0, 0, 0}, hc);  // Catmull-Rom can undershoot
            // clip to what the current samples allow (removes ghosts)
            V3 clipped = vmin(vmax(hc, lo), hi);
            float moved = len(clipped - hc) / (len(hc) + 1e-3f);
            float len = sycl::fmin(sycl::fmax(hl, 1.f) * (moved > 0.3f ? 0.5f : 1.f) + 1.f, maxHistory);
            float a = 1.f / len;
            // blend in inverse-luminance space
            auto tw = [](V3 v) { return 1.f / (1.f + 0.2126f * v.x + 0.7152f * v.y + 0.0722f * v.z); };
            float wc = a * tw(curC), wh = (1.f - a) * tw(clipped);
            V3 blended = (curC * wc + clipped * wh) * (1.f / (wc + wh));
            res = {blended.x, blended.y, blended.z, len};
          }
        }
      }
      hist[size_t(y) * w + x] = res;
      o[size_t(y) * w + x] = V3{res.x(), res.y(), res.z()};
    });
    cur_ ^= 1;
    return sharpen ? sharpenPass() : e;
  }

  float vclip = 0.f;        // variance clipping, its width in spreads (PVC_VCLIP=1.25; 0: the min/max box). Measured: no less flicker, less sharp (FINDINGS)
  float sharpness = 0.35f;  // 0 = off
  bool sharpen = true;

  V3 *out = nullptr;   // final result (sharpened if enabled)
  int width() const { return w_; }
  int height() const { return h_; }

 private:
  // Contrast-adaptive sharpening of the resolved image (after it was stored
  // as history, so sharpening never feeds back into the accumulation). The
  // result is limited to the 3x3 neighborhood's range, so it can't ring.
  sycl::event sharpenPass() {
    const int w = w_, h = h_;
    const sycl::float4 *src = hist_[cur_ ^ 1];  // what run() just wrote
    V3 *o = out; const float k = sharpness;
    sycl::nd_range<2> r{{size_t((h + 7) / 8 * 8), size_t((w + 31) / 32 * 32)}, {8, 32}};
    return q_.parallel_for(r, [=](sycl::nd_item<2> it) {
      int y = int(it.get_global_id(0)), x = int(it.get_global_id(1));
      if (x >= w || y >= h) return;
      auto at = [&](int xx, int yy) {
        sycl::float4 v = src[size_t(sycl::clamp(yy, 0, h - 1)) * w + sycl::clamp(xx, 0, w - 1)];
        return V3{v.x(), v.y(), v.z()};
      };
      V3 c = at(x, y), n = at(x, y - 1), s = at(x, y + 1), e = at(x + 1, y), wv = at(x - 1, y);
      V3 lo = vmin(c, vmin(vmin(n, s), vmin(e, wv))), hi = vmax(c, vmax(vmax(n, s), vmax(e, wv)));
      // less sharpening where local contrast is already high (CAS idea)
      float lc = 0.7152f * (hi.y - lo.y) + 0.2126f * (hi.x - lo.x) + 0.0722f * (hi.z - lo.z);
      float lm = 0.7152f * hi.y + 0.2126f * hi.x + 0.0722f * hi.z + 1e-3f;
      float amt = k * (1.f - sycl::fmin(lc / lm, 1.f));
      V3 sharp = c + (c * 4.f - n - s - e - wv) * (amt * 0.25f);
      o[size_t(y) * w + x] = vmin(vmax(sharp, lo), hi);
    });
  }

  sycl::queue &q_;
  int w_, h_, rw_, rh_;
  sycl::float4 *hist_[2];
  int cur_ = 0, frame_ = 0;
  bool first_ = true;
  sycl::float2 jitter_{0.5f, 0.5f};
};
