// Mesh -> signed distance field baking, entirely on the PVC.
//
// Every voxel of an R^3 grid is an independent work-item (R=128: 2M of them):
//   distance  nearest-triangle query through our BVH (point-AABB pruning)
//   sign      inside/outside by ray parity, majority vote over 3 directions
//             (robust to small holes in not-quite-watertight meshes)
//   color     the mesh material's albedo (incl. texture) at the closest point
//
// The result is sampled with trilinear filtering by the SDF world (scene()),
// so a baked prop can be instanced any number of times for the cost of a few
// grid reads per march step, and it collides like any other SDF.
#pragma once
#include "mesh.hpp"
#include <chrono>
#include <cstdio>

// Device view of a baked grid. Coordinates are local to the mesh center.
struct BakedSDFView {
  // (no default initializers: it lives inside a device_global, which needs a trivial type)
  const sycl::half *dist;  // res^3 signed distances (local units), fp16: half the memory traffic
  const uint32_t *color;   // res^3 albedo, packed RGBA8 (sqrt-encoded for precision in the darks)
  V3 lo;              // grid min corner (local)
  V3 half;            // half extent of the mesh's own bounds (for the cheap far test)
  float voxel;        // voxel size (local units)
  int res;
};

// ---- geometry helpers (host + device) ----------------------------------------

// Closest point on triangle (a,b,c) to p (Ericson, RTCD 5.1.5).
// Also returns barycentric weights of b (u) and c (v).
static inline V3 closestPtTri(V3 p, V3 a, V3 b, V3 c, float &u, float &v) {
  V3 ab = b - a, ac = c - a, ap = p - a;
  float d1 = dot(ab, ap), d2 = dot(ac, ap);
  if (d1 <= 0.f && d2 <= 0.f) { u = 0; v = 0; return a; }
  V3 bp = p - b; float d3 = dot(ab, bp), d4 = dot(ac, bp);
  if (d3 >= 0.f && d4 <= d3) { u = 1; v = 0; return b; }
  float vc = d1 * d4 - d3 * d2;
  if (vc <= 0.f && d1 >= 0.f && d3 <= 0.f) { float t = d1 / (d1 - d3); u = t; v = 0; return a + ab * t; }
  V3 cp = p - c; float d5 = dot(ab, cp), d6 = dot(ac, cp);
  if (d6 >= 0.f && d5 <= d6) { u = 0; v = 1; return c; }
  float vb = d5 * d2 - d1 * d6;
  if (vb <= 0.f && d2 >= 0.f && d6 <= 0.f) { float t = d2 / (d2 - d6); u = 0; v = t; return a + ac * t; }
  float va = d3 * d6 - d5 * d4;
  if (va <= 0.f && (d4 - d3) >= 0.f && (d5 - d6) >= 0.f) {
    float t = (d4 - d3) / ((d4 - d3) + (d5 - d6)); u = 1.f - t; v = t; return b + (c - b) * t;
  }
  float den = 1.f / (va + vb + vc);
  u = vb * den; v = vc * den;
  return a + ab * u + ac * v;
}

static inline float pointAABBDist2(V3 p, V3 lo, V3 hi) {
  V3 d{sycl::fmax(sycl::fmax(lo.x - p.x, 0.f), p.x - hi.x), sycl::fmax(sycl::fmax(lo.y - p.y, 0.f), p.y - hi.y),
       sycl::fmax(sycl::fmax(lo.z - p.z, 0.f), p.z - hi.z)};
  return dot(d, d);
}

// Nearest triangle to p via the BVH. Returns squared distance; tri/u/v of the closest point.
static inline float meshNearest(const MeshView &m, V3 p, int &bestTri, float &bu, float &bv) {
  float best = 1e30f; bestTri = -1;
  uint32_t stack[PVC_BVH_STACK]; int sp = 0; uint32_t node = 0;
  while (true) {
    const BVHNode n = m.nodes[node];
    if (n.count > 0) {
      for (uint32_t i = 0; i < n.count; ++i) {
        const TriPos t = m.pos[n.leftFirst + i];
        if (t._p0 != 0.f) continue;  // cutout cards are thinner than a voxel: not baked
        float u, v;
        V3 c = closestPtTri(p, t.v0, t.v0 + t.e1, t.v0 + t.e2, u, v);
        V3 d = p - c; float d2 = dot(d, d);
        if (d2 < best) { best = d2; bestTri = int(n.leftFirst + i); bu = u; bv = v; }
      }
      if (sp == 0) break;
      node = stack[--sp];
      continue;
    }
    uint32_t c1 = n.leftFirst, c2 = c1 + 1;
    float a1 = pointAABBDist2(p, m.nodes[c1].bmin, m.nodes[c1].bmax);
    float a2 = pointAABBDist2(p, m.nodes[c2].bmin, m.nodes[c2].bmax);
    if (a1 > a2) { float tf = a1; a1 = a2; a2 = tf; uint32_t ti = c1; c1 = c2; c2 = ti; }
    if (a1 >= best) { if (sp == 0) break; node = stack[--sp]; continue; }
    node = c1;
    if (a2 < best && sp < PVC_BVH_STACK) stack[sp++] = c2;
  }
  return best;
}

// Number of triangle crossings along an infinite ray (for inside/outside parity).
static inline int meshCountHits(const MeshView &m, V3 ro, V3 rd) {
  V3 inv{1.f / rd.x, 1.f / rd.y, 1.f / rd.z};  // directions below are never axis-aligned
  uint32_t stack[PVC_BVH_STACK]; int sp = 0; uint32_t node = 0; int hits = 0;
  if (rayAABB(m.nodes[0].bmin, m.nodes[0].bmax, ro, inv, 1e30f) >= 1e30f) return 0;
  while (true) {
    const BVHNode n = m.nodes[node];
    if (n.count > 0) {
      for (uint32_t i = 0; i < n.count; ++i) {
        const TriPos t = m.pos[n.leftFirst + i];
        if (t._p0 != 0.f) continue;  // cutout cards (leaves, fences) are not baked (see meshNearest)
        V3 pv = cross(rd, t.e2);
        float det = dot(t.e1, pv);
        if (sycl::fabs(det) < 1e-12f) continue;
        float id = 1.f / det;
        V3 s = ro - t.v0;
        float u = dot(s, pv) * id;
        if (u < 0.f || u > 1.f) continue;
        V3 qv = cross(s, t.e1);
        float v = dot(rd, qv) * id;
        if (v < 0.f || u + v > 1.f) continue;
        if (dot(t.e2, qv) * id > 0.f) ++hits;
      }
      if (sp == 0) break;
      node = stack[--sp];
      continue;
    }
    uint32_t c1 = n.leftFirst, c2 = c1 + 1;
    bool h1 = rayAABB(m.nodes[c1].bmin, m.nodes[c1].bmax, ro, inv, 1e30f) < 1e30f;
    bool h2 = rayAABB(m.nodes[c2].bmin, m.nodes[c2].bmax, ro, inv, 1e30f) < 1e30f;
    if (h1) { node = c1; if (h2 && sp < PVC_BVH_STACK) stack[sp++] = c2; }
    else if (h2) node = c2;
    else { if (sp == 0) break; node = stack[--sp]; }
  }
  return hits;
}

// ---- bake (host-driven, runs on the GPU) ------------------------------------
class BakedSDF {
 public:
  // `mesh` must be the device view of a mesh with a built BVH; lo/hi its bounds.
  BakedSDF(sycl::queue &q, const MeshView &mesh, V3 lo, V3 hi, int res) : q_(q) {
    V3 center = (lo + hi) * 0.5f, ext = hi - lo;
    float maxExt = std::max(ext.x, std::max(ext.y, ext.z));
    float pad = maxExt * 0.06f;                       // room for the field outside the surface
    float voxel = (maxExt + 2 * pad) / float(res - 1);
    V3 glo = lo - center - V3{pad, pad, pad};
    size_t n = size_t(res) * res * res;
    dist_ = sycl::malloc_device<sycl::half>(n, q_);
    color_ = sycl::malloc_device<uint32_t>(n, q_);
    view_ = {dist_, color_, glo, ext * 0.5f, voxel, res};

    sycl::half *dist = dist_; uint32_t *col = color_; MeshView m = mesh;
    auto t0 = std::chrono::steady_clock::now();
    q_.parallel_for(sycl::range<3>(res, res, res), [=](sycl::item<3> it) {
      int z = int(it.get_id(0)), y = int(it.get_id(1)), x = int(it.get_id(2));
      V3 p = center + glo + V3{float(x), float(y), float(z)} * voxel;  // world position of this voxel
      int tri; float u = 0, v = 0;
      float d = sycl::sqrt(meshNearest(m, p, tri, u, v));
      const V3 dirs[3] = {norm(V3{1.f, 0.131f, 0.071f}), norm(V3{-0.113f, 1.f, 0.173f}), norm(V3{0.071f, -0.193f, -1.f})};
      int inside = 0;
      for (int k = 0; k < 3; ++k) inside += meshCountHits(m, p, dirs[k]) & 1;
      size_t idx = (size_t(z) * res + y) * res + x;
      dist[idx] = sycl::half(inside >= 2 ? -d : d);
      V3 albedo{0.7f, 0.7f, 0.7f};
      if (tri >= 0) {
        const Tri &t = m.tris[tri];
        float w = 1.f - u - v;
        float tu = t.uv[0] * w + t.uv[2] * u + t.uv[4] * v, tv = t.uv[1] * w + t.uv[3] * u + t.uv[5] * v;
        albedo = evalMaterial(m.mats, t.mat, tu, tv).albedo;
      }
      auto q8 = [](float c) { return uint32_t(sycl::clamp(sycl::sqrt(c), 0.f, 1.f) * 255.f + 0.5f); };
      col[idx] = q8(albedo.x) | (q8(albedo.y) << 8) | (q8(albedo.z) << 16);
    }).wait();
    float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
    printf("SDF bake: %d^3 voxels (%.1f M) on the GPU in %.1f ms\n", res, n / 1e6, ms);
  }
  ~BakedSDF() { q_.wait(); sycl::free(dist_, q_); sycl::free(color_, q_); }
  BakedSDFView view() const { return view_; }

 private:
  sycl::queue &q_;
  sycl::half *dist_ = nullptr; uint32_t *color_ = nullptr;
  BakedSDFView view_{};
};

// ---- sampling (device) -------------------------------------------------------
static inline float bakedFetch(const BakedSDFView &b, int x, int y, int z) {
  x = sycl::clamp(x, 0, b.res - 1); y = sycl::clamp(y, 0, b.res - 1); z = sycl::clamp(z, 0, b.res - 1);
  return float(b.dist[(size_t(z) * b.res + y) * b.res + x]);
}

// Signed distance at local point q (trilinear). Far from the prop only the
// box distance is used: it is a valid lower bound, and skips the grid reads.
// Beyond `marginVoxels` outside the model's bounds, the distance to the bounds box
// (a cheap lower bound). Rendering uses 2; collision uses 6 (the grid's padding
// is about 6.8 voxels), so the air under a roof's eaves doesn't count as solid.
static inline float bakedDistance(const BakedSDFView &b, V3 q, float marginVoxels = 2.f) {
  V3 a{sycl::fabs(q.x) - b.half.x, sycl::fabs(q.y) - b.half.y, sycl::fabs(q.z) - b.half.z};
  float boxD = len(vmax(a, V3{0, 0, 0}));
  float margin = b.voxel * marginVoxels;
  if (boxD > margin) return boxD;
  V3 g = (q - b.lo) * (1.f / b.voxel);
  float gmax = float(b.res - 1);
  V3 gc{sycl::clamp(g.x, 0.f, gmax), sycl::clamp(g.y, 0.f, gmax), sycl::clamp(g.z, 0.f, gmax)};
  int x = int(sycl::floor(gc.x)), y = int(sycl::floor(gc.y)), z = int(sycl::floor(gc.z));
  float fx = gc.x - x, fy = gc.y - y, fz = gc.z - z;
  auto lerp = [](float p, float r, float t) { return p + (r - p) * t; };
  float c00 = lerp(bakedFetch(b, x, y, z), bakedFetch(b, x + 1, y, z), fx);
  float c10 = lerp(bakedFetch(b, x, y + 1, z), bakedFetch(b, x + 1, y + 1, z), fx);
  float c01 = lerp(bakedFetch(b, x, y, z + 1), bakedFetch(b, x + 1, y, z + 1), fx);
  float c11 = lerp(bakedFetch(b, x, y + 1, z + 1), bakedFetch(b, x + 1, y + 1, z + 1), fx);
  return lerp(lerp(c00, c10, fy), lerp(c01, c11, fy), fz);
}

static inline V3 bakedColor(const BakedSDFView &b, V3 q) {
  V3 g = (q - b.lo) * (1.f / b.voxel);
  int x = sycl::clamp(int(g.x + 0.5f), 0, b.res - 1), y = sycl::clamp(int(g.y + 0.5f), 0, b.res - 1),
      z = sycl::clamp(int(g.z + 0.5f), 0, b.res - 1);
  uint32_t c = b.color[(size_t(z) * b.res + y) * b.res + x];
  auto ch = [](uint32_t v) { float f = float(v & 255u) * (1.f / 255.f); return f * f; };
  return {ch(c), ch(c >> 8), ch(c >> 16)};
}
