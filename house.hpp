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
#include <vector>

constexpr float kHouseWall = 0.25f;   // wall thickness
constexpr float kHouseFound = 0.6f;   // walls reach this far below the floor (uneven ground)
constexpr float kHouseDoorW = 1.2f, kHouseDoorH = 2.1f;

struct HouseInfo {
  float w = 6.f, d = 5.f, h = 2.6f;   // outer footprint (x, z) and wall height
  float doorX = 0.f;                   // door center along x (in the +z wall)
  int glassMat = -1;                   // the windows' material (cloned per house so each can light up)
};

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

// The door lantern (a lamp light, main.cpp): local position, beside the door on the side with room.
inline V3 houseLantern(const HouseInfo &hi) {
  float sx = hi.doorX + 0.95f < hi.w * 0.5f - 0.3f ? 0.95f : -0.95f;
  return {hi.doorX + sx, 2.25f, hi.d * 0.5f + 0.3f};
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

inline std::vector<Tri> makeHouse(uint32_t style, MaterialSet &ms, HouseInfo &info) {
  using namespace house_detail;
  auto R = [&](uint32_t k) { return houseRand(style, k); };
  HouseInfo hi = houseInfo(style);
  const float rise = 1.5f + 0.7f * R(5), ovZ = 0.45f, ovX = 0.3f, th = 0.18f;

  // materials (linear colors; the textures add the detail)
  static const V3 kWalls[] = {{0.80f, 0.76f, 0.66f}, {0.78f, 0.66f, 0.45f}, {0.62f, 0.70f, 0.74f}, {0.80f, 0.60f, 0.52f}, {0.85f, 0.82f, 0.76f}};
  static const V3 kRoofs[] = {{0.45f, 0.17f, 0.10f}, {0.22f, 0.23f, 0.26f}, {0.33f, 0.20f, 0.12f}, {0.50f, 0.26f, 0.14f}};
  static const V3 kWood[] = {{0.20f, 0.12f, 0.07f}, {0.30f, 0.19f, 0.10f}, {0.14f, 0.10f, 0.08f}};
  int tex[4];
  for (int k = 0; k < 4; ++k) tex[k] = makeTex(ms, k);
  auto add = [&](V3 col, float rough, int t) {
    Material m; m.baseColor = col; m.roughness = rough; m.metallic = 0.f; m.baseTex = t;
    ms.mats.push_back(m);
    return int(ms.mats.size()) - 1;
  };
  Builder B;
  B.mat[kPlaster] = add(kWalls[hh(style * 3u + 1u) % 5], 0.95f, tex[0]);
  B.mat[kTimber] = add(kWood[hh(style * 5u + 2u) % 3], 0.8f, tex[1]);
  B.mat[kRoof] = add(kRoofs[hh(style * 7u + 3u) % 4], 0.75f, tex[2]);
  B.mat[kStone] = add({0.42f, 0.40f, 0.37f}, 0.9f, tex[3]);
  B.mat[kGlass] = add({0.04f, 0.05f, 0.06f}, 0.08f, -1);
  hi.glassMat = B.mat[kGlass];

  const float W = hi.w * 0.5f, D = hi.d * 0.5f, t = kHouseWall, H = hi.h, y0 = -kHouseFound;
  const float slope = rise / D;
  const float winY0 = 0.95f, winY1 = 1.85f;
  // front (+z, with the door), back (-z): full width, they own the corners
  {
    std::vector<Opening> o{{hi.doorX - kHouseDoorW * 0.5f, hi.doorX + kHouseDoorW * 0.5f, y0, kHouseDoorH}};
    std::vector<bool> g{false};
    // a window on the wider side of the door
    float left = (hi.doorX - kHouseDoorW * 0.5f) - (-W + t), right = (W - t) - (hi.doorX + kHouseDoorW * 0.5f);
    float wc = left > right ? (-W + t + left * 0.5f) : (hi.doorX + kHouseDoorW * 0.5f + right * 0.5f);
    if (std::max(left, right) > 1.4f) { o.push_back({wc - 0.45f, wc + 0.45f, winY0, winY1}); g.push_back(true); }
    wall(B, 0, -W, W, D - t, D, y0, H, true, o, g);
  }
  {
    std::vector<Opening> o{{-W * 0.5f - 0.4f, -W * 0.5f + 0.4f, winY0, winY1}, {W * 0.5f - 0.4f, W * 0.5f + 0.4f, winY0, winY1}};
    wall(B, 0, -W, W, -D, -D + t, y0, H, true, o, {true, true});
  }
  // sides (+-x), between the front and back walls: one window each
  for (int s = 0; s < 2; ++s) {
    float x0 = s ? W - t : -W, x1 = s ? W : -W + t;
    std::vector<Opening> o{{-0.45f, 0.45f, winY0, winY1}};
    wall(B, 2, -D + t, D - t, x0, x1, y0, H, false, o, {true});
    // gable: the triangle under the roof, timber boards
    B.prismX({{-D, H}, {D, H}, {0.f, H + rise}}, x0, x1, kTimber);
  }
  // front and back walls end at H; above their inner part, wedges up to the roof's underside
  for (int s = 0; s < 2; ++s) {
    float zo = s ? D : -D, zi = s ? D - t : -D + t;
    float yi = H + t * slope;
    B.prismX({{zo, H}, {zi, H}, {zi, yi}}, -W + t, W - t, kPlaster);
  }
  // the roof: one V-shaped slab (eaves to ridge and back), overhanging all round
  {
    const float ze = D + ovZ, ye = H - ovZ * slope;                 // underside at the eave
    const float tv = th / std::cos(std::atan(slope));               // vertical thickness
    B.prismX({{-ze, ye}, {0.f, H + rise}, {ze, ye}, {ze, ye + tv}, {0.f, H + rise + tv}, {-ze, ye + tv}}, -W - ovX, W + ovX, kRoof, 1);
  }
  // chimney: through the back slope (overlaps the slab a little; only inside the roof)
  {
    float cx = (R(6) < 0.5f ? -1.f : 1.f) * W * 0.45f, cz = -D * 0.45f;
    float ybase = H + rise - (std::fabs(cz) + 0.3f) * slope;
    B.box({cx - 0.3f, ybase, cz - 0.3f}, {cx + 0.3f, H + rise + 0.7f, cz + 0.3f}, kStone);
  }
  // the door, swung open against the inside of the front wall (hinged on the +x side)
  {
    float hx = hi.doorX + kHouseDoorW * 0.5f, zi = D - t;
    B.box({hx - 0.06f, 0.f, zi - kHouseDoorW + 0.05f}, {hx, kHouseDoorH - 0.03f, zi - 0.01f}, kTimber);
  }
  // the lantern's bracket: an arm from the wall to above the bulb
  {
    V3 L = houseLantern(hi);
    B.box({L.x - 0.03f, L.y + 0.09f, D}, {L.x + 0.03f, L.y + 0.15f, L.z + 0.03f}, kTimber);
  }
  info = hi;
  return std::move(B.tris);
}
