// Wavefront path tracer.
//
// The megakernel path tracer runs one long, branchy kernel per pixel. On the
// Max 1100 that leaves SIMD lanes idle: a lane whose path ended (sky hit,
// light hit, Russian roulette) sits masked off until the longest path in its
// 16-wide group finishes, and mesh, SDF and shading code all compete for one
// instruction cache.
//
// Here every bounce is split into small kernels, each doing one kind of work
// over a dense queue:
//
//   generate      camera rays for every pixel           -> ray queue A
//   per bounce:
//     meshHit     closest hit vs triangle BVH           (skipped if no mesh)
//     sdfHit      SDF march, stops at the mesh hit
//     shade       materials; emits a shadow ray (sun NEE) and, if the
//                 path survives, a continuation ray     -> shadow queue, queue B
//     shadowMesh  any-hit vs BVH; kills blocked shadow rays
//     shadowSdf   SDF occlusion; adds unblocked light to the pixel
//   swap A/B
//
// Survivors are compacted with one atomic per sub-group (sub-group prefix sum),
// so later bounces launch only as many busy lanes as there are live paths.
// Every pixel owns exactly one path per sample, so radiance needs no atomics.
#pragma once
#include "scene.hpp"
#include "atmosphere.hpp"
#include "embree_backend.hpp"
#include "denoise.hpp"
#include "probes.hpp"
#include <algorithm>
#include <vector>

#ifndef PVC_FAR
#define PVC_FAR 1
#endif
constexpr float kFarRange = 400.f;  // farField: how far beyond a bounce ray's range it looks for land
#ifndef PVC_BOUNCE_MAP
#define PVC_BOUNCE_MAP 1
#endif
// shadow ray max distance meaning "shadowed from the sun shadow map already" (shade)
constexpr float kShadowMapped = 3e30f;
// ... and "shadowed from the map beyond MarchLimits::mapNear": shadowSdf marches only that far
constexpr float kShadowMappedFar = 2e30f;
#ifndef PVC_SDF_SG
#define PVC_SDF_SG 32
#endif
#ifndef PVC_MESH_SG
#define PVC_MESH_SG 16
#endif
#ifdef PVC_SHADE_SG
#define PVC_SHADE_ATTR [[sycl::reqd_sub_group_size(PVC_SHADE_SG)]]
#else
#define PVC_SHADE_ATTR
#endif

// How far and how many steps each kind of ray marches. The open world needs
// much longer rays than the gallery (see main.cpp).
struct MarchLimits {
  int primarySteps = 160; float primaryRange = 120.f;
  int bounceSteps = 96; float bounceRange = 60.f;
  int mirrorSteps = 96; float mirrorRange = 60.f;  // bounce rays after a mirror (seen sharp: water)
  int shadowSteps = 96; float shadowRange = 40.f;
  // sun/moon shadow rays where the sun shadow map covers them: marched this far, the map beyond
  // (it holds terrain, trees and rocks; NPCs and items are still tested the whole way). 0: march all.
  float mapNear = 0.f;
  float offset = 0.003f;  // new rays start this far off the surface
};

class WavefrontPT {
 public:
  MarchLimits limits;
  int npcs = 0;  // NPCs drawn this frame (0 and no player: their passes are skipped)
  bool player = false;  // the player is drawn by those passes (WorldState::playerPass), not scene()
  bool item = false;  // an errand item lies in the world (false: its passes are skipped)
  // Light probes (probes.hpp, experiment): from bounce giFrom on, a diffuse bounce stops and takes
  // the probes' light instead of tracing on (-1: off). enableProbes sets them up.
  int giFrom = -1;
  void enableProbes(int from) {
    giFrom = from;
    probes_ = std::make_unique<ProbeGrid>(q_);
    probeWf_ = std::make_unique<WavefrontPT>(q_, probes_->maxRays(), 1);
    probeWf_->probePass_ = true;
  }
  WavefrontPT *probeTracer() const { return probeWf_.get(); }
  WavefrontPT(sycl::queue &q, int w, int h) : q_(q), w_(w), h_(h), n_(size_t(w) * h) {
    profile_ = q_.has_property<sycl::property::queue::enable_profiling>();
    for (int k = 0; k < 2; ++k) {
      rayO_[k] = sycl::malloc_device<V3>(n_, q_);
      rayD_[k] = sycl::malloc_device<V3>(n_, q_);
      rayPid_[k] = sycl::malloc_device<int>(n_, q_);
    }
    hitT_ = sycl::malloc_device<float>(n_, q_);
    hitMat_ = sycl::malloc_device<int>(n_, q_);
    hitN_ = sycl::malloc_device<V3>(n_, q_);
    hitUV_ = sycl::malloc_device<sycl::float2>(n_, q_);
    hitMM_ = sycl::malloc_device<int>(n_, q_);
    hitDel_ = sycl::malloc_device<V3>(n_, q_);
    charAlb_ = sycl::malloc_device<V3>(n_, q_);
    perm_ = sycl::malloc_device<int>(n_, q_);
    bins_ = sycl::malloc_device<int>(2 * kSortBins, q_);
    thr_ = sycl::malloc_device<V3>(n_, q_);
    rng_ = sycl::malloc_device<uint32_t>(n_, q_);
    spec_ = sycl::malloc_device<int>(n_, q_);
    shO_ = sycl::malloc_device<V3>(n_, q_);
    shD_ = sycl::malloc_device<V3>(n_, q_);
    shPid_ = sycl::malloc_device<int>(n_, q_);
    shC_ = sycl::malloc_device<V3>(n_, q_);
    shT_ = sycl::malloc_device<float>(n_, q_);
    radiance = sycl::malloc_device<V3>(n_, q_);
    shMap_ = sycl::malloc_device<float>(size_t(kShadowN) * kShadowN, q_);
    counts_ = sycl::malloc_device<int>(kMaxSpp * kCntStride, q_);  // see rayCnt()/shCnt()
  }
  ~WavefrontPT() {
    q_.wait();
    for (int k = 0; k < 2; ++k) { sycl::free(rayO_[k], q_); sycl::free(rayD_[k], q_); sycl::free(rayPid_[k], q_); }
    for (void *p : {(void *)hitT_, (void *)hitMat_, (void *)hitN_, (void *)hitUV_, (void *)hitMM_, (void *)hitDel_, (void *)charAlb_, (void *)thr_, (void *)rng_, (void *)spec_, (void *)shO_,
                    (void *)shD_, (void *)shPid_, (void *)shC_, (void *)shT_, (void *)radiance, (void *)counts_, (void *)shMap_, (void *)perm_, (void *)bins_})
      sycl::free(p, q_);
    for (float *p : farMap_) if (p) sycl::free(p, q_);
    for (LightResv *p : res_) if (p) sycl::free(p, q_);
  }

  // Renders `spp` samples per pixel. Afterwards `radiance[pixel]` holds the
  // SUM of the samples (divide by spp). All work is enqueued; nothing blocks.
  // Returns the first enqueued event (for GPU timing).
  // If gb.pos is set, the first sample's primary hits fill that G-buffer (for the denoiser).
  // jitter: fixed sub-pixel offset of sample 0's camera rays (for the upscaler);
  // x < 0 = random per pixel (antialiasing by accumulation).
  sycl::event render(const Camera &cam, float t, const MeshView &mesh, int spp, uint32_t seed, GBufferView gb = {},
                     sycl::float2 jitter = {-1.f, -1.f}) {
    spp = std::min(spp, kMaxSpp);
#ifdef PVC_HAVE_EMBREE
    const bool useRT = useEmbree && rt_.valid;
    const bool hasMesh = useRT || mesh.valid;
#else
    const bool hasMesh = mesh.valid;
#endif
    sycl::event first = rec(0, q_.memset(radiance, 0, sizeof(V3) * n_));
    // temporal light reuse: this frame's reservoirs (cleared: pixels that don't pick a light keep none)
    const bool useResv = restir && !probePass_ && gb.pos;
    if (useResv && !res_[0]) {
      for (auto &p : res_) { p = sycl::malloc_device<LightResv>(n_, q_); q_.memset(p, 0, sizeof(LightResv) * n_); }
      hasPrev_ = false;
    }
    if (!useResv) hasPrev_ = false;
    resCur_ = useResv ? res_[resIdx_] : nullptr;
    resPrev_ = useResv && hasPrev_ ? res_[resIdx_ ^ 1] : nullptr;
    if (resCur_) rec(0, q_.memset(resCur_, 0, sizeof(LightResv) * n_));
    // every (sample, bounce) has its own queue counters, so one memset resets them all
    rec(2, q_.memset(counts_, 0, sizeof(int) * kCntStride * spp));
    if (gb.fog) rec(2, q_.memset(gb.fog, 0, sizeof(V3) * n_));
    // (with this frame's slice of the far map; the last one swaps it in for the next frame)
    if (atmosphere) bakeSunShadow(t, farSlice_);
    if (farSlice_ >= 0) {
      farSlice_ = -1;
      if (++farPhase_ == kShadowFarSlices) { farPhase_ = 0; farFront_ = farBack_; farFrontIdx_ ^= 1; }
    }
    if (probes_) {  // update a slice of the light probes (they use this frame's sun shadow map)
      WavefrontPT &pw = *probeWf_;
      pw.limits = limits; pw.useEmbree = useEmbree;
#ifdef PVC_HAVE_EMBREE
      pw.rt_ = rt_;
#endif
      pw.traceProbes(*probes_, cam.pos, t, mesh, pcg(seed ^ 0x51ed27u));
      gi_ = probes_->view();
    }
    for (int s = 0; s < spp; ++s) {
      generate(cam, pcg(seed ^ (0x9E3779B9u * uint32_t(s + 1))), rayCnt(s, 0), s == 0 ? jitter : sycl::float2{-1.f, -1.f});
      for (int b = 0; b < kMaxBounces; ++b) {
        int cur = b & 1, nxt = cur ^ 1;
        const int *cnt = rayCnt(s, b);
#ifdef PVC_HAVE_EMBREE
        if (useRT) meshHitRT(cur, cnt, rt_); else
#endif
        if (mesh.valid) meshHit(cur, cnt, mesh);
        sdfHit(cur, cnt, t, b, hasMesh);
        if (PVC_FAR && b > 0) farField(cur, cnt);
        if ((npcs > 0 || player) && b <= 1) npcHit(cur, cnt, b);  // seen and reflected; deeper diffuse bounces skip them (0.5 ms for little)
        if (item && b == 0) itemRays(cur, cnt, b);  // camera rays only: bounce light hardly sees small things (0.15 ms less)
        charSurface(cur, cnt, b);
        if (atmosphere && b == 0) fog(cur, cnt, t, gb.fog);
        if (matSort) sortByMaterial(cnt);
        shade(cur, nxt, b, cnt, rayCnt(s, b + 1), shCnt(s, b), t, mesh, (s == 0 && b == 0) ? gb : GBufferView{});
#ifdef PVC_HAVE_EMBREE
        if (useRT) shadowMeshRT(shCnt(s, b), rt_); else
#endif
        if (mesh.valid) shadowMesh(shCnt(s, b), mesh);
        if (npcs > 0 || player) shadowNpc(shCnt(s, b));
        if (item && b == 0) shadowItem(shCnt(s, b));  // their shadows on what the camera sees
        shadowSdf(shCnt(s, b), t, s == 0 && b == 0 ? resCur_ : nullptr);
      }
    }
    if (useResv && restirDebug) {  // (test: how many pixels reuse, and how far)
      std::vector<LightResv> h(n_); q_.memcpy(h.data(), resCur_, sizeof(LightResv) * n_).wait();
      int hist[13] = {}, vis = 0, sun = 0, lit = 0;
      for (const LightResv &x : h) { hist[std::min(int(x.M), 12)]++; vis += x.vis; sun += x.light == -1; lit += x.light >= 0; }
      fprintf(stderr, "restir: M");
      for (int k = 0; k < 13; ++k) fprintf(stderr, " %d:%d", k, hist[k]);
      fprintf(stderr, " | vis %d sun %d light %d of %zu\n", vis, sun, lit, n_);
    }
    if (useResv) { prevCam_ = cam; hasPrev_ = true; resIdx_ ^= 1; }
    resCur_ = resPrev_ = nullptr;
    return first;
  }

  V3 *radiance = nullptr;
  bool restir = false;      // temporal light reuse on camera hits (PVC_RESTIR=1; measured: little gain, a slight brightening, see FINDINGS)
  int restirMaxM = 10;
  bool restirDebug = false; // test (PVC_RESTIR_DEBUG=1): print the reservoirs' M and what they hold each frame      // how many frames a reservoir can stand for (PVC_RESTIR_M)
  bool grassUp = true;      // grass's G-buffer normal: the ground's up (PVC_GRASSUP=0: the blade's own)
  bool delValid_ = false;   // hitDel_ written this frame's camera rays (npcHit ran)
  bool matSort = false;     // experiment (PVC_MATSORT=1): shade rays grouped by material, see FINDINGS
  bool atmosphere = false;  // open world: valley fog + light shafts (sky.valley / sky.shaft)
  const float *sunShadowMap() const { return shMap_; }
  // The far sun shadow map (atmosphere.hpp). Call once a frame before filling the SkyState: it
  // queues this frame's slice of the bake (render() runs it) and returns the finished map to
  // look up, map null while there is none (sun below 0.03, just turned on, or the sun jumped).
  struct FarShadow { const float *map = nullptr; float texel = 0.f; V3 C{0, 0, 0}, U{1, 0, 0}, V{0, 0, 1}, L{0, 1, 0}; };
  FarShadow farShadowFrame(V3 L, V3 camPos, bool on) {
    if (!on || L.y < 0.03f) { farFront_.map = nullptr; farPhase_ = 0; return farFront_; }
    if (!farMap_[0]) for (auto &p : farMap_) p = sycl::malloc_device<float>(size_t(kShadowFarN) * kShadowFarN, q_);
    // the sun jumped (sleep, the clock keys): the finished map is wrong, start over
    if (farFront_.map && dot(L, farFront_.L) < 0.99985f) { farFront_.map = nullptr; farPhase_ = 0; }
    if (farPhase_ == 0) {  // a new bake into the back buffer, its light and axes fixed until it's done
      FarShadow &b = farBack_;
      b.map = farMap_[farFrontIdx_ ^ 1]; b.L = L;
      b.U = sycl::fabs(L.y) > 0.98f ? V3{1, 0, 0} : norm(cross(V3{0, 1, 0}, L));
      b.V = cross(L, b.U);
      b.texel = 2.f * kShadowFarR / kShadowFarN;
      const float cu = std::round(dot(camPos, b.U) / b.texel) * b.texel, cv = std::round(dot(camPos, b.V) / b.texel) * b.texel;
      b.C = b.U * cu + b.V * cv + L * dot(camPos, L);
    }
    farSlice_ = farPhase_;
    return farFront_;
  }

  bool useEmbree = false;  // hardware-RT mesh backend instead of our BVH (only with PVC_HAVE_EMBREE)
#ifdef PVC_HAVE_EMBREE
  void setEmbree(EmbreeView v) { rt_ = v; }
#endif

  // Per-stage GPU timing (only when the queue has profiling enabled).
  void printStageTimes(int frames) {
    if (!profile_ || evs_.empty()) return;
    static const char *names[] = {"clear", "generate", "counters", "meshHit", "sdfHit", "shade", "shadowMesh", "shadowSdf", "fog", "sunShadow", "chars", "npcHit", "shadowNpc", "matSort", "item", "far", "probeGrid", "probeBlend"};
    double ms[18] = {};
    for (auto &[st, e] : evs_)
      ms[st] += (e.get_profiling_info<sycl::info::event_profiling::command_end>() -
                 e.get_profiling_info<sycl::info::event_profiling::command_start>()) * 1e-6;
    printf(probePass_ ? "  probe stages per frame:" : "  stages per frame:");
    for (int k = 0; k < 18; ++k) if (ms[k] > 0) printf(" %s %.2f |", names[k], ms[k] / frames);
    printf("\n");
    evs_.clear();
    if (probeWf_) probeWf_->printStageTimes(frames);
  }

 private:
  bool profile_ = false;
  std::vector<std::pair<int, sycl::event>> evs_;
  bool probePass_ = false;  // this instance traces the probes' rays (shade: every path ends at its first hit)
  std::unique_ptr<ProbeGrid> probes_;
  std::unique_ptr<WavefrontPT> probeWf_;
  ProbeView gi_{};

  // The probes' rays: from this frame's batch of probes (ProbeGrid::update), kProbeRays each in a
  // spherical Fibonacci set turned at random every frame, through the same kernels as bounce rays
  // (their limits, the sun shadow map, no camera-only effects); shade ends each at its hit with
  // direct light plus the probes' light there. ProbeGrid::blend folds them in.
  void traceProbes(ProbeGrid &grid, V3 cam, float t, const MeshView &mesh, uint32_t seed) {
#ifdef PVC_HAVE_EMBREE
    const bool useRT = useEmbree && rt_.valid;
    const bool hasMesh = useRT || mesh.valid;
#else
    const bool hasMesh = mesh.valid;
#endif
    rec(16, grid.update(cam, t));
    gi_ = grid.view();
    rec(0, q_.memset(radiance, 0, sizeof(V3) * n_));
    rec(2, q_.memset(counts_, 0, sizeof(int) * kCntStride));
    // a random rotation for this frame's ray set
    Rng r{seed};
    const float a = 6.2831853f * r.next(), z = 2.f * r.next() - 1.f, ph = 6.2831853f * r.next();
    const V3 ax{std::sqrt(std::max(1.f - z * z, 0.f)) * std::cos(ph), z, std::sqrt(std::max(1.f - z * z, 0.f)) * std::sin(ph)};
    const float ca = std::cos(a), sa = std::sin(a);
    auto rot = [&](V3 v) { return v * ca + cross(ax, v) * sa + ax * (dot(ax, v) * (1.f - ca)); };  // Rodrigues
    const V3 R0 = rot(V3{1, 0, 0}), R1 = rot(V3{0, 1, 0}), R2 = rot(V3{0, 0, 1});
    {
      V3 *o = rayO_[0], *d = rayD_[0], *thr = thr_; int *pid = rayPid_[0], *spec = spec_; uint32_t *rng = rng_;
      int *cnt = rayCnt(0, 1); const int *list = grid.list(), *ctl = grid.ctl(); const sycl::int4 *key = grid.keys();
      const ProbeView v = grid.view(); size_t n = n_;
      rec(1, q_.parallel_for(launch(), [=](sycl::nd_item<1> it) {
        const size_t i = it.get_global_id(0);
        const int np = ctl[0], batch = ctl[2];
        if (i == 0) *cnt = batch * kProbeRays;
        if (i >= n || int(i) >= batch * kProbeRays) return;
        const int j = int(i) / kProbeRays, k = int(i) % kProbeRays;
        const int s = list[(ctl[1] + j) % np];
        const float fz = 1.f - (2.f * k + 1.f) / kProbeRays, fr = sycl::sqrt(sycl::fmax(1.f - fz * fz, 0.f)), fp = 2.3999632f * k;
        const V3 u{fr * sycl::cos(fp), fz, fr * sycl::sin(fp)};
        o[i] = ProbeGrid::probePos(v, key, s);
        d[i] = R0 * u.x + R1 * u.y + R2 * u.z;
        pid[i] = int(i);
        thr[i] = V3{1, 1, 1};
        spec[i] = 0;  // not a camera ray: sampled lights and the sun disk come by shadow rays
        rng[i] = pcg(uint32_t(i) ^ seed);
      }));
    }
    const int *cnt = rayCnt(0, 1);
#ifdef PVC_HAVE_EMBREE
    if (useRT) meshHitRT(0, cnt, rt_); else
#endif
    if (mesh.valid) meshHit(0, cnt, mesh);
    sdfHit(0, cnt, t, 1, hasMesh);
    if (PVC_FAR) farField(0, cnt);
    shade(0, 1, 1, cnt, rayCnt(0, 2), shCnt(0, 1), t, mesh, GBufferView{});
#ifdef PVC_HAVE_EMBREE
    if (useRT) shadowMeshRT(shCnt(0, 1), rt_); else
#endif
    if (mesh.valid) shadowMesh(shCnt(0, 1), mesh);
    shadowSdf(shCnt(0, 1), t);
    rec(17, grid.blend(radiance, hitT_, hitMat_, rayD_[0]));
  }
  sycl::event rec(int stage, sycl::event e) { if (profile_) evs_.push_back({stage, e}); return e; }

  static constexpr int WG = 256;
  static constexpr int kMaxSpp = 64;
  static constexpr int kCntStride = 2 * kMaxBounces + 1;  // ray queues 0..kMaxBounces, shadow queues 0..kMaxBounces-1
  int *rayCnt(int s, int b) const { return counts_ + s * kCntStride + b; }
  int *shCnt(int s, int b) const { return counts_ + s * kCntStride + kMaxBounces + 1 + b; }
  sycl::nd_range<1> launch(size_t wg = WG) const { return {((n_ + wg - 1) / wg) * wg, wg}; }

  // Work-group-aggregated queue append: a prefix sum over the whole work-group,
  // then ONE atomic per group. Per-sub-group atomics (one per 16 lanes) were
  // ~130k same-address atomics per launch at 1080p and made `shade` take 10 ms.
  // Group size 256: with materials/textures the shade kernel got bigger, and
  // 1024-wide groups then cost occupancy (shade 1.87 -> 1.36 ms on the helmet).
  // Must be reached by every work-item of the group.
#ifndef PVC_WG_SHADE
#define PVC_WG_SHADE 256
#endif
  static constexpr int WG_SHADE = PVC_WG_SHADE;
  static inline int wgAppend(sycl::group<1> g, bool want, int *counter) {
    int w = want ? 1 : 0;
    int off = sycl::exclusive_scan_over_group(g, w, sycl::plus<int>());
    int tot = sycl::reduce_over_group(g, w, sycl::plus<int>());
    int base = 0;
    if (g.leader() && tot > 0)
      base = sycl::atomic_ref<int, sycl::memory_order::relaxed, sycl::memory_scope::device,
                              sycl::access::address_space::global_space>(*counter).fetch_add(tot);
    base = sycl::group_broadcast(g, base, 0);
    return want ? base + off : -1;
  }

  void generate(const Camera &cam, uint32_t seed, int *cnt, sycl::float2 jitter) {
    V3 *o = rayO_[0], *d = rayD_[0], *thr = thr_; int *pid = rayPid_[0], *spec = spec_; uint32_t *rng = rng_;
    int w = w_, h = h_; size_t n = n_;
    rec(1, q_.parallel_for(launch(), [=](sycl::nd_item<1> it) {
      size_t i = it.get_global_id(0);
      if (i >= n) return;
      if (i == 0) *cnt = int(n);
      int x = int(i % w), y = int(i / w);
      Rng r{pcg(uint32_t(i) ^ seed)};
      float jx = r.next(), jy = r.next();
      if (jitter.x() >= 0.f) { jx = jitter.x(); jy = jitter.y(); }
      o[i] = cam.pos;
      d[i] = primaryDir(cam, x + jx, y + jy, w, h);
      pid[i] = int(i);
      thr[i] = V3{1, 1, 1};
      spec[i] = 1;  // camera rays see the sun disk directly
      rng[i] = r.s;
    }));
  }

  void meshHit(int cur, const int *cnt, MeshView mesh) {
    V3 *o = rayO_[cur], *d = rayD_[cur], *hn = hitN_; float *ht = hitT_; int *hm = hitMat_;
    sycl::float2 *huv = hitUV_; int *hmm = hitMM_;
    size_t n = n_;
    rec(3, q_.parallel_for(launch(), [=](sycl::nd_item<1> it) [[sycl::reqd_sub_group_size(PVC_MESH_SG)]] {
      size_t i = it.get_global_id(0);
      if (i >= n || int(i) >= *cnt) return;
      float tm = 1e30f; MeshHitInfo mh;
      V3 rd = d[i];
      if (traceMeshInline(mesh, o[i], rd, tm, mh, false)) {
        ht[i] = tm; hm[i] = 4; hn[i] = dot(mh.n, rd) > 0.f ? -mh.n : mh.n;
        huv[i] = {mh.tu, mh.tv}; hmm[i] = mh.mat;
      } else {
        ht[i] = 1e30f; hm[i] = -1;
      }
    }));
  }

  void sdfHit(int cur, const int *cnt, float t, int bounce, bool hasMesh) {
    V3 *o = rayO_[cur], *d = rayD_[cur], *hn = hitN_; float *ht = hitT_; int *hm = hitMat_, *hmm = hitMM_;
    size_t n = n_;
    const int steps0 = bounce == 0 ? limits.primarySteps : limits.bounceSteps, mSteps = limits.mirrorSteps;
    const float range0 = bounce == 0 ? limits.primaryRange : limits.bounceRange, mRange = limits.mirrorRange;
    const int *pidQ = rayPid_[cur], *spec = spec_;
    rec(4, q_.parallel_for(launch(), [=](sycl::nd_item<1> it) [[sycl::reqd_sub_group_size(PVC_SDF_SG)]] {
      size_t i = it.get_global_id(0);
      if (i >= n || int(i) >= *cnt) return;
      // a mirror bounce (spec: the last bounce was specular) is seen as sharply as the camera
      // ray: full range, and no farField stand-in
      const bool mirror = bounce > 0 && spec[pidQ[i]] != 0;
      const int steps = mirror ? mSteps : steps0;
      const float range = mirror ? mRange : range0;
      float tMesh = hasMesh ? ht[i] : 1e30f;
      int meshMat = hasMesh ? hm[i] : -1;
      V3 ro = o[i], rd = d[i];
      int mat;
      // (no terrainAlong pre-march here: it cut primary and bounce steps by 40% but cost
      // as much as it saved; FINDINGS.md "Skimming rays")
#ifdef PVC_STEPSTATS
      int taken = 0;
      float dd = march(ro, rd, t, mat, steps, sycl::fmin(range, tMesh), &taken);
      { int k = bounce == 0 ? 0 : 1; stepAdd(2 * k, (unsigned long long)taken); stepAdd(2 * k + 1, 1ull); }
#else
      float dd = march(ro, rd, t, mat, steps, sycl::fmin(range, tMesh));
#endif
      if (mat >= 0 && dd < tMesh) {
        V3 n = sdfNormal(ro + rd * dd, t, mat);
        if (mat == 7) hmm[i] = 0;  // the player (see characterRef)
        float tg; V3 ng; bool fl;
        // grass blades for camera rays only: a bounce ray that would hit a blade lands on
        // the ground just behind it, whose color already blends toward grass (grassCover);
        // the images match within 0.1/255 and it saves 0.6-0.9 ms at 1080p
        if (bounce == 0 && grassOnRay(ro, rd, dd, mat, n, t, tg, ng, fl)) { dd = tg; mat = fl ? 16 : 13; n = ng; }
        ht[i] = dd; hm[i] = mat; hn[i] = n;
      } else if (meshMat < 0) {
        // miss: sky; a bounce ray that only reached its range: farField
        if (PVC_FAR && bounce > 0 && !mirror && dd > range) { hm[i] = -2; ht[i] = dd; } else hm[i] = -1;
      }  // else keep the mesh hit written by meshHit
      float tl = hm[i] >= 0 ? ht[i] : 1e30f; int ml; V3 nl;
      if (lampsHit(ro, rd, tl, ml, nl)) { ht[i] = tl; hm[i] = ml; hn[i] = nl; }  // lamps: analytic, cheap
    }));
  }

  // Bounce rays that reached their range (hm -2, ht: how far) without a hit. Taking the
  // sky there brightened shaded walls by 3-6% (the horizon instead of distant land), so
  // the heightfield beyond is found by terrainAlong (no objects) and shaded simply: its
  // albedo under the sun or moon (cloud shadows, no terrain shadows) and the sky, hazed
  // with distance. The colour goes in hn, hm becomes -3 (shade adds it); no ground within
  // kFarRange: sky (-1). About 0.5 ms; the shorter bounce range saves 1.5-2 ms.
  void farField(int cur, const int *cnt) {
    V3 *o = rayO_[cur], *d = rayD_[cur], *hn = hitN_; float *ht = hitT_; int *hm = hitMat_;
    size_t n = n_;
    rec(15, q_.parallel_for(launch(), [=](sycl::nd_item<1> it) {
      size_t i = it.get_global_id(0);
      if (i >= n || int(i) >= *cnt || hm[i] != -2) return;
      if (!gWorld.get().open) { hm[i] = -1; return; }  // (no terrain: the gallery)
      const V3 rd = d[i], p0 = o[i] + rd * ht[i];
      // coarse: a metre or so at that distance, 24 steps (12: shaded walls 3-5% too bright)
      const float ta = terrainAlong(p0, rd, kFarRange, 0.01f, 24);
      if (!(ta < 1e29f)) { hm[i] = -1; return; }
      const WorldState &w = gWorld.get(); const SkyState &sk = w.sky;
      const V3 q = p0 + rd * ta;
      // out of steps still well above the ground: most of those go on to the sky
      if (q.y - sycl::fmax(terrainH(w.terrain, q.x, q.z), w.terrain.water) > 0.03f * (ht[i] + ta)) { hm[i] = -1; return; }
      V3 c;
      if (q.y < w.terrain.water + 0.02f) {
        c = skyColor(V3{rd.x, sycl::fabs(rd.y), rd.z}) * 0.3f;  // water: a dim sky reflection
      } else {
        const V3 nq = terrainNormalAt(w.terrain, q.x, q.z);
        const float ndl = sycl::fmax(dot(nq, sk.lightDir), 0.f);
        const V3 lit = sk.lightCol * (ndl * cloudShadow(q, sk.lightDir)) + skyColor(norm(V3{nq.x, nq.y + 1.f, nq.z})) * 0.8f;
        // albedo from afar (terrainAlbedo's noise costs too much here): grass, rock on
        // steep slopes, snow high up, beach by the water
        const float slope = 1.f - nq.y, wl = w.terrain.water;
        V3 alb = vlerp(seasonGrass(V3{0.11f, 0.19f, 0.05f}, 0.5f), V3{0.31f, 0.29f, 0.26f}, tsmooth(0.15f, 0.3f, slope));
        alb = vlerp(alb, V3{0.85f, 0.87f, 0.9f}, sycl::fmax(tsmooth(100.f, 120.f, q.y) * (1.f - tsmooth(0.35f, 0.5f, slope)), gWorld.get().sky.snow * (1.f - tsmooth(0.2f, 0.35f, slope))));
        alb = vlerp(alb, V3{0.6f, 0.54f, 0.4f}, 1.f - tsmooth(wl + 0.8f, wl + 2.2f, q.y));
        c = mul(alb, lit);
      }
      const float T = sycl::exp(-sk.fog * (ht[i] + ta));
      c = c * T + skyColor(norm(V3{rd.x, 0.06f, rd.z})) * (1.f - T);
      hn[i] = c; hm[i] = -3;
    }));
  }

  // NPCs (see npcMarch): rays that pass the crowd's sphere march its grids up to the current hit.
  void npcHit(int cur, const int *cnt, int bounce) {
    V3 *o = rayO_[cur], *d = rayD_[cur], *hn = hitN_, *ca = charAlb_, *hdel = hitDel_; float *ht = hitT_; int *hm = hitMat_, *hmm = hitMM_;
    sycl::float2 *huv = hitUV_;
    size_t n = n_;
    float range = bounce == 0 ? limits.primaryRange : limits.bounceRange;
    const bool wantDel = bounce == 0;  // (only the camera rays' motion is used: the G-buffer's)
    delValid_ = wantDel;
    rec(11, q_.parallel_for(launch(), [=](sycl::nd_item<1> it) {
      size_t i = it.get_global_id(0);
      if (i >= n || int(i) >= *cnt) return;
      V3 ro = o[i], rd = d[i];
      float th; int who;
      float tEnd = hm[i] >= 0 ? ht[i] : range;
      ca[i] = V3{-1.f, 0.f, 0.f};  // (not a MakeHuman body's: charSurface shades it; the bodies' hits set their albedo)
      if (wantDel) hdel[i] = V3{1e30f, 0.f, 0.f};  // (rigid, unless a body below says where)
      if (npcMarch(ro, rd, tEnd, th, who)) {
        ht[i] = th; hm[i] = 7; hmm[i] = who; tEnd = th;
        hn[i] = characterNormal(characterRef(who), ro + rd * th);
      }
      V3 nH; SurfaceProps sH; int hw = 0;  // MakeHuman bodies (human.hpp), when on: the surface here (charSurface skips it)
      V3 pv;
      if (humanHit(ro, rd, tEnd, th, nH, &sH, false, &hw, wantDel ? &pv : nullptr)) { if (wantDel) hdel[i] = pv - (ro + rd * th); ht[i] = th; hm[i] = 7; hmm[i] = hw; hn[i] = nH; ca[i] = sH.albedo; huv[i] = {sH.emissive.x > 0.f ? -sH.emissive.x : sH.metallic, sH.roughness}; }  // (a glow: as a negative metallic)
    }));
  }
  void shadowNpc(const int *cnt) {
    V3 *so = shO_, *sd = shD_; int *spid = shPid_; float *stm = shT_;
    size_t n = n_;
    float range = limits.shadowRange;
    rec(12, q_.parallel_for(launch(), [=](sycl::nd_item<1> it) {
      size_t i = it.get_global_id(0);
      if (i >= n || int(i) >= *cnt || spid[i] < 0) return;
      float th; int who;
      if (npcMarch(so[i], sd[i], sycl::fmin(range, stm[i]), th, who)) { spid[i] = -1; return; }  // blocked
      V3 nH;
      if (humanHit(so[i], sd[i], sycl::fmin(range, stm[i]), th, nH, nullptr, true)) spid[i] = -1;
    }));
  }
  // The errand item (scene.hpp itemHit): small kernels of its own, like the NPCs. Even its
  // bounding-sphere test inside scene() cost 0.3 ms a frame, and its code in sdfHit and
  // shadowSdf as much again (those kernels are at their register limit).
  void itemRays(int cur, const int *cnt, int bounce) {
    V3 *o = rayO_[cur], *d = rayD_[cur], *hn = hitN_; float *ht = hitT_; int *hm = hitMat_, *hmm = hitMM_;
    size_t n = n_;
    float range = bounce == 0 ? limits.primaryRange : limits.bounceRange;
    rec(14, q_.parallel_for(launch(), [=](sycl::nd_item<1> it) {
      size_t i = it.get_global_id(0);
      if (i >= n || int(i) >= *cnt) return;
      float th; V3 nh; int which;
      if (itemHit(o[i], d[i], hm[i] >= 0 ? ht[i] : range, th, nh, which)) { ht[i] = th; hm[i] = 17; hn[i] = nh; hmm[i] = which; }
    }));
  }
  void shadowItem(const int *cnt) {
    V3 *so = shO_, *sd = shD_; int *spid = shPid_; float *stm = shT_;
    size_t n = n_;
    float range = limits.shadowRange;
    rec(14, q_.parallel_for(launch(), [=](sycl::nd_item<1> it) {
      size_t i = it.get_global_id(0);
      if (i >= n || int(i) >= *cnt || spid[i] < 0) return;
      float th; V3 nh; int which;
      if (itemHit(so[i], sd[i], sycl::fmin(range, stm[i]), th, nh, which)) spid[i] = -1;  // blocked
    }));
  }
  // Character hits get their surface here, in a small kernel of their own: shade is a
  // big kernel at its register limit, and character code in it (per-lane lookups into
  // whichever character was hit) made it about 1.5 ms slower even with no character in view.
  void charSurface(int cur, const int *cnt, int bounce) {
    V3 *o = rayO_[cur], *d = rayD_[cur], *ca = charAlb_, *hn = hitN_; float *ht = hitT_; int *hm = hitMat_, *hmm = hitMM_;
    sycl::float2 *huv = hitUV_;
    size_t n = n_;
    const bool cam = bounce == 0, marked = bounce <= 1;  // (npcHit ran this bounce: it marks every ray's ca)
    rec(10, q_.parallel_for(launch(), [=](sycl::nd_item<1> it) [[sycl::reqd_sub_group_size(PVC_SDF_SG)]] {
      size_t i = it.get_global_id(0);
      if (i >= n || int(i) >= *cnt || (hm[i] != 7 && hm[i] != 17)) return;
      V3 p = o[i] + d[i] * ht[i];
      if (hm[i] == 17) {  // an item (hmm: which): matte; a glow (the forge's coals) as a spirit's is: albedo squared times a negative metallic
        const V3 g = itemGlow(p, hmm[i]);
        const float k = sycl::fmax(g.x, sycl::fmax(g.y, g.z));
        // (the coals' own colour dark: 0.3 of the glow's hue, so the sun on them doesn't wash them sandy; the glow scaled up to match)
        if (k > 0.f) { ca[i] = V3{sycl::sqrt(g.x / k), sycl::sqrt(g.y / k), sycl::sqrt(g.z / k)} * 0.3f; huv[i] = {-k / 0.09f, 1.f}; }
        else { const float sh = itemShine(p, hmm[i]); ca[i] = itemAlbedo(p, hmm[i]); huv[i] = {sh, sh > 0.f ? 0.03f : 1.f}; }  // (the magic mirror's glass: a true mirror)
        return;
      }
      if (marked && gWorld.get().humanN > 0 && ca[i].x >= 0.f) return;  // a MakeHuman body: npcHit shaded it (not what's in hand: those are marked -1)
      const CharacterSDF &ch = characterRef(hmm[i]);
#ifndef PVC_NOREFINE
      // Camera rays onto the exact surface: the grid's hit is up to a voxel off, more than an
      // eyelid is thick (eyes came out as random patches of lid and eyeball). A few steps of the
      // exact field along the ray; the normal again only if the point moved. Near characters
      // only (fine grids): further away the detail is smaller than a pixel.
      if (cam && ch.voxel < 0.015f) {  // (2.5x the 6 mm grid: within about 7 m)
        const V3 q0 = characterLocal(ch, o[i]), qd = characterLocal(ch, o[i] + d[i]) - q0;
        const float t = ht[i], lim = 1.5f * ch.voxel;
        float dt = 0.f, e = 1.f; int part;
        for (int k = 0; k < 4 && sycl::fabs(e) > 2e-4f; ++k) {
          e = characterNear(ch.prims, ch.bounds, ch.count, q0 + qd * (t + dt), part, 0.03f);
          if (k == 0 && sycl::fabs(e) <= 2e-4f) break;
          dt = sycl::clamp(dt + e, -lim, lim);
        }
        const bool moved = sycl::fabs(e) < 1e-3f && sycl::fabs(dt) > 2e-4f;
        if (moved) { ht[i] = t + dt; p = o[i] + d[i] * ht[i]; }
        if (moved) hn[i] = characterNormal(ch, p);
        if (part == kPartSkin) hn[i] = characterSoftNormal(ch, p, hn[i]);  // (seen rays only)
      }
#endif
      SurfaceProps s = characterSurface(ch, p, cam);
      ca[i] = s.albedo; huv[i] = {s.metallic, s.roughness};
    }));
  }
  // `mesh` is only used for its materials, so it works with either mesh backend.
  // Sun shadow map for the light shafts (see atmosphere.hpp). Each texel marches
  // down along -lightDir from where its ray enters the top of the world.
  // slice >= 0: the same launch also bakes that slice (rows) of the far map, with the back
  // buffer's own light and axes, first, so its longer columns start early. In a launch of
  // its own a slice cost 0.3 ms, however few its rows: the time was its slowest columns'
  // march, not the number of texels (the whole far map in one launch: 1.2 ms).
  void bakeSunShadow(float t, int slice) {
    float *m = shMap_;
    const FarShadow b = farBack_;
    float *fm = farMap_[farFrontIdx_ ^ 1];
    const int fRows = kShadowFarN / kShadowFarSlices, fj0 = slice * fRows;
    const int extra = slice >= 0 ? fRows * (kShadowFarN / kShadowN) : 0;  // launch rows of far texels
    rec(9, q_.parallel_for(sycl::nd_range<2>({size_t(kShadowN + extra), kShadowN}, {1, 256}), [=](sycl::nd_item<2> it) [[sycl::reqd_sub_group_size(PVC_SDF_SG)]] {
      int j = int(it.get_global_id(0)), i = int(it.get_global_id(1));
      const WorldState &w = gWorld.get();
      if (j < extra) {  // the far map: its columns march further (600 m out, so ground well below the near map's)
        const int k = j * kShadowN + i, fj = fj0 + k / kShadowFarN, fi = k % kShadowFarN;
        const V3 base = b.C + b.U * ((fi + 0.5f - 0.5f * kShadowFarN) * b.texel) + b.V * ((fj + 0.5f - 0.5f * kShadowFarN) * b.texel);
        const float s0 = sycl::clamp((w.terrain.top + 1.f - base.y) / b.L.y, 0.f, 600.f);
        const V3 ro = base + b.L * s0;
        int mat;
        const float dd = march(ro, b.L * -1.f, t, mat, 192, s0 + 700.f);
        // out of steps creeping along a slope the light grazes, march() calls it a hit up to
        // 0.004 x distance (metres here) above the ground: that's no occluder, only where it stopped
        int m2;
        if (mat >= 0 && scene(ro - b.L * dd, t, m2) > 0.3f) mat = -1;
        fm[size_t(fj) * kShadowFarN + fi] = dot(ro - b.L * dd - b.C, b.L) + (mat >= 0 ? 0.f : kMapMiss);
        return;
      }
      j -= extra;
      const SkyState &sk = w.sky;
      const V3 L = sk.lightDir;
      float &out = m[size_t(j) * kShadowN + i];
      if (L.y < 0.03f || sk.valley + sk.shaft <= 0.f) { out = -1e30f; return; }
      V3 base = sk.shC + sk.shU * ((i + 0.5f - 0.5f * kShadowN) * sk.shTexel) + sk.shV * ((j + 0.5f - 0.5f * kShadowN) * sk.shTexel);
      float s0 = sycl::clamp((w.terrain.top + 1.f - base.y) / L.y, 0.f, 600.f);  // far occluders beyond 600 m: ignored
      V3 ro = base + L * s0;
      int mat;
      float dd = march(ro, L * -1.f, t, mat, 128, s0 + 120.f);
      int m2;
      if (mat >= 0 && scene(ro - L * dd, t, m2) > 0.3f) mat = -1;  // (as above)
      out = dot(ro - L * dd - sk.shC, L) + (mat >= 0 ? 0.f : kMapMiss);  // (nothing found: lit down to there)
    }));
  }
  // Valley fog and light shafts along camera rays (before shading, which then
  // uses the dimmed throughput for whatever the ray hit).
  void fog(int cur, const int *cnt, float t, V3 *fogOut) {
    V3 *o = rayO_[cur], *d = rayD_[cur], *thrA = thr_, *rad = radiance;
    float *ht = hitT_; int *hm = hitMat_, *pidQ = rayPid_[cur]; uint32_t *rngA = rng_;
    size_t n = n_;
    rec(8, q_.parallel_for(launch(), [=](sycl::nd_item<1> it) [[sycl::reqd_sub_group_size(PVC_SDF_SG)]] {
      size_t i = it.get_global_id(0);
      if (i >= n || int(i) >= *cnt) return;
      const SkyState &sk = gWorld.get().sky;
      int pid = pidQ[i];
      V3 ro = o[i], rd = d[i];
      V3 ins{0, 0, 0};
      float T = 1.f;
      if (sk.valley + sk.shaft > 0.f) {
        Rng r{rngA[pid]};
        T = fogAlong(ro, rd, hm[i] < 0 ? 4000.f : ht[i], r.next(), t, ins);
        rngA[pid] = r.s;
      }
      smokeAlong(ro, rd, hm[i] < 0 ? 4000.f : ht[i], hashUnit(uint32_t(pid) * 747796405u + uint32_t(t * 977.f)), t, T, ins);  // the fire's smoke
      // aerial perspective (moved here from shade when the atmosphere pass runs):
      // haze toward hits, taking the horizon's color in that direction (grey under cloud)
      if (hm[i] >= 0 && sk.fog > 0.f) {
        float Th = sycl::exp(-sk.fog * ht[i]);
        V3 hz = norm(V3{rd.x, 0.06f, rd.z});
        ins = ins + cloudsAlong(ro, hz, skyColor(hz), 0.f, 0) * (T * (1.f - Th));
        T *= Th;
      }
      V3 thr = thrA[pid];
      rad[pid] = rad[pid] + mul(thr, ins);
      if (fogOut) fogOut[pid] = fogOut[pid] + mul(thr, ins);
      thrA[pid] = thr * T;
    }));
  }

  // Counting sort of the hit queue by material: perm_ lists queue slots grouped
  // by material, so a sub-group in `shade` mostly runs one material's code.
  // Work-group histograms in local memory keep global atomics to one per bin per group.
  static constexpr int kSortBins = 16;
  void sortByMaterial(const int *cnt) {
    int *hm = hitMat_, *perm = perm_, *bins = bins_, *offs = bins_ + kSortBins;
    size_t n = n_;
    auto key = [](int mat) { return sycl::clamp(mat + 1, 0, kSortBins - 1); };
    rec(13, q_.memset(bins, 0, sizeof(int) * kSortBins));
    rec(13, q_.submit([&](sycl::handler &h) {
      sycl::local_accessor<int, 1> lh(kSortBins, h);
      h.parallel_for(launch(), [=](sycl::nd_item<1> it) {
        size_t i = it.get_global_id(0); int l = int(it.get_local_id(0));
        if (l < kSortBins) lh[l] = 0;
        sycl::group_barrier(it.get_group());
        if (i < n && int(i) < *cnt)
          sycl::atomic_ref<int, sycl::memory_order::relaxed, sycl::memory_scope::work_group, sycl::access::address_space::local_space>(lh[key(hm[i])]).fetch_add(1);
        sycl::group_barrier(it.get_group());
        if (l < kSortBins && lh[l])
          sycl::atomic_ref<int, sycl::memory_order::relaxed, sycl::memory_scope::device, sycl::access::address_space::global_space>(bins[l]).fetch_add(lh[l]);
      });
    }));
    rec(13, q_.single_task([=] { int a = 0; for (int k = 0; k < kSortBins; ++k) { offs[k] = a; a += bins[k]; } }));
    rec(13, q_.submit([&](sycl::handler &h) {
      sycl::local_accessor<int, 1> lh(kSortBins, h), lb(kSortBins, h);
      h.parallel_for(launch(), [=](sycl::nd_item<1> it) {
        size_t i = it.get_global_id(0); int l = int(it.get_local_id(0));
        if (l < kSortBins) lh[l] = 0;
        sycl::group_barrier(it.get_group());
        bool act = i < n && int(i) < *cnt;
        int k = act ? key(hm[i]) : 0, rank = 0;
        if (act) rank = sycl::atomic_ref<int, sycl::memory_order::relaxed, sycl::memory_scope::work_group, sycl::access::address_space::local_space>(lh[k]).fetch_add(1);
        sycl::group_barrier(it.get_group());
        if (l < kSortBins && lh[l])
          lb[l] = sycl::atomic_ref<int, sycl::memory_order::relaxed, sycl::memory_scope::device, sycl::access::address_space::global_space>(offs[l]).fetch_add(lh[l]);
        sycl::group_barrier(it.get_group());
        if (act) perm[lb[k] + rank] = int(i);
      });
    }));
  }

  void shade(int cur, int nxt, int bounce, const int *cnt, int *nextCnt, int *shadowCnt, float t, MeshView mesh, GBufferView gb) {
    V3 *o = rayO_[cur], *d = rayD_[cur], *hn = hitN_; float *ht = hitT_; int *hm = hitMat_; int *pidQ = rayPid_[cur];
    sycl::float2 *huv = hitUV_; int *hmm = hitMM_; V3 *ca = charAlb_;
    const V3 *hdel = delValid_ && bounce == 0 ? hitDel_ : nullptr;
    const bool grassUp = this->grassUp;
    V3 *no = rayO_[nxt], *nd = rayD_[nxt]; int *npid = rayPid_[nxt];
    V3 *so = shO_, *sd = shD_, *sc = shC_; int *spid = shPid_; float *stm = shT_;
    V3 *thrA = thr_, *rad = radiance; uint32_t *rngA = rng_; int *specA = spec_;
    size_t n = n_;
    bool lastBounce = bounce == kMaxBounces - 1;
    const bool hazeDone = atmosphere;  // the fog pass already applied the haze
    const float off = limits.offset;
    const int *perm = matSort ? perm_ : nullptr;
    const bool probePass = probePass_;
    const int giStart = probePass ? 0 : probes_ ? giFrom : -1;
    const ProbeView gi = gi_;
    const float mapNear = limits.mapNear;
    LightResv *resCur = bounce == 0 && gb.pos ? resCur_ : nullptr;
    const LightResv *resPrev = resCur ? resPrev_ : nullptr;
    const Camera pc = prevCam_; const int rw = w_, rh = h_; const int maxM = restirMaxM;
    rec(5, q_.parallel_for(launch(WG_SHADE), [=](sycl::nd_item<1> it) PVC_SHADE_ATTR {
      size_t i = it.get_global_id(0);
      bool active = i < n && int(i) < *cnt;
      if (perm && active) i = size_t(perm[i]);
      bool wantShadow = false, alive = false;
      V3 shadowDir{0, 0, 0}, shadowC{0, 0, 0}, newO{0, 0, 0}, newD{0, 0, 0};
      float shadowMax = 1e30f;
      int pid = 0;
      if (active) {
        pid = pidQ[i];
        V3 thr = thrA[pid];
        Rng r{rngA[pid]};
        int mat = hm[i];
        V3 rd = d[i];
        auto add = [&](V3 c) {
          rad[pid] = rad[pid] + V3{sycl::fmin(c.x, 20.f), sycl::fmin(c.y, 20.f), sycl::fmin(c.z, 20.f)};
        };
        if (mat == -3) {
          add(mul(thr, hn[i]));  // distant land (farField)
        } else if (mat < 0) {
          // clouds: marched for camera and mirror rays, a cheap cover lookup for diffuse bounces
          bool full = specA[pid] != 0;
          float T;
          V3 c = cloudsAlong(o[i], rd, skyColor(rd), r.next(), full ? 32 : 0, &T);
          if (full) c = c + skyDirect(rd) * (T * T * T);  // stars and disks fade fast behind cloud
          add(mul(thr, c));
          if (gb.pos) { gb.z[pid] = -1.f; gb.alb[pid] = V3{1, 1, 1}; gb.gloss[pid] = 0.f; }
        } else {
          V3 p = o[i] + rd * ht[i], nn = hn[i];
          sycl::float2 uv = mat == 4 ? huv[i] : sycl::float2{0.f, 0.f};
          SurfaceProps sp = mat == 7 || mat == 17 ? SurfaceProps{ca[i], {0, 0, 0}, huv[i].x(), huv[i].y()}  // from charSurface
                                     : surfaceOf<false>(mesh, mat, p, uv.x(), uv.y(), mat == 4 ? hmm[i] : 0);
          if ((mat == 7 || mat == 17) && sp.metallic < 0.f) { sp.emissive = mul(sp.albedo, sp.albedo) * -sp.metallic; sp.metallic = 0.f; }  // a glowing body (a spirit's skin, hair: albedo squared keeps its hue)
          seasonSurface(sp, mat, p, nn);  // snow (winter)
          if (mat == 8) applyWater(sp, p, rd, nn, t);
          if (gWorld.get().sky.furnace) { sp.albedo = V3{1, 1, 1}; sp.metallic = 0.f; sp.emissive = V3{0, 0, 0}; }  // white furnace test
          if (gb.pos) {
            // One NaN normal would poison its neighbors' filter weights in every
            // denoiser pass (spreading black areas), so store a safe one. Under
            // -ffast-math a compare is the reliable test: NaN fails it at run time.
            bool okN = dot(nn, nn) > 0.5f;
            // grass blades and flowers (13, 16) face every way: next frame the same pixel lands on another
            // blade, and with its own normal the denoiser threw the history away (grainy meadows whenever the
            // camera moved). They are tagged who = -2: the denoiser's history test then uses the ground's up
            // and ignores the blade normal, while the spatial filter keeps the blade's own (blades stay sharp).
            const V3 gn = !okN ? V3{0, 1, 0} : nn;
            gb.pos[pid] = p; gb.n[pid] = gn; gb.z[pid] = ht[i];
            gb.alb[pid] = sp.albedo; gb.gloss[pid] = sp.metallic * (1.f - sp.roughness);
            if (gb.who) gb.who[pid] = mat == 7 ? hmm[i] : (mat == 13 || mat == 16) && grassUp ? -2 : -1;
            if (gb.prev) gb.prev[pid] = mat != 7 ? p : hdel && hdel[i].x < 1e29f ? p + hdel[i] : characterPrevPoint(hmm[i], p);
          }
          // aerial perspective: fog between the camera and the first hit
          const SkyState &sk = gWorld.get().sky;
          if (bounce == 0 && sk.fog > 0.f && !hazeDone) {
            float T = sycl::exp(-sk.fog * ht[i]);
            V3 hz = norm(V3{rd.x, 0.06f, rd.z});  // fog takes the horizon's color in that direction
            add(mul(thr, cloudsAlong(o[i], hz, skyColor(hz), 0.f, 0)) * (1.f - T));  // grey under cloud
            thr = thr * T;
          }
          // sampled lights were already counted by the previous bounce's shadow ray
          if (bounce == 0 || specA[pid] || !isSampledLight(mat)) add(mul(thr, sp.emissive));
          if (!endsPath(mat)) {  // orbs and the red sphere are pure emitters: the path ends there
            newO = p + nn * off;
            ScatterOut scat;
            // temporal light reuse: last frame's reservoir where this point was (a character's point moved
            // with the body), if it was the same surface
            LightResv prevR; const LightResv *pr = nullptr;
            if (resPrev) {
              const V3 P = mat != 7 ? p : hdel && hdel[i].x < 1e29f ? p + hdel[i] : characterPrevPoint(hmm[i], p);
              const float cpp = sycl::cos(pc.pitch);
              const V3 f{sycl::sin(pc.yaw) * cpp, sycl::sin(pc.pitch), sycl::cos(pc.yaw) * cpp};
              const V3 rr = norm(cross(V3{0, 1, 0}, f)), up = cross(f, rr), dd = P - pc.pos;
              const float cf = dot(dd, f);
              if (cf > 1e-3f) {
                const float px = (dot(dd, rr) / cf * camFocal(pc) * rh + rw) * 0.5f, py = (rh - dot(dd, up) / cf * camFocal(pc) * rh) * 0.5f;
                const int xx = int(sycl::floor(px)), yy = int(sycl::floor(py));
                if (xx >= 0 && yy >= 0 && xx < rw && yy < rh) {
                  prevR = resPrev[size_t(yy) * rw + xx];
                  // the same surface: within a few cm (grass and flowers: each frame lands on another blade, so
                  // the ground's plane and a wider reach, as the denoiser's history test)
                  const V3 dp = prevR.pos - P; const float tol = 0.03f * ht[i] + 0.02f;
                  const bool blade = mat == 13 || mat == 16;
                  if (blade ? sycl::fabs(dp.y) < 4.f * tol && dot(dp, dp) < 36.f * tol * tol : dot(dp, dp) < tol * tol) pr = &prevR;
                }
              }
            }
            alive = scatter(sp, p, rd, nn, t, thr, r, scat, pr, resCur ? &resCur[pid] : nullptr, maxM);
            newD = scat.dir;
            wantShadow = scat.wantShadow; shadowDir = scat.shadowDir; shadowMax = scat.shadowMax;
            shadowC = scat.sun ? scat.shadowC * cloudShadow(p, scat.shadowDir) : scat.shadowC;
            // Sun/moon light at a bounce: the sun shadow map (it holds terrain, trees, rocks) instead of
            // marching shadowSdf; the mesh, NPC and item passes still test the ray. Bounce light
            // is soft after the denoiser, so the map's 0.4 m texels don't show.
            float vis;
            // Not on characters and items: they're smaller than a few texels and would shadow
            // themselves (the map holds the player too).
            if (PVC_BOUNCE_MAP && bounce >= 1 && mat != 7 && mat != 17 && wantShadow && scat.sun && sunShadowMapped(sk, p, nn, vis)) {
              shadowC = shadowC * vis; shadowMax = kShadowMapped;
              if (!(vis > 0.f)) wantShadow = false;
            } else if (mapNear > 0.f && wantShadow && scat.sun && sunShadowMapped(sk, p + sk.lightDir * mapNear, nn, vis)) {
              // Camera hits (and characters, items): what's near still casts marched, sharp shadows;
              // beyond mapNear the map. A step along the light stays in the same texel, so the map
              // at p + L * mapNear answers "is anything further than that between p and the sun".
              shadowC = shadowC * vis; shadowMax = kShadowMappedFar;
              if (!(vis > 0.f)) wantShadow = false;
            }
            specA[pid] = scat.specular ? 1 : 0;
            // light probes: a diffuse bounce (any, for the probes' own rays) takes their light and ends here
            if (giStart >= 0 && alive && bounce >= giStart && (probePass || !scat.specular)) {
              V3 E{0, 0, 0};
#ifdef PVC_GI_DEBUG
              const int lvl = probeIrradiance(gi, p, nn, E, bounce == 0 && !probePass && pid == PVC_GI_DEBUG);
#else
              const int lvl = probeIrradiance(gi, p, nn, E);
#endif
              const bool got = lvl >= 0;
              if (got) add(mul(thr, E) * 0.31830989f);
              if (got || probePass) alive = false;  // (outside the probes: trace on)
#ifdef PVC_GI_DEBUG
              if (bounce == 0 && !probePass) add(lvl < 0 ? V3{4.f, 0.f, 0.f} : lvl == 1 ? V3{0.f, 1.f, 0.f} : lvl == 2 ? V3{0.f, 0.f, 1.f} : V3{0, 0, 0});
#endif
            }
          }
          if (probePass) alive = false;
          if (alive && bounce >= 1) {
            float pr = sycl::fmin(sycl::fmax(thr.x, sycl::fmax(thr.y, thr.z)), 0.95f);
            if (r.next() > pr) alive = false;
            else thr = thr * (1.f / pr);
          }
          if (lastBounce) alive = false;
        }
        thrA[pid] = thr;
        rngA[pid] = r.s;
      }
      auto g = it.get_group();
      int sSlot = wgAppend(g, wantShadow, shadowCnt);
      if (sSlot >= 0) { so[sSlot] = newO; sd[sSlot] = shadowDir; sc[sSlot] = shadowC; spid[sSlot] = pid; stm[sSlot] = shadowMax; }
      int rSlot = wgAppend(g, alive, nextCnt);
      if (rSlot >= 0) { no[rSlot] = newO; nd[rSlot] = newD; npid[rSlot] = pid; }
    }));
  }

#ifdef PVC_HAVE_EMBREE
  // Same as meshHit / shadowMesh, but traversal runs on the hardware RT units.
  // kEmbreeFeatures (triangles only) is a compile-time constant, so Embree's
  // traversal code is specialized without needing a specialization constant.
  void meshHitRT(int cur, const int *cnt, EmbreeView rt) {
    if (rt.hasAlpha) meshHitRTT<true>(cur, cnt, rt); else meshHitRTT<false>(cur, cnt, rt);
  }
  template <bool Alpha> void meshHitRTT(int cur, const int *cnt, EmbreeView rt) {
    V3 *o = rayO_[cur], *d = rayD_[cur], *hn = hitN_; float *ht = hitT_; int *hm = hitMat_;
    sycl::float2 *huv = hitUV_; int *hmm = hitMM_;
    size_t n = n_; auto range = launch();
    rec(3, q_.parallel_for(range, [=](sycl::nd_item<1> it) {
        size_t i = it.get_global_id(0);
        if (i >= n || int(i) >= *cnt) return;
        float tm; MeshHitInfo mh; V3 rd = d[i];
        if (embreeClosest<Alpha>(rt, o[i], rd, 1e30f, tm, mh)) {
          ht[i] = tm; hm[i] = 4; hn[i] = dot(mh.n, rd) > 0.f ? -mh.n : mh.n;
          huv[i] = {mh.tu, mh.tv}; hmm[i] = mh.mat;
        } else {
          ht[i] = 1e30f; hm[i] = -1;
        }
    }));
  }

  void shadowMeshRT(const int *cnt, EmbreeView rt) {
    if (rt.hasAlpha) shadowMeshRTT<true>(cnt, rt); else shadowMeshRTT<false>(cnt, rt);
  }
  template <bool Alpha> void shadowMeshRTT(const int *cnt, EmbreeView rt) {
    V3 *so = shO_, *sd = shD_; int *spid = shPid_; float *stm = shT_;
    size_t n = n_; auto range = launch();
    rec(6, q_.parallel_for(range, [=](sycl::nd_item<1> it) {
        size_t i = it.get_global_id(0);
        if (i >= n || int(i) >= *cnt) return;
        if (embreeOccluded<Alpha>(rt, so[i], sd[i], sycl::fmin(40.f, stm[i]))) spid[i] = -1;  // blocked
    }));
  }
  EmbreeView rt_{};
#endif

  void shadowMesh(const int *cnt, MeshView mesh) {
    V3 *so = shO_, *sd = shD_; int *spid = shPid_; float *stm = shT_;
    size_t n = n_;
    rec(6, q_.parallel_for(launch(), [=](sycl::nd_item<1> it) [[sycl::reqd_sub_group_size(PVC_MESH_SG)]] {
      size_t i = it.get_global_id(0);
      if (i >= n || int(i) >= *cnt) return;
      float tm = sycl::fmin(40.f, stm[i]); MeshHitInfo mh;
      if (traceMeshInline(mesh, so[i], sd[i], tm, mh, true)) spid[i] = -1;  // blocked
    }));
  }

  void shadowSdf(const int *cnt, float t, LightResv *resMark = nullptr) {
    V3 *so = shO_, *sd = shD_, *sc = shC_, *rad = radiance; int *spid = shPid_; float *stm = shT_;
    size_t n = n_;
    int steps = limits.shadowSteps; float range0 = limits.shadowRange;
    const float nearRange = limits.mapNear + 0.5f;  // (overlaps the map's bias)
    rec(7, q_.parallel_for(launch(), [=](sycl::nd_item<1> it) [[sycl::reqd_sub_group_size(PVC_SDF_SG)]] {
      size_t i = it.get_global_id(0);
      if (i >= n || int(i) >= *cnt) return;
      int pid = spid[i];
      if (pid < 0) return;
      int m;
      const float tMax = stm[i], range = sycl::fmin(range0, tMax == kShadowMappedFar ? nearRange : tMax);
      if (tMax == kShadowMapped) {  // already shadowed from the sun shadow map (shade)
        V3 c = sc[i];
        rad[pid] = rad[pid] + V3{sycl::fmin(c.x, 20.f), sycl::fmin(c.y, 20.f), sycl::fmin(c.z, 20.f)};
        if (resMark) resMark[pid].vis = 1;  // the reservoir's light was seen
        return;
      }
      // Shadow rays start on a surface, where the sphere bound is about 0, and creep away
      // from it; the pre-march's ray-directional step leaves the ground at once.
      const float tAlong = PVC_ALONG ? terrainAlong(so[i], sd[i], range) : -1e30f;
#ifdef PVC_STEPSTATS
      int taken = 0;
      march(so[i], sd[i], t, m, steps, range, &taken, tAlong);
      { stepAdd(4, (unsigned long long)taken); stepAdd(5, 1ull); }
#else
      march(so[i], sd[i], t, m, steps, range, nullptr, tAlong);
#endif
      if (m < 0) {  // grass the ray starts in can still shade it
        float tg; V3 ng; bool fl;
        if (grassOnRay(so[i], sd[i], sycl::fmin(2.f, tMax), -1, V3{0, 1, 0}, t, tg, ng, fl)) m = 13;
      }
      if (m < 0) {
        V3 c = sc[i];
        rad[pid] = rad[pid] + V3{sycl::fmin(c.x, 20.f), sycl::fmin(c.y, 20.f), sycl::fmin(c.z, 20.f)};
        if (resMark) resMark[pid].vis = 1;  // the reservoir's light was seen
      }
    }));
  }

  LightResv *res_[2] = {nullptr, nullptr}, *resCur_ = nullptr, *resPrev_ = nullptr;
  int resIdx_ = 0; bool hasPrev_ = false; Camera prevCam_{};
  sycl::queue &q_;
  int w_, h_;
  size_t n_;
  V3 *rayO_[2], *rayD_[2];
  int *rayPid_[2];
  float *hitT_; int *hitMat_; V3 *hitN_;
  V3 *hitDel_;  // character hits (npcHit): where the hit point was last frame, less where it is; x >= 1e29: the body's rigid motion
  sycl::float2 *hitUV_; int *hitMM_;  // mesh hits: texture coords and material index; character hits: (metallic, roughness) and which
  V3 *charAlb_;                       // character hits: albedo (charSurface)
  int *perm_ = nullptr, *bins_ = nullptr;   // matSort: sorted queue order, bin counts + offsets
  V3 *thr_; uint32_t *rng_;
  float *shT_;  // shadow rays: distance to the light (1e30 for the sun/moon)
  float *shMap_;
  float *farMap_[2] = {nullptr, nullptr};
  FarShadow farFront_, farBack_;
  int farFrontIdx_ = 0, farPhase_ = 0, farSlice_ = -1;
  int *spec_;  // per path: last bounce was a mirror (or camera) ray, so sky hits include the sun disk
  V3 *shO_, *shD_, *shC_; int *shPid_;
  int *counts_;
};
