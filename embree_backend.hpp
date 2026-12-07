// Embree 4 (SYCL) mesh backend: triangle traversal on the Max 1100's hardware
// ray tracing units.
//
// Our own BVH is memory-latency-bound once a mesh outgrows the L2 cache (4M
// triangles: ~25 ms of mesh work per 1080p frame). The RT units have their own
// BVH caches and keep many rays in flight, which is exactly that workload.
//
// Embree is built from source (third_party/embree-4.4.1-src): 4.5 needs the
// non-experimental ZE_extension_rtas, while this driver exposes
// ZE_experimental_rtas_builder (via libze-intel-gpu-raytracing).
#pragma once
#ifdef PVC_HAVE_EMBREE
#include <embree4/rtcore.h>
#include <cstdio>
#include <stdexcept>
#include <vector>
#include "mesh.hpp"

// Device-side view: everything a kernel needs to trace and shade a mesh hit.
struct EmbreeView {
  RTCTraversable trav = nullptr;
  const Tri *tris = nullptr;  // opaque triangles, then cutouts (see embreeTriIndex)
  int valid = 0;
  int hasAlpha = 0;           // any alpha-tested material: traversal runs the cutout filter
  MaterialView mats;
  unsigned nOpaque = 0;       // geometry 0 = opaque triangles, geometry 1 = cutouts (tris[nOpaque + primID])
};
static inline unsigned embreeTriIndex(const EmbreeView &e, unsigned geomID, unsigned primID) {
  return geomID == 1 ? e.nOpaque + primID : primID;
}

// Ray query context carrying what the cutout filter needs (Embree passes it through).
struct EmbreeAlphaCtx {
  RTCRayQueryContext ctx;  // must be first
  const Tri *tris;
  MaterialView mats;
  unsigned nOpaque;
};

// Called by the RT traversal for each candidate hit; rejecting it makes the
// ray continue as if the triangle had a hole there.
RTC_SYCL_INDIRECTLY_CALLABLE void embreeAlphaFilter(const RTCFilterFunctionNArguments *a) {
  const EmbreeAlphaCtx *c = (const EmbreeAlphaCtx *)a->context;
  // only geometry 1 (cutout triangles) is registered for filtering
  const Tri &t = c->tris[c->nOpaque + RTCHitN_primID(a->hit, a->N, 0)];
  if (!triAlphaPass(c->mats, t, RTCHitN_u(a->hit, a->N, 0), RTCHitN_v(a->hit, a->N, 0))) a->valid[0] = 0;
}

// Only triangles are used: telling Embree lets it compile out every other
// geometry type from the traversal code (smaller, faster kernels).
static constexpr RTCFeatureFlags kEmbreeFeatures = RTC_FEATURE_FLAG_TRIANGLE;
static constexpr RTCFeatureFlags kEmbreeFeaturesAlpha =
    RTCFeatureFlags(RTC_FEATURE_FLAG_TRIANGLE | RTC_FEATURE_FLAG_FILTER_FUNCTION_IN_ARGUMENTS);

class EmbreeScene {
 public:
  // mats: device material view (for normal maps and alpha cutouts); hostMats tells which are cutouts.
  EmbreeScene(sycl::queue &q, const std::vector<Tri> &tris, MaterialView mats, const std::vector<Material> &hostMats) : q_(q) {
    bool hasAlpha = false;
    for (const Tri &t : tris) if (hostMats[t.mat].alphaTested()) { hasAlpha = true; break; }
    if (!rtcIsSYCLDeviceSupported(q.get_device()))
      throw std::runtime_error("Embree: SYCL device not supported (driver ray tracing extensions missing?)");
    dev_ = rtcNewSYCLDevice(q.get_context(), "");
    if (!dev_) throw std::runtime_error(std::string("Embree: rtcNewSYCLDevice failed: ") + rtcGetErrorString(rtcGetDeviceError(nullptr)));
    rtcSetDeviceSYCLDevice(dev_, q.get_device());
    rtcSetDeviceErrorFunction(dev_, [](void *, RTCError code, const char *msg) {
      fprintf(stderr, "Embree error %d: %s\n", (int)code, msg ? msg : "");
    }, nullptr);

    scene_ = rtcNewScene(dev_);
    rtcSetSceneBuildQuality(scene_, RTC_BUILD_QUALITY_HIGH);
    if (hasAlpha) rtcSetSceneFlags(scene_, RTC_SCENE_FLAG_FILTER_FUNCTION_IN_ARGUMENTS);
    // Opaque triangles first, then cutouts, each set in its own geometry: only
    // the cutout geometry enables filtering, which marks its triangles
    // non-opaque in the hardware BVH. Opaque triangles keep the pure fixed-function path.
    std::vector<Tri> sorted;
    sorted.reserve(tris.size());
    for (const Tri &t : tris) if (!hostMats[t.mat].alphaTested()) sorted.push_back(t);
    const unsigned nOpaque = unsigned(sorted.size());
    for (const Tri &t : tris) if (hostMats[t.mat].alphaTested()) sorted.push_back(t);
    auto addGeometry = [&](size_t first, size_t n, unsigned geomID, bool cutout) {
      RTCGeometry g = rtcNewGeometry(dev_, RTC_GEOMETRY_TYPE_TRIANGLE);
      float *v = (float *)rtcSetNewGeometryBuffer(g, RTC_BUFFER_TYPE_VERTEX, 0, RTC_FORMAT_FLOAT3, 3 * sizeof(float), 3 * n);
      unsigned *ix = (unsigned *)rtcSetNewGeometryBuffer(g, RTC_BUFFER_TYPE_INDEX, 0, RTC_FORMAT_UINT3, 3 * sizeof(unsigned), n);
      for (size_t i = 0; i < n; ++i) {
        const Tri &t = sorted[first + i];
        const V3 p[3] = {t.v0, t.v1, t.v2};
        for (int k = 0; k < 3; ++k) { v[9 * i + 3 * k] = p[k].x; v[9 * i + 3 * k + 1] = p[k].y; v[9 * i + 3 * k + 2] = p[k].z; }
        ix[3 * i] = unsigned(3 * i); ix[3 * i + 1] = unsigned(3 * i + 1); ix[3 * i + 2] = unsigned(3 * i + 2);
      }
      if (cutout) rtcSetGeometryEnableFilterFunctionFromArguments(g, true);
      rtcCommitGeometry(g);
      rtcAttachGeometryByID(scene_, g, geomID);
      rtcReleaseGeometry(g);
    };
    // geometry 0 always exists (possibly empty) so cutouts are always geometry 1
    addGeometry(0, nOpaque, 0, false);
    if (hasAlpha) addGeometry(nOpaque, sorted.size() - nOpaque, 1, true);
    rtcCommitScene(scene_);  // builds the BVH and uploads it to the GPU

    tris_ = sycl::malloc_device<Tri>(sorted.size(), q_);
    q_.memcpy(tris_, sorted.data(), sizeof(Tri) * sorted.size()).wait();
    view_ = {rtcGetSceneTraversable(scene_), tris_, 1, hasAlpha ? 1 : 0, mats, nOpaque};
  }
  ~EmbreeScene() {
    q_.wait();
    if (tris_) sycl::free(tris_, q_);
    if (scene_) rtcReleaseScene(scene_);
    if (dev_) rtcReleaseDevice(dev_);
  }
  EmbreeView view() const { return view_; }

 private:
  sycl::queue &q_;
  RTCDevice dev_ = nullptr;
  RTCScene scene_ = nullptr;
  Tri *tris_ = nullptr;
  EmbreeView view_;
};

// ---- device-side helpers -----------------------------------------------------
// Alpha: compile-time choice of traversal variant. Embree specializes its
// traversal on the feature mask; a runtime branch between the two compiled
// both into one kernel and made opaque meshes 2.4x slower.
template <bool Alpha>
static inline bool embreeClosest(const EmbreeView &e, V3 ro, V3 rd, float tmax, float &tOut, MeshHitInfo &hit) {
  RTCIntersectArguments args;
  rtcInitIntersectArguments(&args);
  args.feature_mask = kEmbreeFeatures;
  EmbreeAlphaCtx ctx;
  if constexpr (Alpha) {
    rtcInitRayQueryContext(&ctx.ctx);
    ctx.tris = e.tris; ctx.mats = e.mats; ctx.nOpaque = e.nOpaque;
    args.context = &ctx.ctx;
    args.filter = embreeAlphaFilter;
    args.feature_mask = kEmbreeFeaturesAlpha;
  }
  RTCRayHit rh;
  rh.ray.org_x = ro.x; rh.ray.org_y = ro.y; rh.ray.org_z = ro.z;
  rh.ray.dir_x = rd.x; rh.ray.dir_y = rd.y; rh.ray.dir_z = rd.z;
  rh.ray.tnear = 1e-4f; rh.ray.tfar = tmax; rh.ray.time = 0.f; rh.ray.mask = 0xFFFFFFFFu; rh.ray.flags = 0;
  rh.hit.geomID = RTC_INVALID_GEOMETRY_ID; rh.hit.instID[0] = RTC_INVALID_GEOMETRY_ID;
  rtcTraversableIntersect1(e.trav, &rh, &args);
  if (rh.hit.geomID == RTC_INVALID_GEOMETRY_ID) return false;
  tOut = rh.ray.tfar;
  hit = meshHitInfo(e.tris[embreeTriIndex(e, rh.hit.geomID, rh.hit.primID)], rh.hit.u, rh.hit.v, e.mats);
  return true;
}

template <bool Alpha>
static inline bool embreeOccluded(const EmbreeView &e, V3 ro, V3 rd, float tmax) {
  RTCOccludedArguments args;
  rtcInitOccludedArguments(&args);
  args.feature_mask = kEmbreeFeatures;
  EmbreeAlphaCtx ctx;
  if constexpr (Alpha) {
    rtcInitRayQueryContext(&ctx.ctx);
    ctx.tris = e.tris; ctx.mats = e.mats; ctx.nOpaque = e.nOpaque;
    args.context = &ctx.ctx;
    args.filter = embreeAlphaFilter;
    args.feature_mask = kEmbreeFeaturesAlpha;
  }
  RTCRay r;
  r.org_x = ro.x; r.org_y = ro.y; r.org_z = ro.z;
  r.dir_x = rd.x; r.dir_y = rd.y; r.dir_z = rd.z;
  r.tnear = 1e-4f; r.tfar = tmax; r.time = 0.f; r.mask = 0xFFFFFFFFu; r.flags = 0;
  rtcTraversableOccluded1(e.trav, &r, &args);
  return r.tfar < 0.f;  // Embree sets tfar = -inf when occluded
}
#endif  // PVC_HAVE_EMBREE
