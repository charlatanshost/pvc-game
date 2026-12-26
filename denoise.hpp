// Real-time denoiser for the wavefront path tracer (SVGF-style), all on the PVC.
//
//   G-buffer    written by the path tracer's first bounce: world position,
//               normal, depth, albedo, and a "how glossy" factor
//   demodulate  lighting = radiance / albedo, so textures are never blurred
//   temporal    reproject each pixel into last frame (camera motion), check the
//               history belongs to the same surface (position + normal), blend;
//               also tracks luminance moments -> per-pixel variance
//   a-trous     5 passes of an edge-aware 5x5 wavelet filter, step 1,2,4,8,16
//               (an 81x81 footprint for 125 taps/pixel). Edge stops: normal,
//               distance to the pixel's plane, and luminance relative to the
//               noise level (sqrt variance), so noisy areas blur and clean edges stay
//   remodulate  multiply albedo back in
//
// Every pass is one pixel per work-item: ~2M items per launch at 1080p.
#pragma once
#include "scene.hpp"
#include <utility>

struct GBufferView {
  V3 *pos; V3 *n; float *z;  // z < 0: sky / nothing hit
  V3 *alb; float *gloss;     // gloss 0 = diffuse (filter fully) .. 1 = mirror (keep detail)
  V3 *fog = nullptr;         // light scattered by fog/haze in front of the hit (sum over samples; part of radiance).
                             // Kept out of the albedo demodulation: divided by a textured albedo and
                             // filtered, it would come back with the texture's pattern stamped on it.
  int *who = nullptr;        // character seen (characterRef index), -1 none, -2 grass/flowers: its history follows the body
  V3 *prev = nullptr;        // where each pixel's point was last frame (its own place, unless a character's: then where that
                             // spot of the body was, swinging limbs and all; the MakeHuman bodies' exactly, from last frame's triangles)
};

// true unless x is inf or NaN (exponent bits all set); safe under -ffast-math
static inline bool finiteBits(float x) { return (sycl::bit_cast<uint32_t>(x) & 0x7f800000u) != 0x7f800000u; }

class Denoiser {
 public:
  Denoiser(sycl::queue &q, int w, int h) : q_(q), w_(w), h_(h), n_(size_t(w) * h) {
    for (int k = 0; k < 2; ++k) {
      pos_[k] = sycl::malloc_device<V3>(n_, q_);
      nrm_[k] = sycl::malloc_device<V3>(n_, q_);
      z_[k] = sycl::malloc_device<float>(n_, q_);
      hist_[k] = sycl::malloc_device<sycl::float4>(n_, q_);  // rgb lighting, history length
      mom_[k] = sycl::malloc_device<sycl::float2>(n_, q_);
      tmp_[k] = sycl::malloc_device<sycl::float4>(n_, q_);   // rgb, variance
      q_.memset(z_[k], 0xff, sizeof(float) * n_);            // -nan: no valid history
    }
    alb_ = sycl::malloc_device<V3>(n_, q_);
    gloss_ = sycl::malloc_device<float>(n_, q_);
    fog_ = sycl::malloc_device<V3>(n_, q_);
    who_ = sycl::malloc_device<int>(n_, q_);
    prev_ = sycl::malloc_device<V3>(n_, q_);
    q_.memset(who_, 0xff, sizeof(int) * n_);
    q_.memset(fog_, 0, sizeof(V3) * n_);
    out = sycl::malloc_device<V3>(n_, q_);
    q_.wait();
  }
  ~Denoiser() {
    q_.wait();
    for (int k = 0; k < 2; ++k)
      for (void *p : {(void *)pos_[k], (void *)nrm_[k], (void *)z_[k], (void *)hist_[k], (void *)mom_[k], (void *)tmp_[k]}) sycl::free(p, q_);
    for (void *p : {(void *)alb_, (void *)gloss_, (void *)fog_, (void *)who_, (void *)prev_, (void *)out}) sycl::free(p, q_);
  }

  // Where the path tracer writes this frame's G-buffer.
  GBufferView gbuffer() const { return {pos_[cur_], nrm_[cur_], z_[cur_], alb_, gloss_, fog_, motion ? who_ : nullptr, motion ? prev_ : nullptr}; }
  bool rawOut = false;    // test view (PVC_RAWOUT=1): this frame's samples unfiltered (noise measurements)
  bool showHist = false;  // test view (PVC_SHOWHIST=1): each pixel's history length, red none .. green full
  bool motion = true;  // characters' motion vectors (PVC_MOTION=0: off, history from where the body is now)

  // radiance: per-pixel SUM of spp samples. Result (linear HDR) in `out`.
  // maxHistory: cap on the frames averaged (lower = less ghosting under animation).
  sycl::event run(const V3 *radiance, int spp, const Camera &prevCam, bool resetHistory, float maxHistory, int passes = 5) {
    const int w = w_, h = h_; const size_t n = n_;
    const int c = cur_, p = cur_ ^ 1;
    V3 *pos = pos_[c], *nrm = nrm_[c], *ppos = pos_[p], *pnrm = nrm_[p], *alb = alb_, *fogB = fog_;
    const int *whoB = motion ? who_ : nullptr;
    const V3 *prevB = motion ? prev_ : nullptr;
    float *z = z_[c], *pz = z_[p], *gloss = gloss_;
    sycl::float4 *hist = hist_[c], *phist = hist_[p], *t0 = tmp_[0], *t1 = tmp_[1];
    sycl::float2 *mom = mom_[c], *pmom = mom_[p];
    const float inv = 1.f / float(spp);
    const bool reset = resetHistory;
    const Camera pc = prevCam;
    const bool showHist = this->showHist, rawOut = this->rawOut;

    // ---- temporal accumulation -------------------------------------------
    sycl::event first = q_.parallel_for(tiles(h, w), [=](sycl::nd_item<2> it) {
      int y = int(it.get_global_id(0)), x = int(it.get_global_id(1));
      if (y >= h || x >= w) return;
      size_t i = size_t(y) * w + x;
      V3 a = alb[i];
      V3 L = (radiance[i] - fogB[i]) * inv;
      V3 lit{L.x / sycl::fmax(a.x, 1e-3f), L.y / sycl::fmax(a.y, 1e-3f), L.z / sycl::fmax(a.z, 1e-3f)};
      float zi = z[i];
      V3 hc{0, 0, 0}; float hm1 = 0, hm2 = 0, hlen = 0, wsum = 0;
      if (zi > 0.f && !reset) {
        // project this pixel's surface point into the previous camera
        V3 P = pos[i], N = nrm[i];
        // a character's point: where it was last frame (it moved with the body)
        const int who = whoB ? whoB[i] : -1;
        if (who >= 0) { P = prevB ? prevB[i] : characterPrevPoint(who, P); N = characterPrevDir(who, N); }
        const bool grass = who == -2;  // grass and flowers: each frame lands on another blade; judge by the ground
        if (grass) N = V3{0, 1, 0};
        float cp = sycl::cos(pc.pitch);
        V3 f{sycl::sin(pc.yaw) * cp, sycl::sin(pc.pitch), sycl::cos(pc.yaw) * cp};
        V3 r = norm(cross(V3{0, 1, 0}, f)), up = cross(f, r);
        V3 d = P - pc.pos;
        float cf = dot(d, f);
        if (cf > 1e-3f) {
          float u = dot(d, r) / cf * camFocal(pc), v = dot(d, up) / cf * camFocal(pc);
          float px = (u * h + w) * 0.5f - 0.5f, py = (h - v * h) * 0.5f - 0.5f;
          int x0 = int(sycl::floor(px)), y0 = int(sycl::floor(py));
          float fx = px - x0, fy = py - y0;
          float tol = 0.02f * zi + 0.01f;  // world-space slack, grows with distance
          for (int k = 0; k < 4; ++k) {    // bilinear, each tap validated
            int xx = x0 + (k & 1), yy = y0 + (k >> 1);
            if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
            size_t j = size_t(yy) * w + xx;
            if (!(pz[j] > 0.f)) continue;
            V3 dp = ppos[j] - P;
            if (sycl::fabs(dot(dp, N)) > tol || dot(dp, dp) > 16.f * tol * tol) continue;  // other surface
            if (!grass && dot(pnrm[j], N) < 0.9f) continue;
            float wt = ((k & 1) ? fx : 1.f - fx) * ((k >> 1) ? fy : 1.f - fy);
            sycl::float4 hh = phist[j]; sycl::float2 mm = pmom[j];
            hc = hc + V3{hh.x(), hh.y(), hh.z()} * wt; hlen += hh.w() * wt;
            hm1 += mm.x() * wt; hm2 += mm.y() * wt; wsum += wt;
          }
        }
      }
      float lum = 0.2126f * lit.x + 0.7152f * lit.y + 0.0722f * lit.z;
      float len = 1.f;
      V3 col = lit; float m1 = lum, m2 = lum * lum;
      if (wsum > 1e-3f) {
        float iw = 1.f / wsum;
        hc = hc * iw; hm1 *= iw; hm2 *= iw; hlen *= iw;
        // reflections don't move with the surface, so glossy pixels keep less history
        len = sycl::fmin(hlen + 1.f, maxHistory + (4.f - maxHistory) * gloss[i]);
        float al = 1.f / len;
        col = hc + (lit - hc) * al;
        m1 = hm1 + (lum - hm1) * al; m2 = hm2 + (lum * lum - hm2) * al;
      }
      float var = sycl::fmax(m2 - m1 * m1, 0.f);
      if (len < 4.f) var = sycl::fmax(var, m2) * (4.f / len);  // little history: assume noisy
      // -ffast-math lets the compiler assume there are no NaNs, so isfinite() and
      // fmax(x, 0) can't be trusted to catch one; a single bad value would then
      // spread through history and the wavelet passes. Check the bits instead.
      if (!finiteBits(col.x + col.y + col.z + m1 + m2)) { col = V3{0, 0, 0}; m1 = m2 = var = 0.f; len = 1.f; }
      hist[i] = {col.x, col.y, col.z, len};
      mom[i] = {m1, m2};
      t0[i] = {col.x, col.y, col.z, var};
    });

    // ---- a-trous wavelet passes ---------------------------------------------
    sycl::float4 *src = t0, *dst = t1;
    for (int pass = 0; pass < passes; ++pass) {
      const int step = 1 << pass;
      const bool feedHistory = pass == 0;  // SVGF: history stores the once-filtered lighting
      q_.parallel_for(tiles(h, w), [=](sycl::nd_item<2> it) {
        int y = int(it.get_global_id(0)), x = int(it.get_global_id(1));
        if (y >= h || x >= w) return;
        size_t i = size_t(y) * w + x;
        sycl::float4 c = src[i];
        float zi = z[i];
        // sky: nothing to filter. Glossy pixels hold reflected detail, not smooth
        // lighting: they only get the small first passes.
        if (!(zi > 0.f) || (pass >= 1 && gloss[i] > 0.85f) || (pass >= 3 && gloss[i] > 0.4f)) { dst[i] = c; return; }
        V3 P = pos[i], N = nrm[i];
        float lum = 0.2126f * c.x() + 0.7152f * c.y() + 0.0722f * c.z();
        // 3x3 blur of the variance: a steadier noise estimate for the luminance stop
        float vs = 0, vw = 0;
        for (int dy = -1; dy <= 1; ++dy)
          for (int dx = -1; dx <= 1; ++dx) {
            int xx = sycl::clamp(x + dx, 0, w - 1), yy = sycl::clamp(y + dy, 0, h - 1);
            float k = (dx == 0 ? 0.5f : 0.25f) * (dy == 0 ? 0.5f : 0.25f);
            vs += src[size_t(yy) * w + xx].w() * k; vw += k;
          }
        float g = gloss[i];
        float sigL = 4.f * sycl::sqrt(sycl::fmax(vs / vw, 0.f)) * (1.f - 0.9f * g) + 1e-4f;
        float sigZ = 0.004f * zi * float(step) + 1e-3f;
        const float kw[3] = {3.f / 8.f, 1.f / 4.f, 1.f / 16.f};
        V3 sum{0, 0, 0}; float vsum = 0, wsum = 0;
        for (int dy = -2; dy <= 2; ++dy)
          for (int dx = -2; dx <= 2; ++dx) {
            int xx = x + dx * step, yy = y + dy * step;
            if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
            size_t j = size_t(yy) * w + xx;
            float zj = z[j];
            if (!(zj > 0.f)) continue;
            sycl::float4 cj = src[j];
            float lj = 0.2126f * cj.x() + 0.7152f * cj.y() + 0.0722f * cj.z();
            // normal stop cos^16 (was cos^64): on small curved surfaces (arms, hands, heads) neighbors
            // two pixels apart already face 15-20 degrees away, and cos^64 left them almost
            // unfiltered, so indoors a black 1-spp sample stayed a black speck on the character
            float wn = sycl::pown(sycl::fmax(dot(N, nrm[j]), 0.f), 16);
            float wz = sycl::fabs(dot(N, pos[j] - P)) / sigZ;
            float wl = sycl::fabs(lum - lj) / sigL;
            float wt = kw[dx < 0 ? -dx : dx] * kw[dy < 0 ? -dy : dy] * wn * sycl::exp(-wz - wl);
            sum = sum + V3{cj.x(), cj.y(), cj.z()} * wt;
            vsum += cj.w() * wt * wt;
            wsum += wt;
          }
        // the center tap normally has weight, unless its normal is bad
        float iw = 1.f / wsum;  // wsum > 0: the center tap always has weight (G-buffer normals are sanitized)
        sycl::float4 r{sum.x * iw, sum.y * iw, sum.z * iw, vsum * iw * iw};

        dst[i] = r;
        if (feedHistory) hist[i] = {r.x(), r.y(), r.z(), hist[i].w()};
      });
      std::swap(src, dst);
    }

    // ---- remodulate ---------------------------------------------------------
    V3 *o = out; const sycl::float4 *fin = src; const V3 *rawIn = radiance;
    sycl::event last = q_.parallel_for(sycl::range<1>(n), [=](sycl::id<1> id) {
      size_t i = id[0];
      sycl::float4 c = fin[i];
      V3 a = alb[i];
      o[i] = (z[i] > 0.f ? mul(V3{c.x(), c.y(), c.z()}, a) : V3{c.x(), c.y(), c.z()}) + fogB[i] * inv;  // sky stored undemodulated
      if (rawOut) o[i] = rawIn[i] * inv;
      if (showHist) { const float l = hist[i].w() / sycl::fmax(maxHistory, 1.f); o[i] = V3{1.f - l, l, 0.f}; }  // (test view: red no history .. green full)
    });
    cur_ ^= 1;
    lastEv_ = last;
    return first;
  }

  V3 *out = nullptr;

 private:
  // Explicit 8x32-pixel work-groups. With a plain range<2> the runtime picks the
  // group shape from the image size, and for 1920x1080 it chose one that made the
  // denoiser take 13 ms instead of ~2 (1080 rows has few power-of-two factors).
  static sycl::nd_range<2> tiles(int h, int w) {
    return {{size_t((h + 7) / 8 * 8), size_t((w + 31) / 32 * 32)}, {8, 32}};
  }
  sycl::queue &q_;
  int w_, h_; size_t n_;
  int cur_ = 0;
  V3 *pos_[2], *nrm_[2]; float *z_[2];
  sycl::float4 *hist_[2], *tmp_[2]; sycl::float2 *mom_[2];
  V3 *alb_; float *gloss_; V3 *fog_; int *who_; V3 *prev_;
  sycl::event lastEv_;
};
