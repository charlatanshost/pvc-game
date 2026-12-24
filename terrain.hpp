// Open-world terrain: a procedural heightfield baked on the GPU, plus trees
// and rocks scattered on a jittered grid.
//
// Everything is a grid lookup, so marching costs the same for every lane
// (no per-ray loops over objects):
//   h      heights, res x res samples (default 4096^2 at 0.5 m = a 2 km island)
//   g      height gradient (dh/dx, dh/dz) per sample, for smooth normals
//   max1   per 16 m tile: highest terrain or object top in the 3x3 tiles around it
//   max2   the same for 128 m tiles
//   slopeK per 4 m tile: step factors 0.95 / sqrt(1 + G^2) for the steepest slope G
//          within 4, 16, 64 and 128 m (around the 4, 16, 16 and 128 m tile holding
//          it), so flat ground can be marched with full-length steps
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
#include <cstdlib>
#include <vector>

enum ObjType { kObjNone = 0, kObjPine = 1, kObjOak = 2, kObjRock = 3, kObjBirch = 4, kObjBush = 5 };
// emptyR: Chebyshev distance (in cells) to the nearest cell with an object (0 = this one; capped)
struct TerrainCell { float x, y, z, top; int type; float size; uint32_t hash; float emptyR; };
constexpr int kEmptySearch = 6;
constexpr float kObjMargin = 0.6f;  // objects stay this far inside their cell
constexpr int kClearSub = 4;        // clearance map texels per object cell side (2 m)

struct TerrainView {
  const float *h;
  const sycl::half2 *g;
  const float *max1, *max2;
  const TerrainCell *cells;
  float x0, z0, cell; int res;   // grid min corner, sample spacing, samples per side
  float t1, t2; int n1, n2;      // coarse tile sizes and tiles per side
  float ocell; int on;           // object cell size and cells per side
  float top, water;              // highest point of terrain + objects; sea level
  float floorY, _p0;             // height outside the island
  const sycl::half2 *wear;       // erosion map (wres^2 over the island): x = depth eroded, y = sediment deposited (m)
  int wres; float wcell;         // its samples per side and spacing (null wear = none)
  const sycl::half *path;        // distance to the nearest path (m, capped at 8), pres^2 over the island (null = no paths)
  int pres; float pcell;
  // Clearance map, kClearSub^2 texels per object cell: x = horizontal distance from the
  // texel to the nearest object footprint of another cell, y = the highest top among
  // objects less than x + 8 m away, z = horizontal distance to every other object (capped),
  // w = the cell's emptyR. See objectsDistance.
  const sycl::float4 *clear;
  // Per t0 (4 m) tile, n0 per side: the step factor 0.95 / sqrt(1 + G^2) for the steepest
  // slope G that a step of up to 4, 16, 64, 128 m can reach (see openSolid).
  const sycl::vec<sycl::half, 4> *slopeK;
  int n0; float t0;
  // baked broadleaf crowns (crowns.hpp): distances and shade, kCrownTotal voxels each
  const sycl::half *crown;
  const sycl::half2 *crownShade;
  // The same four slopes G as floats per t0 tile (half step factors lose small slopes),
  // for the ray-directional pre-march (scene.hpp terrainAlong).
  const sycl::float4 *slopeG;
};
constexpr float kPathHalfWidth = 0.8f;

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
#include "crowns.hpp"  // (uses the hash helpers above)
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
// Erosion at (x, z): {eroded depth, deposited sediment} in meters (bilinear).
static inline sycl::float2 terrainWear(const TerrainView &tv, float x, float z) {
  if (!tv.wear) return {0.f, 0.f};
  float fx = sycl::clamp((x - tv.x0) / tv.wcell, 0.f, tv.wres - 1.001f);
  float fz = sycl::clamp((z - tv.z0) / tv.wcell, 0.f, tv.wres - 1.001f);
  int i = int(fx), j = int(fz);
  float u = fx - i, v = fz - j;
  const sycl::half2 *r0 = tv.wear + size_t(j) * tv.wres + i;
  auto f2 = [](sycl::half2 a) { return sycl::float2{float(a.x()), float(a.y())}; };
  return (f2(r0[0]) * (1.f - u) + f2(r0[1]) * u) * (1.f - v) + (f2(r0[tv.wres]) * (1.f - u) + f2(r0[tv.wres + 1]) * u) * v;
}
// Distance from (x, z) to the nearest path (8 = far / none).
static inline float pathDist(const TerrainView &tv, float x, float z) {
  if (!tv.path) return 8.f;
  float fx = sycl::clamp((x - tv.x0) / tv.pcell, 0.f, tv.pres - 1.001f);
  float fz = sycl::clamp((z - tv.z0) / tv.pcell, 0.f, tv.pres - 1.001f);
  int i = int(fx), j = int(fz);
  float u = fx - i, v = fz - j;
  const sycl::half *r0 = tv.path + size_t(j) * tv.pres + i;
  return tmix(tmix(float(r0[0]), float(r0[1]), u), tmix(float(r0[tv.pres]), float(r0[tv.pres + 1]), u), v);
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
// how far each object type reaches sideways from its base point (a circle that holds
// all of it, with bumps), per unit size; see objectSDF's bounds
static inline float objectReach(int type, float s) {
  return type == kObjPine ? 2.3f * s : type == kObjOak ? 2.7f * s : type == kObjBirch ? 2.75f * s : type == kObjRock ? 1.45f * s :
         type == kObjBush ? 1.55f * s : 0.f;
}
// how far each object type reaches above its base, per unit size
static inline float objectTop(int type, float s) {
  return type == kObjPine ? 8.9f * s : type == kObjOak ? 6.5f * s : type == kObjBirch ? 8.9f * s : type == kObjRock ? 0.8f * s :
         type == kObjBush ? 1.6f * s : -1e30f;
}

// ---- hydraulic erosion (bake time) ----------------------------------------------
// Droplet erosion (after Beyer 2015) on a coarse grid over the island, fully
// parallel: one work-item per raindrop. A drop runs downhill with some inertia,
// picks up sediment while it is faster/steeper than its carrying capacity
// (eroding a 3x3 brush) and drops it where the slope eases. Drops of one batch
// read the heights as the batch started and add their changes to a separate grid
// with fixed-point integer atomics, applied after the batch: integer sums don't
// depend on the order, so the island is the same on every run (float atomics on
// the live heights made every launch's terrain a little different). Batches run
// one after another so later drops follow the channels earlier ones carved. Result: the height change
// (added to the fine heightfield, bilinearly) and a wear map for the materials.
struct ErosionParams {
  int res = 1024;            // grid samples per side (2 m over the 2 km island)
  int drops = 1 << 21;       // total raindrops
  int batches = 32;
  int steps = 96;            // max lifetime per drop
  float inertia = 0.15f, capacity = 1.2f, minSlope = 0.02f, erode = 0.06f, deposit = 0.25f;
  float evaporate = 0.012f, gravity = 4.f, maxSpeed = 3.f;
};
constexpr float kNeedleKeep = 1.f;
struct ErosionResult { float *delta = nullptr; sycl::half2 *wear = nullptr; int res = 0; float cell = 0.f; };
inline ErosionResult erodeIsland(sycl::queue &q, uint32_t seed, float x0, float z0, float size, float half, float floorY,
                                 float water, const ErosionParams &P) {
  const int E = P.res;
  const float ec = size / (E - 1);  // grid spacing in meters
  const size_t n = size_t(E) * E;
  float *H = sycl::malloc_device<float>(n, q), *H0 = sycl::malloc_device<float>(n, q), *Hn = sycl::malloc_device<float>(n, q);
  // fixed point: 2^20 per meter for height changes (about 1 um, +-2 km), 2^16 for the wear totals
  constexpr float kFix = 1048576.f, kFixW = 65536.f;
  int *D = sycl::malloc_device<int>(n, q), *ero = sycl::malloc_device<int>(n, q), *dep = sycl::malloc_device<int>(n, q);
  q.memset(ero, 0, sizeof(int) * n); q.memset(dep, 0, sizeof(int) * n);
  q.parallel_for(sycl::range<2>(E, E), [=](sycl::id<2> id) {
    int j = int(id[0]), i = int(id[1]);
    float h = islandHeight(x0 + i * ec, z0 + j * ec, seed, half, floorY);
    H[size_t(j) * E + i] = h; H0[size_t(j) * E + i] = h;
  });
  const int perBatch = P.drops / P.batches;
  for (int b = 0; b < P.batches; ++b) {
    q.memset(D, 0, sizeof(int) * n);
    q.parallel_for(sycl::range<1>(perBatch), [=](sycl::id<1> id) {
      using AR = sycl::atomic_ref<int, sycl::memory_order::relaxed, sycl::memory_scope::device, sycl::access::address_space::global_space>;
      auto addK = [&](int *a, int i, int j, float v, float k) { AR(a[size_t(j) * E + i]).fetch_add(int(sycl::rint(v * k))); };
      auto add = [&](int *a, int i, int j, float v) { addK(a, i, j, v, a == D ? kFix : kFixW); };
      auto at = [&](int i, int j) { return H[size_t(j) * E + i]; };
      uint32_t r = thash(uint32_t(id[0]) * 0x9e3779b9u ^ thash(uint32_t(b) + seed * 7919u));
      float px = 2.f + hashUnit(r) * (E - 5), pz = 2.f + hashUnit(thash(r)) * (E - 5);
      float dx = 0.f, dz = 0.f, speed = 1.f, wat = 1.f, sed = 0.f;
      for (int s = 0; s < P.steps; ++s) {
        int i = int(px), j = int(pz);
        float u = px - i, v = pz - j;
        float h00 = at(i, j), h10 = at(i + 1, j), h01 = at(i, j + 1), h11 = at(i + 1, j + 1);
        float h = tmix(tmix(h00, h10, u), tmix(h01, h11, u), v);
        if (h < water - 0.5f) break;  // reached the sea: what it carries is lost offshore
        float gx = tmix(h10 - h00, h11 - h01, v), gz = tmix(h01 - h00, h11 - h10, u);
        dx = dx * P.inertia - gx * (1.f - P.inertia);
        dz = dz * P.inertia - gz * (1.f - P.inertia);
        float l = sycl::sqrt(dx * dx + dz * dz);
        if (l < 1e-6f) break;  // flat: stop
        dx /= l; dz /= l;
        float nx = px + dx, nz = pz + dz;
        if (nx < 1.f || nz < 1.f || nx > E - 3.f || nz > E - 3.f) break;
        int ni = int(nx), nj = int(nz); float nu = nx - ni, nv = nz - nj;
        float nh = tmix(tmix(at(ni, nj), at(ni + 1, nj), nu), tmix(at(ni, nj + 1), at(ni + 1, nj + 1), nu), nv);
        float dh = nh - h;  // meters; < 0 downhill
        float cap = sycl::fmax(-dh, P.minSlope) * speed * wat * P.capacity;
        if (sed > cap || dh > 0.f) {
          // drop sediment at the old position (bilinear); uphill: fill the pit, at most dh
          float amt = dh > 0.f ? sycl::fmin(dh, sed) : (sed - cap) * P.deposit;
          sed -= amt;
          add(D, i, j, amt * (1 - u) * (1 - v)); add(D, i + 1, j, amt * u * (1 - v));
          add(D, i, j + 1, amt * (1 - u) * v); add(D, i + 1, j + 1, amt * u * v);
          add(dep, i, j, amt);
        } else {
          // erode a 3x3 brush around the old position, never deeper than the drop's fall
          float amt = sycl::fmin((cap - sed) * P.erode, -dh);
          amt = sycl::fmin(amt, sycl::fmax(h - (water + 0.4f), 0.f));  // don't dig new ponds below sea level
          const float w[3] = {0.5f, 1.f, 0.5f};
          for (int bj = -1; bj <= 1; ++bj)
            for (int bi = -1; bi <= 1; ++bi) add(D, i + bi, j + bj, -amt * w[bi + 1] * w[bj + 1] * 0.25f);
          add(ero, i, j, amt);
          sed += amt;
        }
        speed = sycl::fmin(sycl::sqrt(sycl::fmax(speed * speed - dh * P.gravity, 0.f)), P.maxSpeed);
        wat *= 1.f - P.evaporate;
        px = nx; pz = nz;
      }
    });
    q.parallel_for(sycl::range<1>(n), [=](sycl::id<1> k) { H[k] += D[k] * (1.f / kFix); });  // the batch's changes
  }
  // Remove needles. A batch's drops all see the heights from its start, so many can fill
  // the same pit "at most dh" each, and some pits grew into spikes up to 100 m tall and
  // a few meters wide (rays stepped through them). An opening (3x3 min, then 3x3 max)
  // takes off anything narrower than 3 samples. Only what stands more than kNeedleKeep
  // above it is cut, only deposits, and never below the ground before erosion; and
  // afterwards, so the rest of the island (and where trees grow) stays as it was.
  {
    auto at = [=](const float *a, int i, int j) { return a[size_t(sycl::clamp(j, 0, E - 1)) * E + sycl::clamp(i, 0, E - 1)]; };
    q.parallel_for(sycl::range<2>(E, E), [=](sycl::id<2> id) {
      int j = int(id[0]), i = int(id[1]);
      float m = 1e30f;
      for (int b = -1; b <= 1; ++b)
        for (int a = -1; a <= 1; ++a) m = sycl::fmin(m, at(H, i + a, j + b));
      Hn[size_t(j) * E + i] = m;
    });
    q.parallel_for(sycl::range<2>(E, E), [=](sycl::id<2> id) {
      int j = int(id[0]), i = int(id[1]);
      size_t k = size_t(j) * E + i;
      float m = -1e30f;
      for (int b = -1; b <= 1; ++b)
        for (int a = -1; a <= 1; ++a) m = sycl::fmax(m, at(Hn, i + a, j + b));
      float h = H[k], h0 = H0[k];
      if (h > h0) H[k] = sycl::fmax(sycl::fmin(h, m + kNeedleKeep), h0);
    });
  }
  // results: height change, and a wear map (blurred 3x3 so it reads as areas, not drop tracks)
  ErosionResult R;
  R.res = E; R.cell = ec;
  R.delta = H0;  // reuse: delta = H - H0
  R.wear = sycl::malloc_device<sycl::half2>(n, q);
  sycl::half2 *wear = R.wear;
  q.parallel_for(sycl::range<2>(E, E), [=](sycl::id<2> id) {
    int j = int(id[0]), i = int(id[1]);
    size_t k = size_t(j) * E + i;
    float e = 0.f, d = 0.f;
    for (int b = -1; b <= 1; ++b)
      for (int a = -1; a <= 1; ++a) {
        size_t kk = size_t(sycl::clamp(j + b, 0, E - 1)) * E + sycl::clamp(i + a, 0, E - 1);
        e += ero[kk] * (1.f / kFixW); d += dep[kk] * (1.f / kFixW);
      }
    wear[k] = sycl::half2{sycl::half(sycl::fmin(e / 9.f, 60000.f)), sycl::half(sycl::fmin(d / 9.f, 60000.f))};
  });
  q.parallel_for(sycl::range<1>(n), [=](sycl::id<1> k) { H0[k] = H[k] - H0[k]; });
  q.wait();
  sycl::free(H, q); sycl::free(Hn, q); sycl::free(D, q); sycl::free(ero, q); sycl::free(dep, q);
  return R;
}

// ---- the bake -----------------------------------------------------------------
// A building's footprint: the ground under and around it is leveled, and inside it
// is bare earth (it joins the path map, so no grass or trees).
struct TerrainPad {  // center, half extents, rotation (local x = c dx - s dz),
  float x, z, hx, hz, c, s;
  float lx = 0.f, lz = 0.f;  // the leveled ground's half extents, when bigger (your home: room to redesign it)
};
static inline float padDist(const TerrainPad &p, float x, float z, bool level = false) {  // signed distance to the footprint
  float dx = x - p.x, dz = z - p.z;
  const float hx = level ? sycl::fmax(p.hx, p.lx) : p.hx, hz = level ? sycl::fmax(p.hz, p.lz) : p.hz;
  float lx = sycl::fabs(p.c * dx - p.s * dz) - hx, lz = sycl::fabs(p.s * dx + p.c * dz) - hz;
  float ox = sycl::fmax(lx, 0.f), oz = sycl::fmax(lz, 0.f);
  return sycl::sqrt(ox * ox + oz * oz) + sycl::fmin(sycl::fmax(lx, lz), 0.f);
}

class Terrain {
 public:
  TerrainView view{};
  std::vector<float> hostH;  // heights, for placing things on the ground from the host
  std::vector<TerrainCell> hostCells;  // the trees and rocks (one per object cell), same as on the GPU

  // clear: xz points (with radius in .y) where no trees may grow (spawn, orbs).
  // paths: polylines (x, z in each V3's x, z) drawn as sunken dirt tracks.
  // pads: building footprints, leveled and bare inside.
  Terrain(sycl::queue &q, uint32_t seed, int res, float cell, const std::vector<V3> &clear,
          const std::vector<std::vector<V3>> &paths = {}, const std::vector<TerrainPad> &pads = {}) : q_(q) {
    auto t0 = std::chrono::steady_clock::now();
    const float half = 0.5f * res * cell, floorY = -25.f, water = 0.f;
    const float t1 = 16.f, t2 = 128.f, ocell = 8.f;
    const int n1 = int(std::ceil(res * cell / t1)), n2 = int(std::ceil(res * cell / t2)), on = int(res * cell / ocell);
    const float tf = 4.f; const int n0 = int(std::ceil(res * cell / tf));
    size_t n = size_t(res) * res;
    h_ = sycl::malloc_device<float>(n, q);
    g_ = sycl::malloc_device<sycl::half2>(n, q);
    raw1_ = sycl::malloc_device<float>(n1 * n1, q);
    max1_ = sycl::malloc_device<float>(n1 * n1, q);
    raw2_ = sycl::malloc_device<float>(n2 * n2, q);
    max2_ = sycl::malloc_device<float>(n2 * n2, q);
    rawS_ = sycl::malloc_device<float>(n1 * n1, q);
    slope1_ = sycl::malloc_device<float>(n1 * n1, q);
    rawS2_ = sycl::malloc_device<float>(n2 * n2, q);
    slope4_ = sycl::malloc_device<float>(n1 * n1, q);
    slope0_ = sycl::malloc_device<float>(size_t(n0) * n0, q);
    rawS0_ = sycl::malloc_device<float>(size_t(n0) * n0, q);
    slopeK_ = sycl::malloc_device<sycl::vec<sycl::half, 4>>(size_t(n0) * n0, q);
    slopeG_ = sycl::malloc_device<sycl::float4>(size_t(n0) * n0, q);
    slope2_ = sycl::malloc_device<float>(n2 * n2, q);
    cells_ = sycl::malloc_device<TerrainCell>(size_t(on) * on, q);
    clear_ = sycl::malloc_device<sycl::float4>(size_t(on) * on * kClearSub * kClearSub, q);
    V3 *clearDev = sycl::malloc_device<V3>(std::max<size_t>(clear.size(), 1), q);
    if (!clear.empty()) q.memcpy(clearDev, clear.data(), sizeof(V3) * clear.size());
    int nClear = int(clear.size());
    TerrainPad *padDev = sycl::malloc_device<TerrainPad>(std::max<size_t>(pads.size(), 1), q);
    if (!pads.empty()) q.memcpy(padDev, pads.data(), sizeof(TerrainPad) * pads.size()).wait();
    const int nPads = int(pads.size());
    float x0 = -half, z0 = -half;
    float *h = h_; sycl::half2 *g = g_;
    // 0a. paths: distance to the nearest segment on a 1 m grid
    std::vector<sycl::float4> segs;  // x0 z0 x1 z1
    for (auto &pl : paths)
      for (size_t k = 1; k < pl.size(); ++k) segs.push_back({pl[k - 1].x, pl[k - 1].z, pl[k].x, pl[k].z});
    const int P = 2048; const float pc = (res - 1) * cell / (P - 1);
    if (!segs.empty() || nPads) {
      path_ = sycl::malloc_device<sycl::half>(size_t(P) * P, q);
      sycl::float4 *sd = sycl::malloc_device<sycl::float4>(std::max<size_t>(segs.size(), 1), q);
      if (!segs.empty()) q.memcpy(sd, segs.data(), sizeof(sycl::float4) * segs.size()).wait();
      int ns = int(segs.size()); sycl::half *pm = path_;
      q.parallel_for(sycl::range<2>(P, P), [=](sycl::id<2> id) {
        int j = int(id[0]), i = int(id[1]);
        float x = x0 + i * pc, z = z0 + j * pc, best = 64.f;
        for (int k = 0; k < ns; ++k) {
          sycl::float4 s = sd[k];
          float ax = s.z() - s.x(), az = s.w() - s.y(), px = x - s.x(), pz = z - s.y();
          float t = sycl::clamp((px * ax + pz * az) / sycl::fmax(ax * ax + az * az, 1e-6f), 0.f, 1.f);
          float dx = px - ax * t, dz = pz - az * t;
          best = sycl::fmin(best, dx * dx + dz * dz);
        }
        // wander a little so it doesn't look ruled: offset by low-frequency noise
        float d = sycl::sqrt(best) + 0.35f * gnoise(x * 0.15f, z * 0.15f, 91u);
        for (int k = 0; k < nPads; ++k)  // inside a footprint: bare earth up to the walls
          d = sycl::fmin(d, sycl::fmax(padDist(padDev[k], x, z) + kPathHalfWidth, 0.f));
        pm[size_t(j) * P + i] = sycl::half(sycl::fmin(sycl::fmax(d, 0.f), 8.f));
      }).wait();
      sycl::free(sd, q);
    }
    const sycl::half *pmap = path_;
    auto pathAt = [=](float x, float z) {  // device lambda: bilinear path distance
      if (!pmap) return 8.f;
      float fx = sycl::clamp((x - x0) / pc, 0.f, P - 1.001f), fz = sycl::clamp((z - z0) / pc, 0.f, P - 1.001f);
      int a = int(fx), c = int(fz); float u = fx - a, v = fz - c;
      const sycl::half *r0 = pmap + size_t(c) * P + a;
      return tmix(tmix(float(r0[0]), float(r0[1]), u), tmix(float(r0[P]), float(r0[P + 1]), u), v);
    };
    // 0. erosion on a coarse grid (PVC_EROSION=0 turns it off)
    const char *eEnv = getenv("PVC_EROSION");
    ErosionParams EP;
    if (eEnv) EP.drops = int(atof(eEnv) * (1 << 20));
    auto te = std::chrono::steady_clock::now();
    if (EP.drops > 0) er_ = erodeIsland(q, seed, x0, z0, (res - 1) * cell, half, floorY, water, EP);
    float erodeMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - te).count();
    const float *edelta = er_.delta; const int E = er_.res; const float ec = er_.cell;
    // 1. heights (+ the erosion's change, bilinear)
    q.parallel_for(sycl::range<2>(res, res), [=](sycl::id<2> id) {
      int j = int(id[0]), i = int(id[1]);
      float x = x0 + i * cell, z = z0 + j * cell;
      auto base = [&](float x, float z) {
        float hh = islandHeight(x, z, seed, half, floorY);
        if (edelta) {
          float fx = sycl::clamp((x - x0) / ec, 0.f, E - 1.001f), fz = sycl::clamp((z - z0) / ec, 0.f, E - 1.001f);
          int a = int(fx), c = int(fz); float u = fx - a, v = fz - c;
          const float *r0 = edelta + size_t(c) * E + a;
          hh += tmix(tmix(r0[0], r0[1], u), tmix(r0[E], r0[E + 1], u), v);
        }
        return hh;
      };
      float hh = base(x, z), sunk = 0.f;
      for (int k = 0; k < nPads; ++k) {  // level the ground under a building, blending out over 5 m
        float pd = padDist(padDev[k], x, z, true);
        if (pd < 6.f) hh = tmix(base(padDev[k].x, padDev[k].z), hh, tsmooth(1.f, 6.f, pd));
        // a pad leveled past its footprint (your home): all of it as low as the floor, which sits
        // in the path trough below, so a bigger home you design never has ground above its floor
        if (padDev[k].lx > 0.f) sunk = sycl::fmax(sunk, 1.f - tsmooth(0.f, 1.f, pd));
      }
      // paths: a shallow trough, worn a little deeper in the middle
      if (hh > water + 0.3f) hh -= 0.12f * sycl::fmax(sunk, 1.f - tsmooth(0.3f, kPathHalfWidth + 0.5f, pathAt(x, z)));
      h[size_t(j) * res + i] = hh;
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
      // bushes: scattered in meadows, more toward forest edges
      else if (type == kObjNone && hg > water + 1.5f && slope < 0.6f && hg < 95.f &&
               r3 < 0.05f + 0.06f + 0.2f * tsmooth(-0.3f, 0.1f, forest) * (1.f - tsmooth(0.1f, 0.3f, forest))) {
        type = kObjBush; size = 0.55f + 0.6f * r2;
      }
      if (pathAt(px, pz) < kPathHalfWidth + 2.6f) type = kObjNone;  // keep paths clear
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
    // 6. clearance map (see TerrainView::clear): exact footprint distances to the objects
    //    of the other cells within kEmptySearch rings; anything further is at least that far
    {
      sycl::float4 *cl = clear_;
      const int cr = on * kClearSub; const float cc = ocell / kClearSub;
      q.parallel_for(sycl::range<2>(cr, cr), [=](sycl::id<2> id) {
        int tj = int(id[0]), ti = int(id[1]);
        int ci = ti / kClearSub, cj = tj / kClearSub;
        float ax = x0 + ti * cc, az = z0 + tj * cc;  // texel square [ax, ax + cc] x [az, az + cc]
        const float cap = kEmptySearch * ocell, X = 8.f;
        auto gap = [&](const TerrainCell &c) {
          float dx = sycl::fmax(sycl::fmax(ax - c.x, c.x - ax - cc), 0.f), dz = sycl::fmax(sycl::fmax(az - c.z, c.z - az - cc), 0.f);
          return sycl::fmax(sycl::sqrt(dx * dx + dz * dz) - objectReach(c.type, c.size), 0.f);
        };
        float G = cap;
        for (int b = -kEmptySearch; b <= kEmptySearch; ++b)
          for (int a = -kEmptySearch; a <= kEmptySearch; ++a) {
            int x = ci + a, y = cj + b;
            if ((a == 0 && b == 0) || x < 0 || y < 0 || x >= on || y >= on) continue;
            const TerrainCell c = cells[y * on + x];
            if (c.type != kObjNone) G = sycl::fmin(G, gap(c));
          }
        float T = -1e30f, F = cap;
        for (int b = -kEmptySearch; b <= kEmptySearch; ++b)
          for (int a = -kEmptySearch; a <= kEmptySearch; ++a) {
            int x = ci + a, y = cj + b;
            if ((a == 0 && b == 0) || x < 0 || y < 0 || x >= on || y >= on) continue;
            const TerrainCell c = cells[y * on + x];
            if (c.type == kObjNone) continue;
            float g = gap(c);
            if (g < G + X) T = sycl::fmax(T, c.top); else F = sycl::fmin(F, g);
          }
        cl[size_t(tj) * cr + ti] = sycl::float4{G, T, F, cells[cj * on + ci].emptyR};
      });
    }
    // 7. steepest slope per 16 m tile (forward differences per axis, so it also
    //    bounds the bilinear interpolation between samples), then 3x3 dilation
    //    (and the same per 4 m tile)
    {
      float *raw0 = rawS0_, *dil0 = slope0_;
      q.parallel_for(sycl::range<2>(n0, n0), [=](sycl::id<2> id) {
        int tj = int(id[0]), ti = int(id[1]);
        int s0 = int(ti * tf / cell), s1 = sycl::min(int((ti + 1) * tf / cell) + 1, res - 2);
        int u0 = int(tj * tf / cell), u1 = sycl::min(int((tj + 1) * tf / cell) + 1, res - 2);
        float g2 = 0.f;  // per bilinear cell: |grad| <= |(max x edge, max z edge)|
        for (int j = u0; j <= u1; ++j)
          for (int i = s0; i <= s1; ++i) {
            const float *c = h + size_t(j) * res + i;
            float gx = sycl::fmax(sycl::fabs(c[1] - c[0]), sycl::fabs(c[res + 1] - c[res]));
            float gz = sycl::fmax(sycl::fabs(c[res] - c[0]), sycl::fabs(c[res + 1] - c[1]));
            g2 = sycl::fmax(g2, gx * gx + gz * gz);
          }
        raw0[size_t(tj) * n0 + ti] = sycl::sqrt(g2) / cell;
      });
      q.parallel_for(sycl::range<2>(n0, n0), [=](sycl::id<2> id) {
        int tj = int(id[0]), ti = int(id[1]);
        float m = 0.f;
        for (int b = -1; b <= 1; ++b)
          for (int a = -1; a <= 1; ++a)
            m = sycl::fmax(m, raw0[size_t(sycl::clamp(tj + b, 0, n0 - 1)) * n0 + sycl::clamp(ti + a, 0, n0 - 1)]);
        dil0[size_t(tj) * n0 + ti] = m;
      });
    }
    {
      float *raw = rawS_, *dil = slope1_;
      int nt = n1; float tsz = t1;
      q.parallel_for(sycl::range<2>(nt, nt), [=](sycl::id<2> id) {
        int tj = int(id[0]), ti = int(id[1]);
        int s0 = int(ti * tsz / cell), s1 = sycl::min(int((ti + 1) * tsz / cell) + 1, res - 2);
        int u0 = int(tj * tsz / cell), u1 = sycl::min(int((tj + 1) * tsz / cell) + 1, res - 2);
        float g2 = 0.f;  // per bilinear cell: |grad| <= |(max x edge, max z edge)|
        for (int j = u0; j <= u1; ++j)
          for (int i = s0; i <= s1; ++i) {
            const float *c = h + size_t(j) * res + i;
            float gx = sycl::fmax(sycl::fabs(c[1] - c[0]), sycl::fabs(c[res + 1] - c[res]));
            float gz = sycl::fmax(sycl::fabs(c[res] - c[0]), sycl::fabs(c[res + 1] - c[1]));
            g2 = sycl::fmax(g2, gx * gx + gz * gz);
          }
        raw[tj * nt + ti] = sycl::sqrt(g2) / cell;
      });
      q.parallel_for(sycl::range<2>(nt, nt), [=](sycl::id<2> id) {
        int tj = int(id[0]), ti = int(id[1]);
        float m = 0.f;
        for (int b = -1; b <= 1; ++b)
          for (int a = -1; a <= 1; ++a)
            m = sycl::fmax(m, raw[sycl::clamp(tj + b, 0, nt - 1) * nt + sycl::clamp(ti + a, 0, nt - 1)]);
        dil[tj * nt + ti] = m;
      });
      // 9x9 dilation (steps up to 4 tiles)
      float *dil4 = slope4_;
      q.parallel_for(sycl::range<2>(nt, nt), [=](sycl::id<2> id) {
        int tj = int(id[0]), ti = int(id[1]);
        float m = 0.f;
        for (int b = -4; b <= 4; ++b)
          for (int a = -4; a <= 4; ++a)
            m = sycl::fmax(m, raw[sycl::clamp(tj + b, 0, nt - 1) * nt + sycl::clamp(ti + a, 0, nt - 1)]);
        dil4[tj * nt + ti] = m;
      });
      // 128 m tiles: the steepest 16 m tile inside, then 3x3 dilation
      float *raw2 = rawS2_, *dil2 = slope2_;
      const int per = int(t2 / t1), m1 = n1;
      q.parallel_for(sycl::range<2>(n2, n2), [=](sycl::id<2> id) {
        int tj = int(id[0]), ti = int(id[1]);
        float m = 0.f;
        for (int b = tj * per; b < sycl::min((tj + 1) * per, m1); ++b)
          for (int a = ti * per; a < sycl::min((ti + 1) * per, m1); ++a) m = sycl::fmax(m, raw[b * m1 + a]);
        raw2[tj * n2 + ti] = m;
      });
      q.parallel_for(sycl::range<2>(n2, n2), [=](sycl::id<2> id) {
        int tj = int(id[0]), ti = int(id[1]);
        float m = 0.f;
        for (int b = -1; b <= 1; ++b)
          for (int a = -1; a <= 1; ++a)
            m = sycl::fmax(m, raw2[sycl::clamp(tj + b, 0, n2 - 1) * n2 + sycl::clamp(ti + a, 0, n2 - 1)]);
        dil2[tj * n2 + ti] = m;
      });
      // pack the four levels per 4 m tile as step factors (half: 0.95 leaves room for its rounding)
      auto *K = slopeK_; auto *KG = slopeG_; const float *s0p = slope0_, *s1p = slope1_, *s4p = slope4_, *s2p = slope2_;
      const int per1 = int(t1 / tf), per2 = int(t2 / tf);
      q.parallel_for(sycl::range<2>(n0, n0), [=](sycl::id<2> id) {
        int tj = int(id[0]), ti = int(id[1]);
        int a1 = sycl::min(tj / per1, n1 - 1) * n1 + sycl::min(ti / per1, n1 - 1), a2 = sycl::min(tj / per2, n2 - 1) * n2 + sycl::min(ti / per2, n2 - 1);
        auto k = [](float G) { return sycl::half(0.95f * sycl::rsqrt(1.f + G * G)); };
        K[size_t(tj) * n0 + ti] = sycl::vec<sycl::half, 4>{k(s0p[size_t(tj) * n0 + ti]), k(s1p[a1]), k(s4p[a1]), k(s2p[a2])};
        KG[size_t(tj) * n0 + ti] = sycl::float4{s0p[size_t(tj) * n0 + ti], s1p[a1], s4p[a1], s2p[a2]};
      });
    }
    q.wait();
    sycl::free(clearDev, q); sycl::free(padDev, q);
    hostH.resize(n);
    q.memcpy(hostH.data(), h_, sizeof(float) * n).wait();
    std::vector<float> m2(n2 * n2);
    q.memcpy(m2.data(), max2_, sizeof(float) * m2.size()).wait();
    float top = -1e30f;
    for (float v : m2) top = std::max(top, v);
    std::vector<TerrainCell> &hc = hostCells;
    hc.resize(size_t(on) * on);
    q.memcpy(hc.data(), cells_, sizeof(TerrainCell) * hc.size()).wait();
    on_ = on; ocell_ = ocell; water_ = water;
    int nObj[6] = {};
    for (auto &c : hc) nObj[c.type]++;
    if (getenv("PVC_LIST_OBJ"))  // test views: objects near the start
      for (auto &c : hc)
        if (c.type != kObjNone && c.x * c.x + c.z * c.z < 40.f * 40.f)
          printf("obj type %d at %.1f %.1f %.1f size %.2f\n", c.type, c.x, c.y, c.z, c.size);
    view = TerrainView{h_, g_, max1_, max2_, cells_, x0, z0, cell, res, t1, t2, n1, n2, ocell, on, top, water, floorY, 0.f,
                       er_.wear, er_.res, er_.cell, path_, P, pc, clear_, slopeK_, n0, tf};
    crown_ = sycl::malloc_device<sycl::half>(kCrownTotal, q);
    crownShade_ = sycl::malloc_device<sycl::half2>(kCrownTotal, q);
    const float crownMs = bakeCrowns(q, crown_, crownShade_);
    view.crown = crown_; view.crownShade = crownShade_; view.slopeG = slopeG_;
    if (getenv("PVC_CROWN_CHECK")) {  // test aid: the steepest slope of the baked distances along each axis, near the surface
      std::vector<sycl::half> g(kCrownTotal);
      q.memcpy(g.data(), crown_, sizeof(sycl::half) * kCrownTotal).wait();
      for (int t = 0; t < 2; ++t) {
        const int nx = kCrownN[t][0], ny = kCrownN[t][1], nz = kCrownN[t][2];
        const float hx = (kCrownHi[t][0] - kCrownLo[t][0]) / (nx - 1), hy = (kCrownHi[t][1] - kCrownLo[t][1]) / (ny - 1), hz = (kCrownHi[t][2] - kCrownLo[t][2]) / (nz - 1);
        float worst = 0.f; double sum = 0.0; long cnt = 0;
        for (int v = 0; v < kCrownVariants; ++v) {
          const sycl::half *b = g.data() + crownOffset(t, v);
          for (int z = 0; z + 1 < nz; ++z) for (int y = 0; y + 1 < ny; ++y) for (int x = 0; x + 1 < nx; ++x) {
            const size_t i = (size_t(z) * ny + y) * nx + x;
            const float d0 = float(b[i]);
            if (std::fabs(d0) > 0.5f) continue;
            const float gx = (float(b[i + 1]) - d0) / hx, gy = (float(b[i + nx]) - d0) / hy, gz = (float(b[i + size_t(nx) * ny]) - d0) / hz;
            const float gl = std::sqrt(gx * gx + gy * gy + gz * gz);
            worst = std::max({worst, std::fabs(gx), std::fabs(gy), std::fabs(gz)}); sum += gl; ++cnt;
          }
        }
        printf("Crown check: type %d, near the surface: mean gradient %.2f, steepest along an axis %.2f\n", t, sum / std::max(cnt, 1L), worst);
      }
    }
    printf("Crowns: %d oak and %d birch variants, %.1f MB, baked in %.0f ms\n", kCrownVariants, kCrownVariants,
           kCrownTotal * (sizeof(sycl::half) + sizeof(sycl::half2)) / 1048576.0, crownMs);
    if (er_.delta) {  // a few numbers to tune the erosion by
      std::vector<float> dl(size_t(er_.res) * er_.res);
      q.memcpy(dl.data(), er_.delta, sizeof(float) * dl.size()).wait();
      float mn = 0.f, mx = 0.f; double moved = 0.0;
      for (float d : dl) { mn = std::min(mn, d); mx = std::max(mx, d); moved += std::fabs(d); }
      printf("Erosion: %d drops on %d^2 (%.1f m cells) in %.0f ms; carved up to %.1f m, deposited up to %.1f m, mean change %.2f m\n",
             EP.drops, er_.res, er_.cell, erodeMs, -mn, mx, moved / dl.size());
    }
    res_ = res; cell_ = cell; x0_ = x0; z0_ = z0;
    printf("Terrain: %dx%d samples (%.0f m island), %d pines, %d oaks, %d birches, %d bushes, %d rocks, highest point %.0f m, baked in %.0f ms\n",
           res, res, res * cell, nObj[1], nObj[2], nObj[4], nObj[5], nObj[3], top,
           std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count());
  }
  ~Terrain() {
    q_.wait();
    for (void *p : {(void *)h_, (void *)g_, (void *)raw1_, (void *)max1_, (void *)raw2_, (void *)max2_, (void *)rawS_, (void *)slope1_, (void *)rawS2_, (void *)slope2_, (void *)slope4_, (void *)slope0_, (void *)rawS0_, (void *)slopeK_, (void *)slopeG_, (void *)cells_, (void *)clear_, (void *)crown_, (void *)crownShade_}) if (p) sycl::free(p, q_);
    if (er_.delta) sycl::free(er_.delta, q_);
    if (er_.wear) sycl::free(er_.wear, q_);
    if (path_) sycl::free(path_, q_);
  }
  // bilinear height, same as the GPU's terrainH
  float heightAt(float x, float z) const {
    float fx = std::clamp((x - x0_) / cell_, 0.f, res_ - 1.001f), fz = std::clamp((z - z0_) / cell_, 0.f, res_ - 1.001f);
    int i = int(fx), j = int(fz);
    float u = fx - i, v = fz - j;
    const float *r0 = hostH.data() + size_t(j) * res_ + i;
    return (r0[0] * (1 - u) + r0[1] * u) * (1 - v) + (r0[res_] * (1 - u) + r0[res_ + 1] * u) * v;
  }
  // Room for something of radius r lying at (x, z): dry land (no deeper than a
  // puddle's edge), fairly flat, and clear of every tree and rock's footprint.
  float originX() const { return x0_; }
  float originZ() const { return z0_; }
  float extent() const { return float(res_ - 1) * cell_; }
  float waterLevel() const { return water_; }
  // maxStep: how much higher or lower the ground may be just around it (0.35: nearly flat)
  bool clearSpot(float x, float z, float r, float maxStep = 0.35f) const {
    float h = heightAt(x, z);
    if (h < water_ + 0.4f) return false;
    for (int k = 0; k < 4; ++k) {  // flat: the ground within r + 0.5 m varies by less than maxStep
      float a = 1.5708f * k, e = r + 0.5f;
      if (std::fabs(heightAt(x + e * std::cos(a), z + e * std::sin(a)) - h) > maxStep) return false;
    }
    int ci = int(std::floor((x - x0_) / ocell_)), cj = int(std::floor((z - z0_) / ocell_));
    for (int b = -1; b <= 1; ++b)
      for (int a = -1; a <= 1; ++a) {
        int i = ci + a, j = cj + b;
        if (i < 0 || j < 0 || i >= on_ || j >= on_) continue;
        const TerrainCell &c = hostCells[size_t(j) * on_ + i];
        if (c.type == kObjNone) continue;
        float dx = x - c.x, dz = z - c.z, reach = objectReach(c.type, c.size) + r + 0.3f;
        if (dx * dx + dz * dz < reach * reach) return false;
      }
    return true;
  }

  // Room to walk at (x, z) for a body of radius r: clear of trunks, rocks and bushes
  // (under the crowns is fine). For the animals (creatures.hpp).
  bool trunkClear(float x, float z, float r) const {
    const int ci = int(std::floor((x - x0_) / ocell_)), cj = int(std::floor((z - z0_) / ocell_));
    for (int b = -1; b <= 1; ++b)
      for (int a = -1; a <= 1; ++a) {
        const int i = ci + a, j = cj + b;
        if (i < 0 || j < 0 || i >= on_ || j >= on_) continue;
        const TerrainCell &c = hostCells[size_t(j) * on_ + i];
        if (c.type == kObjNone) continue;
        const float body = c.type == kObjPine ? 0.25f * c.size : c.type == kObjOak ? 0.45f * c.size : c.type == kObjBirch ? 0.42f * c.size
                         : objectReach(c.type, c.size);
        const float dx = x - c.x, dz = z - c.z, reach = body + r;
        if (dx * dx + dz * dz < reach * reach) return false;
      }
    return true;
  }
  // How many trees (pines, oaks, birches) stand within R of (x, z).
  int treesNear(float x, float z, float R) const {
    const int ci = int(std::floor((x - x0_) / ocell_)), cj = int(std::floor((z - z0_) / ocell_)), k = int(std::ceil(R / ocell_));
    int n = 0;
    for (int j = std::max(cj - k, 0); j <= std::min(cj + k, on_ - 1); ++j)
      for (int i = std::max(ci - k, 0); i <= std::min(ci + k, on_ - 1); ++i) {
        const TerrainCell &c = hostCells[size_t(j) * on_ + i];
        if (c.type != kObjPine && c.type != kObjOak && c.type != kObjBirch) continue;
        const float dx = x - c.x, dz = z - c.z;
        n += dx * dx + dz * dz < R * R;
      }
    return n;
  }

 private:
  sycl::queue &q_;
  float *h_, *raw1_, *max1_, *raw2_, *max2_, *rawS_, *slope1_, *rawS2_, *slope2_, *slope4_, *slope0_, *rawS0_;
  sycl::vec<sycl::half, 4> *slopeK_;
  sycl::float4 *slopeG_ = nullptr;
  sycl::half2 *g_;
  TerrainCell *cells_;
  sycl::float4 *clear_;
  ErosionResult er_;
  sycl::half *path_ = nullptr;
  sycl::half *crown_ = nullptr;
  sycl::half2 *crownShade_ = nullptr;
  int res_; float cell_, x0_, z0_;
  int on_ = 0; float ocell_ = 8.f, water_ = 0.f;
};
