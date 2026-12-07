// Open-world terrain: a procedural heightfield baked on the GPU, plus trees
// and rocks scattered on a jittered grid.
//
// Everything is a grid lookup, so marching costs the same for every lane
// (no per-ray loops over objects):
//   h      heights, res x res samples (default 4096^2 at 0.5 m = a 2 km island)
//   g      height gradient (dh/dx, dh/dz) per sample, for smooth normals
//   max1   per 16 m tile: highest terrain or object top in the 3x3 tiles around it
//   max2   the same for 128 m tiles
//   slope1 per 16 m tile: the steepest slope in the 3x3 tiles around it, so flat
//          ground can be marched with full-length steps
//   cells  one object (or none) per 8 m cell, kept inside its cell, and how far
//          the nearest object is (in cells), so empty land isn't marched cell by cell
// A point above a tile's max is at least min(tile size, height above max)
// from anything, so rays above the ground take steps of up to 128 m.
#pragma once
#include "vecmath.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

enum ObjType { kObjNone = 0, kObjPine = 1, kObjOak = 2, kObjRock = 3, kObjBirch = 4 };
// emptyR: Chebyshev distance (in cells) to the nearest cell with an object (0 = this one; capped)
struct TerrainCell { float x, y, z, top; int type; float size; uint32_t hash; float emptyR; };
constexpr int kEmptySearch = 6;
constexpr float kObjMargin = 0.6f;  // objects stay this far inside their cell

struct TerrainView {
  const float *h;
  const sycl::half2 *g;
  const float *max1, *max2;
  const float *slope1;           // per 16 m tile: steepest terrain slope in the 3x3 tiles around it
  const TerrainCell *cells;
  float x0, z0, cell; int res;   // grid min corner, sample spacing, samples per side
  float t1, t2; int n1, n2;      // coarse tile sizes and tiles per side
  float ocell; int on;           // object cell size and cells per side
  float top, water;              // highest point of terrain + objects; sea level
  float floorY, _p0;             // height outside the island
};

// ---- noise (used by the bake and for surface detail) --------------------------
static inline float tsmooth(float a, float b, float x) {
  float t = sycl::clamp((x - a) / (b - a), 0.f, 1.f);
  return t * t * (3.f - 2.f * t);
}
static inline float tmix(float a, float b, float t) { return a + (b - a) * t; }
static inline uint32_t thash(uint32_t x) {
  x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
  return x;
}
static inline uint32_t thash2(int x, int y, uint32_t s) {
  return thash(uint32_t(x) * 0x8da6b343u ^ thash(uint32_t(y) * 0xd8163841u ^ s));
}
static inline float hashUnit(uint32_t h) { return float(h & 0xffffffu) * (1.f / 16777216.f); }
// 2D gradient noise, roughly in [-1, 1]
static inline float gnoise(float x, float y, uint32_t s) {
  float fx = sycl::floor(x), fy = sycl::floor(y);
  int ix = int(fx), iy = int(fy);
  float u = x - fx, v = y - fy;
  auto grad = [&](int i, int j, float dx, float dy) {
    uint32_t hh = thash2(ix + i, iy + j, s);
    float a = float(hh & 0xffffu) * (6.2831853f / 65536.f);
    return sycl::cos(a) * dx + sycl::sin(a) * dy;
  };
  float n00 = grad(0, 0, u, v), n10 = grad(1, 0, u - 1.f, v);
  float n01 = grad(0, 1, u, v - 1.f), n11 = grad(1, 1, u - 1.f, v - 1.f);
  float su = u * u * u * (u * (u * 6.f - 15.f) + 10.f), sv = v * v * v * (v * (v * 6.f - 15.f) + 10.f);
  return 1.4f * tmix(tmix(n00, n10, su), tmix(n01, n11, su), sv);
}
static inline float fbm(float x, float y, int oct, uint32_t s) {
  float a = 0.5f, sum = 0.f;
  for (int i = 0; i < oct; ++i) {
    sum += a * gnoise(x, y, s + 101u * i);
    float nx = 1.6f * x - 1.2f * y, ny = 1.2f * x + 1.6f * y;  // x2 frequency, rotated
    x = nx; y = ny; a *= 0.5f;
  }
  return sum;
}
// ridged multifractal: sharp crests, roughly [0, 1]
static inline float ridged(float x, float y, int oct, uint32_t s) {
  float a = 0.5f, sum = 0.f, w = 1.f;
  for (int i = 0; i < oct; ++i) {
    float n = 1.f - sycl::fabs(gnoise(x, y, s + 101u * i));
    n *= n;
    sum += a * n * w;
    w = sycl::clamp(n * 1.8f, 0.f, 1.f);
    float nx = 1.6f * x - 1.2f * y, ny = 1.2f * x + 1.6f * y;
    x = nx; y = ny; a *= 0.5f;
  }
  return sum * 1.6f;
}

// The island's shape (meters). half = half the island's width.
static inline float islandHeight(float x, float z, uint32_t s, float half, float floorY) {
  float r = sycl::sqrt(x * x + z * z);
  float wx = x + 70.f * fbm(x * 0.002f, z * 0.002f, 3, s + 7u);
  float wz = z + 70.f * fbm(x * 0.002f + 5.2f, z * 0.002f + 1.3f, 3, s + 9u);
  float n0 = fbm(wx * 0.0011f, wz * 0.0011f, 5, s);
  float hills = fbm(wx * 0.007f, wz * 0.007f, 4, s + 3u);
  float rid = ridged(wx * 0.0022f, wz * 0.0022f, 6, s + 5u);
  float detail = fbm(x * 0.05f, z * 0.05f, 4, s + 11u);
  float mountains = tsmooth(-0.02f, 0.35f, n0);
  float h = 3.f + 40.f * n0 + 9.f * hills + mountains * rid * rid * 150.f + 0.7f * detail;
  // a gentle meadow around the start
  float spawn = 1.f - tsmooth(30.f, 160.f, r);
  h = tmix(h, 2.5f + 2.f * hills + 0.5f * detail, spawn);
  // sink the edges into the sea: the world is an island
  return tmix(h, floorY, tsmooth(0.76f * half, 0.95f * half, r));
}

// ---- queries used by scene() --------------------------------------------------
static inline float terrainH(const TerrainView &tv, float x, float z) {
  float fx = sycl::clamp((x - tv.x0) / tv.cell, 0.f, tv.res - 1.001f);
  float fz = sycl::clamp((z - tv.z0) / tv.cell, 0.f, tv.res - 1.001f);
  int i = int(fx), j = int(fz);
  float u = fx - i, v = fz - j;
  const float *r0 = tv.h + size_t(j) * tv.res + i;
  return tmix(tmix(r0[0], r0[1], u), tmix(r0[tv.res], r0[tv.res + 1], u), v);
}
static inline V3 terrainNormalAt(const TerrainView &tv, float x, float z) {
  float fx = sycl::clamp((x - tv.x0) / tv.cell, 0.f, tv.res - 1.001f);
  float fz = sycl::clamp((z - tv.z0) / tv.cell, 0.f, tv.res - 1.001f);
  int i = int(fx), j = int(fz);
  float u = fx - i, v = fz - j;
  const sycl::half2 *r0 = tv.g + size_t(j) * tv.res + i;
  auto f2 = [](sycl::half2 a) { return sycl::float2{float(a.x()), float(a.y())}; };
  sycl::float2 a = f2(r0[0]), b = f2(r0[1]), c = f2(r0[tv.res]), d = f2(r0[tv.res + 1]);
  sycl::float2 gr = (a * (1.f - u) + b * u) * (1.f - v) + (c * (1.f - u) + d * u) * v;
  return norm(V3{-gr.x(), 1.f, -gr.y()});
}
// Lower bound on the distance to terrain and objects from the coarse max tiles (0 = no information).
static inline float terrainCoarse(const TerrainView &tv, V3 p) {
#ifdef PVC_NO_COARSE
  return 0.f;
#endif
  float fx = p.x - tv.x0, fz = p.z - tv.z0;
  int i2 = sycl::clamp(int(sycl::floor(fx / tv.t2)), 0, tv.n2 - 1), j2 = sycl::clamp(int(sycl::floor(fz / tv.t2)), 0, tv.n2 - 1);
  float m2 = tv.max2[j2 * tv.n2 + i2];
  float b = p.y > m2 ? sycl::fmin(tv.t2, p.y - m2) : 0.f;
  if (b < tv.t1) {
    int i1 = sycl::clamp(int(sycl::floor(fx / tv.t1)), 0, tv.n1 - 1), j1 = sycl::clamp(int(sycl::floor(fz / tv.t1)), 0, tv.n1 - 1);
    float m1 = tv.max1[j1 * tv.n1 + i1];
    if (p.y > m1) b = sycl::fmax(b, sycl::fmin(tv.t1, p.y - m1));
  }
  return b;
}
// The object cell containing p (-1 outside the grid).
static inline int objectCellIndex(const TerrainView &tv, V3 p) {
  int ci = int(sycl::floor((p.x - tv.x0) / tv.ocell)), cj = int(sycl::floor((p.z - tv.z0) / tv.ocell));
  if (ci < 0 || cj < 0 || ci >= tv.on || cj >= tv.on) return -1;
  return cj * tv.on + ci;
}
// how far each object type reaches above its base, per unit size
static inline float objectTop(int type, float s) {
  return type == kObjPine ? 8.9f * s : type == kObjOak ? 6.5f * s : type == kObjBirch ? 8.9f * s : type == kObjRock ? 0.7f * s : -1e30f;
}

// ---- the bake -----------------------------------------------------------------
class Terrain {
 public:
  TerrainView view{};
  std::vector<float> hostH;  // heights, for placing things on the ground from the host

  // clear: xz points (with radius in .y) where no trees may grow (spawn, orbs)
  Terrain(sycl::queue &q, uint32_t seed, int res, float cell, const std::vector<V3> &clear) : q_(q) {
    auto t0 = std::chrono::steady_clock::now();
    const float half = 0.5f * res * cell, floorY = -25.f, water = 0.f;
    const float t1 = 16.f, t2 = 128.f, ocell = 8.f;
    const int n1 = int(std::ceil(res * cell / t1)), n2 = int(std::ceil(res * cell / t2)), on = int(res * cell / ocell);
    size_t n = size_t(res) * res;
    h_ = sycl::malloc_device<float>(n, q);
    g_ = sycl::malloc_device<sycl::half2>(n, q);
    raw1_ = sycl::malloc_device<float>(n1 * n1, q);
    max1_ = sycl::malloc_device<float>(n1 * n1, q);
    raw2_ = sycl::malloc_device<float>(n2 * n2, q);
    max2_ = sycl::malloc_device<float>(n2 * n2, q);
    rawS_ = sycl::malloc_device<float>(n1 * n1, q);
    slope1_ = sycl::malloc_device<float>(n1 * n1, q);
    cells_ = sycl::malloc_device<TerrainCell>(size_t(on) * on, q);
    V3 *clearDev = sycl::malloc_device<V3>(std::max<size_t>(clear.size(), 1), q);
    if (!clear.empty()) q.memcpy(clearDev, clear.data(), sizeof(V3) * clear.size());
    int nClear = int(clear.size());
    float x0 = -half, z0 = -half;
    float *h = h_; sycl::half2 *g = g_;
    // 1. heights
    q.parallel_for(sycl::range<2>(res, res), [=](sycl::id<2> id) {
      int j = int(id[0]), i = int(id[1]);
      h[size_t(j) * res + i] = islandHeight(x0 + i * cell, z0 + j * cell, seed, half, floorY);
    });
    // 2. gradients (central differences)
    q.parallel_for(sycl::range<2>(res, res), [=](sycl::id<2> id) {
      int j = int(id[0]), i = int(id[1]);
      auto H = [&](int a, int b) { return h[size_t(sycl::clamp(b, 0, res - 1)) * res + sycl::clamp(a, 0, res - 1)]; };
      float gx = (H(i + 1, j) - H(i - 1, j)) / (2.f * cell), gz = (H(i, j + 1) - H(i, j - 1)) / (2.f * cell);
      g[size_t(j) * res + i] = sycl::half2{sycl::half(gx), sycl::half(gz)};
    });
    // 3. one object per 8 m cell, chosen by forest density, height and slope
    TerrainCell *cells = cells_;
    q.parallel_for(sycl::range<2>(on, on), [=](sycl::id<2> id) {
      int cj = int(id[0]), ci = int(id[1]);
      uint32_t hh = thash2(ci, cj, seed ^ 0x5bd1e995u);
      float jit = 0.6f;  // + kObjMargin + the widest crown (2.4 * 1.15 m) must fit in half a cell
      float px = x0 + (ci + 0.5f) * ocell + (hashUnit(hh) * 2.f - 1.f) * jit;
      float pz = z0 + (cj + 0.5f) * ocell + (hashUnit(thash(hh)) * 2.f - 1.f) * jit;
      uint32_t h2 = thash(hh ^ 0x9e3779b9u), h3 = thash(h2);
      float r1 = hashUnit(h2), r2 = hashUnit(h3), r3 = hashUnit(thash(h3));
      // sample the baked grid (what is actually rendered)
      float fx = sycl::clamp((px - x0) / cell, 0.f, res - 1.001f), fz = sycl::clamp((pz - z0) / cell, 0.f, res - 1.001f);
      int i = int(fx), j = int(fz);
      float u = fx - i, v = fz - j;
      const float *r0 = h + size_t(j) * res + i;
      float hg = tmix(tmix(r0[0], r0[1], u), tmix(r0[res], r0[res + 1], u), v);
      float slope = sycl::fmax(sycl::fabs(r0[1] - r0[0]), sycl::fabs(r0[res] - r0[0])) / cell;
      float forest = fbm(px * 0.004f, pz * 0.004f, 3, seed + 21u);
      int type = kObjNone; float size = 1.f;
      if (hg > water + 1.5f && slope < 0.75f && hg < 115.f) {
        float pTree = tsmooth(-0.12f, 0.22f, forest) * 0.8f + 0.04f;
        pTree *= 1.f - tsmooth(70.f, 115.f, hg);
        if (r1 < pTree) {
          type = (hg > 45.f || forest > 0.1f) ? kObjPine : hashUnit(thash(h3 ^ 0x51u)) < 0.35f ? kObjBirch : kObjOak;
          size = 0.75f + 0.4f * r2;
        }
      }
      if (type == kObjNone && r3 < 0.05f && hg > water - 2.f) { type = kObjRock; size = 0.5f + r2; }
      for (int k = 0; k < nClear; ++k) {
        V3 c = clearDev[k];
        float dx = px - c.x, dz = pz - c.z;
        if (dx * dx + dz * dz < c.y * c.y) type = kObjNone;
      }
      TerrainCell tc{px, hg - 0.1f, pz, 0.f, type, size, h3, 0.f};  // emptyR: filled in below
      tc.top = type == kObjNone ? -1e30f : tc.y + objectTop(type, size);
      cells[cj * on + ci] = tc;
    });
    // 4. coarse max tiles: raw tile max (terrain samples + object tops), then 3x3 dilation
    auto tileMax = [&](float *raw, float *dil, int nt, float tsz) {
      q.parallel_for(sycl::range<2>(nt, nt), [=](sycl::id<2> id) {
        int tj = int(id[0]), ti = int(id[1]);
        int s0 = int(ti * tsz / cell), s1 = sycl::min(int((ti + 1) * tsz / cell) + 1, res - 1);
        int u0 = int(tj * tsz / cell), u1 = sycl::min(int((tj + 1) * tsz / cell) + 1, res - 1);
        float m = -1e30f;
        for (int j = u0; j <= u1; ++j)
          for (int i = s0; i <= s1; ++i) m = sycl::fmax(m, h[size_t(j) * res + i]);
        int c0 = int(ti * tsz / ocell), c1 = sycl::min(int((ti + 1) * tsz / ocell), on) - 1;
        int d0 = int(tj * tsz / ocell), d1 = sycl::min(int((tj + 1) * tsz / ocell), on) - 1;
        for (int cj = d0; cj <= d1; ++cj)
          for (int ci = c0; ci <= c1; ++ci) m = sycl::fmax(m, cells[cj * on + ci].top);
        raw[tj * nt + ti] = m;
      });
      q.parallel_for(sycl::range<2>(nt, nt), [=](sycl::id<2> id) {
        int tj = int(id[0]), ti = int(id[1]);
        float m = -1e30f;
        for (int b = -1; b <= 1; ++b)
          for (int a = -1; a <= 1; ++a) {
            int x = sycl::clamp(ti + a, 0, nt - 1), y = sycl::clamp(tj + b, 0, nt - 1);
            m = sycl::fmax(m, raw[y * nt + x]);
          }
        dil[tj * nt + ti] = m + 0.05f;
      });
    };
    tileMax(raw1_, max1_, n1, t1);
    tileMax(raw2_, max2_, n2, t2);
    // 5. distance from each cell to the nearest object, in cells (Chebyshev rings)
    q.parallel_for(sycl::range<2>(on, on), [=](sycl::id<2> id) {
      int cj = int(id[0]), ci = int(id[1]);
      int r = 0;
      for (; r <= kEmptySearch; ++r) {
        bool found = false;
        for (int b = -r; b <= r && !found; ++b)
          for (int a = -r; a <= r; ++a) {
            if (sycl::max(sycl::abs(a), sycl::abs(b)) != r) continue;  // ring only
            int x = ci + a, y = cj + b;
            if (x < 0 || y < 0 || x >= on || y >= on) continue;
            if (cells[y * on + x].type != kObjNone) { found = true; break; }
          }
        if (found) break;
      }
      cells[cj * on + ci].emptyR = float(r);  // kEmptySearch + 1: nothing nearby
    });
    // 6. steepest slope per 16 m tile (forward differences per axis, so it also
    //    bounds the bilinear interpolation between samples), then 3x3 dilation
    {
      float *raw = rawS_, *dil = slope1_;
      int nt = n1; float tsz = t1;
      q.parallel_for(sycl::range<2>(nt, nt), [=](sycl::id<2> id) {
        int tj = int(id[0]), ti = int(id[1]);
        int s0 = int(ti * tsz / cell), s1 = sycl::min(int((ti + 1) * tsz / cell) + 1, res - 2);
        int u0 = int(tj * tsz / cell), u1 = sycl::min(int((tj + 1) * tsz / cell) + 1, res - 2);
        float gx = 0.f, gz = 0.f;
        for (int j = u0; j <= u1; ++j)
          for (int i = s0; i <= s1; ++i) {
            float h0 = h[size_t(j) * res + i];
            gx = sycl::fmax(gx, sycl::fabs(h[size_t(j) * res + i + 1] - h0));
            gz = sycl::fmax(gz, sycl::fabs(h[size_t(j + 1) * res + i] - h0));
          }
        raw[tj * nt + ti] = sycl::sqrt(gx * gx + gz * gz) / cell;
      });
      q.parallel_for(sycl::range<2>(nt, nt), [=](sycl::id<2> id) {
        int tj = int(id[0]), ti = int(id[1]);
        float m = 0.f;
        for (int b = -1; b <= 1; ++b)
          for (int a = -1; a <= 1; ++a)
            m = sycl::fmax(m, raw[sycl::clamp(tj + b, 0, nt - 1) * nt + sycl::clamp(ti + a, 0, nt - 1)]);
        dil[tj * nt + ti] = m;
      });
    }
    q.wait();
    sycl::free(clearDev, q);
    hostH.resize(n);
    q.memcpy(hostH.data(), h_, sizeof(float) * n).wait();
    std::vector<float> m2(n2 * n2);
    q.memcpy(m2.data(), max2_, sizeof(float) * m2.size()).wait();
    float top = -1e30f;
    for (float v : m2) top = std::max(top, v);
    std::vector<TerrainCell> hc(size_t(on) * on);
    q.memcpy(hc.data(), cells_, sizeof(TerrainCell) * hc.size()).wait();
    int nObj[5] = {};
    for (auto &c : hc) nObj[c.type]++;
    view = TerrainView{h_, g_, max1_, max2_, slope1_, cells_, x0, z0, cell, res, t1, t2, n1, n2, ocell, on, top, water, floorY, 0.f};
    res_ = res; cell_ = cell; x0_ = x0; z0_ = z0;
    printf("Terrain: %dx%d samples (%.0f m island), %d pines, %d oaks, %d birches, %d rocks, highest point %.0f m, baked in %.0f ms\n",
           res, res, res * cell, nObj[1], nObj[2], nObj[4], nObj[3], top,
           std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count());
  }
  ~Terrain() {
    q_.wait();
    for (void *p : {(void *)h_, (void *)g_, (void *)raw1_, (void *)max1_, (void *)raw2_, (void *)max2_, (void *)rawS_, (void *)slope1_, (void *)cells_}) sycl::free(p, q_);
  }
  // bilinear height, same as the GPU's terrainH
  float heightAt(float x, float z) const {
    float fx = std::clamp((x - x0_) / cell_, 0.f, res_ - 1.001f), fz = std::clamp((z - z0_) / cell_, 0.f, res_ - 1.001f);
    int i = int(fx), j = int(fz);
    float u = fx - i, v = fz - j;
    const float *r0 = hostH.data() + size_t(j) * res_ + i;
    return (r0[0] * (1 - u) + r0[1] * u) * (1 - v) + (r0[res_] * (1 - u) + r0[res_ + 1] * u) * v;
  }

 private:
  sycl::queue &q_;
  float *h_, *raw1_, *max1_, *raw2_, *max2_, *rawS_, *slope1_;
  sycl::half2 *g_;
  TerrainCell *cells_;
  int res_; float cell_, x0_, z0_;
};
