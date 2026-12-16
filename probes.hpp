// Light probes: a cache of the light bouncing around the scene (experiment, PVC_GI=probe0/probe1).
//
// The path tracer normally follows every path for up to 3 bounces, each with its own march
// and shadow ray. Here a diffuse bounce can stop and take the light it would have gathered
// from a grid of probes instead: each probe stores the light arriving from every direction
// (L1 spherical harmonics, RGB) and how far it sees in 16 directions (mean and mean square
// distance) so a point behind a wall doesn't take light from a
// probe on the other side of it (a Chebyshev test, as in DDGI, Majercik et al. 2019).
//
// Probes sit on fixed world lattices (three levels: 1, 4 and 16 m apart, 48 across each) that
// scroll with the camera; storage wraps around (toroidal), so a probe keeps its light while
// the camera moves and only the probes that newly come into range start from nothing. Each
// frame a slice of the probes in use (near a surface, not inside one) traces a few rays
// through the same kernels as the camera's paths (wavefront.hpp traceProbes): what those rays
// hit is shaded with direct light (sun, lamps, sky) plus the probes' own light where they
// land, so light keeps bouncing from frame to frame. The results blend in over ~20 updates.
#pragma once
#include "scene.hpp"
#include <cmath>
#include <cstdio>

constexpr int kProbeLevels = 3;
constexpr int kProbeRays = 16;     // rays per probe per update
constexpr int kProbeSH = 12;       // floats per probe: RGB x (L0, L1 y, L1 z, L1 x)
constexpr int kProbeDirs = 16;     // depth directions per probe (a spherical Fibonacci set)
constexpr int kProbeDepth = 2 * kProbeDirs;  // floats per probe: per direction (mean, mean of squares)
// Depth direction k, and a narrow lobe round it (cos^8: half weight at 25 degrees; neighbours
// are about 50 degrees apart). Six axis-aligned bins were too wide: a probe outside a wall
// averaged in rays running along it for meters, so it "saw" into the room and lit it.
static inline V3 probeDir(int k) {
  const float z = 1.f - (2.f * k + 1.f) / kProbeDirs, r = sycl::sqrt(sycl::fmax(1.f - z * z, 0.f)), ph = 2.3999632f * k;
  return V3{r * sycl::cos(ph), z, r * sycl::sin(ph)};
}
static inline float probeLobe(float c) { c = sycl::fmax(c, 0.f); c *= c; c *= c; return c * c; }
// probe state: 0 = not used (nothing near: no point ever looks it up), 1 = in use, 2 = inside something
struct ProbeLevel { int nx, ny, nz; float cell; int ox, oy, oz; int base; };
struct ProbeView {
  const float *sh = nullptr, *depth = nullptr;
  const int *state = nullptr, *age = nullptr;
  ProbeLevel lv[kProbeLevels];
  int levels = 0;
};

// slot of world lattice point (ix, iy, iz) in level l (toroidal), -1 if out of the level's range
static inline int probeSlot(const ProbeLevel &L, int ix, int iy, int iz) {
  if (ix < L.ox || iy < L.oy || iz < L.oz || ix >= L.ox + L.nx || iy >= L.oy + L.ny || iz >= L.oz + L.nz) return -1;
  const int sx = ((ix % L.nx) + L.nx) % L.nx, sy = ((iy % L.ny) + L.ny) % L.ny, sz = ((iz % L.nz) + L.nz) % L.nz;
  return L.base + (sz * L.ny + sy) * L.nx + sx;
}

// Irradiance at p (normal n) from the probes: the level used, or -1 where they can't say (outside
// the grids, no probe with light near p). The caller takes E / pi times its albedo as the light a
// diffuse bounce would have gathered.
static inline int probeIrradiance(const ProbeView &g, V3 p, V3 n, V3 &E, bool dbg = false) {
  for (int l = 0; l < g.levels; ++l) {
    const ProbeLevel &L = g.lv[l];
    const V3 q = p + n * (0.25f * L.cell);  // off the surface: less self-shadowing in the depth test
    const float inv = 1.f / L.cell;
    const float fx = q.x * inv, fy = q.y * inv, fz = q.z * inv;
    const int bx = int(sycl::floor(fx)), by = int(sycl::floor(fy)), bz = int(sycl::floor(fz));
    // (a cell short of the edges: there the next level takes over)
    if (bx < L.ox + 1 || by < L.oy || bz < L.oz + 1 || bx + 1 >= L.ox + L.nx - 1 || by + 1 >= L.oy + L.ny || bz + 1 >= L.oz + L.nz - 1) continue;
    const float ux = fx - bx, uy = fy - by, uz = fz - bz;
    V3 sum{0, 0, 0}; float wsum = 0.f;
#pragma unroll 1
    for (int c = 0; c < 8; ++c) {
      const int cx = bx + (c & 1), cy = by + ((c >> 1) & 1), cz = bz + (c >> 2);
      const int s = probeSlot(L, cx, cy, cz);
#ifdef PVC_GI_DEBUG
      if (dbg) sycl::ext::oneapi::experimental::printf("L%d c%d slot %d state %d age %d at %d %d %d\n", l, c, s, s >= 0 ? g.state[s] : -9, s >= 0 ? g.age[s] : -9, cx, cy, cz);
#endif
      if (s < 0 || g.state[s] != 1 || g.age[s] == 0) continue;
      const V3 P{cx * L.cell, cy * L.cell, cz * L.cell};
      const float tw = ((c & 1) ? ux : 1.f - ux) * (((c >> 1) & 1) ? uy : 1.f - uy) * ((c >> 2) ? uz : 1.f - uz);
      // probes behind the surface count less (they see its back, or the inside of what it bounds)
      const V3 toP = P - p;
      const float lp = sycl::sqrt(dot(toP, toP));
      const float bf = lp > 1e-4f ? (dot(toP, n) / lp + 1.f) * 0.5f : 1.f;
      float w = bf * bf + 0.2f;
      // visibility: is q within what the probe sees in its direction (mean and variance of depth)?
      const V3 v = q - P;
      const float dist = sycl::sqrt(dot(v, v));
      if (dist > 1e-4f) {
        const V3 dn = v * (1.f / dist);
        const float *dp = g.depth + size_t(s) * kProbeDepth;
        float mean = 0.f, mean2 = 0.f, lw = 0.f;
#pragma unroll
        for (int k = 0; k < kProbeDirs; ++k) {
          const float wk = probeLobe(dot(dn, probeDir(k)));
          mean += wk * dp[2 * k]; mean2 += wk * dp[2 * k + 1]; lw += wk;
        }
        mean /= lw; mean2 /= lw;
        if (dist > mean) {
          const float var = sycl::fabs(mean2 - mean * mean) + 1e-4f * L.cell * L.cell;
          const float dd = dist - mean;
          float ch = var / (var + dd * dd);
          w *= sycl::fmax(ch * ch * ch, 0.f);
        }
      }
      if (w < 0.2f) w *= w * w * (1.f / 0.04f);  // crush tiny weights: light leaks start there
      w *= tw;
#ifdef PVC_GI_DEBUG
      if (dbg) sycl::ext::oneapi::experimental::printf("   P %.1f %.1f %.1f tw %.3f bf %.3f dist %.3f w %.5f\n", P.x, P.y, P.z, tw, bf, sycl::sqrt(dot(q - P, q - P)), w);
#endif
      if (!(w > 0.f)) continue;
      const float *c4 = g.sh + size_t(s) * kProbeSH;
      // irradiance from L1 SH: E(n) = pi c00 Y00 + 2pi/3 sum c1m Y1m(n)
      const float y1y = 0.488603f * n.y, y1z = 0.488603f * n.z, y1x = 0.488603f * n.x;
      const float k0 = 3.14159265f * 0.282095f, k1 = 2.0943951f;
      const V3 e{sycl::fmax(k0 * c4[0] + k1 * (c4[1] * y1y + c4[2] * y1z + c4[3] * y1x), 0.f),
                 sycl::fmax(k0 * c4[4] + k1 * (c4[5] * y1y + c4[6] * y1z + c4[7] * y1x), 0.f),
                 sycl::fmax(k0 * c4[8] + k1 * (c4[9] * y1y + c4[10] * y1z + c4[11] * y1x), 0.f)};
      sum = sum + e * w; wsum += w;
    }
    if (wsum > 1e-3f) { E = sum * (1.f / wsum); return l; }
    // no usable probe at this level (they're inside things, or can't see p): try the coarser one
  }
  return -1;
}

// The grids and their per-frame bookkeeping (host side; the tracing is in wavefront.hpp).
class ProbeGrid {
 public:
  int perFrame = 6144;  // probes updated per frame (round robin over those in use)
  float hysteresis = 0.06f;  // weight of a new update once a probe has settled
  ProbeGrid(sycl::queue &q) : q_(q) {
    const int dims[kProbeLevels][3] = {{48, 24, 48}, {48, 16, 48}, {48, 12, 48}};
    const float cells[kProbeLevels] = {1.f, 4.f, 16.f};
    int base = 0;
    for (int l = 0; l < kProbeLevels; ++l) {
      ProbeLevel &L = view_.lv[l];
      L.nx = dims[l][0]; L.ny = dims[l][1]; L.nz = dims[l][2]; L.cell = cells[l];
      L.ox = L.oy = L.oz = -1000000; L.base = base;
      base += L.nx * L.ny * L.nz;
    }
    view_.levels = kProbeLevels;
    total_ = base;
    sh_ = sycl::malloc_device<float>(size_t(total_) * kProbeSH, q_);
    depth_ = sycl::malloc_device<float>(size_t(total_) * kProbeDepth, q_);
    state_ = sycl::malloc_device<int>(total_, q_);
    age_ = sycl::malloc_device<int>(total_, q_);
    key_ = sycl::malloc_device<sycl::int4>(total_, q_);
    list_ = sycl::malloc_device<int>(total_, q_);
    gcount_ = sycl::malloc_device<int>((total_ + 255) / 256, q_);
    ctl_ = sycl::malloc_device<int>(4, q_);  // count in use, round-robin start, this frame's batch
    q_.memset(state_, 0, sizeof(int) * total_);
    q_.memset(age_, 0, sizeof(int) * total_);
    q_.memset(ctl_, 0, sizeof(int) * 4);
    q_.parallel_for(sycl::range<1>(total_), [k = key_](sycl::id<1> i) { k[i] = sycl::int4{-2000000, 0, 0, 0}; }).wait();
    view_.sh = sh_; view_.depth = depth_; view_.state = state_; view_.age = age_;
    printf("Light probes: %d (1 m: %dx%dx%d, 4 m: %dx%dx%d, 16 m: %dx%dx%d), %d per frame x %d rays\n", total_, dims[0][0], dims[0][1], dims[0][2],
           dims[1][0], dims[1][1], dims[1][2], dims[2][0], dims[2][1], dims[2][2], perFrame, kProbeRays);
  }
  ~ProbeGrid() {
    q_.wait();
    for (void *p : {(void *)sh_, (void *)depth_, (void *)state_, (void *)age_, (void *)key_, (void *)list_, (void *)ctl_, (void *)gcount_}) sycl::free(p, q_);
  }
  const ProbeView &view() const { return view_; }
  int maxRays() const { return perFrame * kProbeRays; }
  const int *list() const { return list_; }
  int *ctl() const { return ctl_; }

  // Scroll the grids to the camera; reset the probes that came into range (classified by the
  // scene's distance there), then list the probes in use and pick this frame's batch.
  sycl::event update(V3 cam, float t) {
    for (int l = 0; l < kProbeLevels; ++l) {
      ProbeLevel &L = view_.lv[l];
      L.ox = int(std::floor(cam.x / L.cell)) - L.nx / 2;
      L.oz = int(std::floor(cam.z / L.cell)) - L.nz / 2;
      L.oy = int(std::floor(cam.y / L.cell)) - (l == 0 ? L.ny / 2 : L.ny / 3);
    }
    const ProbeView v = view_;
    float *sh = sh_, *depth = depth_; int *state = state_, *age = age_; sycl::int4 *key = key_;
    sycl::event ev = q_.parallel_for(sycl::range<1>(total_), [=](sycl::id<1> id) {
      const int s = int(id[0]);
      int l = 0;
      while (l + 1 < kProbeLevels && s >= v.lv[l + 1].base) ++l;
      const ProbeLevel &L = v.lv[l];
      const int r = s - L.base, sx = r % L.nx, sy = (r / L.nx) % L.ny, sz = r / (L.nx * L.ny);
      // the world lattice point this slot holds now: the one in range with these residues
      auto pick = [](int o, int n, int sres) { return o + (((sres - o) % n) + n) % n; };
      const int ix = pick(L.ox, L.nx, sx), iy = pick(L.oy, L.ny, sy), iz = pick(L.oz, L.nz, sz);
      const sycl::int4 k = key[s];
      if (k.x() == ix && k.y() == iy && k.z() == iz) return;
      key[s] = sycl::int4{ix, iy, iz, 0};
      // the scene's distance, and the collision bakes': houses are triangle meshes (traced, not
      // in scene()), and only their collision bakes say where their walls are
      int m, pi;
      const V3 P{ix * L.cell, iy * L.cell, iz * L.cell};
      const float d = propsDistance(P, scene(P, t, m), pi, kPropCollide);
      state[s] = d < 0.f ? 2 : d > 1.8f * L.cell ? 0 : 1;
      age[s] = 0;
      for (int c = 0; c < kProbeSH; ++c) sh[size_t(s) * kProbeSH + c] = 0.f;
      for (int c = 0; c < kProbeDirs; ++c) { depth[size_t(s) * kProbeDepth + 2 * c] = 2.f * L.cell; depth[size_t(s) * kProbeDepth + 2 * c + 1] = 4.f * L.cell * L.cell; }
    });
    // The list of probes in use, in slot order (deterministic: the same probes update on the same
    // frame every run, which the golden images need): count per group of 256 slots, a prefix sum
    // over the groups in one work-group, then each group writes its part.
    int *list = list_, *ctl = ctl_, *gcount = gcount_; const int tot = total_, per = perFrame, ng = (tot + 255) / 256;
    q_.parallel_for(sycl::nd_range<1>(size_t(ng) * 256, 256), [=](sycl::nd_item<1> it) {
      const int s = int(it.get_global_id(0));
      const int sum = sycl::reduce_over_group(it.get_group(), s < tot && state[s] == 1 ? 1 : 0, sycl::plus<int>());
      if (it.get_local_id(0) == 0) gcount[it.get_group_linear_id()] = sum;
    });
    q_.parallel_for(sycl::nd_range<1>(1024, 1024), [=](sycl::nd_item<1> it) {
      const int k = int(it.get_local_id(0));
      int run = 0;
      for (int b0 = 0; b0 < ng; b0 += 1024) {  // (ng is about 470: one pass)
        const int v = b0 + k < ng ? gcount[b0 + k] : 0;
        const int ex = sycl::exclusive_scan_over_group(it.get_group(), v, sycl::plus<int>());
        const int tot2 = sycl::reduce_over_group(it.get_group(), v, sycl::plus<int>());
        sycl::group_barrier(it.get_group());
        if (b0 + k < ng) gcount[b0 + k] = run + ex;
        run += tot2;
      }
      if (k == 0) ctl[0] = run;
    });
    q_.parallel_for(sycl::nd_range<1>(size_t(ng) * 256, 256), [=](sycl::nd_item<1> it) {
      const int s = int(it.get_global_id(0));
      const bool use = s < tot && state[s] == 1;
      const int off = sycl::exclusive_scan_over_group(it.get_group(), use ? 1 : 0, sycl::plus<int>());
      if (use) list[gcount[it.get_group_linear_id()] + off] = s;
    });
    q_.single_task([=] {
      const int n = ctl[0];
      if (ctl[1] >= n) ctl[1] = 0;
      ctl[2] = n < per ? n : per;
    });
    return ev;
  }

  // Probe position of slot s.
  static inline V3 probePos(const ProbeView &v, const sycl::int4 *key, int s) {
    int l = 0;
    while (l + 1 < kProbeLevels && s >= v.lv[l + 1].base) ++l;
    const sycl::int4 k = key[s];
    return V3{k.x() * v.lv[l].cell, k.y() * v.lv[l].cell, k.z() * v.lv[l].cell};
  }
  const sycl::int4 *keys() const { return key_; }

  // Fold this frame's rays (radiance per ray, hit distance and material per ray) into the probes.
  sycl::event blend(const V3 *rad, const float *ht, const int *hm, const V3 *dirs) {
    const ProbeView v = view_;
    float *sh = sh_, *depth = depth_; int *age = age_; const int *list = list_, *ctl = ctl_;
    const float hyst = hysteresis; const int per = perFrame;
    // one sub-group of kProbeRays lanes per probe: lane k holds ray k; the harmonics are sums over
    // the lanes, and lane q gathers depth direction q from every ray (shuffled across)
    static_assert(kProbeRays == 16 && kProbeDirs == 16, "one lane per ray and per direction");
    sycl::event ev = q_.parallel_for(sycl::nd_range<1>(size_t(per) * kProbeRays, 128), [=](sycl::nd_item<1> it) [[sycl::reqd_sub_group_size(16)]] {
      const auto sg = it.get_sub_group();
      const int i = int(it.get_global_id(0)), j = i / kProbeRays, lane = int(sg.get_local_linear_id());
      const int n = ctl[0], batch = ctl[2];
      if (j >= batch || n == 0) return;  // (whole sub-groups: batch is per probe)
      const int s = list[(ctl[1] + j) % n];
      int l = 0;
      while (l + 1 < kProbeLevels && s >= v.lv[l + 1].base) ++l;
      const float cell = v.lv[l].cell, cap = 2.f * cell;
      const V3 d = dirs[i], L = rad[i];
      const float t = hm[i] >= 0 ? sycl::fmin(ht[i], cap) : cap;
      const float y0 = 0.282095f, y1y = 0.488603f * d.y, y1z = 0.488603f * d.z, y1x = 0.488603f * d.x;
      const float basis[4] = {y0, y1y, y1z, y1x};
      const float col[3] = {L.x, L.y, L.z};
      // lane q < 12 keeps coefficient q (channel q / 4, basis q % 4)
      float mine = 0.f;
#pragma unroll
      for (int q = 0; q < kProbeSH; ++q) {
        const float sum = sycl::reduce_over_group(sg, col[q / 4] * basis[q % 4], sycl::plus<float>());
        if (lane == q) mine = sum;
      }
      const V3 bd = probeDir(lane);
      float dm = 0.f, dm2 = 0.f, dw = 0.f;
#pragma unroll
      for (int k = 0; k < kProbeRays; ++k) {
        const V3 dk{sycl::select_from_group(sg, d.x, k), sycl::select_from_group(sg, d.y, k), sycl::select_from_group(sg, d.z, k)};
        const float tk = sycl::select_from_group(sg, t, k);
        const float w = probeLobe(dot(dk, bd));
        dm += w * tk; dm2 += w * tk * tk; dw += w;
      }
      const int a = age[s];
      const float al = sycl::fmax(1.f / float(a + 1), hyst), ald = sycl::fmax(1.f / float(a + 1), 0.2f);
      if (lane < kProbeSH) {
        float &o = sh[size_t(s) * kProbeSH + lane];
        o = o + (mine * (4.f * 3.14159265f / kProbeRays) - o) * al;
      }
      if (dw > 0.05f) {
        float *od = depth + size_t(s) * kProbeDepth + 2 * lane;
        od[0] = od[0] + (dm / dw - od[0]) * ald;
        od[1] = od[1] + (dm2 / dw - od[1]) * ald;
      }
      sycl::group_barrier(sg);  // (every lane has read age before lane 0 bumps it)
      if (lane == 0) age[s] = a < 1000 ? a + 1 : a;
    });
    int *c2 = ctl_;
    q_.single_task([=] { const int n = c2[0]; if (n > 0) c2[1] = (c2[1] + c2[2]) % n; });
    return ev;
  }

 private:
  sycl::queue &q_;
  ProbeView view_;
  int total_ = 0;
  float *sh_ = nullptr, *depth_ = nullptr;
  int *state_ = nullptr, *age_ = nullptr, *list_ = nullptr, *ctl_ = nullptr, *gcount_ = nullptr;
  sycl::int4 *key_ = nullptr;
};
