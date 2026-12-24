// The home designer's house (house.hpp), without the game: a design's text round trip, the limits a
// wing and a porch keep to (the ground is levelled for them), where the wing's doorway goes, what
// houseCovers counts as under the roofs, the mesh staying inside the levelled ground, and the inner walls'
// rooms (each its least, the front door in the middle room, no window or chimney in a wall), and an upper floor
// (its limits, the stairs fitting the room at a climbable pitch, the designer's rows that skip what it rules out).
// Build and run: tests/house_test.sh
#include "../house.hpp"
#include <cstdio>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)

int main() {
  {  // text: 18 fields round trip; the old 13 still read (no wing, no porch)
    HouseDesign g; g.w = 7.8f; g.d = 6.f; g.wing = 2; g.wingW = 2.6f; g.wingD = 4.4f; g.porch = 1; g.porchD = 1.6f; g.wallCol = 4;
    g = houseDesignClamp(g);
    HouseDesign r; CHECK(parseHouseDesign(houseDesignText(g).c_str(), r));
    CHECK(houseDesignText(r) == houseDesignText(g) && r.wing == 2 && r.porch == 1);
    HouseDesign o = g; CHECK(parseHouseDesign("8.50,6.80,2.90,2.40,1.50,2,3,2,2,1,5,3,4", o));
    CHECK(o.wing == 0 && o.porch == 0 && o.w == 8.5f && o.roofCol == 4);
    CHECK(!parseHouseDesign("8.5,6.8", o));
    g.inner = 3; g.bedW = 2.8f; g.workW = 2.4f; g.w = 8.6f; g = houseDesignClamp(g);  // 21 fields: the inner walls
    CHECK(parseHouseDesign(houseDesignText(g).c_str(), r) && r.inner == 3 && houseDesignText(r) == houseDesignText(g));
    CHECK(parseHouseDesign("7.80,6.00,2.80,1.80,0.90,1,2,1,1,1,0,0,0,2,3.60,4.40,1,1.60", o) && o.inner == 0 && o.wing == 2);  // (18: none)
    g.inner = 2; g.upper = 1; g = houseDesignClamp(g);  // 22: the upper floor
    CHECK(parseHouseDesign(houseDesignText(g).c_str(), r) && r.upper == 1 && houseDesignText(r) == houseDesignText(g));
    CHECK(parseHouseDesign("7.80,6.00,2.80,1.80,0.90,1,2,1,1,1,0,0,0,2,3.60,4.40,1,1.60,3,2.60,2.20", o) && o.upper == 0 && o.inner == 3);  // (21: none)
  }
  {  // the village's houses: no extensions
    for (uint32_t s = 0; s < 64; ++s) { const HouseInfo hi = houseDesign(s).info(); CHECK(!hi.wing && !hi.porch); }
  }
  {  // a wing and a porch stay on the levelled ground, whatever is asked; the doorway clears the bed and the chest
    for (int wing = 1; wing <= 2; ++wing)
      for (float w = 4.f; w <= 10.f; w += 0.7f)
        for (float d = 3.5f; d <= 8.f; d += 0.6f)
          for (float ww = 1.f; ww <= 6.f; ww += 1.3f)
            for (float wd = 2.f; wd <= 8.f; wd += 1.5f) {
              HouseDesign g; g.w = w; g.d = d; g.wing = wing; g.wingW = ww; g.wingD = wd; g.porch = 2; g.porchD = 3.f;
              g = houseDesignClamp(g);
              const HouseInfo hi = g.info();
              CHECK(g.w * 0.5f + g.wingW <= kHomeReachX + 1e-4f && g.wingW >= 2.4f - 1e-4f && g.wingD <= g.d + 1e-4f && g.wingD >= 3.f - 1e-4f);
              CHECK(g.d * 0.5f + g.porchD <= kHomeReachZ + 1e-4f && g.porchD >= 1.2f - 1e-4f);
              const float D = g.d * 0.5f, t = kHouseWall;
              CHECK(hi.wingDoorZ - 0.45f >= -D + t + (wing == 1 ? 1.1f : 0.7f) - 1e-4f);  // (the bed, left; the chest, right)
              CHECK(hi.wingDoorZ + 0.45f <= -D + g.wingD - t + 1e-4f);                     // inside the wing
            }
  }
  {  // what's under the roofs
    HouseDesign g; g.w = 6.f; g.d = 5.f; g.wing = 1; g.wingW = 3.f; g.wingD = 3.6f; g.porch = 1; g.porchD = 1.6f; g.doorX = 0.f;
    const HouseInfo hi = houseDesignClamp(g).info();
    CHECK(houseCovers(hi, 0.f, 0.f));
    CHECK(houseCovers(hi, -4.5f, -1.5f) && !houseCovers(hi, 4.5f, -1.5f));  // the wing's on the left
    CHECK(!houseCovers(hi, -4.5f, 2.f));                                      // (it's against the back: not out front)
    CHECK(houseCovers(hi, 0.5f, 3.f) && !houseCovers(hi, 0.5f, 4.5f));       // the porch, before the door
    CHECK(!houseCovers(hi, 2.9f, 3.f));                                       // (by the door: not the full width)
  }
  {  // the mesh: inside the levelled ground (the roofs' overhangs a little past the walls)
    MaterialSet ms;
    HouseDesign g; g.w = 9.f; g.d = 7.4f; g.wing = 2; g.wingW = 9.f; g.wingD = 9.f; g.porch = 2; g.porchD = 9.f; g.chimney = 2; g.floor = 2;
    g = houseDesignClamp(g);
    const HouseMats hm = makeHouseMats(g, ms);
    const std::vector<Tri> tris = buildHouse(g, hm);
    float maxX = 0.f, maxZ = 0.f, minZ = 0.f;
    for (const Tri &tr : tris) for (V3 v : {tr.v0, tr.v1, tr.v2}) { maxX = std::max(maxX, std::fabs(v.x)); maxZ = std::max(maxZ, v.z); minZ = std::min(minZ, v.z); }
    CHECK(!tris.empty() && maxX <= kHomeReachX + 0.31f && maxZ <= kHomeReachZ + 0.21f && -minZ <= kHomeMaxD * 0.5f + 0.46f);
    const size_t plain = buildHouse(houseDesignClamp(HouseDesign{}), hm).size();
    CHECK(tris.size() > plain);  // (the wing and the porch add to it)
  }
  {  // inner walls: whatever is asked, each room keeps its least, the front door opens into the middle room, and the
     // doorways clear the bed (left) and the chest (right); no window glass in an inner wall, nor a chimney through one
    MaterialSet ms;
    const HouseMats hm = makeHouseMats(houseDesignClamp(HouseDesign{}), ms);
    for (int inner = 1; inner <= 3; ++inner)
      for (int wing = 0; wing <= 2; ++wing)
        for (float w = 4.f; w <= 10.f; w += 0.9f)
          for (float bw = 1.f; bw <= 6.f; bw += 1.7f)
            for (float kw = 1.f; kw <= 6.f; kw += 1.7f)
              for (float dx = -4.f; dx <= 4.f; dx += 1.6f) {
                HouseDesign g; g.w = w; g.inner = inner; g.bedW = bw; g.workW = kw; g.doorX = dx; g.wing = wing; g.winFront = 2; g.winBack = 3; g.chimney = 1 + (inner & 1);
                g = houseDesignClamp(g);
                const HouseInfo hi = g.info();
                const float Wi = g.w * 0.5f - kHouseWall, Di = g.d * 0.5f - kHouseWall;
                CHECK(hi.bedroom == bool(inner & 1) && hi.workroom == bool(inner & 2));
                CHECK(hi.midX1 - hi.midX0 >= houseMidMin(inner) - 1e-3f);
                if (hi.bedroom) CHECK(hi.bedWallX - 0.5f * kInnerWall - (-Wi) >= 2.4f - 1e-3f && hi.bedDoorZ - 0.45f >= -Di + 2.2f - 1e-3f && hi.bedDoorZ + 0.45f <= Di - 0.1f + 1e-3f);
                if (hi.workroom) CHECK(Wi - (hi.workWallX + 0.5f * kInnerWall) >= 2.f - 1e-3f && hi.workDoorZ - 0.45f >= -Di + 0.85f - 1e-3f && hi.workDoorZ + 0.45f <= Di - 0.1f + 1e-3f);
                CHECK(g.doorX - kHouseDoorW * 0.5f >= hi.midX0 - 1e-3f && g.doorX + kHouseDoorW * 0.5f <= hi.midX1 + 1e-3f);
                if (dx != -4.f || bw > 2.f || wing) continue;  // (the mesh: some of them)
                for (const Tri &tr : buildHouse(g, hm)) {
                  if (tr.mat != hm.m[4]) continue;  // glass
                  const float x = (tr.v0.x + tr.v1.x + tr.v2.x) / 3.f;
                  if (hi.bedroom) CHECK(std::fabs(x - hi.bedWallX) > 0.5f * kInnerWall + 0.1f);
                  if (hi.workroom) CHECK(std::fabs(x - hi.workWallX) > 0.5f * kInnerWall + 0.1f);
                }
              }
  }
  {  // an upper floor: whatever is asked, deep and wide enough, no bedroom below or wing on the stairs' side, the stairs
     // inside the room at a pitch you can walk (risers <= 22 cm, treads >= 22 cm), the door clear of their foot
    for (int inner = 0; inner <= 3; ++inner)
      for (int wing = 0; wing <= 2; ++wing)
        for (float w = 4.f; w <= 10.f; w += 0.9f)
          for (float d = 3.5f; d <= 8.f; d += 0.7f)
            for (float h = 2.f; h <= 3.5f; h += 0.4f)
              for (float dx = -4.f; dx <= 4.f; dx += 2.f) {
                HouseDesign g; g.w = w; g.d = d; g.h = h; g.inner = inner; g.wing = wing; g.doorX = dx; g.upper = 1; g.floor = int(w) % 3;
                g = houseDesignClamp(g);
                const HouseInfo hi = g.info();
                const float Wi = g.w * 0.5f - kHouseWall, Di = g.d * 0.5f - kHouseWall;
                CHECK(hi.upper && g.d >= 5.6f - 1e-3f && g.w >= 5.4f - 1e-3f && !(g.inner & 1) && g.wing != 1);
                CHECK(hi.stairRise <= 0.22f && hi.stairTread >= 0.22f && hi.stairRampZ <= Di - 0.3f + 1e-3f && hi.stairEdgeZ > -Di);
                CHECK(std::fabs(hi.stairY0 + float(hi.stairN) * hi.stairRise - hi.upY) < 1e-3f && hi.h > hi.upY + 2.f);
                CHECK(g.doorX - kHouseDoorW * 0.5f >= hi.stairX1 + 0.1f && g.doorX + kHouseDoorW * 0.5f <= hi.midX1 + 1e-3f);
                CHECK(g.w * 0.5f + (g.wing ? g.wingW : 0.f) <= kHomeReachX + 1e-3f);
                if (hi.workroom) CHECK(hi.workWallX - 0.5f * kInnerWall - hi.stairX1 >= 1.8f - 1e-3f);  // (the stove beside the stairs)
                (void)Wi;
              }
    HouseDesign g; g.upper = 1; g = houseDesignClamp(g);  // the designer: the rows it rules out are stepped past
    for (int k = 0; k < 4; ++k) { CHECK(houseDesignStep(g, 10, 1)); CHECK(!(g.inner & 1)); }
    for (int k = 0; k < 4; ++k) { CHECK(houseDesignStep(g, 14, k & 1 ? -1 : 1)); CHECK(g.wing != 1); }
    MaterialSet ms;
    const HouseMats hm = makeHouseMats(g, ms);
    CHECK(buildHouse(g, hm).size() > buildHouse(houseDesignClamp(HouseDesign{}), hm).size());
  }
  {  // the plot's new house: a cottage whatever is asked; each stage of it more than the one before
    HouseDesign g; g.upper = 1; g.wing = 1; g.porch = 1; g.inner = 3; g = plotDesignClamp(g);
    CHECK(!g.upper && !g.wing && !g.porch && !g.inner);
    MaterialSet ms;
    const HouseMats hm = makeHouseMats(g, ms);
    size_t n0 = 0;
    for (int st = kSiteStakes; st <= kHouseBuilt; ++st) { const size_t n = buildHouse(g, hm, st).size(); CHECK(n > n0); n0 = n; }
    CHECK(buildHouse(g, hm, kHouseBuilt).size() == buildHouse(g, hm).size());
  }
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails ? 1 : 0;
}
