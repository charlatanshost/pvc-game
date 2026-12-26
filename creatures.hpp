// Animals on the island (host only, no GPU work of their own): deer in small herds at the
// woods' edges, rabbits in the meadows, foxes near the woods. Each grazes and wanders round
// its home, looks up when you come near and runs if you come nearer (sooner if you're running);
// a herd runs together. They come out at their own hours (foxes from late afternoon through
// the night) and appear or leave only out of your sight.
// Wolves: small packs deep in the woods, out at night. Out in the wilds (well away from the houses) they
// come for you: circle a while, then one lunges and snatches what food you carry (bites, for main.cpp).
// A blade waved at them (scare) sends the pack off for a good while. Deer and rabbits can be hunted (hunt).
// Drawn as items (scene.hpp shapes 42-44, ItemsState, own ray kernels): the nearest few in view.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

enum CreatureKind { kDeer = 0, kFox = 1, kRabbit = 2, kWolf = 3, kCreatureKinds = 4 };
constexpr int kCreatureShape0 = 42;  // scene.hpp itemShape: 42 deer, 43 fox, 44 rabbit; a wolf is the fox's, bigger and grey
constexpr float kWolfScale = 1.5f;   // (the fox's shape this much bigger)
inline int creatureShapeOf(int kind) { return kind == kWolf ? kCreatureShape0 + 1 : kCreatureShape0 + kind; }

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
    {1.3f, 7.f, 1.2f, 3.3f, 38.f, 0.f, 70.f, 60.f, 0.3f, 0.8f, 20.5f, 5.5f},    // wolf (alert: comes for you from here; safe: runs this far when scared)
};
constexpr float kCreatureRunMul = 1.6f;  // you running: they notice and flee from this much further

enum CreatureState { kCrGraze = 0, kCrWalk = 1, kCrAlert = 2, kCrFlee = 3, kCrStalk = 4, kCrLunge = 5 };  // (stalk, lunge: wolves)
constexpr float kWolfFromHouses = 70.f;  // wolves come no nearer the houses than this (the village is safe)
constexpr float kWolfBolder = 25.f, kWolfBoldReach = 1.4f, kWolfBoldFrom = 17.f, kWolfBoldTo = 7.5f;
constexpr float kWolfCircle = 7.f;       // stalking: circling you this far off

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
  float shy = 0.f;  // a wolf: seconds it won't come for you (scared off, or it's had its snatch)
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
  int bites = 0;     // a wolf reached you (main.cpp: it snatches food) - counts up
  bool safe = false; // you're where wolves won't come (main.cpp: indoors, flying...): set before update
  bool bold = false; // bolder wolves (main.cpp: the challenge option, in winter): out from dusk to after dawn, nearer the
                     // village (kWolfFromHouses less kWolfBolder), and they notice you from further (kWolfBoldReach)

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
  void build(uint32_t seed, const CreatureWorld &w, int deerHerds = 8, int rabbitPairs = 14, int foxes = 6, int wolfPacks = 4) {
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
        if (sl < 0.4f && w.trees(x, z, 20.f) >= 6 && w.trees(x, z, 2.5f) == 0 && hd > 160.f) cand[kWolf].push_back({x, z, h, 600.f * u - 0.3f * hd});  // (deep in the woods)
      }
    const int want[kCreatureKinds] = {deerHerds, foxes, rabbitPairs, wolfPacks};
    const float apart[kCreatureKinds] = {100.f, 140.f, 45.f, 220.f};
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
        const int members = k == kDeer ? 2 + int(rnd(r) * 3.f) : k == kRabbit ? 2 : k == kWolf ? 2 + int(rnd(r) * 2.f) : 1;
        for (int m = 0; m < members; ++m) {
          Creature cr;
          cr.kind = k; cr.herd = k == kDeer || k == kWolf ? herd : -1;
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
          cr.head = cr.headGoal = k == kFox || k == kWolf ? 0.f : 1.f;
          cr.phase = rnd(cr.rng);
          all.push_back(cr);
        }
        if (k == kDeer || k == kWolf) ++herd;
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
      const bool want = outAt(c.kind, hour) || (bold && c.kind == kWolf && (hour >= kWolfBoldFrom || hour < kWolfBoldTo));
      if (want != c.out && d > 80.f) {
        c.out = want;
        if (want) {  // back from wherever it went: home, grazing
          c.x = c.homeX; c.z = c.homeZ; c.state = kCrGraze; c.timer = 3.f + 6.f * rnd(c.rng); c.speed = 0.f;
          if (!w.walkable(c.x, c.z, s.body)) c.out = false;
        }
      }
      c.shy = std::max(0.f, c.shy - dt);
      if (!c.out || d > 260.f) continue;  // (far away: as it was)
      if (c.kind == kWolf) { wolf(c, dt, px, pz, d, running, w); continue; }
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

  // Wave a blade at the wolves: those within r (and their packs) run off and stay away a good while.
  // Returns how many ran.
  int scare(float px, float pz, float r, float shySecs = 150.f) {
    int n = 0;
    std::vector<int> packs;
    for (const Creature &c : all) if (c.kind == kWolf && c.out && std::hypot(c.x - px, c.z - pz) < r) packs.push_back(c.herd);
    for (Creature &c : all)
      if (c.kind == kWolf && c.out && std::find(packs.begin(), packs.end(), c.herd) != packs.end()) {
        c.state = kCrFlee; c.shy = shySecs; c.timer = 0.f; ++n;
      }
    return n;
  }
  // Wolves coming for you now (stalking or lunging), and the nearest one's distance.
  int stalking(float px, float pz, float *nearest = nullptr) const {
    int n = 0; float best = 1e30f;
    for (const Creature &c : all)
      if (c.kind == kWolf && c.out && (c.state == kCrStalk || c.state == kCrLunge)) { ++n; best = std::min(best, std::hypot(c.x - px, c.z - pz)); }
    if (nearest) *nearest = best;
    return n;
  }
  // A shot (or a thrust) from (px, pz) along (dx, dz) (unit): the deer or rabbit nearest along it within
  // range, no more than `cone` radians off (wider up close: half a meter either side). -1: a miss.
  // A hit one is gone (out = false) until it comes back home out of sight.
  int hunt(float px, float pz, float dx, float dz, float range, float cone) {
    int best = -1; float bd = range;
    for (size_t i = 0; i < all.size(); ++i) {
      const Creature &c = all[i];
      if (!c.out || (c.kind != kDeer && c.kind != kRabbit)) continue;
      const float ex = c.x - px, ez = c.z - pz, along = ex * dx + ez * dz;
      if (along <= 0.f || along > bd) continue;
      const float side = std::fabs(ex * dz - ez * dx);
      if (side > std::max(along * std::tan(cone), 0.5f + kSpecies[c.kind].body)) continue;
      best = int(i); bd = along;
    }
    if (best >= 0) {
      Creature &c = all[size_t(best)];
      c.out = false; c.state = kCrGraze; c.speed = 0.f;
      for (Creature &o : all)  // (the rest of the herd runs, and keeps away)
        if (&o != &c && o.out && o.herd >= 0 && o.herd == c.herd) { o.state = kCrFlee; o.timer = 0.f; }
    }
    return best;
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
  // A wolf: roams its woods; at night, with you out in the wilds within its range, the pack comes and
  // circles you, then one lunges; reaching you it snatches (bites) and the pack melts away. Scared: runs.
  void wolf(Creature &c, float dt, float px, float pz, float d, bool running, const CreatureWorld &w) {
    const Species &s = kSpecies[kWolf];
    const float dx = c.x - px, dz = c.z - pz;
    const float fromHouses = kWolfFromHouses - (bold ? kWolfBolder : 0.f), reach = s.alert * (bold ? kWolfBoldReach : 1.f);
    const bool wild = !safe && calm <= 0.f && c.shy <= 0.f && w.houseDist(px, pz) > fromHouses;
    float goalSpeed = 0.f, goalYaw = c.yaw;
    c.timer -= dt;
    switch (c.state) {
      case kCrFlee:  // scared off (or away with its snatch): back to the woods
        c.headGoal = 0.f;
        if (d > s.safe) { c.state = kCrWalk; c.tx = c.homeX; c.tz = c.homeZ; c.timer = 60.f; break; }
        goalYaw = std::atan2(dx, dz); goalSpeed = s.run;
        break;
      case kCrStalk: {  // circling you, closing in; after a while one lunges
        c.headGoal = 0.35f;
        if (!wild || d > reach * 1.6f) { c.state = kCrWalk; c.tx = c.homeX; c.tz = c.homeZ; c.timer = 60.f; break; }
        const float a = std::atan2(dx, dz) + 0.5f * (c.rng & 1u ? 1.f : -1.f);  // (round you, each its own way)
        const float r = d > kWolfCircle + 4.f ? d - 4.f : kWolfCircle;
        const float tx = px + r * std::sin(a), tz = pz + r * std::cos(a);
        goalYaw = std::atan2(tx - c.x, tz - c.z);
        goalSpeed = d > kWolfCircle + 6.f ? s.walk * 2.6f : s.walk * 1.3f;
        if (c.timer <= 0.f && d < kWolfCircle + 3.f) {  // the lunge: only one of the pack at a time
          bool other = false;
          for (const Creature &o : all) other = other || (&o != &c && o.kind == kWolf && o.state == kCrLunge);
          if (!other) { c.state = kCrLunge; c.timer = 4.f; } else c.timer = 2.f;
        }
        break;
      }
      case kCrLunge:
        c.headGoal = 0.f;
        if (!wild) { c.state = kCrFlee; break; }
        goalYaw = std::atan2(-dx, -dz); goalSpeed = s.run;
        if (d < 1.1f) {  // got you: a snatch, and the pack slinks off
          ++bites;
          for (Creature &o : all) if (o.kind == kWolf && o.herd == c.herd && o.out) { o.state = kCrFlee; o.shy = 240.f; }
        } else if (c.timer <= 0.f) { c.state = kCrStalk; c.timer = 3.f + 3.f * rnd(c.rng); }
        break;
      default: {  // roaming its woods
        c.headGoal = 0.3f;
        if (wild && d < reach * (running ? 1.3f : 1.f)) {  // you: in reach; the whole pack comes
          for (Creature &o : all)
            if (o.kind == kWolf && o.herd == c.herd && o.out && o.state != kCrLunge) { o.state = kCrStalk; o.timer = 9.f + 6.f * rnd(o.rng); }
          break;
        }
        const float ex = c.tx - c.x, ez = c.tz - c.z;
        if (c.state == kCrWalk && std::hypot(ex, ez) > 1.f && c.timer > 0.f) { goalYaw = std::atan2(ex, ez); goalSpeed = s.walk; break; }
        if (c.timer <= 0.f || c.state == kCrWalk) {
          c.state = kCrGraze; c.timer = 4.f + 8.f * rnd(c.rng);
          for (int tries = 0; tries < 6; ++tries) {
            const float a = 6.2832f * rnd(c.rng), r = s.roam * std::sqrt(rnd(c.rng));
            const float x = c.homeX + r * std::cos(a), z = c.homeZ + r * std::sin(a);
            if (w.walkable(x, z, s.body) && w.houseDist(x, z) > kWolfFromHouses) { c.tx = x; c.tz = z; c.state = kCrWalk; c.timer = 40.f; break; }
          }
        }
        break;
      }
    }
    step(c, dt, goalSpeed, goalYaw, w, c.state != kCrStalk && c.state != kCrLunge);
  }
  // turn toward goalYaw and step at goalSpeed where the ground allows (else try aside); keepOut: not
  // into the village
  void step(Creature &c, float dt, float goalSpeed, float goalYaw, const CreatureWorld &w, bool keepOut) {
    const Species &s = kSpecies[c.kind];
    const float turn = (goalSpeed > 2.f * s.walk ? 7.f : 3.f) * dt;
    c.yaw += std::clamp(std::remainder(goalYaw - c.yaw, 6.2832f), -turn, turn);
    c.speed += std::clamp(goalSpeed - c.speed, -12.f * dt, (goalSpeed > 2.f * s.walk ? 14.f : 3.f) * dt);
    if (c.speed > 0.01f) {
      bool moved = false;
      for (float off : {0.f, 0.5f, -0.5f, 1.f, -1.f, 1.6f, -1.6f}) {
        const float a = c.yaw + off, st = c.speed * dt;
        const float nx = c.x + std::sin(a) * st, nz = c.z + std::cos(a) * st;
        const float look = std::max(0.6f, c.speed * 0.35f);
        if (w.walkable(c.x + std::sin(a) * look, c.z + std::cos(a) * look, s.body) && slopeAt(w, nx, nz) < s.maxSlope &&
            (!keepOut || w.houseDist(nx, nz) > kWolfFromHouses - (bold ? kWolfBolder : 0.f) - 10.f || w.houseDist(nx, nz) > w.houseDist(c.x, c.z))) {
          c.x = nx; c.z = nz;
          if (off != 0.f) c.yaw += std::clamp(off, -turn * 2.f, turn * 2.f);
          moved = true;
          break;
        }
      }
      if (!moved) c.speed = 0.f;
    }
    c.y = w.height(c.x, c.z);
    const float stride = c.speed > 1.8f * s.walk ? s.runStride : s.stride;
    c.phase = std::fmod(c.phase + c.speed * dt / stride, 1.f);
    c.head += std::clamp(c.headGoal - c.head, -2.5f * dt, 2.5f * dt);
  }
  static float slopeAt(const CreatureWorld &w, float x, float z) {
    const float gx = w.height(x + 0.7f, z) - w.height(x - 0.7f, z), gz = w.height(x, z + 0.7f) - w.height(x, z - 0.7f);
    return std::sqrt(gx * gx + gz * gz) / 1.4f;
  }
};
