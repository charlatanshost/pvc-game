// Where villagers can walk: a grid of 0.5 m cells around the village, built once on the
// GPU from the collision world (one work-item per cell: the ground height and whether
// someone fits there), then searched on the CPU (A*) for a path to each new target.
// The GPU still does the walking: it steers from one waypoint of the path to the next,
// around the others and the player (npc.hpp npcWalk).
//
// Cells: walkable if dry, with room at waist height (the same tests as npcFree). Two
// neighbors connect if the step between them is low enough, diagonals too: no step can
// cross a wall (walls are 0.25 m thick and every walkable cell keeps 0.3 m of room, so
// free cells on both sides are 0.85 m apart, more than a diagonal; and a doorway at 45
// degrees to the grid is only passable diagonally; a fence thinner than 0.1 m could be
// crossed). Connected regions get a label, so "can they get there at all" needs no search.
#pragma once
#include "game.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <queue>
#include <tbb/parallel_for.h>
#include <vector>

// Ground height under p: march down through the collision world from about knee height.
static inline float npcGround(V3 p, float t) {
  V3 q = p + V3{0, 0.6f, 0};
  for (int k = 0; k < 32; ++k) {
    float d = collideDist(q, t);
    if (d < 0.004f) break;
    q.y -= d;
    if (q.y < p.y - 4.f) return p.y - 4.f;  // a hole or cliff: report a big drop
  }
  return q.y;
}
// Can an NPC stand at p? Not in water, not into a wall (a probe at waist height). On a jetty's deck, yes
// (nothing there to walk into; at its land end the probe would find the steep bank behind).
static inline bool npcFree(V3 p, float t) {
  const WorldState &w = gWorld.get();
  if (w.decks.n && onDeck(w.decks, p)) return true;
  if (w.open && terrainH(w.terrain, p.x, p.z) < w.terrain.water + 0.15f) return false;
  return collideDist(p + V3{0, 0.9f, 0}, t) > 0.3f;
}

class WalkGrid {
 public:
  static constexpr float kNone = -1e30f;  // height of a cell nobody can stand in
  float x0 = 0.f, z0 = 0.f, cell = 0.5f;
  int n = 0;                               // n x n cells, x fastest
  std::vector<float> h, clr;               // ground height (kNone: not walkable); room at waist height (m)
  std::vector<int> region;                 // connected region, -1: not walkable

  bool ok() const { return n > 0; }
  // One cell: the ground's height there (kNone: nobody can stand there) and the room at waist height
  static inline void cellAt(float x, float z, float &hOut, float &roomOut) {
    const WorldState &w = gWorld.get();
    const float th = terrainH(w.terrain, x, z);
    const float y = npcGround(V3{x, th + 1.f, z}, 0.f);  // (from under tree crowns and door lintels)
    const float room = collideDist(V3{x, y + 0.9f, z}, 0.f);
    const bool walk = th >= w.terrain.water + 0.15f && room > 0.3f && y > th - 1.5f;
    hOut = walk ? y : kNone;
    roomOut = room;
  }
  // The cells within r of (cx, cz) found again (something there was rebuilt: your home), your yard's kept
  void rebuildBox(sycl::queue &q, float cx, float cz, float r) {
    if (!ok() || cx + r < x0 || cz + r < z0 || cx - r > x0 + n * cell || cz - r > z0 + n * cell) return;
    const std::vector<Block> yb = yardBlocks_;
    yard({});  // (its cells given back first)
    const int i0 = std::max(int(std::floor((cx - r - x0) / cell)), 0), i1 = std::min(int(std::floor((cx + r - x0) / cell)), n - 1);
    const int j0 = std::max(int(std::floor((cz - r - z0) / cell)), 0), j1 = std::min(int(std::floor((cz + r - z0) / cell)), n - 1);
    const int wi = i1 - i0 + 1, wj = j1 - j0 + 1;
    if (wi <= 0 || wj <= 0) { yard(yb); return; }
    const size_t M = size_t(wi) * size_t(wj);
    float *hd = sycl::malloc_device<float>(2 * M, q);
    const float X0 = x0, Z0 = z0, C = cell;
    q.parallel_for(sycl::range<1>(M), [=](sycl::id<1> id) {
      const int k = int(id[0]), i = i0 + k % wi, j = j0 + k / wi;
      cellAt(X0 + (i + 0.5f) * C, Z0 + (j + 0.5f) * C, hd[k], hd[M + k]);
    }).wait();
    std::vector<float> hh(2 * M);
    q.memcpy(hh.data(), hd, sizeof(float) * 2 * M).wait();
    sycl::free(hd, q);
    for (int j = 0; j < wj; ++j)
      for (int i = 0; i < wi; ++i) {
        const size_t k = size_t(j0 + j) * n + size_t(i0 + i), m = size_t(j) * wi + i;
        h[k] = hh[m]; clr[k] = hh[M + m];
      }
    yard(yb);
    stale_ = true;
  }
  // Built on the GPU around (cx, cz), `half` meters each way (the open world's terrain must be in gWorld).
  void build(sycl::queue &q, float cx, float cz, float half, float cellSize = 0.5f) {
    cell = cellSize; n = int(std::ceil(2.f * half / cell));
    x0 = cx - 0.5f * n * cell; z0 = cz - 0.5f * n * cell;
    const size_t N = size_t(n) * size_t(n);
    float *hd = sycl::malloc_device<float>(2 * N, q);
    const float X0 = x0, Z0 = z0, C = cell; const int nn = n;
    q.parallel_for(sycl::range<1>(N), [=](sycl::id<1> id) {
      const int k = int(id[0]), i = k % nn, j = k / nn;
      cellAt(X0 + (i + 0.5f) * C, Z0 + (j + 0.5f) * C, hd[k], hd[N + k]);
    }).wait();
    h.resize(N); clr.resize(N);
    q.memcpy(h.data(), hd, sizeof(float) * N);
    q.memcpy(clr.data(), hd + N, sizeof(float) * N).wait();
    sycl::free(hd, q);
    label();
    landmarks();
    g_.assign(N, 0.f); from_.assign(N, -1); seen_.assign(N, 0u);  // (A*'s scratch, ahead: not on the first search's frame)
  }
  // Landmarks for A* (ALT): the walking distance from each of kLandmarks cells at the edge of the walkable
  // ground to every cell, found once (all cores). d(L, goal) - d(L, cell) never overestimates the way left,
  // and around a lake or a dead-end bay it's far closer than the straight line: A* expands a fraction of
  // the cells. Later small changes (decks, your yard, the fire) leave the tables a little out: the search
  // still runs on the grid as it is, so paths stay right; only the guess is a touch off.
  static constexpr int kLandmarks = 8;
  void landmarks() {
    lm_.reset();
    if (!ok() || getenv("PVC_NO_ALT")) return;
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<int> big(size_t(std::max(*std::max_element(region.begin(), region.end()) + 1, 1)), 0);  // the largest region
    for (int r : region) if (r >= 0) ++big[size_t(r)];
    const int reg = int(std::max_element(big.begin(), big.end()) - big.begin());
    int L[kLandmarks];  // its farthest cells out along 8 directions from the middle
    for (int d = 0; d < kLandmarks; ++d) {
      const float a = 6.2831853f * d / kLandmarks, ux = std::cos(a), uz = std::sin(a);
      float best = -1e30f; L[d] = -1;
      for (int k = 0; k < n * n; ++k)
        if (region[size_t(k)] == reg) { const float p = (k % n - n * 0.5f) * ux + (k / n - n * 0.5f) * uz; if (p > best) { best = p; L[d] = k; } }
    }
    auto t = std::make_shared<std::vector<float>>(size_t(kLandmarks) * h.size(), 1e30f);
    tbb::parallel_for(0, kLandmarks, [&](int d) {  // Dijkstra from each, over the same steps and costs as A*
      if (L[d] < 0) return;
      float *dist = t->data() + size_t(d) * h.size();
      using Q = std::pair<float, int>;
      std::priority_queue<Q, std::vector<Q>, std::greater<Q>> open;
      dist[L[d]] = 0.f; open.push({0.f, L[d]});
      while (!open.empty()) {
        const auto [g, k] = open.top(); open.pop();
        if (g > dist[k]) continue;
        neighbors(k, [&](int m, float len) { const float gm = g + cost(m, len); if (gm < dist[m]) { dist[m] = gm; open.push({gm, m}); } });
      }
    });
    lm_ = t;
    if (getenv("PVC_PATHDBG")) printf("walk grid: %d landmarks in %.0f ms\n", kLandmarks, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
  }
  // Nobody walks within r of p (the cooking fire).
  void block(V3 p, float r) {
    if (!ok()) return;
    const int i0 = std::max(int(std::floor((p.x - r - x0) / cell)), 0), i1 = std::min(int(std::floor((p.x + r - x0) / cell)), n - 1);
    const int j0 = std::max(int(std::floor((p.z - r - z0) / cell)), 0), j1 = std::min(int(std::floor((p.z + r - z0) / cell)), n - 1);
    for (int j = j0; j <= j1; ++j)
      for (int i = i0; i <= i1; ++i)
        if (std::hypot(x0 + (i + 0.5f) * cell - p.x, z0 + (j + 0.5f) * cell - p.z) < r) h[size_t(j) * n + i] = kNone;
    stale_ = true;  // (labelled again when next asked: several blocks in a row cost one flood fill)
  }
  // A deck to walk on (a jetty, game.hpp Deck): its cells become walkable at its top (or the ground's, where that's higher).
  void deck(const Deck &e) {
    if (!ok()) return;
    const float r = e.hl + e.hw + 1.f;
    const int i0 = std::max(int(std::floor((e.c.x - r - x0) / cell)), 0), i1 = std::min(int(std::floor((e.c.x + r - x0) / cell)), n - 1);
    const int j0 = std::max(int(std::floor((e.c.z - r - z0) / cell)), 0), j1 = std::min(int(std::floor((e.c.z + r - z0) / cell)), n - 1);
    for (int j = j0; j <= j1; ++j)
      for (int i = i0; i <= i1; ++i) {
        const float dx = x0 + (i + 0.5f) * cell - e.c.x, dz = z0 + (j + 0.5f) * cell - e.c.z;
        if (std::fabs(dx * e.ux + dz * e.uz) > e.hl || std::fabs(dz * e.ux - dx * e.uz) > e.hw + 0.15f) continue;
        const size_t k = size_t(j) * n + i;
        undo_.push_back({k, h[k], clr[k], wet_.empty() ? uint8_t(0) : wet_[k]});
        if (h[k] == kNone) { if (wet_.size() != h.size()) wet_.assign(h.size(), 0); wet_[k] = 1; }
        h[k] = h[k] == kNone ? e.c.y : std::max(h[k], e.c.y);
        clr[k] = std::max(clr[k], 0.8f);
      }
    decks_.push_back(e);
    stale_ = true;
  }
  // Take the decks away again (a new game: no jetty yet).
  void clearDecks() {
    for (auto u = undo_.rbegin(); u != undo_.rend(); ++u) { h[u->k] = u->h; clr[u->k] = u->clr; if (!wet_.empty()) wet_[u->k] = u->wet; }
    undo_.clear(); decks_.clear();
    stale_ = true;
  }
  // Your yard's solid things (main.cpp: fences, gate posts, lamp posts, the arbor's sides): the cells within
  // r of each segment blocked, the last set's given back first (they move when you pick one up).
  struct Block { V3 a, b; float r; };
  void yard(const std::vector<Block> &bs) {
    if (!ok()) return;
    yardBlocks_ = bs;
    for (auto u = yardUndo_.rbegin(); u != yardUndo_.rend(); ++u) h[u->first] = u->second;
    yardUndo_.clear();
    for (const Block &bl : bs) {
      const float lx = std::min(bl.a.x, bl.b.x) - bl.r, hx = std::max(bl.a.x, bl.b.x) + bl.r;
      const float lz = std::min(bl.a.z, bl.b.z) - bl.r, hz = std::max(bl.a.z, bl.b.z) + bl.r;
      const int i0 = std::max(int(std::floor((lx - x0) / cell)), 0), i1 = std::min(int(std::floor((hx - x0) / cell)), n - 1);
      const int j0 = std::max(int(std::floor((lz - z0) / cell)), 0), j1 = std::min(int(std::floor((hz - z0) / cell)), n - 1);
      const float dx = bl.b.x - bl.a.x, dz = bl.b.z - bl.a.z, l2 = std::max(dx * dx + dz * dz, 1e-6f);
      for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i) {
          const float px = x0 + (i + 0.5f) * cell - bl.a.x, pz = z0 + (j + 0.5f) * cell - bl.a.z;
          const float t = std::min(std::max((px * dx + pz * dz) / l2, 0.f), 1.f);
          const size_t k = size_t(j) * n + i;
          if (std::hypot(px - dx * t, pz - dz * t) >= bl.r || h[k] == kNone) continue;
          yardUndo_.push_back({k, h[k]}); h[k] = kNone;
        }
    }
    stale_ = true;
  }
  int walkable() const { int c = 0; for (float v : h) c += v != kNone; return c; }

  // The walkable cell nearest (x, z) within r meters, -1: none (or outside the grid).
  int snap(float x, float z, float r = 1.2f) const {
    if (!ok()) return -1;
    const int ci = int(std::floor((x - x0) / cell)), cj = int(std::floor((z - z0) / cell));
    const int R = int(std::ceil(r / cell));
    int best = -1; float bd = r * r;
    for (int j = cj - R; j <= cj + R; ++j)
      for (int i = ci - R; i <= ci + R; ++i) {
        if (i < 0 || j < 0 || i >= n || j >= n || h[size_t(j) * n + i] == kNone) continue;
        const float dx = x0 + (i + 0.5f) * cell - x, dz = z0 + (j + 0.5f) * cell - z, d = dx * dx + dz * dz;
        if (d <= bd) { bd = d; best = j * n + i; }
      }
    return best;
  }
  bool inside(float x, float z) const { return ok() && x > x0 && z > z0 && x < x0 + n * cell && z < z0 + n * cell; }
  // Can one walk from a to b? (Outside the grid: who knows, so yes.)
  bool reachable(V3 a, V3 b) const {
    if (!inside(a.x, a.z) || !inside(b.x, b.z)) return true;
    fresh();
    const int ka = snap(a.x, a.z), kb = snap(b.x, b.z);
    return ka >= 0 && kb >= 0 && region[size_t(ka)] == region[size_t(kb)];
  }
  // A path from a to b: waypoints (the last one is b itself). 1: found; 0: no way there;
  // -1: a or b outside the grid (walk straight).
  int route(V3 a, V3 b, std::vector<V3> &out) {
    const auto t0 = std::chrono::steady_clock::now();
    const int r = routeImpl(a, b, out);
    const float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
    ++searches_; ms_ += ms; maxMs_ = std::max(maxMs_, ms);
    return r;
  }
  // searches since the last call, their total and longest time (ms)
  void takeStats(long &n, float &total, float &longest) { n = searches_; total = ms_; longest = maxMs_; searches_ = 0; ms_ = maxMs_ = 0.f; }
  V3 at(int k) const { return {x0 + (k % n + 0.5f) * cell, h[size_t(k)], z0 + (k / n + 0.5f) * cell}; }

 private:
  std::vector<uint8_t> wet_;  // cells walkable only on a deck (over the water): straight lines across them keep to it
  std::vector<Deck> decks_;
  struct Undo { size_t k; float h, clr; uint8_t wet; };
  std::vector<Undo> undo_;  // the cells the decks changed, as they were
  std::vector<std::pair<size_t, float>> yardUndo_;
  std::vector<Block> yardBlocks_;  // (the last set: rebuildBox puts them back)  // the cells your yard blocked, and their heights
  bool onADeck(float x, float z) const {
    for (const Deck &e : decks_) {
      const float dx = x - e.c.x, dz = z - e.c.z;
      if (std::fabs(dx * e.ux + dz * e.uz) < e.hl && std::fabs(dz * e.ux - dx * e.uz) < e.hw + 0.1f) return true;
    }
    return false;
  }
  long searches_ = 0;
  float ms_ = 0.f, maxMs_ = 0.f;
  int routeImpl(V3 a, V3 b, std::vector<V3> &out) {
    out.clear();
    if (!inside(a.x, a.z) || !inside(b.x, b.z)) return -1;
    fresh();
    const int ka = snap(a.x, a.z), kb = snap(b.x, b.z);
    if (ka < 0 || kb < 0 || region[size_t(ka)] != region[size_t(kb)]) return 0;
    if (ka == kb || sight(a, b)) { out.push_back(b); return 1; }
    std::vector<int> cells;
    const auto ta = std::chrono::steady_clock::now();
    if (!astar(ka, kb, cells)) return 0;
    const float msA = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - ta).count();
    struct Dbg { const char *e = getenv("PVC_PATHDBG"); } static dbg;
    // straighten: from each kept point, on to the farthest cell in plain sight (at most 16 m)
    V3 from = a;
    size_t k = 0;
    while (k + 1 < cells.size()) {
      size_t best = k + 1;
      for (size_t m = k + 2; m < cells.size(); ++m) {  // (cells along the path: within 16 m, the last one in sight)
        const V3 p = at(cells[m]);
        if (std::hypot(p.x - from.x, p.z - from.z) > 16.f) break;
        if (sight(from, p)) best = m;
      }
      from = at(cells[best]);
      out.push_back(from);
      k = best;
    }
    if (dbg.e) printf("path %.1f m: A* %.2f ms (%zu cells, %ld expanded), straighten %.2f ms, %zu waypoints\n", std::hypot(b.x - a.x, b.z - a.z), msA, cells.size(), expanded_,
                      std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - ta).count() - msA, out.size());
    if (!out.empty() && sight(out.size() > 1 ? out[out.size() - 2] : a, b)) out.back() = b;  // (the last cell: the target itself)
    else out.push_back(b);
    return 1;
  }

 public:
  // (test aid) the cells within r of (x, z) as text: '.' in the same region as (rx, rz), 'o' another, '#' none
  void dump(float x, float z, float r, float rx, float rz) const {
    fresh();
    const int k0 = snap(rx, rz, 3.f), reg = k0 >= 0 ? region[size_t(k0)] : -2;
    for (float zz = z + r; zz >= z - r; zz -= cell) {
      for (float xx = x - r; xx <= x + r; xx += cell) {
        const int i = int(std::floor((xx - x0) / cell)), j = int(std::floor((zz - z0) / cell));
        if (i < 0 || j < 0 || i >= n || j >= n) { putchar(' '); continue; }
        const int k = j * n + i;
        putchar(h[size_t(k)] == kNone ? '#' : region[size_t(k)] == reg ? '.' : 'o');
      }
      putchar('\n');
    }
  }
 private:
  long expanded_ = 0;
  std::shared_ptr<const std::vector<float>> lm_;  // kLandmarks distance tables (shared by copies of the grid)
  std::vector<float> g_; std::vector<int> from_; std::vector<uint32_t> seen_; uint32_t stamp_ = 0;

  bool step(int a, int b, float dmax) const {
    const float ha = h[size_t(a)], hb = h[size_t(b)];
    return ha != kNone && hb != kNone && std::fabs(ha - hb) < dmax;
  }
  // the neighbors of cell k that can be stepped to (8-connected, no corner cutting)
  template <class F> void neighbors(int k, F f) const {
    static const int di[8] = {1, -1, 0, 0, 1, 1, -1, -1}, dj[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    const int i = k % n, j = k / n;
    for (int d = 0; d < 8; ++d) {
      const int ii = i + di[d], jj = j + dj[d];
      if (ii < 0 || jj < 0 || ii >= n || jj >= n) continue;
      const int m = jj * n + ii;
      if (d < 4) { if (step(k, m, 0.3f)) f(m, 1.f); continue; }
      if (step(k, m, 0.42f)) f(m, 1.41421f);
    }
  }
  bool stale_ = false;
  void fresh() const { if (stale_) const_cast<WalkGrid *>(this)->label(); }
  void label() {
    stale_ = false;
    region.assign(h.size(), -1);
    int next = 0;
    std::vector<int> stack;
    for (int s = 0; s < n * n; ++s) {
      if (h[size_t(s)] == kNone || region[size_t(s)] >= 0) continue;
      region[size_t(s)] = next; stack.push_back(s);
      while (!stack.empty()) {
        const int k = stack.back(); stack.pop_back();
        neighbors(k, [&](int m, float) { if (region[size_t(m)] < 0) { region[size_t(m)] = next; stack.push_back(m); } });
      }
      ++next;
    }
  }
  // cost of stepping into cell m: its length, more close to walls and trunks (paths keep off them)
  float cost(int m, float len) const { const float c = clr[size_t(m)]; return len * (c < 0.8f ? 1.f + 4.f * (0.8f - c) : 1.f); }
  bool astar(int ka, int kb, std::vector<int> &cells) {
    const size_t N = h.size();
    if (g_.size() != N) { g_.assign(N, 0.f); from_.assign(N, -1); seen_.assign(N, 0u); }
    expanded_ = 0;
    if (++stamp_ == 0) { std::fill(seen_.begin(), seen_.end(), 0u); stamp_ = 1; }
    const int bi = kb % n, bj = kb / n;
    const float *lm = lm_ ? lm_->data() : nullptr;
    float lmB[kLandmarks];  // each landmark's distance to the goal
    for (int d = 0; lm && d < kLandmarks; ++d) lmB[d] = lm[size_t(d) * N + size_t(kb)];
    auto heur = [&](int k) {  // octile distance in cells, or the landmarks' bound if more, weighted: at most 1.5 times the shortest way, found much faster
      const float dx = std::fabs(float(k % n - bi)), dz = std::fabs(float(k / n - bj));
      float e = std::max(dx, dz) + 0.41421f * std::min(dx, dz);
      for (int d = 0; lm && d < kLandmarks; ++d) {
        const float a = lm[size_t(d) * N + size_t(k)];
        if (a < 1e29f && lmB[d] < 1e29f) e = std::max(e, std::fabs(lmB[d] - a));
      }
      return 1.5f * e;
    };
    using Q = std::pair<float, int>;
    std::priority_queue<Q, std::vector<Q>, std::greater<Q>> open;
    g_[size_t(ka)] = 0.f; from_[size_t(ka)] = -1; seen_[size_t(ka)] = stamp_;
    open.push({heur(ka), ka});
    while (!open.empty()) {
      const auto [f, k] = open.top(); open.pop(); ++expanded_;
      if (k == kb) break;
      if (f > g_[size_t(k)] + heur(k) + 1e-4f) continue;  // (an outdated entry)
      neighbors(k, [&](int m, float len) {
        const float gm = g_[size_t(k)] + cost(m, len);
        if (seen_[size_t(m)] == stamp_ && gm >= g_[size_t(m)]) return;
        seen_[size_t(m)] = stamp_; g_[size_t(m)] = gm; from_[size_t(m)] = k;
        open.push({gm + heur(m), m});
      });
    }
    if (seen_[size_t(kb)] != stamp_) return false;
    for (int k = kb; k >= 0; k = from_[size_t(k)]) cells.push_back(k);
    std::reverse(cells.begin(), cells.end());
    return true;
  }
  // Walkable all the way from a to b, with room to pass and no steep step (checked every quarter meter)?
  bool sight(V3 a, V3 b) const {
    const float d = std::hypot(b.x - a.x, b.z - a.z);
    const int steps = std::max(1, int(d / (cell * 0.5f)));
    int prev = -1;
    for (int s = 0; s <= steps; ++s) {
      const float t = float(s) / steps, x = a.x + (b.x - a.x) * t, z = a.z + (b.z - a.z) * t;
      const int i = int(std::floor((x - x0) / cell)), j = int(std::floor((z - z0) / cell));
      if (i < 0 || j < 0 || i >= n || j >= n) return false;
      const int k = j * n + i;
      if (k == prev && (wet_.empty() || !wet_[size_t(k)])) continue;
      if (h[size_t(k)] == kNone || clr[size_t(k)] < 0.4f) return false;
      if (!wet_.empty() && wet_[size_t(k)] && !onADeck(x, z)) return false;  // (off the side of a jetty)
      if (prev >= 0 && std::fabs(h[size_t(k)] - h[size_t(prev)]) > 0.3f) return false;
      prev = k;
    }
    return true;
  }
};
