// Broadleaf tree crowns (oaks, birches), baked once into small 3D distance grids.
//
// A crown evaluated analytically (clusters, smooth unions, sine bumps) cost about 3 ms
// of a 1080p frame among trees, all of it per march step: a grid lookup costs the same
// however detailed the crown is. Each type has kCrownVariants crowns, built on the host
// from lobes covered with leaf clumps (crownShape), sampled on the GPU (bakeCrowns) and
// looked up by objectSDF (crownDist): a tree picks a variant by its hash, turned by its
// yaw and mirrored by a hash bit, scaled by its size.
// A second grid (crownShade) holds, per voxel, how far out of the crown's inner mass the
// point is (0: deep in a crevice, 1: the tip of an outer clump) and the nearest clump's
// tint, for objectAlbedo.
// Included by terrain.hpp after its hash helpers.
#pragma once
#include <vector>

constexpr int kCrownVariants = 8;           // per type
constexpr float kCrownMargin = 0.12f;       // the crown stays this far inside its box (tree sizes)
constexpr float kCrownLip = 0.92f;         // distance scale: the bake caps the slope at 1 along the axes; trilinear lookups bend it a little
// grid box per type (0 oak, 1 birch), in tree sizes in the tree's own frame (base at 0)
constexpr float kCrownLo[2][3] = {{-2.6f, 2.0f, -2.6f}, {-2.15f, 2.3f, -2.15f}};
constexpr float kCrownHi[2][3] = {{2.6f, 6.45f, 2.6f}, {2.55f, 8.8f, 2.15f}};
constexpr int kCrownN[2][3] = {{64, 56, 64}, {48, 66, 44}};
constexpr size_t crownVoxels(int t) { return size_t(kCrownN[t][0]) * kCrownN[t][1] * kCrownN[t][2]; }
constexpr size_t crownOffset(int t, int v) { return (t == 0 ? 0 : kCrownVariants * crownVoxels(0)) + size_t(v) * crownVoxels(t); }
constexpr size_t kCrownTotal = kCrownVariants * (crownVoxels(0) + crownVoxels(1));

// Trilinear lookup position: the voxel (ix, iy, iz) and the fractions, for p in tree sizes.
// Returns the distance to the box (> 0: outside; then nothing else is set).
static inline float crownCell(int t, V3 p, int &ix, int &iy, int &iz, float &fx, float &fy, float &fz) {
  const float lx = kCrownLo[t][0], ly = kCrownLo[t][1], lz = kCrownLo[t][2];
  const float hx = kCrownHi[t][0], hy = kCrownHi[t][1], hz = kCrownHi[t][2];
  const float ox = sycl::fmax(lx - p.x, p.x - hx), oy = sycl::fmax(ly - p.y, p.y - hy), oz = sycl::fmax(lz - p.z, p.z - hz);
  const float ax = sycl::fmax(ox, 0.f), ay = sycl::fmax(oy, 0.f), az = sycl::fmax(oz, 0.f);
  const float out = sycl::sqrt(ax * ax + ay * ay + az * az);
  if (out > 0.f) return out;
  const int nx = kCrownN[t][0], ny = kCrownN[t][1], nz = kCrownN[t][2];
  const float gx = sycl::fmin((p.x - lx) * ((nx - 1) / (hx - lx)), nx - 1.001f);
  const float gy = sycl::fmin((p.y - ly) * ((ny - 1) / (hy - ly)), ny - 1.001f);
  const float gz = sycl::fmin((p.z - lz) * ((nz - 1) / (hz - lz)), nz - 1.001f);
  ix = int(gx); iy = int(gy); iz = int(gz);
  fx = gx - ix; fy = gy - iy; fz = gz - iz;
  return 0.f;
}
// Distance (tree sizes) to crown variant v of type t at p (tree sizes, the tree's frame).
// Outside the box: the distance to it plus the margin is a bound, but on the box's faces that's
// only 0.11 tree sizes, below the hit tolerance of distant rays (up to 0.3 m), which then
// stopped on the faces: specks outlining the box round far trees, plainest against a bright
// sunrise. So outside it's also the grid at the nearest point on the box less the way there
// (the distance is 1-Lipschitz): the crown's real clearance there, and the larger is used.
static inline float crownDist(const sycl::half *g, int t, int v, V3 p) {
  int ix = 0, iy = 0, iz = 0; float fx = 0.f, fy = 0.f, fz = 0.f;
  // How far out along each axis: fmax(lo - p, p - hi, 0) is exactly 0 inside. (Not p - clamp(p):
  // p is computed (crownPoint's multiply) and under -ffast-math the compiler fused that
  // subtraction into an FMA, leaving a residual of about 1e-8 inside the box, so every point
  // counted as outside and the crowns vanished.)
  const float ax = sycl::fmax(sycl::fmax(kCrownLo[t][0] - p.x, p.x - kCrownHi[t][0]), 0.f);
  const float ay = sycl::fmax(sycl::fmax(kCrownLo[t][1] - p.y, p.y - kCrownHi[t][1]), 0.f);
  const float az = sycl::fmax(sycl::fmax(kCrownLo[t][2] - p.z, p.z - kCrownHi[t][2]), 0.f);
  const float o2 = ax * ax + ay * ay + az * az;
  if (o2 > 0.16f) return sycl::sqrt(o2) + 0.9f * kCrownMargin;  // (over 0.4 out: the plain bound clears the tolerance)
  const V3 pc{sycl::clamp(p.x, kCrownLo[t][0], kCrownHi[t][0]), sycl::clamp(p.y, kCrownLo[t][1], kCrownHi[t][1]), sycl::clamp(p.z, kCrownLo[t][2], kCrownHi[t][2])};
  crownCell(t, pc, ix, iy, iz, fx, fy, fz);
  const int nx = kCrownN[t][0], ny = kCrownN[t][1];
  const sycl::half *b = g + crownOffset(t, v) + (size_t(iz) * ny + iy) * nx + ix;
  const size_t sy = size_t(nx), sz = size_t(nx) * ny;
  const float c00 = tmix(float(b[0]), float(b[1]), fx), c10 = tmix(float(b[sy]), float(b[sy + 1]), fx);
  const float c01 = tmix(float(b[sz]), float(b[sz + 1]), fx), c11 = tmix(float(b[sz + sy]), float(b[sz + sy + 1]), fx);
  const float in = kCrownLip * tmix(tmix(c00, c10, fy), tmix(c01, c11, fy), fz);
  if (!(o2 > 0.f)) return in;
  const float out = sycl::sqrt(o2);
  return sycl::fmax(out + 0.9f * kCrownMargin, in - out);  // (the crown is at least kCrownMargin inside the box)
}
// Shade at p: x = 0 (crevice) .. 1 (outer tip), y = the clump's tint 0..1.
static inline sycl::float2 crownShade(const sycl::half2 *g, int t, int v, V3 p) {
  int ix, iy, iz; float fx, fy, fz;
  if (crownCell(t, p, ix, iy, iz, fx, fy, fz) > 0.f) return {1.f, 0.5f};
  const int nx = kCrownN[t][0], ny = kCrownN[t][1];
  const sycl::half2 *b = g + crownOffset(t, v) + (size_t(iz) * ny + iy) * nx + ix;
  const size_t sy = size_t(nx), sz = size_t(nx) * ny;
  auto f = [](sycl::half2 h) { return sycl::float2{float(h.x()), float(h.y())}; };
  auto l = [](sycl::float2 a, sycl::float2 c, float u) { return a + (c - a) * u; };
  return l(l(l(f(b[0]), f(b[1]), fx), l(f(b[sy]), f(b[sy + 1]), fx), fy), l(l(f(b[sz]), f(b[sz + 1]), fx), l(f(b[sz + sy]), f(b[sz + sy + 1]), fx), fy), fz);
}

// ---- building the crowns (host) ----------------------------------------------------
// A ball: a lobe of the crown's mass (stretched upward by `stretch` for birches) or a leaf clump on it.
struct CrownBall { float x, y, z, r, tint; };
struct CrownShape { std::vector<CrownBall> lobes, clumps; float stretch, inner; };

static inline float crownSmin(float a, float b, float k) {
  const float h = std::max(k - std::fabs(a - b), 0.f) / k;
  return std::min(a, b) - h * h * k * 0.25f;
}
// The crown's inner mass: a smooth union of its lobes (lower bound of the distance).
static inline float crownEnvelope(const CrownShape &cs, float x, float y, float z) {
  float d = 1e30f;
  for (const CrownBall &b : cs.lobes) {
    const float dx = x - b.x, dy = (y - b.y) * cs.stretch, dz = z - b.z;
    d = crownSmin(d, (std::sqrt(dx * dx + dy * dy + dz * dz) - b.r) * cs.stretch, 0.4f);
  }
  return d;
}
// Variant v of type t (0 oak, 1 birch). Oaks: a broad dome of 6-8 lobes round a core and
// one on top; birches: a tall, narrow, leaning column of small lobes. Clumps sit on the
// lobes' surfaces where no other lobe covers them, so the outside is all clumps with
// dips between them; a few are left out (gaps), more on birches.
static inline CrownShape crownShape(int t, int v) {
  CrownShape cs;
  uint32_t r = thash(uint32_t(t * 1000 + v) * 0x9e3779b9u + 17u);
  auto rnd = [&]() { r = thash(r + 0x632be5abu); return hashUnit(r); };
  if (t == 0) {
    cs.stretch = 1.f; cs.inner = 0.18f;
    cs.lobes.push_back({0.f, 4.45f, 0.f, 1.25f, 0.f});
    const int L = 6 + v % 3;
    const float a0 = 6.2831853f * rnd();
    for (int k = 0; k < L; ++k) {
      const float a = a0 + 6.2831853f * (k + 0.35f * rnd()) / L, rho = 0.75f + 0.35f * rnd();
      cs.lobes.push_back({rho * std::cos(a), 3.8f + 1.f * rnd(), rho * std::sin(a), 0.7f + 0.25f * rnd(), 0.f});
    }
    cs.lobes.push_back({0.3f * (rnd() - 0.5f), 5.f, 0.3f * (rnd() - 0.5f), 0.8f, 0.f});
  } else {
    cs.stretch = 0.75f; cs.inner = 0.2f;
    const int L = 6 + v % 2;
    for (int k = 0; k < L; ++k) {
      const float y = 3.9f + 3.2f * k / (L - 1) + 0.15f * (rnd() - 0.5f), a = 6.2831853f * rnd(), rho = 0.2f + 0.35f * rnd();
      cs.lobes.push_back({0.25f * y / 7.f + rho * std::cos(a), y, rho * std::sin(a), 0.6f + 0.25f * rnd() - 0.04f * k, 0.f});
    }
  }
  const float cr0 = t == 0 ? 0.24f : 0.17f, crR = t == 0 ? 0.12f : 0.1f, skip = t == 0 ? 0.06f : 0.18f;
  for (const CrownBall &L : cs.lobes) {
    const int M = int(std::round((t == 0 ? 28.f : 30.f) * (L.r / 0.8f) * (L.r / 0.8f)));
    for (int k = 0; k < M; ++k) {  // a jittered Fibonacci sphere
      const float u = (k + 0.5f) / M, y = 1.f - 2.f * u, rr = std::sqrt(std::max(1.f - y * y, 0.f));
      const float a = 2.3999632f * k + 0.6f * rnd();
      const float dx = rr * std::cos(a), dz = rr * std::sin(a);
      const float x = L.x + dx * L.r * 0.9f, py = L.y + y * L.r * 0.9f / cs.stretch, z = L.z + dz * L.r * 0.9f;
      float cr = cr0 + crR * rnd();
      if (y < -0.5f) cr *= 0.8f;                         // a flatter underside
      if (crownEnvelope(cs, x, py, z) < -0.12f) continue;  // buried under another lobe
      if (rnd() < skip) continue;                         // a gap
      // inside the box, with the margin and room for the wind's sway (objectSDF)
      if (x - cr < kCrownLo[t][0] + kCrownMargin || x + cr > kCrownHi[t][0] - kCrownMargin ||
          py - cr < kCrownLo[t][1] + kCrownMargin || py + cr > kCrownHi[t][1] - kCrownMargin ||
          z - cr < kCrownLo[t][2] + kCrownMargin || z + cr > kCrownHi[t][2] - kCrownMargin) continue;
      cs.clumps.push_back({x, py, z, cr, rnd()});
    }
  }
  return cs;
}

// 3D value noise in -1..1 (smooth, about unit features), for the leaves' small bumps.
static inline float crownNoise(V3 p) {
  const float fx = sycl::floor(p.x), fy = sycl::floor(p.y), fz = sycl::floor(p.z);
  const int ix = int(fx), iy = int(fy), iz = int(fz);
  float ux = p.x - fx, uy = p.y - fy, uz = p.z - fz;
  ux = ux * ux * (3.f - 2.f * ux); uy = uy * uy * (3.f - 2.f * uy); uz = uz * uz * (3.f - 2.f * uz);
  auto h = [&](int a, int b, int c) { return hashUnit(thash(uint32_t(ix + a) * 0x8da6b343u ^ thash(uint32_t(iy + b) * 0xd8163841u ^ uint32_t(iz + c) * 0xcb1ab31fu))) * 2.f - 1.f; };
  return tmix(tmix(tmix(h(0, 0, 0), h(1, 0, 0), ux), tmix(h(0, 1, 0), h(1, 1, 0), ux), uy),
              tmix(tmix(h(0, 0, 1), h(1, 0, 1), ux), tmix(h(0, 1, 1), h(1, 1, 1), ux), uy), uz);
}
// Bake every variant of both types into dist (kCrownTotal halfs) and shade (kCrownTotal half2s).
// Returns the milliseconds taken.
static inline float bakeCrowns(sycl::queue &q, sycl::half *dist, sycl::half2 *shade) {
  auto t0 = std::chrono::steady_clock::now();
  std::vector<CrownBall> balls;       // per variant: its lobes, then its clumps
  std::vector<sycl::int4> ranges;     // per variant: lobes begin, clumps begin, end, type
  std::vector<float> geo;             // per variant: stretch, inner
  for (int t = 0; t < 2; ++t)
    for (int v = 0; v < kCrownVariants; ++v) {
      const CrownShape cs = crownShape(t, v);
      const int b0 = int(balls.size());
      balls.insert(balls.end(), cs.lobes.begin(), cs.lobes.end());
      const int b1 = int(balls.size());
      balls.insert(balls.end(), cs.clumps.begin(), cs.clumps.end());
      ranges.push_back({b0, b1, int(balls.size()), t});
      geo.push_back(cs.stretch); geo.push_back(cs.inner);
    }
  CrownBall *bd = sycl::malloc_device<CrownBall>(balls.size(), q);
  sycl::int4 *rd = sycl::malloc_device<sycl::int4>(ranges.size(), q);
  float *gd = sycl::malloc_device<float>(geo.size(), q);
  q.memcpy(bd, balls.data(), sizeof(CrownBall) * balls.size());
  q.memcpy(rd, ranges.data(), sizeof(sycl::int4) * ranges.size());
  q.memcpy(gd, geo.data(), sizeof(float) * geo.size()).wait();
  q.parallel_for(sycl::range<1>(kCrownTotal), [=](sycl::id<1> id) {
     const size_t i = id[0];
     const int t = i < kCrownVariants * crownVoxels(0) ? 0 : 1;
     const size_t local = i - crownOffset(t, 0);
     const int v = int(local / crownVoxels(t));
     const size_t k = local % crownVoxels(t);
     const int nx = kCrownN[t][0], ny = kCrownN[t][1], nz = kCrownN[t][2];
     const int ix = int(k % nx), iy = int(k / nx % ny), iz = int(k / (size_t(nx) * ny));
     const V3 p{kCrownLo[t][0] + (kCrownHi[t][0] - kCrownLo[t][0]) * ix / (nx - 1), kCrownLo[t][1] + (kCrownHi[t][1] - kCrownLo[t][1]) * iy / (ny - 1),
                kCrownLo[t][2] + (kCrownHi[t][2] - kCrownLo[t][2]) * iz / (nz - 1)};
     const sycl::int4 rg = rd[t * kCrownVariants + v];
     const float st = gd[2 * (t * kCrownVariants + v)], inner = gd[2 * (t * kCrownVariants + v) + 1];
     auto smin = [](float a, float b, float kk) { const float h = sycl::fmax(kk - sycl::fabs(a - b), 0.f) / kk; return sycl::fmin(a, b) - h * h * kk * 0.25f; };
     float env = 1e30f;
     for (int b = rg.x(); b < rg.y(); ++b) {
       const CrownBall L = bd[b];
       env = smin(env, (len(V3{p.x - L.x, (p.y - L.y) * st, p.z - L.z}) - L.r) * st, 0.4f);
     }
     float cl = 1e30f, best = 1e30f, tint = 0.5f;
     for (int b = rg.y(); b < rg.z(); ++b) {
       const CrownBall C = bd[b];
       const float d = len(p - V3{C.x, C.y, C.z}) - C.r;
       if (d < best) { best = d; tint = C.tint; }
       cl = smin(cl, d, 0.16f);
     }
     // the leaves: clumps over an inner mass, with small bumps on them
     const float bumps = 0.05f * crownNoise(p * 2.5f) + 0.02f * crownNoise(p * 6.f + V3{3.1f, 1.7f, 5.3f});
     const float d = sycl::fmin(cl, env + inner) + bumps;
     dist[i] = sycl::half(d);
     shade[i] = sycl::half2(sycl::half(sycl::clamp((env + inner + 0.05f) / (inner + 0.35f), 0.f, 1.f)), sycl::half(tint));
   }).wait();
  // The bumps make the field steeper than 1 in places (up to 1.45 along an axis). Lowering
  // each value to at most a neighbor's plus the spacing caps the slope at 1 and keeps it a
  // lower bound (values only go down), so the march can use nearly full steps (kCrownLip).
  sycl::half *tmp = sycl::malloc_device<sycl::half>(kCrownTotal, q);
  for (int pass = 0; pass < 24; ++pass) {
    const sycl::half *src = pass & 1 ? tmp : dist;
    sycl::half *dst = pass & 1 ? dist : tmp;
    q.parallel_for(sycl::range<1>(kCrownTotal), [=](sycl::id<1> id) {
       const size_t i = id[0];
       const int t = i < kCrownVariants * crownVoxels(0) ? 0 : 1;
       const size_t k = (i - crownOffset(t, 0)) % crownVoxels(t);
       const int nx = kCrownN[t][0], ny = kCrownN[t][1], nz = kCrownN[t][2];
       const int ix = int(k % nx), iy = int(k / nx % ny), iz = int(k / (size_t(nx) * ny));
       const float hx = (kCrownHi[t][0] - kCrownLo[t][0]) / (nx - 1), hy = (kCrownHi[t][1] - kCrownLo[t][1]) / (ny - 1), hz = (kCrownHi[t][2] - kCrownLo[t][2]) / (nz - 1);
       const size_t sy = size_t(nx), sz = size_t(nx) * ny;
       float d = float(src[i]);
       if (ix > 0) d = sycl::fmin(d, float(src[i - 1]) + hx);
       if (ix + 1 < nx) d = sycl::fmin(d, float(src[i + 1]) + hx);
       if (iy > 0) d = sycl::fmin(d, float(src[i - sy]) + hy);
       if (iy + 1 < ny) d = sycl::fmin(d, float(src[i + sy]) + hy);
       if (iz > 0) d = sycl::fmin(d, float(src[i - sz]) + hz);
       if (iz + 1 < nz) d = sycl::fmin(d, float(src[i + sz]) + hz);
       dst[i] = sycl::half(d);
     });
  }
  q.wait();  // (an even number of passes: the result is back in dist)
  sycl::free(tmp, q);
  sycl::free(bd, q); sycl::free(rd, q); sycl::free(gd, q);
  return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
}
