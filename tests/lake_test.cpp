// The ways across the water for the fisher's boat (lake.hpp), without the game: a pool joined to
// the open lake by a narrow channel, and a pool on its own; spots out in open water, the ways
// there all over water, the legs pulled straight.
// Build and run: tests/lake_test.sh
#include <cmath>
struct V3 { float x, y, z; };  // (the game's, scene.hpp: only built here)
#include "../lake.hpp"
#include <cstdio>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)

// Ground 1 m up, the water at 0: a lake (x < -40, 2 m deep), a pool round (0, 0) (radius 5),
// a channel 3 m wide from the pool along z = 0 to the lake, a second pool round (0, 40) on its own.
static float H(float x, float z) {
  if (x < -40.f) return -2.f;
  if (std::hypot(x, z) < 5.f) return -1.f;
  if (std::fabs(z) < 1.5f && x < 0.f) return -1.f;
  if (std::hypot(x, z - 40.f) < 5.f) return -1.f;
  return 1.f;
}

int main() {
  WaterNav nav;
  nav.build(H, 0.f, 0.f, 0.f, 90.f);
  CHECK(nav.search(0.f, 0.f));
  const auto ways = nav.spots(8, 15.f, 70.f, -0.12f);
  CHECK(!ways.empty());
  for (const auto &w : ways) {
    CHECK(!w.empty());
    const V3 e = w.back();
    CHECK(e.x < -44.f);  // (out in the lake, clear of its shore)
    float px = 0.f, pz = 0.f;
    for (const V3 &p : w) { CHECK(nav.clearLeg(px, pz, p.x, p.z)); px = p.x; pz = p.z; }  // every leg over water
    CHECK(w.size() <= 4);  // (pulled straight: out along the channel, then across)
  }
  printf("pool joined to the lake: %zu ways out, the first %zu legs to %.1f %.1f\n", ways.size(), ways[0].size(), ways[0].back().x, ways[0].back().z);
  CHECK(nav.search(0.f, 40.f));  // the pool on its own: no open water joined to it
  CHECK(nav.spots(8, 15.f, 70.f, -0.12f).empty());
  CHECK(!nav.search(20.f, 20.f));  // dry land: no water there
  CHECK(nav.spots(8, 15.f, 70.f, -0.12f).empty());
  printf(fails ? "lake: %d FAILED\n" : "lake: all passed\n", fails);
  return fails ? 1 : 0;
}
