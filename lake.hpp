// Ways across the water for the fisher's boat (main.cpp; npc.hpp setBoatDay rows along them).
//
// A grid of 1 m cells round a mooring: wet where the water is deep enough for the boat. A
// breadth-first search from the mooring finds the water joined to it (the lakes are ragged:
// small pools and inlets beside the open water), and the cells in open water (wet for a few
// meters all round) give the spots to row out to. A way there is the search's chain of cells,
// pulled straight wherever the water allows (fewer, longer legs: the boat turns at each).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

struct WaterNav {
  static constexpr float kCell = 1.f;
  float x0 = 0.f, z0 = 0.f; int n = 0;
  std::vector<uint8_t> wet, open;
  std::vector<int> from, dist;  // the search: each cell's previous one, and its distance (cells; -1 unreached)
  int start = -1;

  // round (cx, cz), half a side `half`: wet where the ground's below water - depth
  void build(const std::function<float(float, float)> &H, float water, float cx, float cz, float half = 90.f, float depth = 0.4f) {
    n = int(2.f * half / kCell) + 1; x0 = cx - half; z0 = cz - half;
    wet.assign(size_t(n) * size_t(n), 0); open.assign(wet.size(), 0);
    for (int z = 0; z < n; ++z)
      for (int x = 0; x < n; ++x) wet[size_t(z) * size_t(n) + size_t(x)] = H(x0 + x * kCell, z0 + z * kCell) < water - depth;
    for (int z = 0; z < n; ++z)  // open: wet 4 m out all round (8 ways), and 2 m
      for (int x = 0; x < n; ++x) {
        bool ok = wetAt(x, z);
        for (int k = 0; k < 8 && ok; ++k) {
          const float a = 0.7853982f * k;
          for (float r : {2.f, 4.f}) ok = ok && wetAt(x + int(std::lround(r * std::cos(a))), z + int(std::lround(r * std::sin(a))));
        }
        open[size_t(z) * size_t(n) + size_t(x)] = ok;
      }
  }
  bool wetAt(int x, int z) const { return x >= 0 && z >= 0 && x < n && z < n && wet[size_t(z) * size_t(n) + size_t(x)]; }
  int cellOf(float x, float z) const {
    const int cx = int(std::lround((x - x0) / kCell)), cz = int(std::lround((z - z0) / kCell));
    return cx >= 0 && cz >= 0 && cx < n && cz < n ? cz * n + cx : -1;
  }
  float cx(int c) const { return x0 + (c % n) * kCell; }
  float cz(int c) const { return z0 + (c / n) * kCell; }
  // the water joined to (x, z) (the nearest wet cell within 2 m); false: none there
  bool search(float x, float z) {
    from.assign(wet.size(), -1); dist.assign(wet.size(), -1); start = -1;
    const int c0 = cellOf(x, z);
    if (c0 < 0) return false;
    float best = 1e30f;
    for (int dz = -2; dz <= 2; ++dz)
      for (int dx = -2; dx <= 2; ++dx) {
        const int X = c0 % n + dx, Z = c0 / n + dz;
        if (wetAt(X, Z) && float(dx * dx + dz * dz) < best) { best = float(dx * dx + dz * dz); start = Z * n + X; }
      }
    if (start < 0) return false;
    std::vector<int> q{start}; dist[size_t(start)] = 0;
    for (size_t h = 0; h < q.size(); ++h) {
      const int c = q[h], X = c % n, Z = c / n;
      const int nx[4] = {X + 1, X - 1, X, X}, nz[4] = {Z, Z, Z + 1, Z - 1};
      for (int k = 0; k < 4; ++k) {
        if (!wetAt(nx[k], nz[k])) continue;
        const int d = nz[k] * n + nx[k];
        if (dist[size_t(d)] >= 0) continue;
        dist[size_t(d)] = dist[size_t(c)] + 1; from[size_t(d)] = c; q.push_back(d);
      }
    }
    return true;
  }
  // a straight leg a..b all over water (every half meter)
  bool clearLeg(float ax, float az, float bx, float bz) const {
    const float l = std::hypot(bx - ax, bz - az);
    for (float t = 0.f; t <= l; t += 0.5f) {
      const float f = l > 0.f ? t / l : 0.f;
      const int c = cellOf(ax + (bx - ax) * f, az + (bz - az) * f);
      if (c < 0 || !wet[size_t(c)]) return false;
    }
    return true;
  }
  // the way from the search's start to cell c: the turns, from the first after the start to c (y: y)
  std::vector<V3> way(int c, float y) const {
    std::vector<int> chain;
    for (int k = c; k >= 0; k = from[size_t(k)]) chain.push_back(k);
    std::reverse(chain.begin(), chain.end());
    std::vector<V3> out;
    size_t a = 0;
    while (a + 1 < chain.size()) {  // the farthest cell still in a straight line over water
      size_t b = a + 1;
      for (size_t t = chain.size() - 1; t > a + 1; --t)
        if (clearLeg(cx(chain[a]), cz(chain[a]), cx(chain[t]), cz(chain[t]))) { b = t; break; }
      out.push_back(V3{cx(chain[b]), y, cz(chain[b])});
      a = b;
    }
    return out;
  }
  // up to `count` spots in open water, minD..maxD (m, along the water) from the start, on different
  // bearings (the farthest in each of `count` sectors), each with its way there
  std::vector<std::vector<V3>> spots(int count, float minD, float maxD, float y) const {
    std::vector<int> best(size_t(count), -1);
    if (start < 0) return {};
    for (size_t c = 0; c < wet.size(); ++c) {
      if (!open[c] || dist[c] < 0 || float(dist[c]) * kCell < minD || float(dist[c]) * kCell > maxD) continue;
      const float a = std::atan2(cz(int(c)) - cz(start), cx(int(c)) - cx(start)) + 3.1415927f;
      const size_t s = std::min(size_t(a / 6.2831853f * float(count)), size_t(count - 1));
      if (best[s] < 0 || dist[c] > dist[size_t(best[s])]) best[s] = int(c);
    }
    std::vector<std::vector<V3>> out;
    for (int c : best) if (c >= 0) out.push_back(way(c, y));
    return out;
  }
};
