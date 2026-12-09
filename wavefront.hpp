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
#include <algorithm>
#include <vector>

#ifndef PVC_SDF_SG
#define PVC_SDF_SG 32
#endif
#ifndef PVC_MESH_SG
#define PVC_MESH_SG 16
#endif

// How far and how many steps each kind of ray marches. The open world needs
// much longer rays than the gallery (see main.cpp).
struct MarchLimits {
  int primarySteps = 160; float primaryRange = 120.f;
  int bounceSteps = 96; float bounceRange = 60.f;
  int shadowSteps = 96; float shadowRange = 40.f;
  float offset = 0.003f;  // new rays start this far off the surface
};

class WavefrontPT {
 public:
  MarchLimits limits;
  int npcs = 0;  // NPCs drawn this frame (0: their passes are skipped)
  bool item = false;  // an errand item lies in the world (false: its passes are skipped)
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
    for (void *p : {(void *)hitT_, (void *)hitMat_, (void *)hitN_, (void *)hitUV_, (void *)hitMM_, (void *)charAlb_, (void *)thr_, (void *)rng_, (void *)spec_, (void *)shO_,
                    (void *)shD_, (void *)shPid_, (void *)shC_, (void *)shT_, (void *)radiance, (void *)counts_, (void *)shMap_, (void *)perm_, (void *)bins_})
      sycl::free(p, q_);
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
    // every (sample, bounce) has its own queue counters, so one memset resets them all
    rec(2, q_.memset(counts_, 0, sizeof(int) * kCntStride * spp));
    if (gb.fog) rec(2, q_.memset(gb.fog, 0, sizeof(V3) * n_));
    if (atmosphere) bakeSunShadow(t);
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
        if (npcs > 0 && b <= 1) npcHit(cur, cnt, b);  // seen and reflected; deeper diffuse bounces skip them (0.5 ms for little)
        if (item && b == 0) itemRays(cur, cnt, b);  // camera rays only: bounce light hardly sees small things (0.15 ms less)
        charSurface(cur, cnt);
        if (atmosphere && b == 0) fog(cur, cnt, t, gb.fog);
        if (matSort) sortByMaterial(cnt);
        shade(cur, nxt, b, cnt, rayCnt(s, b + 1), shCnt(s, b), t, mesh, (s == 0 && b == 0) ? gb : GBufferView{});
#ifdef PVC_HAVE_EMBREE
        if (useRT) shadowMeshRT(shCnt(s, b), rt_); else
#endif
        if (mesh.valid) shadowMesh(shCnt(s, b), mesh);
        if (npcs > 0) shadowNpc(shCnt(s, b));
        if (item && b == 0) shadowItem(shCnt(s, b));  // their shadows on what the camera sees
        shadowSdf(shCnt(s, b), t);
      }
    }
    return first;
  }

  V3 *radiance = nullptr;
  bool matSort = false;     // experiment (PVC_MATSORT=1): shade rays grouped by material, see FINDINGS
  bool atmosphere = false;  // open world: valley fog + light shafts (sky.valley / sky.shaft)
  const float *sunShadowMap() const { return shMap_; }

  bool useEmbree = false;  // hardware-RT mesh backend instead of our BVH (only with PVC_HAVE_EMBREE)
#ifdef PVC_HAVE_EMBREE
  void setEmbree(EmbreeView v) { rt_ = v; }
#endif

  // Per-stage GPU timing (only when the queue has profiling enabled).
  void printStageTimes(int frames) {
    if (!profile_ || evs_.empty()) return;
    static const char *names[] = {"clear", "generate", "counters", "meshHit", "sdfHit", "shade", "shadowMesh", "shadowSdf", "fog", "sunShadow", "chars", "npcHit", "shadowNpc", "matSort", "item"};
    double ms[15] = {};
    for (auto &[st, e] : evs_)
      ms[st] += (e.get_profiling_info<sycl::info::event_profiling::command_end>() -
                 e.get_profiling_info<sycl::info::event_profiling::command_start>()) * 1e-6;
    printf("  stages per frame:");
    for (int k = 0; k < 15; ++k) if (ms[k] > 0) printf(" %s %.2f |", names[k], ms[k] / frames);
    printf("\n");
    evs_.clear();
  }

 private:
  bool profile_ = false;
  std::vector<std::pair<int, sycl::event>> evs_;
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
    int steps = bounce == 0 ? limits.primarySteps : limits.bounceSteps;
    float range = bounce == 0 ? limits.primaryRange : limits.bounceRange;
    rec(4, q_.parallel_for(launch(), [=](sycl::nd_item<1> it) [[sycl::reqd_sub_group_size(PVC_SDF_SG)]] {
      size_t i = it.get_global_id(0);
      if (i >= n || int(i) >= *cnt) return;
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
        hm[i] = -1;  // miss: sky
      }  // else keep the mesh hit written by meshHit
      float tl = hm[i] >= 0 ? ht[i] : 1e30f; int ml; V3 nl;
      if (lampsHit(ro, rd, tl, ml, nl)) { ht[i] = tl; hm[i] = ml; hn[i] = nl; }  // lamps: analytic, cheap
    }));
  }

  // NPCs (see npcMarch): rays that pass the crowd's sphere march its grids up to the current hit.
  void npcHit(int cur, const int *cnt, int bounce) {
    V3 *o = rayO_[cur], *d = rayD_[cur], *hn = hitN_; float *ht = hitT_; int *hm = hitMat_, *hmm = hitMM_;
    size_t n = n_;
    float range = bounce == 0 ? limits.primaryRange : limits.bounceRange;
    rec(11, q_.parallel_for(launch(), [=](sycl::nd_item<1> it) {
      size_t i = it.get_global_id(0);
      if (i >= n || int(i) >= *cnt) return;
      V3 ro = o[i], rd = d[i];
      float th; int who;
      if (npcMarch(ro, rd, hm[i] >= 0 ? ht[i] : range, th, who)) {
        ht[i] = th; hm[i] = 7; hmm[i] = who;
        hn[i] = characterNormal(characterRef(who), ro + rd * th);
      }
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
      if (npcMarch(so[i], sd[i], sycl::fmin(range, stm[i]), th, who)) spid[i] = -1;  // blocked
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
  void charSurface(int cur, const int *cnt) {
    V3 *o = rayO_[cur], *d = rayD_[cur], *ca = charAlb_; float *ht = hitT_; int *hm = hitMat_, *hmm = hitMM_;
    sycl::float2 *huv = hitUV_;
    size_t n = n_;
    rec(10, q_.parallel_for(launch(), [=](sycl::nd_item<1> it) {
      size_t i = it.get_global_id(0);
      if (i >= n || int(i) >= *cnt || (hm[i] != 7 && hm[i] != 17)) return;
      const V3 p = o[i] + d[i] * ht[i];
      if (hm[i] == 17) { ca[i] = itemAlbedo(p, hmm[i]); huv[i] = {0.f, 1.f}; return; }  // an item (hmm: which): matte
      SurfaceProps s = characterSurface(characterRef(hmm[i]), p);
      ca[i] = s.albedo; huv[i] = {s.metallic, s.roughness};
    }));
  }
  // `mesh` is only used for its materials, so it works with either mesh backend.
  // Sun shadow map for the light shafts (see atmosphere.hpp). Each texel marches
  // down along -lightDir from where its ray enters the top of the world.
  void bakeSunShadow(float t) {
    float *m = shMap_;
    rec(9, q_.parallel_for(sycl::nd_range<2>({kShadowN, kShadowN}, {1, 256}), [=](sycl::nd_item<2> it) [[sycl::reqd_sub_group_size(PVC_SDF_SG)]] {
      int j = int(it.get_global_id(0)), i = int(it.get_global_id(1));
      const WorldState &w = gWorld.get();
      const SkyState &sk = w.sky;
      const V3 L = sk.lightDir;
      float &out = m[size_t(j) * kShadowN + i];
      if (L.y < 0.03f || sk.valley + sk.shaft <= 0.f) { out = -1e30f; return; }
      V3 base = sk.shC + sk.shU * ((i + 0.5f - 0.5f * kShadowN) * sk.shTexel) + sk.shV * ((j + 0.5f - 0.5f * kShadowN) * sk.shTexel);
      float s0 = sycl::clamp((w.terrain.top + 1.f - base.y) / L.y, 0.f, 600.f);  // far occluders beyond 600 m: ignored
      V3 ro = base + L * s0;
      int mat;
      float dd = march(ro, L * -1.f, t, mat, 128, s0 + 120.f);
      out = mat >= 0 ? dot(ro - L * dd - sk.shC, L) : -1e30f;
    }));
  }
  // Valley fog and light shafts along camera rays (before shading, which then
  // uses the dimmed throughput for whatever the ray hit).
  void fog(int cur, const int *cnt, float t, V3 *fogOut) {
    V3 *o = rayO_[cur], *d = rayD_[cur], *thrA = thr_, *rad = radiance;
    float *ht = hitT_; int *hm = hitMat_, *pidQ = rayPid_[cur]; uint32_t *rngA = rng_;
    size_t n = n_;
    rec(8, q_.parallel_for(launch(), [=](sycl::nd_item<1> it) {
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
    V3 *no = rayO_[nxt], *nd = rayD_[nxt]; int *npid = rayPid_[nxt];
    V3 *so = shO_, *sd = shD_, *sc = shC_; int *spid = shPid_; float *stm = shT_;
    V3 *thrA = thr_, *rad = radiance; uint32_t *rngA = rng_; int *specA = spec_;
    size_t n = n_;
    bool lastBounce = bounce == kMaxBounces - 1;
    const bool hazeDone = atmosphere;  // the fog pass already applied the haze
    const float off = limits.offset;
    const int *perm = matSort ? perm_ : nullptr;
    rec(5, q_.parallel_for(launch(WG_SHADE), [=](sycl::nd_item<1> it) {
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
        if (mat < 0) {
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
          if (mat == 8) applyWater(sp, p, rd, nn, t);
          if (gWorld.get().sky.furnace) { sp.albedo = V3{1, 1, 1}; sp.metallic = 0.f; sp.emissive = V3{0, 0, 0}; }  // white furnace test
          if (gb.pos) {
            // One NaN normal would poison its neighbors' filter weights in every
            // denoiser pass (spreading black areas), so store a safe one. Under
            // -ffast-math a compare is the reliable test: NaN fails it at run time.
            bool okN = dot(nn, nn) > 0.5f;
            gb.pos[pid] = p; gb.n[pid] = okN ? nn : V3{0, 1, 0}; gb.z[pid] = ht[i];
            gb.alb[pid] = sp.albedo; gb.gloss[pid] = sp.metallic * (1.f - sp.roughness);
            if (gb.who) gb.who[pid] = mat == 7 ? hmm[i] : -1;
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
            alive = scatter(sp, p, rd, nn, t, thr, r, scat);
            newD = scat.dir;
            wantShadow = scat.wantShadow; shadowDir = scat.shadowDir; shadowMax = scat.shadowMax;
            shadowC = scat.sun ? scat.shadowC * cloudShadow(p, scat.shadowDir) : scat.shadowC;
            specA[pid] = scat.specular ? 1 : 0;
          }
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

  void shadowSdf(const int *cnt, float t) {
    V3 *so = shO_, *sd = shD_, *sc = shC_, *rad = radiance; int *spid = shPid_; float *stm = shT_;
    size_t n = n_;
    int steps = limits.shadowSteps; float range0 = limits.shadowRange;
    rec(7, q_.parallel_for(launch(), [=](sycl::nd_item<1> it) [[sycl::reqd_sub_group_size(PVC_SDF_SG)]] {
      size_t i = it.get_global_id(0);
      if (i >= n || int(i) >= *cnt) return;
      int pid = spid[i];
      if (pid < 0) return;
      int m;
      const float tMax = stm[i], range = sycl::fmin(range0, tMax);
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
      }
    }));
  }

  sycl::queue &q_;
  int w_, h_;
  size_t n_;
  V3 *rayO_[2], *rayD_[2];
  int *rayPid_[2];
  float *hitT_; int *hitMat_; V3 *hitN_;
  sycl::float2 *hitUV_; int *hitMM_;  // mesh hits: texture coords and material index; character hits: (metallic, roughness) and which
  V3 *charAlb_;                       // character hits: albedo (charSurface)
  int *perm_ = nullptr, *bins_ = nullptr;   // matSort: sorted queue order, bin counts + offsets
  V3 *thr_; uint32_t *rng_;
  float *shT_;  // shadow rays: distance to the light (1e30 for the sun/moon)
  float *shMap_;
  int *spec_;  // per path: last bounce was a mirror (or camera) ray, so sky hits include the sun disk
  V3 *shO_, *shD_, *shC_; int *shPid_;
  int *counts_;
};
