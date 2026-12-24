// Triangle meshes for the compute renderer:
//   - host side: OBJ loader, procedural test mesh, binned-SAH BVH builder
//   - device side: BVH traversal (closest-hit and any-hit) running on the shader cores
//
// This is the "own BVH in SYCL" path. It is also the fallback if Embree's
// hardware-RT path is unavailable.
#pragma once
#include "vecmath.hpp"
#include "materials.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <utility>
#include <tbb/blocked_range.h>
#include <tbb/parallel_for.h>
#include <tbb/parallel_invoke.h>
#include <tbb/parallel_reduce.h>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#ifndef PVC_BVH_STACK
#define PVC_BVH_STACK 64
#endif

// One triangle with per-vertex normals, texture coordinates and a material
// index (into MaterialSet; 0 = default). Stored in BVH leaf order.
struct Tri {
  V3 v0, v1, v2, n0, n1, n2;
  float uv[6] = {0, 0, 0, 0, 0, 0};  // (u,v) per vertex
  int mat = 0;
};

// What a mesh hit returns for shading.
struct MeshHitInfo { V3 n; float tu, tv; int mat; int tri = -1; float bu = 0.f, bv = 0.f; };  // (tri, bu, bv: which triangle and where in it)

static inline void triUV(const Tri &t, float u, float v, float &tu, float &tv) {
  float w = 1.f - u - v;
  tu = t.uv[0] * w + t.uv[2] * u + t.uv[4] * v;
  tv = t.uv[1] * w + t.uv[3] * u + t.uv[5] * v;
}

// Alpha cutout test at barycentrics (u, v) of triangle t.
static inline bool triAlphaPass(const MaterialView &mv, const Tri &t, float u, float v) {
  float tu, tv; triUV(t, u, v, tu, tv);
  return alphaPass(mv, t.mat, tu, tv);
}

// Interpolate shading attributes at barycentrics (u, v) of triangle t, and
// apply the material's normal map. The tangent frame comes from the
// triangle's own position/UV derivatives, so meshes need no stored tangents.
static inline MeshHitInfo meshHitInfo(const Tri &t, float u, float v, const MaterialView &mv) {
  float w = 1.f - u - v;
  MeshHitInfo h;
  h.n = norm(t.n0 * w + t.n1 * u + t.n2 * v);
  triUV(t, u, v, h.tu, h.tv);
  h.mat = t.mat;
  if (mv.mats) {
    const Material &m = mv.mats[t.mat];
#ifndef PVC_NO_NORMALMAP
    if (m.normTex >= 0) {
      V3 dp1 = t.v1 - t.v0, dp2 = t.v2 - t.v0;
      float du1 = t.uv[2] - t.uv[0], dv1 = t.uv[3] - t.uv[1], du2 = t.uv[4] - t.uv[0], dv2 = t.uv[5] - t.uv[1];
      float det = du1 * dv2 - du2 * dv1;
      if (sycl::fabs(det) > 1e-12f) {
        float r = 1.f / det;
        V3 T = (dp1 * dv2 - dp2 * dv1) * r;   // dP/du
        V3 B = (dp2 * du1 - dp1 * du2) * r;   // dP/dv
        T = T - h.n * dot(h.n, T);            // Gram-Schmidt against the shading normal
        float tl = dot(T, T);
        if (tl > 1e-20f) {
          T = T * sycl::rsqrt(tl);
          // glTF: normal map +Y is "up" in the image, i.e. towards -v
          V3 Bn = cross(h.n, T);
          if (dot(Bn, B) > 0.f) Bn = -Bn;
          V3 tn = sampleTex(mv, m.normTex, h.tu, h.tv) * 2.f - V3{1, 1, 1};
          tn.x *= m.normScale; tn.y *= m.normScale;
          V3 nn = T * tn.x + Bn * tn.y + h.n * tn.z;
          if (dot(nn, nn) > 1e-12f) h.n = norm(nn);
        }
      }
    }
#endif
  }
  return h;
}

// 32-byte node. Leaf: count > 0, leftFirst = first triangle.
// Interior: count == 0, children at leftFirst and leftFirst + 1.
struct BVHNode { V3 bmin; uint32_t leftFirst; V3 bmax; uint32_t count; };

struct MeshHost {
  std::vector<Tri> tris;
  std::vector<BVHNode> nodes;
};

// What device code sees (plain pointers into USM device memory).
// Intersection-only triangle data (48 bytes, vs 72 for Tri): what BVH traversal touches.
// Normals live in the full Tri array and are read once, for the final hit.
// Halving the bytes per triangle test matters because large meshes are far
// bigger than the GPU's L2 cache, so traversal is memory-bound.
// Padded to 48 bytes / 16-byte aligned so each field is one aligned vector
// load. (A packed 36-byte version was only 4-byte aligned, forced scalar
// gathers, and made the megakernel 2.4x slower.)
struct alignas(16) TriPos { V3 v0; float _p0; V3 e1; float _p1; V3 e2; float _p2; };

struct MeshView {
  const BVHNode *nodes = nullptr;
  const TriPos *pos = nullptr;  // leaf-ordered, parallel to tris
  const Tri *tris = nullptr;    // full data (normals, uvs, material) for shading the hit
  int valid = 0;
  MaterialView mats;            // shared by every mesh backend
};

// _p0 doubles as a flag: 1 = the triangle's material is alpha-tested, so a
// candidate hit must check the texture before it counts. Opaque triangles
// (the common case) never touch the material data during traversal.
inline std::vector<TriPos> makeTriPos(const std::vector<Tri> &tris, const std::vector<Material> &mats) {
  std::vector<TriPos> out(tris.size());
  for (size_t i = 0; i < tris.size(); ++i)
    out[i] = {tris[i].v0, mats[tris[i].mat].alphaTested() ? 1.f : 0.f, tris[i].v1 - tris[i].v0, 0.f, tris[i].v2 - tris[i].v0, 0.f};
  return out;
}

// ---------------------------------------------------------------------------
// Host: mesh sources
// ---------------------------------------------------------------------------

// Rotate a mesh about the Y axis (degrees): positions and normals.
inline void rotateMeshY(std::vector<Tri> &tris, float degrees) {
  float a = degrees * 3.14159265f / 180.f, c = std::cos(a), sn = std::sin(a);
  auto r = [&](V3 v) { return V3{c * v.x + sn * v.z, v.y, -sn * v.x + c * v.z}; };
  for (auto &t : tris) {
    t.v0 = r(t.v0); t.v1 = r(t.v1); t.v2 = r(t.v2);
    t.n0 = r(t.n0); t.n1 = r(t.n1); t.n2 = r(t.n2);
  }
}

// Fit a mesh into a box of size `size` (largest extent) centered at `center`.
inline void fitMesh(std::vector<Tri> &tris, V3 center, float size) {
  V3 lo{FLT_MAX, FLT_MAX, FLT_MAX}, hi{-FLT_MAX, -FLT_MAX, -FLT_MAX};
  for (auto &t : tris) for (V3 v : {t.v0, t.v1, t.v2}) { lo = vmin(lo, v); hi = vmax(hi, v); }
  V3 c = (lo + hi) * 0.5f, e = hi - lo;
  float s = size / std::max(e.x, std::max(e.y, e.z));
  for (auto &t : tris) {
    t.v0 = (t.v0 - c) * s + center; t.v1 = (t.v1 - c) * s + center; t.v2 = (t.v2 - c) * s + center;
  }
}

// (p,q) torus knot swept with a circular tube: a smooth, self-occluding test mesh.
inline std::vector<Tri> makeTorusKnot(int segs = 1024, int sides = 32, int p = 2, int q = 3,
                                      float R = 1.0f, float r = 0.4f, float tube = 0.16f) {
  auto curve = [&](float t) {
    float rr = R + r * std::cos(q * t);
    return V3{rr * std::cos(p * t), r * std::sin(q * t), rr * std::sin(p * t)};
  };
  std::vector<V3> pos((size_t)segs * sides), nrm((size_t)segs * sides);
  for (int i = 0; i < segs; ++i) {
    float t = 6.2831853f * i / segs, dt = 1e-3f;
    V3 c = curve(t), T = norm(curve(t + dt) - curve(t - dt));
    V3 B = norm(cross(T, curve(t + dt) + curve(t - dt) - c * 2.f));  // binormal from curvature
    V3 N = cross(B, T);
    for (int j = 0; j < sides; ++j) {
      float a = 6.2831853f * j / sides;
      V3 n = N * std::cos(a) + B * std::sin(a);
      pos[(size_t)i * sides + j] = c + n * tube;
      nrm[(size_t)i * sides + j] = n;
    }
  }
  std::vector<Tri> tris;
  tris.reserve((size_t)segs * sides * 2);
  for (int i = 0; i < segs; ++i)
    for (int j = 0; j < sides; ++j) {
      size_t a = (size_t)i * sides + j, b = (size_t)((i + 1) % segs) * sides + j;
      size_t c = (size_t)((i + 1) % segs) * sides + (j + 1) % sides, d = (size_t)i * sides + (j + 1) % sides;
      float u0 = float(i) / segs, u1 = float(i + 1) / segs, v0 = float(j) / sides, v1 = float(j + 1) / sides;
      Tri t1{pos[a], pos[b], pos[c], nrm[a], nrm[b], nrm[c]}, t2{pos[a], pos[c], pos[d], nrm[a], nrm[c], nrm[d]};
      float uv1[6] = {u0, v0, u1, v0, u1, v1}, uv2[6] = {u0, v0, u1, v1, u0, v1};
      std::copy(uv1, uv1 + 6, t1.uv); std::copy(uv2, uv2 + 6, t2.uv);
      tris.push_back(t1); tris.push_back(t2);
    }
  return tris;
}

// Minimal Wavefront OBJ loader: v / vn / f (any polygon, fan-triangulated,
// negative indices OK). Missing normals are generated by smoothing face normals.
inline bool loadOBJ(const std::string &path, std::vector<Tri> &out) {
  std::ifstream f(path);
  if (!f) { fprintf(stderr, "cannot open %s\n", path.c_str()); return false; }
  std::vector<V3> P, N;
  struct Corner { int p, n; };
  std::vector<std::array<Corner, 3>> faces;
  std::string line;
  while (std::getline(f, line)) {
    std::istringstream ss(line);
    std::string tag; ss >> tag;
    if (tag == "v") { V3 v; ss >> v.x >> v.y >> v.z; P.push_back(v); }
    else if (tag == "vn") { V3 v; ss >> v.x >> v.y >> v.z; N.push_back(v); }
    else if (tag == "f") {
      std::vector<Corner> poly; std::string tok;
      while (ss >> tok) {
        int pi = 0, ti = 0, ni = 0;
        size_t s1 = tok.find('/');
        pi = std::stoi(tok.substr(0, s1));
        if (s1 != std::string::npos) {
          size_t s2 = tok.find('/', s1 + 1);
          if (s2 != std::string::npos) {
            if (s2 > s1 + 1) ti = std::stoi(tok.substr(s1 + 1, s2 - s1 - 1));
            if (s2 + 1 < tok.size()) ni = std::stoi(tok.substr(s2 + 1));
          }
        }
        (void)ti;
        Corner c{pi < 0 ? (int)P.size() + pi : pi - 1, ni == 0 ? -1 : (ni < 0 ? (int)N.size() + ni : ni - 1)};
        poly.push_back(c);
      }
      for (size_t k = 1; k + 1 < poly.size(); ++k) faces.push_back({poly[0], poly[k], poly[k + 1]});
    }
  }
  if (faces.empty()) { fprintf(stderr, "%s: no faces\n", path.c_str()); return false; }

  // smooth normals for vertices that lack them
  std::vector<V3> gen(P.size(), V3{0, 0, 0});
  for (auto &fc : faces) {
    V3 fn = cross(P[fc[1].p] - P[fc[0].p], P[fc[2].p] - P[fc[0].p]);  // area-weighted
    for (auto &c : fc) gen[c.p] = gen[c.p] + fn;
  }
  out.clear(); out.reserve(faces.size());
  for (auto &fc : faces) {
    V3 v[3], n[3];
    for (int k = 0; k < 3; ++k) {
      v[k] = P[fc[k].p];
      V3 nn = fc[k].n >= 0 ? N[fc[k].n] : gen[fc[k].p];
      float l = std::sqrt(dot(nn, nn));
      n[k] = l > 0 ? nn * (1.f / l) : V3{0, 1, 0};
    }
    out.push_back({v[0], v[1], v[2], n[0], n[1], n[2]});
  }
  return true;
}

// ---------------------------------------------------------------------------
// Host: binned SAH BVH build (parallel)
// ---------------------------------------------------------------------------
inline float area(V3 lo, V3 hi) {
  V3 e = hi - lo;
  return (e.x < 0) ? 0.f : 2.f * (e.x * e.y + e.y * e.z + e.z * e.x);
}

// Parallel binned-SAH build (TBB):
//   - sibling subtrees are built as independent tasks (task parallelism)
//   - big nodes also bin their triangles in parallel (data parallelism), since
//     the top levels touch every triangle and would otherwise run on one core
// Node slots come from an atomic counter, so the node order depends on thread
// timing, but the tree itself is identical to a serial build.
struct BVHBuilder {
  static constexpr int BINS = 16;
  static constexpr uint32_t kParallelBinMin = 1u << 16;   // bin in parallel above this
  static constexpr uint32_t kSpawnMin = 1u << 12;          // spawn child tasks above this
  struct Bin { V3 lo{FLT_MAX, FLT_MAX, FLT_MAX}, hi{-FLT_MAX, -FLT_MAX, -FLT_MAX}; uint32_t n = 0; };
  struct Bins { Bin b[3][BINS]; };

  MeshHost &m;
  std::vector<uint32_t> idx;
  std::vector<V3> cen, tlo, thi;
  std::atomic<uint32_t> nodeCount{1};

  explicit BVHBuilder(MeshHost &mh) : m(mh) {}

  void bounds(BVHNode &n) {
    V3 lo{FLT_MAX, FLT_MAX, FLT_MAX}, hi{-FLT_MAX, -FLT_MAX, -FLT_MAX};
    if (n.count >= kParallelBinMin) {
      using LH = std::pair<V3, V3>;
      LH r = tbb::parallel_reduce(
          tbb::blocked_range<uint32_t>(n.leftFirst, n.leftFirst + n.count, 8192), LH{lo, hi},
          [&](const tbb::blocked_range<uint32_t> &rg, LH acc) {
            for (uint32_t i = rg.begin(); i != rg.end(); ++i) { acc.first = vmin(acc.first, tlo[idx[i]]); acc.second = vmax(acc.second, thi[idx[i]]); }
            return acc;
          },
          [](LH a, LH b) { return LH{vmin(a.first, b.first), vmax(a.second, b.second)}; });
      lo = r.first; hi = r.second;
    } else {
      for (uint32_t i = 0; i < n.count; ++i) { lo = vmin(lo, tlo[idx[n.leftFirst + i]]); hi = vmax(hi, thi[idx[n.leftFirst + i]]); }
    }
    n.bmin = lo; n.bmax = hi;
  }

  void binRange(Bins &B, uint32_t a, uint32_t b, V3 clo, V3 scale) {
    for (uint32_t i = a; i < b; ++i) {
      uint32_t ti = idx[i];
      for (int axis = 0; axis < 3; ++axis) {
        float sc = comp(scale, axis);
        if (sc <= 0.f) continue;
        int k = std::min(BINS - 1, (int)((comp(cen[ti], axis) - comp(clo, axis)) * sc));
        Bin &bn = B.b[axis][k];
        bn.n++; bn.lo = vmin(bn.lo, tlo[ti]); bn.hi = vmax(bn.hi, thi[ti]);
      }
    }
  }

  void build(uint32_t ni) {
    BVHNode node = m.nodes[ni];
    if (node.count <= 2) return;

    // centroid bounds
    V3 clo{FLT_MAX, FLT_MAX, FLT_MAX}, chi{-FLT_MAX, -FLT_MAX, -FLT_MAX};
    for (uint32_t i = 0; i < node.count; ++i) { V3 c = cen[idx[node.leftFirst + i]]; clo = vmin(clo, c); chi = vmax(chi, c); }
    V3 ext = chi - clo;
    V3 scale{ext.x > 1e-9f ? BINS / ext.x : 0.f, ext.y > 1e-9f ? BINS / ext.y : 0.f, ext.z > 1e-9f ? BINS / ext.z : 0.f};

    Bins B;
    uint32_t a = node.leftFirst, e = node.leftFirst + node.count;
    if (node.count >= kParallelBinMin) {
      B = tbb::parallel_reduce(
          tbb::blocked_range<uint32_t>(a, e, 8192), Bins{},
          [&](const tbb::blocked_range<uint32_t> &rg, Bins acc) { binRange(acc, rg.begin(), rg.end(), clo, scale); return acc; },
          [](Bins x, const Bins &y) {
            for (int ax = 0; ax < 3; ++ax)
              for (int k = 0; k < BINS; ++k) {
                x.b[ax][k].n += y.b[ax][k].n;
                x.b[ax][k].lo = vmin(x.b[ax][k].lo, y.b[ax][k].lo);
                x.b[ax][k].hi = vmax(x.b[ax][k].hi, y.b[ax][k].hi);
              }
            return x;
          });
    } else {
      binRange(B, a, e, clo, scale);
    }

    float bestCost = FLT_MAX; int bestAxis = -1; float bestPos = 0;
    for (int axis = 0; axis < 3; ++axis) {
      float sc = comp(scale, axis);
      if (sc <= 0.f) continue;
      Bin *bins = B.b[axis];
      float leftA[BINS - 1], rightA[BINS - 1]; uint32_t leftN[BINS - 1], rightN[BINS - 1];
      V3 l0{FLT_MAX, FLT_MAX, FLT_MAX}, l1{-FLT_MAX, -FLT_MAX, -FLT_MAX}, r0 = l0, r1 = l1;
      uint32_t ls = 0, rs = 0;
      for (int i = 0; i < BINS - 1; ++i) {
        ls += bins[i].n; l0 = vmin(l0, bins[i].lo); l1 = vmax(l1, bins[i].hi); leftN[i] = ls; leftA[i] = area(l0, l1);
        int j = BINS - 1 - i;
        rs += bins[j].n; r0 = vmin(r0, bins[j].lo); r1 = vmax(r1, bins[j].hi); rightN[j - 1] = rs; rightA[j - 1] = area(r0, r1);
      }
      for (int i = 0; i < BINS - 1; ++i) {
        float cost = leftN[i] * leftA[i] + rightN[i] * rightA[i];
        if (leftN[i] && rightN[i] && cost < bestCost) { bestCost = cost; bestAxis = axis; bestPos = comp(clo, axis) + (i + 1) / sc; }
      }
    }
    float leafCost = node.count * area(node.bmin, node.bmax);
    if (bestAxis < 0 || (bestCost >= leafCost && node.count <= 8)) return;

    uint32_t *first = idx.data() + a, *last = idx.data() + e;
    uint32_t *mid = std::partition(first, last, [&](uint32_t ti) { return comp(cen[ti], bestAxis) < bestPos; });
    uint32_t leftCount = uint32_t(mid - first);
    if (leftCount == 0 || leftCount == node.count) return;

    uint32_t li = nodeCount.fetch_add(2);
    m.nodes[li] = {{0, 0, 0}, a, {0, 0, 0}, leftCount};
    m.nodes[li + 1] = {{0, 0, 0}, a + leftCount, {0, 0, 0}, node.count - leftCount};
    bounds(m.nodes[li]); bounds(m.nodes[li + 1]);
    m.nodes[ni].leftFirst = li; m.nodes[ni].count = 0;

    if (node.count >= kSpawnMin) tbb::parallel_invoke([&] { build(li); }, [&] { build(li + 1); });
    else { build(li); build(li + 1); }
  }

  // Parallel builds hand out node slots in thread-timing order, scattering a
  // subtree across memory. Re-lay the tree out depth-first so a traversal walks
  // mostly-contiguous memory. Siblings stay adjacent (children at i, i+1).
  void relayoutDepthFirst() {
    std::vector<BVHNode> out;
    out.reserve(m.nodes.size());
    out.push_back(m.nodes[0]);
    // stack of (old index, new index) for interior nodes whose children still need placing
    std::vector<std::pair<uint32_t, uint32_t>> st{{0u, 0u}};
    while (!st.empty()) {
      auto [oldI, newI] = st.back(); st.pop_back();
      const BVHNode &on = m.nodes[oldI];
      if (on.count > 0) continue;
      uint32_t c = on.leftFirst, nc = (uint32_t)out.size();
      out.push_back(m.nodes[c]); out.push_back(m.nodes[c + 1]);
      out[newI].leftFirst = nc;
      st.push_back({c + 1, nc + 1});  // right pushed first so left is laid out next
      st.push_back({c, nc});
    }
    m.nodes.swap(out);
  }

  void run() {
    const uint32_t N = (uint32_t)m.tris.size();
    idx.resize(N); cen.resize(N); tlo.resize(N); thi.resize(N);
    tbb::parallel_for(tbb::blocked_range<uint32_t>(0, N, 4096), [&](const tbb::blocked_range<uint32_t> &rg) {
      for (uint32_t i = rg.begin(); i != rg.end(); ++i) {
        const Tri &t = m.tris[i];
        idx[i] = i;
        tlo[i] = vmin(t.v0, vmin(t.v1, t.v2));
        thi[i] = vmax(t.v0, vmax(t.v1, t.v2));
        cen[i] = (t.v0 + t.v1 + t.v2) * (1.f / 3.f);
      }
    });
    m.nodes.assign(std::max<size_t>(2 * size_t(N), 1), BVHNode{});
    m.nodes[0] = {{0, 0, 0}, 0, {0, 0, 0}, N};
    bounds(m.nodes[0]);
    build(0);
    m.nodes.resize(nodeCount.load());
    relayoutDepthFirst();

    // reorder triangles into leaf order so leaves are contiguous
    std::vector<Tri> sorted(N);
    tbb::parallel_for(tbb::blocked_range<uint32_t>(0, N, 4096), [&](const tbb::blocked_range<uint32_t> &rg) {
      for (uint32_t k = rg.begin(); k != rg.end(); ++k) sorted[k] = m.tris[idx[k]];
    });
    m.tris.swap(sorted);
  }
};

inline void buildBVH(MeshHost &m) { BVHBuilder(m).run(); }
// ... and where each leaf-ordered triangle came from (order[k]: its index before the build)
inline void buildBVH(MeshHost &m, std::vector<uint32_t> &order) { BVHBuilder b(m); b.run(); order = b.idx; }

// ---------------------------------------------------------------------------
// Device: traversal
// ---------------------------------------------------------------------------
static inline float rayAABB(V3 bmin, V3 bmax, V3 ro, V3 inv, float tBest) {
  float tx1 = (bmin.x - ro.x) * inv.x, tx2 = (bmax.x - ro.x) * inv.x;
  float ty1 = (bmin.y - ro.y) * inv.y, ty2 = (bmax.y - ro.y) * inv.y;
  float tz1 = (bmin.z - ro.z) * inv.z, tz2 = (bmax.z - ro.z) * inv.z;
  float tmin = sycl::fmax(sycl::fmax(sycl::fmin(tx1, tx2), sycl::fmin(ty1, ty2)), sycl::fmin(tz1, tz2));
  float tmax = sycl::fmin(sycl::fmin(sycl::fmax(tx1, tx2), sycl::fmax(ty1, ty2)), sycl::fmax(tz1, tz2));
  return (tmax >= tmin && tmin < tBest && tmax > 0.f) ? tmin : 1e30f;
}

// Closest hit (anyHit=false) or shadow query (anyHit=true) against the mesh.
// On a closest hit, tBest shrinks to the hit distance and nOut gets the
// interpolated shading normal.
static inline bool traceMeshInline(const MeshView &m, V3 ro, V3 rd, float &tBest, MeshHitInfo &hit, bool anyHit) {
  if (!m.valid) return false;
  auto safeInv = [](float d) { return 1.f / (sycl::fabs(d) > 1e-9f ? d : (d < 0 ? -1e-9f : 1e-9f)); };
  V3 inv{safeInv(rd.x), safeInv(rd.y), safeInv(rd.z)};
  uint32_t stack[PVC_BVH_STACK]; int sp = 0;
  uint32_t node = 0;
  if (rayAABB(m.nodes[0].bmin, m.nodes[0].bmax, ro, inv, tBest) >= 1e30f) return false;
  int hitTri = -1; float hu = 0, hv = 0;
  while (true) {
    const BVHNode n = m.nodes[node];
    if (n.count > 0) {
      for (uint32_t i = 0; i < n.count; ++i) {
        const TriPos t = m.pos[n.leftFirst + i];
        V3 e1 = t.e1, e2 = t.e2, p = cross(rd, e2);
        float det = dot(e1, p);
        if (sycl::fabs(det) < 1e-12f) continue;
        float id = 1.f / det;
        V3 s = ro - t.v0;
        float u = dot(s, p) * id;
        if (u < 0.f || u > 1.f) continue;
        V3 qv = cross(s, e1);
        float v = dot(rd, qv) * id;
        if (v < 0.f || u + v > 1.f) continue;
        float tt = dot(e2, qv) * id;
        if (tt > 1e-4f && tt < tBest) {
          if (t._p0 != 0.f && !triAlphaPass(m.mats, m.tris[n.leftFirst + i], u, v)) continue;  // cut out
          tBest = tt; hitTri = (int)(n.leftFirst + i); hu = u; hv = v;
          if (anyHit) return true;
        }
      }
      if (sp == 0) break;
      node = stack[--sp];
      continue;
    }
    uint32_t c1 = n.leftFirst, c2 = c1 + 1;
    float d1 = rayAABB(m.nodes[c1].bmin, m.nodes[c1].bmax, ro, inv, tBest);
    float d2 = rayAABB(m.nodes[c2].bmin, m.nodes[c2].bmax, ro, inv, tBest);
    if (d1 > d2) { float tf = d1; d1 = d2; d2 = tf; uint32_t ti = c1; c1 = c2; c2 = ti; }
    if (d1 >= 1e30f) {
      if (sp == 0) break;
      node = stack[--sp];
    } else {
      node = c1;
      if (d2 < 1e30f && sp < PVC_BVH_STACK) stack[sp++] = c2;
    }
  }
  if (hitTri < 0) return false;
  hit = meshHitInfo(m.tris[hitTri], hu, hv, m.mats);
  hit.tri = hitTri; hit.bu = hu; hit.bv = hv;
  return true;
}

// Non-inlined entry point for the megakernel paths. It is called from several
// places there, and inlining every copy bloats the kernel enough to thrash the GPU
// instruction cache. Measured on the Max 1100: 82 -> 137 fps at 1080p path tracing
// (and 100 -> 165 fps with no mesh loaded at all).
// Wavefront kernels call traceMeshInline directly: each lives in its own small kernel.
__attribute__((noinline)) static bool traceMesh(const MeshView &m, V3 ro, V3 rd, float &tBest, MeshHitInfo &hit, bool anyHit) {
  return traceMeshInline(m, ro, rd, tBest, hit, anyHit);
}
