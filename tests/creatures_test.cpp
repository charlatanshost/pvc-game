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
  {  // wolves: packs of 2-3 deep in the woods, well away from the houses
    int packs = 0; for (const Creature &c : cr.all) if (c.kind == kWolf) { CHECK(c.herd >= 0 && w.houseDist(c.homeX, c.homeZ) > 160.f); packs = std::max(packs, 1); }
    printf("wolves: %d\n", cr.count(kWolf));
    CHECK(cr.count(kWolf) >= 2 && packs);
  }
  auto pack = [&](float x) {  // two wolves at (x, 0), home there
    Creatures c;
    for (int k = 0; k < 2; ++k) { Creature a; a.kind = kWolf; a.herd = 0; a.x = a.homeX = x; a.z = a.homeZ = 3.f * k; a.y = 2.f; a.timer = 5.f; a.rng = 777u + k; c.all.push_back(a); }
    return c;
  };
  {  // at night, out in the wilds: they come, circle, and one lunges and snatches; then the pack keeps off a while
    Creatures c = pack(220.f);
    int stalked = -1, bit = -1;
    for (int s = 0; s < 30 * 90 && bit < 0; ++s) {
      c.update(1.f / 30.f, 190.f, 0.f, false, 23.f, w);
      if (stalked < 0 && c.stalking(190.f, 0.f) > 0) stalked = s;
      if (c.bites > 0) bit = s;
    }
    printf("wolves: stalking after %.1f s, a bite after %.1f s\n", stalked / 30.f, bit / 30.f);
    CHECK(stalked >= 0 && bit > stalked && bit - stalked > 30 * 5);  // (circling a while first)
    for (int s = 0; s < 30 * 60; ++s) c.update(1.f / 30.f, 190.f, 0.f, false, 23.f, w);
    CHECK(c.bites == 1);  // (off with it: not straight back)
  }
  {  // a blade waved while they circle: they run, past safe, and don't bite
    Creatures c = pack(220.f);
    bool scared = false;
    for (int s = 0; s < 30 * 90; ++s) {
      c.update(1.f / 30.f, 190.f, 0.f, false, 23.f, w);
      if (!scared && c.stalking(190.f, 0.f) > 0) { float nd = 0.f; c.stalking(190.f, 0.f, &nd); if (nd < 14.f) { CHECK(c.scare(190.f, 0.f, 14.f) == 2); scared = true; } }
    }
    CHECK(scared && c.bites == 0);
    for (const Creature &a : c.all) CHECK(std::hypot(a.x - 190.f, a.z) > 20.f);
  }
  {  // by the village (within kWolfFromHouses), in the day, or safe (flying, swimming): they leave you be
    Creatures c = pack(80.f);
    for (int s = 0; s < 30 * 60; ++s) c.update(1.f / 30.f, 55.f, 0.f, false, 23.f, w);
    CHECK(c.bites == 0 && c.stalking(55.f, 0.f) == 0);
    for (const Creature &a : c.all) CHECK(w.houseDist(a.x, a.z) > kWolfFromHouses - 10.5f);
    Creatures d = pack(220.f); d.safe = true;
    for (int s = 0; s < 30 * 60; ++s) d.update(1.f / 30.f, 190.f, 0.f, false, 23.f, w);
    CHECK(d.bites == 0 && d.stalking(190.f, 0.f) == 0);
  }
  {  // hunting: a shot along the line hits the deer (gone, its herd runs); off the line, a miss; wolves can't be hunted
    Creatures c = lone(kDeer);
    Creature b = c.all[0]; b.herd = 5; c.all[0].herd = 5; b.z = 6.f; c.all.push_back(b);
    CHECK(c.hunt(80.f, 0.f, 0.f, 1.f, 38.f, 0.06f) == -1);
    CHECK(c.hunt(80.f, 0.f, 1.f, 0.f, 38.f, 0.06f) == 0 && !c.all[0].out && c.all[1].state == kCrFlee);
    CHECK(c.hunt(80.f, 0.f, 1.f, 0.f, 38.f, 0.06f) == -1);  // (the other is 6 m off the line at 20 m: wide)
    Creatures p = pack(100.f); CHECK(p.hunt(90.f, 0.f, 1.f, 0.f, 38.f, 0.06f) == -1);
  }
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails ? 1 : 0;
}
