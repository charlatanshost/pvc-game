// Things that grow wild, to be picked (host only, no GPU work): placed once from the
// terrain and its objects, so the same island always grows the same things.
//   mushrooms    under trees (pines, oaks, birches)
//   berries      beside bushes
//   herbs        on hillsides and high ground
//   wildflowers  in low, flat meadows
//   deadwood     fallen branches near trees, driftwood on the shores (kItemFirewood): split with the woodcutter's axe, not picked
//   outcrops     stone on steep ground, iron ore (rust-streaked) high up (kItemStone, kItemOre): dug with the tinker's pick
// Walk over one to pick it (main.cpp); it grows back after kRegrowDays, in its season (deadwood:
// kRegrowWood, any season). The nearest
// ones are drawn as items (scene.hpp ItemsState, own ray kernels): they are not in
// scene(), and nothing draws or tests the thousands of others.
#pragma once
#include "errand.hpp"
#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

constexpr int kRegrowDays = 3, kRegrowWood = 4;
static inline int regrowDays(int kind) { return kind == kItemFirewood || isMined(kind) ? kRegrowWood : kRegrowDays; }
constexpr float kPickReach = 1.1f;  // walk this close (m) to pick one

struct ForageSpot { float x, y, z, yaw; int kind; };  // kind: what goes in the bag (kItemHerbs..kItemBerries; kItemFirewood: deadwood)

// What the island offers: trees and bushes (for mushrooms and berries), the ground.
struct ForageWorld {
  struct Obj { float x, z, size; int type; };  // terrain.hpp ObjType: 1 pine, 2 oak, 4 birch, 5 bush
  std::vector<Obj> objs;
  float x0 = 0.f, z0 = 0.f, size = 0.f, water = 0.f;  // the island's square
  std::function<float(float, float)> height;
  std::function<bool(float, float)> clear;  // away from objects, props and houses (any slope)
};

class Forage {
 public:
  std::vector<ForageSpot> spots;
  std::vector<int> picked;  // per spot: the day it was picked (-1: never)

  static uint32_t hash(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
  }
  static float unit(uint32_t h) { return float(h >> 8) * (1.f / 16777216.f); }

  void build(uint32_t seed, const ForageWorld &w) {
    spots.clear();
    auto slope = [&](float x, float z) {
      float gx = w.height(x + 1.f, z) - w.height(x - 1.f, z), gz = w.height(x, z + 1.f) - w.height(x, z - 1.f);
      return 0.5f * std::sqrt(gx * gx + gz * gz);
    };
    auto add = [&](float x, float z, int kind, uint32_t h) {
      float y = w.height(x, z);
      if (y < w.water + 0.4f) return;
      spots.push_back({x, y - 0.02f, z, 6.2832f * unit(hash(h ^ 0x51ed27u)), kind});
    };
    // beside trees and bushes
    for (size_t k = 0; k < w.objs.size(); ++k) {
      const ForageWorld::Obj &o = w.objs[k];
      const uint32_t h = hash(seed * 0x9E3779B1u ^ uint32_t(k) * 0x85ebca6bu);
      const bool tree = o.type == 1 || o.type == 2 || o.type == 4, bush = o.type == 5;
      if (!(tree && unit(h) < 0.22f) && !(bush && unit(h) < 0.5f)) continue;
      const float a = 6.2832f * unit(hash(h)), r = tree ? (0.6f + 0.5f * unit(hash(h + 1u))) * o.size + 0.4f : 1.3f * o.size + 0.35f;
      const float x = o.x + r * std::cos(a), z = o.z + r * std::sin(a);
      if (slope(x, z) > 0.6f) continue;
      add(x, z, tree ? kItemMushrooms : kItemBerries, h);
    }
    // in the open: herbs on slopes and high ground, flowers in low meadows
    const float cell = 12.f;
    const int n = int(w.size / cell);
    for (int j = 0; j < n; ++j)
      for (int i = 0; i < n; ++i) {
        const uint32_t h = hash(seed * 0x27d4eb2du ^ uint32_t(j * n + i) * 0x165667b1u);
        if (unit(h) > 0.2f) continue;
        const float x = w.x0 + (i + unit(hash(h + 7u))) * cell, z = w.z0 + (j + unit(hash(h + 9u))) * cell;
        const float y = w.height(x, z), alt = y - w.water, sl = slope(x, z);
        int kind = -1;
        if (sl < 0.18f && alt > 0.6f && alt < 25.f) kind = kItemFlowers;
        else if (sl < 0.8f && (sl > 0.25f || alt > 40.f)) kind = kItemHerbs;
        if (kind < 0 || (w.clear && !w.clear(x, z))) continue;
        add(x, z, kind, h);
      }
    // deadwood (last, so older saves' picked plants keep their numbers): a fallen branch lying a little way out from about one tree in three, on gentle ground
    for (size_t k = 0; k < w.objs.size(); ++k) {
      const ForageWorld::Obj &o = w.objs[k];
      if (!(o.type == 1 || o.type == 2 || o.type == 4)) continue;
      const uint32_t h = hash(seed * 0x2545F491u ^ uint32_t(k) * 0x9E3779B1u);
      if (unit(h) > 0.33f) continue;
      const float a = 6.2832f * unit(hash(h + 3u)), r = (0.9f + 0.6f * unit(hash(h + 5u))) * o.size + 1.f;
      const float x = o.x + r * std::cos(a), z = o.z + r * std::sin(a);
      if (slope(x, z) > 0.35f) continue;  // (like mushrooms: by a tree, so not the open-ground check)
      add(x, z, kItemFirewood, h);
    }
    // driftwood: branches washed up along the shores (a 12 m grid, the cells just above the water)
    for (int j = 0; j < n; ++j)
      for (int i = 0; i < n; ++i) {
        const uint32_t h = hash(seed * 0x61C88647u ^ uint32_t(j * n + i) * 0x3C6EF372u);
        if (unit(h) > 0.3f) continue;
        const float x = w.x0 + (i + unit(hash(h + 11u))) * cell, z = w.z0 + (j + unit(hash(h + 13u))) * cell;
        const float alt = w.height(x, z) - w.water;
        if (alt < 0.5f || alt > 1.6f || slope(x, z) > 0.3f || (w.clear && !w.clear(x, z))) continue;
        add(x, z, kItemFirewood, h);
      }
    // outcrops (last of all, so older saves keep their numbers): stone where the ground is steep, iron
    // ore among them where it's high and bare (a 12 m grid)
    for (int j = 0; j < n; ++j)
      for (int i = 0; i < n; ++i) {
        const uint32_t h = hash(seed * 0x7F4A7C15u ^ uint32_t(j * n + i) * 0x94D049BBu);
        if (unit(h) > 0.16f) continue;
        const float x = w.x0 + (i + unit(hash(h + 19u))) * cell, z = w.z0 + (j + unit(hash(h + 23u))) * cell;
        const float alt = w.height(x, z) - w.water, sl = slope(x, z);
        if (sl < 0.45f || sl > 1.05f || alt < 4.f || (w.clear && !w.clear(x, z))) continue;
        add(x, z, alt > 28.f && unit(hash(h + 29u)) < 0.45f ? kItemOre : kItemStone, h);
      }
    picked.assign(spots.size(), -1);
    // a grid of cells for nearby lookups
    gx0_ = w.x0; gz0_ = w.z0; gn_ = std::max(1, int(w.size / kGrid) + 1);
    start_.assign(size_t(gn_) * gn_ + 1, 0);
    std::vector<int> cellOf(spots.size());
    for (size_t k = 0; k < spots.size(); ++k) { cellOf[k] = cellIndex(spots[k].x, spots[k].z); ++start_[size_t(cellOf[k]) + 1]; }
    for (size_t c = 1; c < start_.size(); ++c) start_[c] += start_[c - 1];
    order_.assign(spots.size(), 0);
    std::vector<int> fill(start_.begin(), start_.end() - 1);
    for (size_t k = 0; k < spots.size(); ++k) order_[size_t(fill[size_t(cellOf[k])]++)] = int(k);
  }

  bool available(int i, int day) const {  // in season (errand.hpp inSeason) and grown back
    const int kind = spots[size_t(i)].kind;
    return inSeason(kind, day) && (picked[size_t(i)] < 0 || day - picked[size_t(i)] >= regrowDays(kind));
  }

  // Spots that can be picked within radius of (px, pz), nearest first, at most max.
  void nearest(float px, float pz, float radius, int day, int max, std::vector<int> &out) const {
    out.clear();
    std::vector<std::pair<float, int>> found;
    visit(px, pz, radius, [&](int k, float d2) { if (available(k, day)) found.push_back({d2, k}); });
    std::sort(found.begin(), found.end());
    for (size_t k = 0; k < found.size() && int(k) < max; ++k) out.push_back(found[k].second);
  }
  // The nearest spot of one kind that can be picked (-1: none within radius).
  int nearestOfKind(int kind, float px, float pz, int day, float radius) const {
    int best = -1; float bd = radius * radius;
    visit(px, pz, radius, [&](int k, float d2) { if (spots[size_t(k)].kind == kind && available(k, day) && d2 < bd) { bd = d2; best = k; } });
    return best;
  }
  int count(int kind) const { int c = 0; for (const ForageSpot &s : spots) c += s.kind == kind; return c; }
  // The growth spell: what's been picked within radius grows back now, if in season (how many). rock: the
  // unearth spell's instead: the outcrops dug (stone, ore), and only those.
  int regrowNear(float px, float pz, float radius, int day, bool rock = false) {
    int n = 0;
    visit(px, pz, radius, [&](int k, float) {
      const int kd = spots[size_t(k)].kind;
      if ((kd == kItemStone || kd == kItemOre) != rock) return;
      if (picked[size_t(k)] >= 0 && !available(k, day) && inSeason(kd, day)) { picked[size_t(k)] = -1; ++n; }
    });
    return n;
  }

 private:
  static constexpr float kGrid = 32.f;
  float gx0_ = 0.f, gz0_ = 0.f; int gn_ = 0;
  std::vector<int> start_, order_;
  int cellIndex(float x, float z) const {
    int i = std::min(std::max(int((x - gx0_) / kGrid), 0), gn_ - 1), j = std::min(std::max(int((z - gz0_) / kGrid), 0), gn_ - 1);
    return j * gn_ + i;
  }
  template <class F> void visit(float px, float pz, float radius, F f) const {
    if (!gn_) return;
    const int i0 = std::max(int((px - radius - gx0_) / kGrid), 0), i1 = std::min(int((px + radius - gx0_) / kGrid), gn_ - 1);
    const int j0 = std::max(int((pz - radius - gz0_) / kGrid), 0), j1 = std::min(int((pz + radius - gz0_) / kGrid), gn_ - 1);
    for (int j = j0; j <= j1; ++j)
      for (int i = i0; i <= i1; ++i) {
        const int c = j * gn_ + i;
        for (int o = start_[size_t(c)]; o < start_[size_t(c) + 1]; ++o) {
          const int k = order_[size_t(o)];
          const float dx = spots[size_t(k)].x - px, dz = spots[size_t(k)].z - pz, d2 = dx * dx + dz * dz;
          if (d2 <= radius * radius) f(k, d2);
        }
      }
  }
};
