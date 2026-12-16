// The animals (creatures.hpp), without the game: homes away from the houses, deer near
// woods; grazing round home; watching you, then running (from further if you run), a herd
// together; out at their own hours and never appearing in sight; never crossing what they
// can't walk on; the pose for the GPU shape.
// Build and run: tests/creatures_test.sh
#include "../creatures.hpp"
#include <cstdio>
#include <cstdlib>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)

// A flat island 1 km across: a house at the middle, woods in rings of trees, a long wall
// (say, a cliff) along x = 300 that nothing may cross.
struct TestWorld {
  std::vector<std::pair<float, float>> trees;
  CreatureWorld w;
  TestWorld() {
    for (int k = 0; k < 400; ++k) {  // clumps of woods around the island, 150-450 m out
      const float a = 6.2832f * Creatures::unit(Creatures::hash(k * 7u + 1u)), r = 150.f + 300.f * Creatures::unit(Creatures::hash(k * 7u + 2u));
      const float cx = r * std::cos(a), cz = r * std::sin(a);
      for (int t = 0; t < 6; ++t) {
        const float b = 6.2832f * Creatures::unit(Creatures::hash(k * 31u + t)), d = 3.f + 6.f * Creatures::unit(Creatures::hash(k * 37u + t));
        trees.push_back({cx + d * std::cos(b), cz + d * std::sin(b)});
      }
    }
    w.x0 = -500.f; w.z0 = -500.f; w.size = 1000.f; w.water = 0.f;
    w.height = [](float, float) { return 2.f; };
    w.houseDist = [](float x, float z) { return std::hypot(x, z); };
    w.trees = [this](float x, float z, float r) {
      int n = 0;
      for (auto &t : trees) n += (t.first - x) * (t.first - x) + (t.second - z) * (t.second - z) < r * r;
      return n;
    };
    w.walkable = [this](float x, float z, float r) {
      if (std::fabs(x) > 480.f || std::fabs(z) > 480.f) return false;  // the sea
      if (std::hypot(x, z) < 8.f + r) return false;                       // the house
      if (std::fabs(x - 300.f) < 1.f + r) return false;                   // the wall
      for (auto &t : trees) if ((t.first - x) * (t.first - x) + (t.second - z) * (t.second - z) < (0.4f + r) * (0.4f + r)) return false;
      return true;
    };
  }
};

int main() {
  TestWorld tw;
  const CreatureWorld &w = tw.w;
  Creatures cr;
  cr.build(7u, w);
  printf("placed: %d deer, %d foxes, %d rabbits\n", cr.count(kDeer), cr.count(kFox), cr.count(kRabbit));
  CHECK(cr.count(kDeer) >= 8 && cr.count(kFox) >= 3 && cr.count(kRabbit) >= 10);
  for (const Creature &c : cr.all) {
    CHECK(w.walkable(c.x, c.z, kSpecies[c.kind].body));
    const float hd = w.houseDist(c.homeX, c.homeZ);
    CHECK(hd > (c.kind == kDeer ? 70.f : c.kind == kFox ? 45.f : 18.f));
    if (c.kind == kDeer) CHECK(w.trees(c.homeX, c.homeZ, 25.f) >= 3);  // at the woods' edge
  }
  {  // the same island, the same animals
    Creatures again; again.build(7u, w);
    CHECK(again.all.size() == cr.all.size());
    for (size_t i = 0; i < cr.all.size() && i < again.all.size(); ++i) CHECK(again.all[i].x == cr.all[i].x && again.all[i].z == cr.all[i].z);
  }
  {  // left alone for 10 minutes at noon (you far away): they graze and wander round home, on ground they can walk
    Creatures c = cr;
    float worst = 0.f; int walked = 0;
    for (int s = 0; s < 18000; ++s) {
      c.update(1.f / 30.f, 0.f, 0.f, false, 12.f, w);
      for (const Creature &a : c.all) {
        if (!a.out || a.kind == kFox) continue;
        worst = std::max(worst, std::hypot(a.x - a.homeX, a.z - a.homeZ) - kSpecies[a.kind].roam);
        if (s % 300 == 0) CHECK(w.walkable(a.x, a.z, 0.f));
        walked += a.state == kCrWalk;
      }
    }
    CHECK(worst < 1.5f);
    CHECK(walked > 0);
  }
  // one deer, alone, grazing at (100, 0) with home there
  auto lone = [&](int kind) {
    Creatures c;
    Creature a; a.kind = kind; a.x = a.homeX = 100.f; a.z = a.homeZ = 0.f; a.y = 2.f; a.timer = 1e9f; a.rng = 12345u;
    c.all.push_back(a);
    return c;
  };
  {  // you walk up slowly: it looks up and watches first, then runs once you're close, until it's safe
    Creatures c = lone(kDeer);
    float px = 100.f - 60.f;
    int watched = -1, ran = -1;
    for (int s = 0; s < 3000; ++s) {
      if (ran < 0 && c.all[0].state != kCrFlee) px += 1.2f / 30.f;  // (you stop once it runs)
      c.update(1.f / 30.f, px, 0.f, false, 12.f, w);
      const Creature &a = c.all[0];
      const float d = std::hypot(a.x - px, a.z);
      if (watched < 0 && a.state == kCrAlert) { watched = s; CHECK(d < kSpecies[kDeer].alert + 0.1f && d > kSpecies[kDeer].flee); }
      if (ran < 0 && a.state == kCrFlee) { ran = s; CHECK(d < kSpecies[kDeer].flee + 0.1f); }
    }
    CHECK(watched >= 0 && ran > watched);
    const Creature &a = c.all[0];
    CHECK(a.state != kCrFlee && std::hypot(a.x - px, a.z) > kSpecies[kDeer].safe);
    CHECK(a.x > 100.f);  // away from you
  }
  {  // running, you're noticed from further: at 20 m a walker is only watched, a runner makes it flee
    for (bool running : {false, true}) {
      Creatures c = lone(kDeer);
      bool fled = false;
      for (int s = 0; s < 120; ++s) { c.update(1.f / 30.f, 80.f, 0.f, running, 12.f, w); fled = fled || c.all[0].state == kCrFlee; }
      CHECK(fled == running);
    }
  }
  {  // it reaches a run's speed, and its pose says so (gait 2); grazing, the head is down
    Creatures c = lone(kDeer);
    float top = 0.f; float pose = 0.f;
    for (int s = 0; s < 90; ++s) { c.update(1.f / 30.f, 92.f, 0.f, false, 12.f, w); if (c.all[0].speed > top) { top = c.all[0].speed; pose = c.all[0].pose(); } }
    CHECK(top > 0.9f * kSpecies[kDeer].run);
    const float hl = std::floor(pose / 8.f), r = pose - 8.f * hl;
    CHECK(int(std::floor(r / 2.f)) == 2);
    Creature g; g.kind = kDeer; g.speed = 0.f; g.head = 1.f; g.phase = 0.3f;
    const float gp = g.pose(), ghl = std::floor(gp / 8.f), gr = gp - 8.f * ghl;
    CHECK(int(ghl) == 7 && int(std::floor(gr / 2.f)) == 0 && std::fabs(gr - 0.3f) < 1e-5f);
  }
  {  // a herd runs together: you come near one, the others (out of your range) go too
    Creatures c;
    for (int k = 0; k < 3; ++k) {
      Creature a; a.kind = kDeer; a.herd = 0; a.x = a.homeX = 100.f + 6.f * k; a.z = a.homeZ = 0.f; a.y = 2.f; a.timer = 1e9f; a.rng = 99u + k;
      c.all.push_back(a);
    }
    for (int s = 0; s < 20; ++s) c.update(1.f / 30.f, 88.f, 0.f, false, 12.f, w);  // 12 m from the first, 24 and 30 from the others
    for (const Creature &a : c.all) CHECK(a.state == kCrFlee);
  }
  {  // a fleeing deer stops at the wall, never through it
    Creatures c = lone(kDeer);
    c.all[0].x = c.all[0].homeX = 290.f;
    bool crossed = false;
    for (int s = 0; s < 600; ++s) { c.update(1.f / 30.f, 280.f, 0.f, true, 12.f, w); crossed = crossed || c.all[0].x > 300.f; }
    CHECK(!crossed);
  }
  {  // a rabbit zigzags as it runs: its heading changes
    Creatures c = lone(kRabbit);
    float minYaw = 1e9f, maxYaw = -1e9f; int fleeing = 0;
    for (int s = 0; s < 90; ++s) {
      c.update(1.f / 30.f, 97.f, 0.f, false, 12.f, w);
      if (c.all[0].state == kCrFlee && c.all[0].speed > 3.f) { ++fleeing; minYaw = std::min(minYaw, c.all[0].yaw); maxYaw = std::max(maxYaw, c.all[0].yaw); }
    }
    CHECK(fleeing > 15 && maxYaw - minYaw > 0.2f);
  }
  {  // hours: a fox goes in at 10:00 and comes out at 17:00 (you far away); not while you're near
    Creatures c = lone(kFox);
    c.update(0.1f, -300.f, 0.f, false, 10.f, w);
    CHECK(!c.all[0].out);
    c.update(0.1f, -300.f, 0.f, false, 17.f, w);
    CHECK(c.all[0].out);
    c.update(0.1f, 110.f, 0.f, false, 10.f, w);  // morning, but you're 10 m away: it stays
    CHECK(c.all[0].out);
    Creatures d = lone(kDeer);
    d.update(0.1f, -300.f, 0.f, false, 23.f, w);
    CHECK(!d.all[0].out);
    d.update(0.1f, -300.f, 0.f, false, 12.f, w);
    CHECK(d.all[0].out && d.all[0].x == 100.f);  // back home
  }
  {  // nearest: only those out, nearest first, at most n
    Creatures c = cr;
    std::vector<int> near;
    c.nearest(0.f, 0.f, 1e9f, 5, near);
    CHECK(near.size() == 5);
    for (size_t k = 1; k < near.size(); ++k)
      CHECK(std::hypot(c.all[size_t(near[k])].x, c.all[size_t(near[k])].z) >= std::hypot(c.all[size_t(near[k - 1])].x, c.all[size_t(near[k - 1])].z));
    for (Creature &a : c.all) a.out = false;
    c.nearest(0.f, 0.f, 1e9f, 5, near);
    CHECK(near.empty());
  }
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails ? 1 : 0;
}
