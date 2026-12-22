// Animals on the island (host only, no GPU work of their own): deer in small herds at the
// woods' edges, rabbits in the meadows, foxes near the woods. Each grazes and wanders round
// its home, looks up when you come near and runs if you come nearer (sooner if you're running);
// a herd runs together. They come out at their own hours (foxes from late afternoon through
// the night) and appear or leave only out of your sight.
// Drawn as items (scene.hpp shapes 42-44, ItemsState, own ray kernels): the nearest few in view.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

enum CreatureKind { kDeer = 0, kFox = 1, kRabbit = 2, kCreatureKinds = 3 };
constexpr int kCreatureShape0 = 42;  // scene.hpp itemShape: 42 deer, 43 fox, 44 rabbit

// What the animals know of the world (main.cpp fills it from the terrain, houses and props).
struct CreatureWorld {
  float x0 = 0.f, z0 = 0.f, size = 0.f, water = 0.f;  // the island's square
  std::function<float(float, float)> height;
  std::function<bool(float, float, float)> walkable;  // a body of radius r here: dry, clear of trunks, rocks, houses, props, the fire
  std::function<int(float, float, float)> trees;      // trees within R
  std::function<float(float, float)> houseDist;       // to the nearest house's middle
};

struct Species {
  float walk, run;            // m/s
  float stride, runStride;    // m per gait cycle
  float alert, flee, safe;    // you within alert: it looks up and watches; within flee: it runs, until safe
  float roam;                 // wanders this far from home
  float body, maxSlope;       // radius for walkable(); steepest ground it goes on
  float from, to;             // out between these hours (to < from: through midnight)
};
constexpr Species kSpecies[kCreatureKinds] = {
    {1.1f, 7.5f, 1.3f, 3.4f, 24.f, 15.f, 48.f, 22.f, 0.35f, 0.7f, 4.5f, 21.5f},  // deer
    {1.3f, 6.5f, 0.8f, 2.2f, 15.f, 9.f, 32.f, 35.f, 0.2f, 0.8f, 16.f, 9.f},      // fox
    {0.7f, 5.5f, 0.45f, 1.3f, 8.f, 4.5f, 16.f, 7.f, 0.12f, 0.6f, 5.f, 21.f},     // rabbit
};
constexpr float kCreatureRunMul = 1.6f;  // you running: they notice and flee from this much further

enum CreatureState { kCrGraze = 0, kCrWalk = 1, kCrAlert = 2, kCrFlee = 3 };

struct Creature {
  int kind = 0, herd = -1;
  float x = 0.f, z = 0.f, y = 0.f, yaw = 0.f;
  float homeX = 0.f, homeZ = 0.f;
  int state = kCrGraze; float timer = 0.f;
  float tx = 0.f, tz = 0.f;  // where it's walking to
  float speed = 0.f, phase = 0.f;
  float head = 1.f, headGoal = 1.f;  // 0 up .. 1 down (grazing)
  float zig = 0.f;                   // a rabbit's zigzag while running
  uint32_t rng = 1u;
  bool out = true;
  // the pose for itemShape (scene.hpp shapes 42-44): gait phase 0..1 + 2 x gait (0 stand, 1 walk,
  // 2 run) + 8 x the head's level (0 up .. 7 down)
  float pose() const {
    const Species &s = kSpecies[kind];
    const int gait = speed < 0.05f ? 0 : speed < 1.8f * s.walk ? 1 : 2;
    const int hl = std::clamp(int(std::lround(head * 7.f)), 0, 7);
    return std::min(phase, 0.999f) + 2.f * float(gait) + 8.f * float(hl);
  }
};

class Creatures {
 public:
  std::vector<Creature> all;
  float calm = 0.f;  // seconds left of the speak-with-animals spell (main.cpp): nobody flees

  static uint32_t hash(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
  }
  static float unit(uint32_t h) { return float(h >> 8) * (1.f / 16777216.f); }
  static float rnd(uint32_t &s) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return unit(s); }

  static bool outAt(int kind, float hour) {
    const Species &s = kSpecies[kind];
    return s.from < s.to ? hour >= s.from && hour < s.to : hour >= s.from || hour < s.to;
  }

  // Homes from the land: herds where meadow meets woods, rabbits in open meadows, foxes in
  // the woods' edges; far enough from the houses. The same island always gets the same animals.
  void build(uint32_t seed, const CreatureWorld &w, int deerHerds = 8, int rabbitPairs = 14, int foxes = 6) {
    all.clear();
    auto slope = [&](float x, float z) {
      const float gx = w.height(x + 1.f, z) - w.height(x - 1.f, z), gz = w.height(x, z + 1.f) - w.height(x, z - 1.f);
      return 0.5f * std::sqrt(gx * gx + gz * gz);
    };
    struct Cand { float x, z; uint32_t h; float key; };
    std::vector<Cand> cand[kCreatureKinds];
    const float cell = 20.f;
    const int n = int(w.size / cell);
    for (int j = 1; j < n - 1; ++j)
      for (int i = 1; i < n - 1; ++i) {
        const uint32_t h = hash(seed * 0x2545F491u ^ uint32_t(j * n + i) * 0x9E3779B1u);
        const float x = w.x0 + (i + unit(hash(h + 1u))) * cell, z = w.z0 + (j + unit(hash(h + 2u))) * cell;
        const float y = w.height(x, z), alt = y - w.water, sl = slope(x, z), hd = w.houseDist(x, z);
        if (alt < 1.f || !w.walkable(x, z, 0.4f)) continue;
        const int t25 = w.trees(x, z, 25.f), t6 = w.trees(x, z, 6.f);
        // first choice: nearer the houses, with a random part (rabbits stay close; deer and foxes roam wider)
        const float u = unit(hash(h + 3u));
        if (sl < 0.25f && alt < 70.f && t25 >= 3 && t6 == 0 && hd > 70.f) cand[kDeer].push_back({x, z, h, hd + 700.f * u});
        if (sl < 0.18f && alt < 35.f && w.trees(x, z, 5.f) == 0 && hd > 18.f) cand[kRabbit].push_back({x, z, h, hd + 250.f * u});
        if (sl < 0.4f && w.trees(x, z, 15.f) >= 4 && w.trees(x, z, 3.f) == 0 && hd > 45.f) cand[kFox].push_back({x, z, h, hd + 900.f * u});
      }
    const int want[kCreatureKinds] = {deerHerds, foxes, rabbitPairs};
    const float apart[kCreatureKinds] = {100.f, 140.f, 45.f};
    int herd = 0;
    for (int k = 0; k < kCreatureKinds; ++k) {
      std::vector<Cand> &c = cand[k];
      std::sort(c.begin(), c.end(), [](const Cand &a, const Cand &b) { return a.key < b.key; });
      std::vector<Cand> homes;
      for (const Cand &p : c) {
        if (int(homes.size()) >= want[k]) break;
        bool ok = true;
        for (const Cand &o : homes) ok = ok && std::hypot(p.x - o.x, p.z - o.z) > apart[k];
        if (ok) homes.push_back(p);
      }
      for (const Cand &hm : homes) {
        uint32_t r = hash(hm.h ^ 0xC0FFEEu) | 1u;
        const int members = k == kDeer ? 2 + int(rnd(r) * 3.f) : k == kRabbit ? 2 : 1;
        for (int m = 0; m < members; ++m) {
          Creature cr;
          cr.kind = k; cr.herd = k == kDeer ? herd : -1;
          for (int tries = 0; tries < 12; ++tries) {
            const float a = 6.2832f * rnd(r), d = m == 0 ? 0.f : 1.5f + 5.f * rnd(r);
            cr.x = hm.x + d * std::cos(a); cr.z = hm.z + d * std::sin(a);
            if (w.walkable(cr.x, cr.z, kSpecies[k].body)) break;
            cr.x = hm.x; cr.z = hm.z;
          }
          cr.homeX = hm.x; cr.homeZ = hm.z;
          cr.y = w.height(cr.x, cr.z);
          cr.yaw = 6.2832f * rnd(r);
          cr.rng = hash(r + uint32_t(m)) | 1u;
          cr.timer = 2.f + 8.f * rnd(cr.rng);
          cr.head = cr.headGoal = k == kFox ? 0.f : 1.f;
          cr.phase = rnd(cr.rng);
          all.push_back(cr);
        }
        if (k == kDeer) ++herd;
      }
    }
  }

  int count(int kind) const { int n = 0; for (const Creature &c : all) n += c.kind == kind; return n; }

  // px, pz: you (or the camera); running: you're running. hour: the clock (who's out).
  void update(float dt, float px, float pz, bool running, float hour, const CreatureWorld &w) {
    calm = std::max(0.f, calm - dt);
    if (dt <= 0.f) return;
    dt = std::min(dt, 0.1f);
    for (size_t i = 0; i < all.size(); ++i) {
      Creature &c = all[i];
      const Species &s = kSpecies[c.kind];
      const float dx = c.x - px, dz = c.z - pz, d = std::hypot(dx, dz);
      // coming out or going in: only where you can't see it happen
      const bool want = outAt(c.kind, hour);
      if (want != c.out && d > 80.f) {
        c.out = want;
        if (want) {  // back from wherever it went: home, grazing
          c.x = c.homeX; c.z = c.homeZ; c.state = kCrGraze; c.timer = 3.f + 6.f * rnd(c.rng); c.speed = 0.f;
          if (!w.walkable(c.x, c.z, s.body)) c.out = false;
        }
      }
      if (!c.out || d > 260.f) continue;  // (far away: as it was)
      const bool calmNow = calm > 0.f;  // (speak with animals: they watch you, close, and don't run)
      const float mul = running ? kCreatureRunMul : 1.f, alertR = s.alert * mul * (calmNow ? 0.4f : 1.f), fleeR = calmNow ? 0.f : s.flee * mul;
      if (calmNow && c.state == kCrFlee) { c.state = kCrAlert; c.timer = 1.f; }
      bool herdFlees = false;
      if (c.herd >= 0)
        for (const Creature &o : all)
          if (&o != &c && o.herd == c.herd && o.state == kCrFlee && std::hypot(o.x - c.x, o.z - c.z) < 30.f) herdFlees = true;
      float goalSpeed = 0.f, goalYaw = c.yaw;
      c.timer -= dt;
      switch (c.state) {
        case kCrGraze:
          c.headGoal = c.kind == kFox ? (std::fmod(c.timer, 5.f) < 2.f ? 0.6f : 0.f) : (std::fmod(c.timer, 6.f) < 1.2f ? 0.f : 1.f);  // (looks up now and then)
          if (herdFlees) { c.state = kCrFlee; c.timer = 0.f; break; }
          if (d < alertR) { c.state = kCrAlert; c.timer = 1.f + 1.5f * rnd(c.rng); break; }
          if (c.timer <= 0.f) {  // somewhere else to graze, round home
            for (int tries = 0; tries < 6; ++tries) {
              const float a = 6.2832f * rnd(c.rng), r = s.roam * std::sqrt(rnd(c.rng));
              const float x = c.homeX + r * std::cos(a), z = c.homeZ + r * std::sin(a);
              if (w.walkable(x, z, s.body) && slopeAt(w, x, z) < s.maxSlope) { c.tx = x; c.tz = z; c.state = kCrWalk; c.timer = 40.f; break; }
            }
            if (c.state == kCrGraze) c.timer = 3.f + 5.f * rnd(c.rng);
          }
          break;
        case kCrWalk: {
          c.headGoal = c.kind == kFox ? 0.3f : 0.15f;
          const float ex = c.tx - c.x, ez = c.tz - c.z;
          if (herdFlees) { c.state = kCrFlee; c.timer = 0.f; break; }
          if (d < alertR) { c.state = kCrAlert; c.timer = 1.f + 1.5f * rnd(c.rng); break; }
          if (std::hypot(ex, ez) < 0.6f || c.timer <= 0.f) { c.state = kCrGraze; c.timer = 4.f + 10.f * rnd(c.rng); break; }
          goalYaw = std::atan2(ex, ez); goalSpeed = s.walk;
          break;
        }
        case kCrAlert:  // stands, head up, watching you
          c.headGoal = 0.f; goalYaw = std::atan2(-dx, -dz);
          if (d < fleeR || herdFlees) { c.state = kCrFlee; c.timer = 0.f; break; }
          if (c.timer <= 0.f) {
            if (d < alertR) c.timer = 1.f + rnd(c.rng);  // still watching
            else { c.state = kCrGraze; c.timer = 3.f + 6.f * rnd(c.rng); }
          }
          break;
        case kCrFlee: {
          c.headGoal = 0.f;
          if (d > s.safe && !herdFlees) {  // far enough: this is home now, for a while
            c.state = kCrAlert; c.timer = 2.f + 2.f * rnd(c.rng); c.homeX = c.x; c.homeZ = c.z;
            break;
          }
          if (c.kind == kRabbit && c.timer <= 0.f) { c.zig = (rnd(c.rng) - 0.5f) * 1.4f; c.timer = 0.4f + 0.5f * rnd(c.rng); }
          goalYaw = std::atan2(dx, dz) + c.zig; goalSpeed = s.run;
          break;
        }
      }
      // turn (faster when running), then step if the ground ahead allows; else try turning aside
      const float turn = (goalSpeed > 2.f * s.walk ? 7.f : 3.f) * dt;
      float dy = std::remainder(goalYaw - c.yaw, 6.2832f);
      c.yaw += std::clamp(dy, -turn, turn);
      c.speed += std::clamp(goalSpeed - c.speed, -12.f * dt, (goalSpeed > 2.f * s.walk ? 14.f : 3.f) * dt);
      if (c.speed > 0.01f) {
        bool moved = false;
        for (float off : {0.f, 0.5f, -0.5f, 1.f, -1.f, 1.6f, -1.6f}) {
          const float a = c.yaw + off, step = c.speed * dt;
          const float nx = c.x + std::sin(a) * step, nz = c.z + std::cos(a) * step;
          const float look = std::max(0.6f, c.speed * 0.35f);  // (a little ahead: room for the body)
          if (w.walkable(c.x + std::sin(a) * look, c.z + std::cos(a) * look, s.body) && slopeAt(w, nx, nz) < s.maxSlope) {
            c.x = nx; c.z = nz;
            if (off != 0.f) c.yaw += std::clamp(off, -turn * 2.f, turn * 2.f);
            moved = true;
            break;
          }
        }
        if (!moved) {
          c.speed = 0.f;
          if (c.state == kCrWalk) { c.state = kCrGraze; c.timer = 2.f + 3.f * rnd(c.rng); }
        }
      }
      c.y = w.height(c.x, c.z);
      const float stride = c.speed > 1.8f * s.walk ? s.runStride : s.stride;
      c.phase = std::fmod(c.phase + c.speed * dt / stride, 1.f);
      c.head += std::clamp(c.headGoal - c.head, -2.5f * dt, 2.5f * dt);
    }
  }

  // The creatures out within maxDist of (x, z), nearest first (at most maxN).
  void nearest(float x, float z, float maxDist, int maxN, std::vector<int> &out) const {
    static std::vector<std::pair<float, int>> d;
    d.clear(); out.clear();
    for (size_t i = 0; i < all.size(); ++i) {
      const Creature &c = all[i];
      if (!c.out) continue;
      const float e = std::hypot(c.x - x, c.z - z);
      if (e < maxDist) d.push_back({e, int(i)});
    }
    std::sort(d.begin(), d.end());
    for (size_t k = 0; k < d.size() && int(k) < maxN; ++k) out.push_back(d[k].second);
  }

 private:
  static float slopeAt(const CreatureWorld &w, float x, float z) {
    const float gx = w.height(x + 0.7f, z) - w.height(x - 0.7f, z), gz = w.height(x, z + 0.7f) - w.height(x, z - 0.7f);
    return std::sqrt(gx * gx + gz * gz) / 1.4f;
  }
};
