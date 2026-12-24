// Procedural village houses ("house" lines in scene files, see world.hpp).
//
// A house is a triangle mesh, traced like any `model` (hardware RT), and baked
// into an SDF so it collides. Plastered walls with a timber frame and a stone
// plinth, a tiled gable roof with a chimney, glass windows, and an open doorway
// with the door swung inward, so villagers (npc.hpp) can walk in at night.
//
// The baker decides inside/outside by ray parity, so the mesh is built from
// closed pieces that never overlap (boxes and extruded polygons, side by side):
// walls are cut into columns around their openings, each piece with its own
// material. Local space: door in the +z wall, floor (the ground) at y = 0,
// footprint centered on x = z = 0 (so the model's bounds center is too).
#pragma once
#include "materials.hpp"
#include "mesh.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

constexpr float kHouseWall = 0.25f;   // wall thickness
constexpr float kHouseFound = 0.6f;   // walls reach this far below the floor (uneven ground)
constexpr float kHouseDoorW = 1.2f, kHouseDoorH = 2.1f;

struct HouseInfo {
  float w = 6.f, d = 5.f, h = 2.6f;   // outer footprint (x, z) and wall height
  float doorX = 0.f;                   // door center along x (in the +z wall)
  int glassMat = -1;                   // the windows' material (cloned per house so each can light up)
  // extensions (your home, the home designer; the village's houses have none): a wing on one side (-1 left,
  // +1 right) against the back wall, wingW out from the side wall, wingD deep, through a doorway at z wingDoorZ;
  // a porch on the front, porchD deep, from x porchX0 to porchX1
  int wing = 0; float wingW = 0.f, wingD = 0.f, wingDoorZ = 0.f;
  bool porch = false; float porchD = 0.f, porchX0 = 0.f, porchX1 = 0.f;
  // inner walls (house stage 3): a bedroom walled off on the left (round the bed), a workroom on the right
  // (round the chest and the workbench); each wall's middle x and its doorway's z. midX0..midX1: the room
  // between them, with the front door, the stove and the lantern (without walls: the whole inside)
  bool bedroom = false, workroom = false;
  float bedWallX = 0.f, bedDoorZ = 0.f, workWallX = 0.f, workDoorZ = 0.f, midX0 = 0.f, midX1 = 0.f;
};
constexpr float kInnerWall = 0.12f;  // an inner wall's thickness
// The porch roof (a lean-to from the front wall's top): its underside's height at local z (>= d/2)
inline float housePorchUnder(const HouseInfo &hi, float z) {
  const float top = hi.h - 0.02f, th = 0.12f;
  const float s = std::clamp((top - th - 2.2f) / std::max(hi.porchD, 0.5f), 0.05f, 0.3f);
  return top - th - (z - hi.d * 0.5f) * s;
}
// Is local point (x, z) under the house's roofs (the main box, the wing, the porch)? margin: beyond the walls
inline bool houseCovers(const HouseInfo &hi, float x, float z, float margin = 0.f) {
  const float W = hi.w * 0.5f, D = hi.d * 0.5f;
  if (std::fabs(x) < W + margin && std::fabs(z) < D + margin) return true;
  if (hi.wing) {
    const float a = W, b = W + hi.wingW, xs = x * float(hi.wing);
    if (xs > a - margin && xs < b + margin && z > -D - margin && z < -D + hi.wingD + margin) return true;
  }
  if (hi.porch && x > hi.porchX0 - margin && x < hi.porchX1 + margin && z > D - margin && z < D + hi.porchD + margin) return true;
  return false;
}

namespace house_detail {
inline uint32_t hh(uint32_t x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }
inline float h01(uint32_t x) { return float(hh(x) >> 8) * (1.f / 16777216.f); }
inline float vnoise(float x, float y, uint32_t s) {  // value noise, tiling every 16 cells
  int xi = int(std::floor(x)), yi = int(std::floor(y));
  float u = x - xi, v = y - yi;
  u = u * u * (3 - 2 * u); v = v * v * (3 - 2 * v);
  auto c = [&](int a, int b) { return h01(uint32_t(a & 15) * 73856093u ^ uint32_t(b & 15) * 19349663u ^ s); };
  return (c(xi, yi) * (1 - u) + c(xi + 1, yi) * u) * (1 - v) + (c(xi, yi + 1) * (1 - u) + c(xi + 1, yi + 1) * u) * v;
}
// Small grey detail textures (the material's base color tints them).
inline int makeTex(MaterialSet &ms, int kind) {
  const int N = 128;
  std::vector<uint8_t> px(size_t(N) * N * 4);
  for (int y = 0; y < N; ++y)
    for (int x = 0; x < N; ++x) {
      float u = x / float(N), v = y / float(N), g = 1.f;
      float n = vnoise(u * 16, v * 16, 11u) * 0.5f + vnoise(u * 64 / 4, v * 64 / 4, 23u) * 0.5f;
      if (kind == 0) {  // plaster: soft blotches
        g = 0.86f + 0.14f * n;
      } else if (kind == 1) {  // timber: planks along v with grain
        int plank = int(u * 4);
        float pu = u * 4 - plank;
        g = 0.75f + 0.25f * h01(uint32_t(plank) * 977u + 5u);
        g *= 0.85f + 0.15f * vnoise(u * 4 * 1.f + plank * 3.f, v * 64.f / 16.f * 4.f, 31u);
        if (pu < 0.04f || pu > 0.96f) g *= 0.45f;
      } else if (kind == 2) {  // roof tiles: rows along u, staggered, shaded toward each row's lower edge
        float rv = v * 6, ru = u * 8 + (int(rv) % 2) * 0.5f;
        float fr = rv - std::floor(rv), fu = ru - std::floor(ru);
        int tile = int(std::floor(ru)) * 31 + int(rv) * 7;
        g = 0.7f + 0.3f * h01(uint32_t(tile) + 99u);
        g *= 0.6f + 0.4f * fr;               // darker where the row above overlaps
        if (fu < 0.05f || fu > 0.95f) g *= 0.55f;
        g *= 0.9f + 0.1f * n;
      } else {  // stone: irregular blocks
        float rv = v * 4, ru = u * 3 + h01(uint32_t(int(rv)) * 13u) ;
        float fr = rv - std::floor(rv), fu = ru - std::floor(ru);
        g = 0.65f + 0.35f * h01(uint32_t(int(std::floor(ru))) * 57u + uint32_t(int(rv)) * 3u);
        g *= 0.85f + 0.15f * n;
        if (fr < 0.07f || fu < 0.05f) g *= 0.4f;
      }
      uint8_t c = uint8_t(std::clamp(g, 0.f, 1.f) * 255.f + 0.5f);
      uint8_t *p = &px[(size_t(y) * N + x) * 4];
      p[0] = p[1] = p[2] = c; p[3] = 255;
    }
  return ms.addTexture(N, N, px.data());
}

struct Builder {
  std::vector<Tri> tris;
  float tile[8] = {2.f, 1.f, 1.2f, 1.f, 1.f, 1.f, 1.f, 1.f};  // meters per texture repeat, by part
  int mat[8];                                                  // material index, by part
  void tri(V3 a, V3 b, V3 c, V3 n, const float uv[6], int m) {
    Tri t{a, b, c, n, n, n};
    std::copy(uv, uv + 6, t.uv);
    t.mat = m;
    tris.push_back(t);
  }
  // quad a b c d (in order around it), uv from two world axes
  void quad(V3 a, V3 b, V3 c, V3 d, V3 n, int part, int ua, int va) {
    auto U = [&](V3 p) { float q[3] = {p.x, p.y, p.z}; return q[ua] / tile[part]; };
    auto Vv = [&](V3 p) { float q[3] = {p.x, p.y, p.z}; return q[va] / tile[part]; };
    float uv1[6] = {U(a), Vv(a), U(b), Vv(b), U(c), Vv(c)}, uv2[6] = {U(a), Vv(a), U(c), Vv(c), U(d), Vv(d)};
    tri(a, b, c, n, uv1, mat[part]); tri(a, c, d, n, uv2, mat[part]);
  }
  void box(V3 lo, V3 hi, int part) {
    if (hi.x - lo.x < 1e-4f || hi.y - lo.y < 1e-4f || hi.z - lo.z < 1e-4f) return;
    V3 p[8];
    for (int i = 0; i < 8; ++i) p[i] = {i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z};
    quad(p[0], p[4], p[6], p[2], {-1, 0, 0}, part, 2, 1);
    quad(p[1], p[3], p[7], p[5], {1, 0, 0}, part, 2, 1);
    quad(p[0], p[1], p[5], p[4], {0, -1, 0}, part, 0, 2);
    quad(p[2], p[6], p[7], p[3], {0, 1, 0}, part, 0, 2);
    quad(p[0], p[2], p[3], p[1], {0, 0, -1}, part, 0, 1);
    quad(p[4], p[5], p[7], p[6], {0, 0, 1}, part, 0, 1);
  }
  // A polygon in the (z, y) plane, extruded along x from x0 to x1. Caps are fanned
  // from vertex `fan` (the polygon must be star-shaped around it). Side faces get
  // u = x, v = distance along the outline (roof tile rows run along x).
  void prismX(const std::vector<std::pair<float, float>> &poly, float x0, float x1, int part, int fan = 0) {
    const int n = int(poly.size());
    float area = 0.f;
    for (int i = 0; i < n; ++i) { auto [z0, y0] = poly[i]; auto [z1, y1] = poly[(i + 1) % n]; area += z0 * y1 - z1 * y0; }
    const float sgn = area > 0.f ? 1.f : -1.f;
    float run = 0.f;
    for (int i = 0; i < n; ++i) {
      auto [z0, y0] = poly[i]; auto [z1, y1] = poly[(i + 1) % n];
      float dz = z1 - z0, dy = y1 - y0, l = std::sqrt(dz * dz + dy * dy);
      if (l < 1e-5f) continue;
      V3 nrm{0, -dz / l * sgn, dy / l * sgn};
      float t = tile[part], v0 = run / t, v1 = (run + l) / t;
      float uv1[6] = {x0 / t, v0, x1 / t, v0, x1 / t, v1}, uv2[6] = {x0 / t, v0, x1 / t, v1, x0 / t, v1};
      tri({x0, y0, z0}, {x1, y0, z0}, {x1, y1, z1}, nrm, uv1, mat[part]);
      tri({x0, y0, z0}, {x1, y1, z1}, {x0, y1, z1}, nrm, uv2, mat[part]);
      run += l;
    }
    for (int s = 0; s < 2; ++s) {
      float x = s ? x1 : x0;
      V3 nrm{s ? 1.f : -1.f, 0, 0};
      auto [fz, fy] = poly[fan];
      for (int k = 1; k + 1 < n; ++k) {
        auto [az, ay] = poly[(fan + k) % n]; auto [bz, by] = poly[(fan + k + 1) % n];
        float t = tile[part];
        float uv[6] = {fz / t, fy / t, az / t, ay / t, bz / t, by / t};
        tri({x, fy, fz}, {x, ay, az}, {x, by, bz}, nrm, uv, mat[part]);
      }
    }
  }
};

enum { kPlaster = 0, kTimber = 1, kRoof = 2, kStone = 3, kGlass = 4 };
struct Opening { float u0, u1, y0, y1; };

// A straight wall: along axis `ax` (0 = x, 2 = z) from u0 to u1, thickness t0..t1 on
// the other horizontal axis, from y0 to y1, with openings (holes; windows get glass).
// It is cut into columns and rows at the opening edges (plus a timber frame around
// them), so every piece is a box that touches but never overlaps its neighbors.
inline void wall(Builder &B, int ax, float u0, float u1, float t0, float t1, float y0, float y1, bool corners,
                 const std::vector<Opening> &open, const std::vector<bool> &glass) {
  const float f = 0.1f, plinth = 0.35f, beam = 0.2f;
  std::vector<float> us{u0, u1};
  if (corners) { us.push_back(u0 + kHouseWall); us.push_back(u1 - kHouseWall); }
  for (auto &o : open) for (float u : {o.u0 - f, o.u0, o.u1, o.u1 + f}) us.push_back(u);
  std::sort(us.begin(), us.end());
  us.erase(std::unique(us.begin(), us.end(), [](float a, float b) { return std::fabs(a - b) < 1e-4f; }), us.end());
  auto mk = [&](float ua, float ub, float ya, float yb) -> std::pair<V3, V3> {
    return ax == 0 ? std::pair<V3, V3>{V3{ua, ya, t0}, V3{ub, yb, t1}} : std::pair<V3, V3>{V3{t0, ya, ua}, V3{t1, yb, ub}};
  };
  for (size_t i = 0; i + 1 < us.size(); ++i) {
    float a = us[i], b = us[i + 1], m = 0.5f * (a + b);
    if (a < u0 - 1e-4f || b > u1 + 1e-4f) continue;
    std::vector<float> ys{y0, y1, plinth, y1 - beam};
    for (auto &o : open)
      if (m > o.u0 - f && m < o.u1 + f) for (float y : {o.y0 - f, o.y0, o.y1, o.y1 + f}) ys.push_back(std::clamp(y, y0, y1));
    std::sort(ys.begin(), ys.end());
    ys.erase(std::unique(ys.begin(), ys.end(), [](float p, float q) { return std::fabs(p - q) < 1e-4f; }), ys.end());
    const bool corner = corners && (m < u0 + kHouseWall || m > u1 - kHouseWall);
    for (size_t j = 0; j + 1 < ys.size(); ++j) {
      float c = ys[j], d = ys[j + 1], ym = 0.5f * (c + d);
      int part = ym < plinth ? kStone : kPlaster;
      bool hole = false;
      for (size_t k = 0; k < open.size(); ++k) {
        const Opening &o = open[k];
        if (m > o.u0 && m < o.u1 && ym > o.y0 && ym < o.y1) {
          hole = true;
          if (glass[k]) {  // a pane in the middle of the wall (recessed on both sides)
            float tm = 0.5f * (t0 + t1);
            auto [lo, hi] = mk(a, b, c, d);
            if (ax == 0) { lo.z = tm - 0.02f; hi.z = tm + 0.02f; } else { lo.x = tm - 0.02f; hi.x = tm + 0.02f; }
            B.box(lo, hi, kGlass);
          }
        } else if (m > o.u0 - f && m < o.u1 + f && ym > o.y0 - f && ym < o.y1 + f && ym > 0.f) {
          part = kTimber;  // frame
        }
      }
      if (hole) continue;
      if (corner && ym > plinth) part = kTimber;
      if (ym > y1 - beam) part = kTimber;
      auto [lo, hi] = mk(a, b, c, d);
      B.box(lo, hi, part);
    }
  }
}
}  // namespace house_detail

// Build house `style` (any number; it seeds the proportions and colors). Adds its
// materials to ms. Returns the triangles in local space (see the top of this file).
inline float houseRand(uint32_t style, uint32_t k) { return house_detail::h01(style * 2654435761u + k * 40503u + 17u); }
// The proportions of house `style` (also used before building it, to level its ground).
inline HouseInfo houseInfo(uint32_t style) {
  auto R = [&](uint32_t k) { return houseRand(style, k); };
  HouseInfo hi;
  hi.w = 5.6f + 1.8f * R(1);
  hi.d = 4.6f + 1.0f * R(2);
  hi.h = 2.5f + 0.35f * R(3);
  hi.doorX = (R(4) - 0.5f) * (hi.w - 3.4f);
  return hi;
}

// A house's design: what the village's houses are made from (houseDesign(style)) and what you change in yours
// (the home designer, main.cpp). Colors are indices into the palettes below; windows count per wall.
constexpr int kHouseWallCols = 9, kHouseWoodCols = 5, kHouseRoofCols = 7;
inline const V3 &houseWallCol(int k) {
  static const V3 c[kHouseWallCols] = {{0.80f, 0.76f, 0.66f}, {0.78f, 0.66f, 0.45f}, {0.62f, 0.70f, 0.74f}, {0.80f, 0.60f, 0.52f}, {0.85f, 0.82f, 0.76f},
                                       {0.62f, 0.72f, 0.56f}, {0.86f, 0.78f, 0.52f}, {0.70f, 0.62f, 0.76f}, {0.56f, 0.40f, 0.32f}};
  return c[std::clamp(k, 0, kHouseWallCols - 1)];
}
inline const V3 &houseWoodCol(int k) {
  static const V3 c[kHouseWoodCols] = {{0.20f, 0.12f, 0.07f}, {0.30f, 0.19f, 0.10f}, {0.14f, 0.10f, 0.08f}, {0.52f, 0.40f, 0.26f}, {0.16f, 0.22f, 0.30f}};
  return c[std::clamp(k, 0, kHouseWoodCols - 1)];
}
inline const V3 &houseRoofCol(int k) {
  static const V3 c[kHouseRoofCols] = {{0.45f, 0.17f, 0.10f}, {0.22f, 0.23f, 0.26f}, {0.33f, 0.20f, 0.12f}, {0.50f, 0.26f, 0.14f},
                                       {0.20f, 0.30f, 0.20f}, {0.18f, 0.24f, 0.38f}, {0.55f, 0.46f, 0.30f}};
  return c[std::clamp(k, 0, kHouseRoofCols - 1)];
}
inline const char *houseWallColName(int k) { static const char *n[kHouseWallCols] = {"Cream", "Ochre", "Blue grey", "Rose", "White", "Sage", "Yellow", "Lilac", "Brick"}; return n[std::clamp(k, 0, kHouseWallCols - 1)]; }
inline const char *houseWoodColName(int k) { static const char *n[kHouseWoodCols] = {"Walnut", "Oak", "Ebony", "Pine", "Slate blue"}; return n[std::clamp(k, 0, kHouseWoodCols - 1)]; }
inline const char *houseRoofColName(int k) { static const char *n[kHouseRoofCols] = {"Red tile", "Slate", "Brown tile", "Terracotta", "Moss green", "Blue slate", "Thatch"}; return n[std::clamp(k, 0, kHouseRoofCols - 1)]; }

struct HouseDesign {
  float w = 6.f, d = 5.f, h = 2.6f, rise = 1.8f, doorX = 0.f;  // footprint, wall height, roof rise above the walls, door along the front
  int winFront = 1;   // beside the door: 0 none, 1 on the wider side, 2 both sides (where there's room)
  int winBack = 2;    // 0..3 along the back wall
  int winSide = 1;    // 0..2 in each side wall
  int chimney = 1;    // 0 none, 1 on the left (-x), 2 on the right
  int floor = 0;      // 0 the bare earth, 1 floorboards, 2 flagstones
  int wallCol = 0, woodCol = 0, roofCol = 0;
  int wing = 0;       // 0 none, 1 on the left (-x), 2 on the right: a room against the back wall, through a doorway
  float wingW = 3.2f, wingD = 3.6f;  // (how far it reaches out from the side wall, how deep from the back)
  int porch = 0;      // 0 none, 1 by the door, 2 the full width of the front
  float porchD = 1.6f;
  int inner = 0;      // inner walls: 0 none, 1 a bedroom (left), 2 a workroom (right), 3 both
  float bedW = 2.8f, workW = 2.4f;  // (their widths inside, from the side wall to the inner wall)
  bool operator==(const HouseDesign &o) const {
    return w == o.w && d == o.d && h == o.h && rise == o.rise && doorX == o.doorX && winFront == o.winFront && winBack == o.winBack &&
           winSide == o.winSide && chimney == o.chimney && floor == o.floor && wallCol == o.wallCol && woodCol == o.woodCol && roofCol == o.roofCol &&
           wing == o.wing && (!wing || (wingW == o.wingW && wingD == o.wingD)) && porch == o.porch && (!porch || porchD == o.porchD) &&
           inner == o.inner && (!(inner & 1) || bedW == o.bedW) && (!(inner & 2) || workW == o.workW);
  }
  bool operator!=(const HouseDesign &o) const { return !(*this == o); }
  bool sameShape(const HouseDesign &o) const {  // (colors aside)
    HouseDesign a = *this; a.wallCol = o.wallCol; a.woodCol = o.woodCol; a.roofCol = o.roofCol; return a == o;
  }
  HouseInfo info() const {
    HouseInfo hi; hi.w = w; hi.d = d; hi.h = h; hi.doorX = doorX;
    const float W = w * 0.5f, D = d * 0.5f;
    if (wing) {  // the doorway as far back as the bed (left) or the chest (right) leave room for
      hi.wing = wing == 1 ? -1 : 1; hi.wingW = wingW; hi.wingD = wingD;
      hi.wingDoorZ = std::min(-D + kHouseWall + (wing == 1 ? 1.1f : 0.7f) + 0.45f, -D + wingD - kHouseWall - 0.5f);
    }
    if (porch) {
      hi.porch = true; hi.porchD = porchD;
      hi.porchX0 = porch == 2 ? -W : std::max(-W, doorX - 1.6f); hi.porchX1 = porch == 2 ? W : std::min(W, doorX + 1.6f);
    }
    const float Wi = W - kHouseWall, Di = D - kHouseWall;
    hi.midX0 = -Wi; hi.midX1 = Wi;
    if (inner & 1) {  // the bedroom's doorway: near the front, clear of the wardrobe (against this wall, before the bed)
      hi.bedroom = true; hi.bedWallX = -Wi + bedW + 0.5f * kInnerWall; hi.midX0 = hi.bedWallX + 0.5f * kInnerWall;
      hi.bedDoorZ = std::min(Di - 0.55f, std::max(-Di + 2.65f, 0.2f));
    }
    if (inner & 2) {
      hi.workroom = true; hi.workWallX = Wi - workW - 0.5f * kInnerWall; hi.midX1 = hi.workWallX - 0.5f * kInnerWall;
      hi.workDoorZ = std::min(Di - 0.55f, std::max(-Di + 1.3f, 0.2f));
    }
    return hi;
  }
};
inline HouseDesign houseDesign(uint32_t style) {
  using namespace house_detail;
  const HouseInfo hi = houseInfo(style);
  HouseDesign g;
  g.w = hi.w; g.d = hi.d; g.h = hi.h; g.doorX = hi.doorX;
  g.rise = 1.5f + 0.7f * houseRand(style, 5);
  g.chimney = houseRand(style, 6) < 0.5f ? 1 : 2;
  g.wallCol = int(hh(style * 3u + 1u) % 5); g.woodCol = int(hh(style * 5u + 2u) % 3); g.roofCol = int(hh(style * 7u + 3u) % 4);
  return g;
}
// The home designer's limits: the door and windows must fit (and the ground was levelled for the house as it was)
// A design as text, for the save's "homedesign" line and PVC_HOMEDESIGN:
// "w,d,h,rise,doorX,winFront,winBack,winSide,chimney,floor,wallCol,woodCol,roofCol,wing,wingW,wingD,porch,porchD,inner,bedW,workW"
// (the first 13 alone: no wing, no porch; the first 18: no inner walls)
inline std::string houseDesignText(const HouseDesign &g) {
  char t[240];
  snprintf(t, sizeof t, "%.2f,%.2f,%.2f,%.2f,%.2f,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.2f,%.2f,%d,%.2f,%d,%.2f,%.2f", g.w, g.d, g.h, g.rise, g.doorX, g.winFront,
           g.winBack, g.winSide, g.chimney, g.floor, g.wallCol, g.woodCol, g.roofCol, g.wing, g.wingW, g.wingD, g.porch, g.porchD, g.inner, g.bedW, g.workW);
  return t;
}
inline bool parseHouseDesign(const char *s, HouseDesign &g) {
  HouseDesign o = g; int a[11]; float f[5];
  if (!s) return false;
  const int n = sscanf(s, "%f,%f,%f,%f,%f,%d,%d,%d,%d,%d,%d,%d,%d,%d,%f,%f,%d,%f,%d,%f,%f", &o.w, &o.d, &o.h, &o.rise, &o.doorX, &a[0], &a[1], &a[2],
                       &a[3], &a[4], &a[5], &a[6], &a[7], &a[8], &f[0], &f[1], &a[9], &f[2], &a[10], &f[3], &f[4]);
  if (n != 13 && n != 18 && n != 21) return false;
  o.winFront = a[0]; o.winBack = a[1]; o.winSide = a[2]; o.chimney = a[3]; o.floor = a[4]; o.wallCol = a[5]; o.woodCol = a[6]; o.roofCol = a[7];
  o.wing = 0; o.porch = 0; o.inner = 0;
  if (n >= 18) { o.wing = a[8]; o.wingW = f[0]; o.wingD = f[1]; o.porch = a[9]; o.porchD = f[2]; }
  if (n == 21) { o.inner = a[10]; o.bedW = f[3]; o.workW = f[4]; }
  g = o; return true;
}
constexpr float kHomeMaxW = 9.f, kHomeMaxD = 7.4f;  // the largest home you can design (its ground is leveled for it)
constexpr float kHomeReachX = 6.6f, kHomeReachZ = 5.f;  // how far its walls (a wing, a porch) may reach from its middle
// Inner walls: a bedroom holds the bed (2 m) and is 2.4 m wide or more, a workroom 2 m; the room between keeps the
// stove and the front door (1.6 m), or with no bedroom the bed, the wardrobe and the stove as well (3.9 m)
inline float houseMidMin(int inner) { return (inner & 1) ? 1.6f : (inner & 2) ? 3.9f : 0.f; }
inline HouseDesign houseDesignClamp(HouseDesign g) {
  g.wing = std::clamp(g.wing, 0, 2); g.porch = std::clamp(g.porch, 0, 2); g.inner = std::clamp(g.inner, 0, 3);
  const float innerMin = ((g.inner & 1) ? 2.4f + kInnerWall : 0.f) + ((g.inner & 2) ? 2.f + kInnerWall : 0.f) + houseMidMin(g.inner);
  const float wMax = g.wing ? 2.f * (kHomeReachX - 2.4f) : kHomeMaxW;
  g.w = std::clamp(g.w, std::max(4.6f, innerMin + 2.f * kHouseWall + 0.02f), wMax); g.d = std::clamp(g.d, 4.f, kHomeMaxD);
  {  // the rooms' widths: each at least its least, together leaving the middle its least (the workroom gives way first)
    const float in = g.w - 2.f * kHouseWall, mid = houseMidMin(g.inner);
    if (g.inner & 1) g.bedW = std::clamp(g.bedW, 2.4f, in - kInnerWall - mid - ((g.inner & 2) ? 2.f + kInnerWall : 0.f));
    if (g.inner & 2) g.workW = std::clamp(g.workW, 2.f, in - kInnerWall - mid - ((g.inner & 1) ? g.bedW + kInnerWall : 0.f));
  }
  g.h = std::clamp(g.h, 2.3f, 3.2f); g.rise = std::clamp(g.rise, 0.9f, 3.f);
  g.wingW = std::clamp(g.wingW, 2.4f, std::min(4.5f, kHomeReachX - g.w * 0.5f));
  g.wingD = std::clamp(g.wingD, 3.f, g.d);
  g.porchD = std::clamp(g.porchD, 1.2f, std::min(2.f, kHomeReachZ - g.d * 0.5f));
  const float lim = g.w * 0.5f - kHouseWall - kHouseDoorW * 0.5f - 0.15f;
  g.doorX = std::clamp(g.doorX, -lim, lim);
  if (g.inner) {  // the front door opens into the middle room (its leaf swings in on the +x side)
    const HouseInfo hi = g.info();
    g.doorX = std::clamp(g.doorX, hi.midX0 + kHouseDoorW * 0.5f + 0.05f, std::max(hi.midX0 + kHouseDoorW * 0.5f + 0.05f, hi.midX1 - kHouseDoorW * 0.5f - 0.12f));
  }
  g.winFront = std::clamp(g.winFront, 0, 2); g.winBack = std::clamp(g.winBack, 0, 3); g.winSide = std::clamp(g.winSide, 0, 2);
  g.chimney = std::clamp(g.chimney, 0, 2); g.floor = std::clamp(g.floor, 0, 2);
  g.wallCol = std::clamp(g.wallCol, 0, kHouseWallCols - 1); g.woodCol = std::clamp(g.woodCol, 0, kHouseWoodCols - 1); g.roofCol = std::clamp(g.roofCol, 0, kHouseRoofCols - 1);
  return g;
}

// The door lantern (a lamp light, main.cpp): local position, beside the door on the side with room.
inline V3 houseLantern(const HouseInfo &hi) {
  float sx = hi.doorX + 0.95f < hi.w * 0.5f - 0.3f ? 0.95f : -0.95f;
  const float z = hi.d * 0.5f + 0.3f;
  float y = 2.25f;
  if (hi.porch && hi.doorX + sx > hi.porchX0 && hi.doorX + sx < hi.porchX1) y = std::min(y, housePorchUnder(hi, z + 0.03f) - 0.2f);  // (under the porch roof)
  return {hi.doorX + sx, y, z};
}

// Where a wreath can hang beside the door at eye height (local x on the front wall), clear of
// the front window and the wall's end; false: no room either side.
inline bool houseWreathX(const HouseInfo &hi, float &x) {
  const float W = hi.w * 0.5f, t = kHouseWall;
  const float left = (hi.doorX - kHouseDoorW * 0.5f) - (-W + t), right = (W - t) - (hi.doorX + kHouseDoorW * 0.5f);
  const bool win = std::max(left, right) > 1.4f;  // (as makeHouse: a window on the wider side, wc wide 0.9)
  const float wc = left > right ? (-W + t + left * 0.5f) : (hi.doorX + kHouseDoorW * 0.5f + right * 0.5f);
  for (float s : {left > right ? 1.f : -1.f, left > right ? -1.f : 1.f}) {  // the narrower side first
    const float c = hi.doorX + s * (kHouseDoorW * 0.5f + 0.33f);
    if (std::fabs(c) > W - t - 0.3f || (win && std::fabs(c - wc) < 0.45f + 0.3f)) continue;
    x = c; return true;
  }
  return false;
}

// The home designer's rows (main.cpp): a label, the value as shown, and a step left or right (dir -1, 1).
// Returns false when the value can't go further that way. (Sizes in steps that keep the clamps' bounds.)
constexpr int kDesignRows = 21;
inline const char *houseDesignLabel(int row) {
  static const char *k[kDesignRows] = {"Width", "Depth", "Wall height", "Roof pitch", "Door", "Front windows", "Back windows",
                                       "Side windows", "Chimney", "Floor", "Inner walls", "Bedroom width", "Workroom width", "Wing", "Wing width", "Wing depth", "Porch", "Porch depth",
                                       "Walls", "Timber", "Roof"};
  return row >= 0 && row < kDesignRows ? k[row] : "";
}
inline std::string houseDesignValue(const HouseDesign &g, int row) {
  char t[64] = "";
  static const char *kFront[3] = {"None", "Beside the door", "Both sides"}, *kSide[3] = {"None", "One each", "Two each"};
  static const char *kChim[3] = {"None", "Left", "Right"}, *kFloor[3] = {"Bare earth", "Floorboards", "Flagstones"};
  static const char *kWing[3] = {"None", "Left", "Right"}, *kPorch[3] = {"None", "By the door", "Full width"};
  static const char *kInner[4] = {"None (one room)", "A bedroom", "A workroom", "Bedroom and workroom"};
  switch (row) {
    case 0: snprintf(t, sizeof t, "%.1f m", g.w); break;
    case 1: snprintf(t, sizeof t, "%.1f m", g.d); break;
    case 2: snprintf(t, sizeof t, "%.2f m", g.h); break;
    case 3: snprintf(t, sizeof t, "%s (%.1f m)", g.rise < 1.4f ? "Low" : g.rise < 2.1f ? "Medium" : g.rise < 2.6f ? "Steep" : "Very steep", g.rise); break;
    case 4: snprintf(t, sizeof t, "%s", std::fabs(g.doorX) < 0.15f ? "Centered" : g.doorX < 0.f ? "Left" : "Right");
            if (std::fabs(g.doorX) >= 0.15f) snprintf(t + strlen(t), sizeof t - strlen(t), " (%.1f m)", std::fabs(g.doorX)); break;
    case 5: snprintf(t, sizeof t, "%s", kFront[std::clamp(g.winFront, 0, 2)]); break;
    case 6: snprintf(t, sizeof t, "%d", g.winBack); break;
    case 7: snprintf(t, sizeof t, "%s", kSide[std::clamp(g.winSide, 0, 2)]); break;
    case 8: snprintf(t, sizeof t, "%s", kChim[std::clamp(g.chimney, 0, 2)]); break;
    case 9: snprintf(t, sizeof t, "%s", kFloor[std::clamp(g.floor, 0, 2)]); break;
    case 10: snprintf(t, sizeof t, "%s", kInner[std::clamp(g.inner, 0, 3)]); break;
    case 11: if (g.inner & 1) snprintf(t, sizeof t, "%.1f m", g.bedW); else snprintf(t, sizeof t, "-"); break;
    case 12: if (g.inner & 2) snprintf(t, sizeof t, "%.1f m", g.workW); else snprintf(t, sizeof t, "-"); break;
    case 13: snprintf(t, sizeof t, "%s", kWing[std::clamp(g.wing, 0, 2)]); break;
    case 14: if (g.wing) snprintf(t, sizeof t, "%.1f m", g.wingW); else snprintf(t, sizeof t, "-"); break;
    case 15: if (g.wing) snprintf(t, sizeof t, "%.1f m", g.wingD); else snprintf(t, sizeof t, "-"); break;
    case 16: snprintf(t, sizeof t, "%s", kPorch[std::clamp(g.porch, 0, 2)]); break;
    case 17: if (g.porch) snprintf(t, sizeof t, "%.1f m", g.porchD); else snprintf(t, sizeof t, "-"); break;
    case 18: snprintf(t, sizeof t, "%s", houseWallColName(g.wallCol)); break;
    case 19: snprintf(t, sizeof t, "%s", houseWoodColName(g.woodCol)); break;
    case 20: snprintf(t, sizeof t, "%s", houseRoofColName(g.roofCol)); break;
  }
  return t;
}
inline bool houseDesignStep(HouseDesign &g, int row, int dir) {
  const HouseDesign was = g;
  auto cyc = [&](int &v, int n) { v = (v + dir + n) % n; };
  switch (row) {
    case 0: g.w += 0.4f * dir; break;
    case 1: g.d += 0.4f * dir; break;
    case 2: g.h += 0.1f * dir; break;
    case 3: g.rise += 0.3f * dir; break;
    case 4: g.doorX += 0.3f * dir; break;
    case 5: g.winFront += dir; break;
    case 6: g.winBack += dir; break;
    case 7: g.winSide += dir; break;
    case 8: g.chimney += dir; break;
    case 9: g.floor += dir; break;
    case 10: g.inner = (g.inner + dir + 4) % 4; break;
    case 11: if (g.inner & 1) g.bedW += 0.2f * dir; break;
    case 12: if (g.inner & 2) g.workW += 0.2f * dir; break;
    case 13: g.wing += dir; break;
    case 14: if (g.wing) g.wingW += 0.4f * dir; break;
    case 15: if (g.wing) g.wingD += 0.4f * dir; break;
    case 16: g.porch += dir; break;
    case 17: if (g.porch) g.porchD += 0.2f * dir; break;
    case 18: cyc(g.wallCol, kHouseWallCols); break;
    case 19: cyc(g.woodCol, kHouseWoodCols); break;
    case 20: cyc(g.roofCol, kHouseRoofCols); break;
  }
  g = houseDesignClamp(g);
  return g != was;
}

// The materials a house is built from, in this order: plaster, timber, roof, stone, glass, floorboards, flagstones
// (their indices in ms; the home designer recolors its own in place).
struct HouseMats { int m[7]; };
inline HouseMats makeHouseMats(const HouseDesign &g, MaterialSet &ms) {
  using namespace house_detail;
  int tex[4];
  for (int k = 0; k < 4; ++k) tex[k] = makeTex(ms, k);
  auto add = [&](V3 col, float rough, int t) {
    Material m; m.baseColor = col; m.roughness = rough; m.metallic = 0.f; m.baseTex = t;
    ms.mats.push_back(m);
    return int(ms.mats.size()) - 1;
  };
  HouseMats hm;
  hm.m[kPlaster] = add(houseWallCol(g.wallCol), 0.95f, tex[0]);
  hm.m[kTimber] = add(houseWoodCol(g.woodCol), 0.8f, tex[1]);
  hm.m[kRoof] = add(houseRoofCol(g.roofCol), 0.75f, tex[2]);
  hm.m[kStone] = add({0.42f, 0.40f, 0.37f}, 0.9f, tex[3]);
  hm.m[kGlass] = add({0.04f, 0.05f, 0.06f}, 0.08f, -1);
  hm.m[5] = add({0.46f, 0.32f, 0.19f}, 0.7f, tex[1]);   // floorboards
  hm.m[6] = add({0.50f, 0.48f, 0.44f}, 0.85f, tex[3]);  // flagstones
  return hm;
}
// A design's colors into its materials (the home designer: recolored in place, then uploaded)
inline void houseRecolor(const HouseDesign &g, const HouseMats &hm, MaterialSet &ms) {
  using namespace house_detail;
  ms.mats[size_t(hm.m[kPlaster])].baseColor = houseWallCol(g.wallCol);
  ms.mats[size_t(hm.m[kTimber])].baseColor = houseWoodCol(g.woodCol);
  ms.mats[size_t(hm.m[kRoof])].baseColor = houseRoofCol(g.roofCol);
}

// A design's triangles (local space, see the top of this file), with the given materials
inline std::vector<Tri> buildHouse(const HouseDesign &g, const HouseMats &hm) {
  using namespace house_detail;
  const HouseInfo hi = g.info();
  const float rise = g.rise, ovZ = 0.45f, ovX = 0.3f, th = 0.18f;
  Builder B;
  for (int k = 0; k < 5; ++k) B.mat[k] = hm.m[k];
  const float W = hi.w * 0.5f, D = hi.d * 0.5f, t = kHouseWall, H = hi.h, y0 = -kHouseFound;
  const float slope = rise / D;
  const float winY0 = 0.95f, winY1 = 1.85f;
  // inner walls (x of their middles): a window in the front or back wall where one meets it moves aside, or
  // goes if there's no room for it there
  std::vector<float> inner;
  if (hi.bedroom) inner.push_back(hi.bedWallX);
  if (hi.workroom) inner.push_back(hi.workWallX);
  auto clearOfInner = [&](std::vector<Opening> &o, std::vector<bool> &gl) {
    const float m = 0.5f * kInnerWall + 0.15f;  // (its face, the window's frame, a hand)
    for (size_t k = 0; k < o.size(); ++k) {
      if (!gl[k]) continue;
      for (float x : inner)
        if (o[k].u1 > x - m && o[k].u0 < x + m) {
          const float half = 0.5f * (o[k].u1 - o[k].u0), c = 0.5f * (o[k].u0 + o[k].u1) < x ? x - m - half : x + m + half;
          o[k].u0 = c - half; o[k].u1 = c + half;
        }
      bool ok = o[k].u0 > -W + t + 0.15f && o[k].u1 < W - t - 0.15f;
      for (float x : inner) ok = ok && !(o[k].u1 > x - m + 1e-3f && o[k].u0 < x + m - 1e-3f);
      for (size_t j = 0; j < o.size() && ok; ++j) ok = j == k || o[k].u1 + 0.25f < o[j].u0 || o[k].u0 > o[j].u1 + 0.25f;
      if (!ok) { o.erase(o.begin() + long(k)); gl.erase(gl.begin() + long(k)); --k; }
    }
  };
  // front (+z, with the door), back (-z): full width, they own the corners
  {
    std::vector<Opening> o{{hi.doorX - kHouseDoorW * 0.5f, hi.doorX + kHouseDoorW * 0.5f, y0, kHouseDoorH}};
    std::vector<bool> gl{false};
    float left = (hi.doorX - kHouseDoorW * 0.5f) - (-W + t), right = (W - t) - (hi.doorX + kHouseDoorW * 0.5f);
    if (g.winFront == 1) {  // a window on the wider side of the door
      float wc = left > right ? (-W + t + left * 0.5f) : (hi.doorX + kHouseDoorW * 0.5f + right * 0.5f);
      if (std::max(left, right) > 1.4f) { o.push_back({wc - 0.45f, wc + 0.45f, winY0, winY1}); gl.push_back(true); }
    } else if (g.winFront == 2) {  // one each side, where there's room
      if (left > 1.4f) { const float wc = -W + t + left * 0.5f; o.push_back({wc - 0.45f, wc + 0.45f, winY0, winY1}); gl.push_back(true); }
      if (right > 1.4f) { const float wc = hi.doorX + kHouseDoorW * 0.5f + right * 0.5f; o.push_back({wc - 0.45f, wc + 0.45f, winY0, winY1}); gl.push_back(true); }
    }
    clearOfInner(o, gl);
    wall(B, 0, -W, W, D - t, D, y0, H, true, o, gl);
  }
  {
    std::vector<Opening> o; std::vector<bool> gl;
    std::vector<float> at;
    if (g.winBack == 1) at = {0.f};
    else if (g.winBack == 2) at = {-W * 0.5f, W * 0.5f};
    else if (g.winBack == 3) at = {-W * 0.62f, 0.f, W * 0.62f};
    for (float c : at) { o.push_back({c - 0.4f, c + 0.4f, winY0, winY1}); gl.push_back(true); }
    clearOfInner(o, gl);
    wall(B, 0, -W, W, -D, -D + t, y0, H, true, o, gl);
  }
  // sides (+-x), between the front and back walls (the wing's side: a doorway into it, no windows)
  for (int s = 0; s < 2; ++s) {
    float x0 = s ? W - t : -W, x1 = s ? W : -W + t;
    std::vector<Opening> o; std::vector<bool> gl;
    if (hi.wing == (s ? 1 : -1)) { o.push_back({hi.wingDoorZ - 0.45f, hi.wingDoorZ + 0.45f, y0, kHouseDoorH}); gl.push_back(false); }
    else if (g.winSide == 1) { o.push_back({-0.45f, 0.45f, winY0, winY1}); gl.push_back(true); }
    else if (g.winSide == 2) for (float c : {-D * 0.45f, D * 0.45f}) { o.push_back({c - 0.4f, c + 0.4f, winY0, winY1}); gl.push_back(true); }
    wall(B, 2, -D + t, D - t, x0, x1, y0, H, false, o, gl);
    // gable: the triangle under the roof, timber boards
    B.prismX({{-D, H}, {D, H}, {0.f, H + rise}}, x0, x1, kTimber);
  }
  // front and back walls end at H; above their inner part, wedges up to the roof's underside
  for (int s = 0; s < 2; ++s) {
    float zo = s ? D : -D, zi = s ? D - t : -D + t;
    float yi = H + t * slope;
    B.prismX({{zo, H}, {zi, H}, {zi, yi}}, -W + t, W - t, kPlaster);
  }
  // the roof: one V-shaped slab (eaves to ridge and back), overhanging all round; not over a wing (its own roof
  // meets the wall) or out over a porch (whose roof starts under the eave), so the pieces never overlap
  const float tv = th / std::cos(std::atan(slope));                 // vertical thickness
  {
    auto slab = [&](float xa, float xb, bool front) {
      if (xb - xa < 1e-3f) return;
      const float ze = D + ovZ, ye = H - ovZ * slope;               // underside at the eave
      const float zf = front ? ze : D, yf = front ? ye : H;
      B.prismX({{-ze, ye}, {0.f, H + rise}, {zf, yf}, {zf, yf + tv}, {0.f, H + rise + tv}, {-ze, ye + tv}}, xa, xb, kRoof, 1);
    };
    const float xa = hi.wing < 0 ? -W : -W - ovX, xb = hi.wing > 0 ? W : W + ovX;
    if (hi.porch) { slab(xa, hi.porchX0, true); slab(hi.porchX0, hi.porchX1, false); slab(hi.porchX1, xb, true); }
    else slab(xa, xb, true);
  }
  // the wing: a room against the back wall, a little lower, its roof's ridge along x like the house's
  if (hi.wing) {
    const float sg = float(hi.wing), Xi = W, Xo = W + hi.wingW;   // (distances out from the middle; sg the side)
    auto X = [&](float a, float b) { return std::pair<float, float>{std::min(sg * a, sg * b), std::max(sg * a, sg * b)}; };
    const float zb = -D, zf = -D + hi.wingD, zc = 0.5f * (zb + zf), Hw = std::max(2.2f, H - 0.25f), rw = 0.5f * hi.wingD * slope;
    {  // back and front walls (they own the corners), a window in the front
      auto [a, b] = X(Xi, Xo);
      wall(B, 0, a, b, zb, zb + t, y0, Hw, true, {}, {});
      std::vector<Opening> o; std::vector<bool> gl;
      if (hi.wingW >= 2.3f) { const float c = sg * (Xi + 0.5f * hi.wingW); o.push_back({c - 0.45f, c + 0.45f, winY0, winY1}); gl.push_back(true); }
      wall(B, 0, a, b, zf - t, zf, y0, Hw, true, o, gl);
    }
    {  // the end wall, a window in it, and its gable
      auto [a, b] = X(Xo - t, Xo);
      std::vector<Opening> o{{zc - 0.45f, zc + 0.45f, winY0, winY1}}; std::vector<bool> gl{true};
      wall(B, 2, zb + t, zf - t, a, b, y0, Hw, false, o, gl);
      B.prismX({{zb, Hw}, {zf, Hw}, {zc, Hw + rw}}, a, b, kTimber);
    }
    {  // over the front and back walls, wedges up to the roof's underside
      auto [a, b] = X(Xi, Xo - t);
      for (int s = 0; s < 2; ++s) {
        const float zo = s ? zf : zb, zi = s ? zf - t : zb + t;
        B.prismX({{zo, Hw}, {zi, Hw}, {zi, Hw + t * slope}}, a, b, kPlaster);
      }
    }
    {  // its roof, overhanging at the back, the front and the far end
      auto [a, b] = X(Xi, Xo + ovX);
      const float ze = 0.5f * hi.wingD + ovZ, ye = Hw - ovZ * slope;
      B.prismX({{zc - ze, ye}, {zc, Hw + rw}, {zc + ze, ye}, {zc + ze, ye + tv}, {zc, Hw + rw + tv}, {zc - ze, ye + tv}}, a, b, kRoof, 1);
    }
    if (g.floor > 0) {  // its floor, and the doorway's threshold
      B.mat[5] = hm.m[g.floor == 1 ? 5 : 6]; B.tile[5] = g.floor == 1 ? 1.2f : 0.9f;
      auto [a, b] = X(Xi, Xo - t);
      B.box({a, -0.05f, zb + t}, {b, 0.02f, zf - t}, 5);
      auto [c, d] = X(Xi - t, Xi);
      B.box({c, -0.05f, hi.wingDoorZ - 0.45f}, {d, 0.02f, hi.wingDoorZ + 0.45f}, 5);
    }
  }
  // inner walls: front to back, up to the roof's underside, each with a doorway near the front (stone at the
  // foot and a beam at the top like the outer walls); on the floor, if there is one
  for (int k = 0; k < 2; ++k) {
    if (!(k ? hi.workroom : hi.bedroom)) continue;
    const float x = k ? hi.workWallX : hi.bedWallX, zd = k ? hi.workDoorZ : hi.bedDoorZ, Di = D - t, yb = g.floor > 0 ? 0.02f : -0.3f;
    const float x0 = x - 0.5f * kInnerWall, x1 = x + 0.5f * kInnerWall;
    wall(B, 2, -Di, Di, x0, x1, yb, H, false, {{zd - 0.45f, zd + 0.45f, yb, kHouseDoorH}}, {false});
    B.prismX({{-Di, H}, {Di, H}, {Di, H + t * slope}, {0.f, H + rise}, {-Di, H + t * slope}}, x0, x1, kPlaster);
  }
  // the porch: a deck before the front wall, two posts, a lean-to roof from under the eave
  if (hi.porch) {
    const float z1 = D + hi.porchD, x0 = hi.porchX0, x1 = hi.porchX1, th2 = 0.12f, ze = z1 + 0.2f;
    B.box({x0, -0.08f, D}, {x1, 0.04f, z1}, kTimber);
    for (float px : {x0 + 0.1f, x1 - 0.1f})
      B.box({px - 0.07f, 0.04f, z1 - 0.17f}, {px + 0.07f, housePorchUnder(hi, z1 - 0.03f), z1 - 0.03f}, kTimber);
    const float uIn = housePorchUnder(hi, D), uOut = housePorchUnder(hi, ze);
    B.prismX({{D, uIn}, {ze, uOut}, {ze, uOut + th2}, {D, uIn + th2}}, x0, x1, kRoof);
  }
  // chimney: through the back slope (overlaps the slab a little; only inside the roof)
  if (g.chimney > 0) {
    float cx = (g.chimney == 1 ? -1.f : 1.f) * W * 0.45f, cz = -D * 0.45f;
    for (float x : inner)  // (it dips under the roof: clear of an inner wall, towards its own side)
      if (std::fabs(cx - x) < 0.3f + 0.5f * kInnerWall + 0.05f) cx = x + (cx < 0.f ? -1.f : 1.f) * (0.3f + 0.5f * kInnerWall + 0.05f);
    float ybase = H + rise - (std::fabs(cz) + 0.3f) * slope;
    B.box({cx - 0.3f, ybase, cz - 0.3f}, {cx + 0.3f, H + rise + 0.7f, cz + 0.3f}, kStone);
  }
  // the door, swung open against the inside of the front wall (hinged on the +x side)
  {
    float hx = hi.doorX + kHouseDoorW * 0.5f, zi = D - t;
    B.box({hx - 0.06f, g.floor > 0 ? 0.02f : 0.f, zi - kHouseDoorW + 0.05f}, {hx, kHouseDoorH - 0.03f, zi - 0.01f}, kTimber);  // (on the floor, if any: pieces never overlap)
  }
  // the lantern's bracket: an arm from the wall to above the bulb
  {
    V3 L = houseLantern(hi);
    B.box({L.x - 0.03f, L.y + 0.09f, D}, {L.x + 0.03f, L.y + 0.15f, L.z + 0.03f}, kTimber);
  }
  // a floor inside the walls (boards or flags, a little above the ground)
  if (g.floor > 0) {
    B.mat[5] = hm.m[g.floor == 1 ? 5 : 6]; B.tile[5] = g.floor == 1 ? 1.2f : 0.9f;
    B.box({-W + t, -0.05f, -D + t}, {W - t, 0.02f, D - t}, 5);
  }
  return std::move(B.tris);
}

inline std::vector<Tri> makeHouse(uint32_t style, MaterialSet &ms, HouseInfo &info, HouseMats *matsOut = nullptr) {
  const HouseDesign g = houseDesign(style);
  const HouseMats hm = makeHouseMats(g, ms);
  if (matsOut) *matsOut = hm;
  info = g.info(); info.glassMat = hm.m[house_detail::kGlass];
  return buildHouse(g, hm);
}
