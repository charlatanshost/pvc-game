// Footprints in the snow (footprints.hpp), without the game: steps leave prints at a
// stride, left and right of the way; none off the snow or across a jump; the GPU's grid
// names every print near the player in the cells it reaches; old ones fill in.
// Build and run: tests/footprints_test.sh
#include "../footprints.hpp"
#include <cstdio>
#include <cstdlib>
#include <memory>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)

int main() {
  auto sp = std::make_unique<SnowPrints>();  // (large)
  {  // a 10 m walk along +z at 1.4 m/s: a print every stride, alternating sides, facing +z
    Footprints f; f.tick(22.f, 10.f, 0.f, 0.f);
    for (int s = 0; s <= 200; ++s) f.step(0, 0.f, 0.05f * s, 1.4f, true);
    const float stride = 0.3f + 0.11f * 1.4f;
    CHECK(std::abs(int(f.size()) - int(10.f / stride)) <= 1);
    f.build(*sp, 0.f, 5.f);
    CHECK(sp->n == int(f.size()));
    int left = 0, right = 0;
    for (int i = 0; i < sp->n; ++i) {
      const float *q = sp->p[i];
      CHECK(std::fabs(q[2]) < 1e-3f && std::fabs(q[3] - 1.f) < 1e-3f);  // facing +z (sin, cos), fresh
      (q[0] > 0.f ? right : left)++;
      CHECK(std::fabs(std::fabs(q[0]) - 0.085f) < 1e-3f);
      // it's named in the cell under its middle
      const int cx = int(std::floor((q[0] - sp->x0) / kPrintCell)), cz = int(std::floor((q[1] - sp->z0) / kPrintCell));
      bool named = false;
      for (int s = 0; s < kPrintSlots; ++s) named = named || sp->cell[cz * kPrintN + cx][s] == i;
      CHECK(named);
    }
    CHECK(std::abs(left - right) <= 1);
  }
  {  // off the snow, and a jump of over 2 m (a teleport): no prints for it
    Footprints f; f.tick(22.f, 10.f, 0.f, 0.f);
    for (int s = 0; s <= 100; ++s) f.step(0, 0.f, 0.05f * s, 1.4f, false);
    CHECK(f.size() == 0);
    f.step(1, 0.f, 0.f, 1.4f, true);
    f.step(1, 0.f, 30.f, 1.4f, true);
    CHECK(f.size() == 0);
  }
  {  // they fill in: fresh, half filled at about two thirds of their life, gone after it; snow fills them faster
    Footprints f; f.tick(22.f, 10.f, 0.f, 0.f);
    for (int s = 0; s <= 40; ++s) f.step(0, 0.f, 0.05f * s, 1.4f, true);
    f.tick(22.f, 10.f + 0.65f * Footprints::kLife, 0.f, 0.f);
    f.build(*sp, 0.f, 0.f);
    CHECK(sp->n > 0 && std::fabs(sp->p[0][3] - 0.5f) < 0.05f);
    f.tick(22.f, 10.f + Footprints::kLife + 0.1f, 0.f, 0.f);
    f.build(*sp, 0.f, 0.f);
    CHECK(sp->n == 0);
    Footprints g; g.tick(22.f, 10.f, 0.f, 0.f);
    for (int s = 0; s <= 40; ++s) g.step(0, 0.f, 0.05f * s, 1.4f, true);
    g.tick(22.f, 10.f + 0.2f * Footprints::kLife, 0.2f * Footprints::kLife, 1.f);  // snowing: 6 times as fast
    g.build(*sp, 0.f, 0.f);
    CHECK(sp->n == 0);
  }
  {  // far ones stay off the GPU's grid; a trodden cell keeps only the newest
    Footprints f; f.tick(22.f, 10.f, 0.f, 0.f);
    for (int s = 0; s <= 40; ++s) f.step(0, 100.f, 0.05f * s, 1.4f, true);
    f.build(*sp, 0.f, 0.f);
    CHECK(sp->n == 0);
    for (int k = 0; k < 12; ++k) {  // twelve walks over the same 2 m
      for (int s = 0; s <= 40; ++s) f.step(1, 0.2f, 0.05f * s, 1.4f, true);
      f.step(1, 0.2f, 50.f, 1.4f, true);  // (and away)
    }
    f.build(*sp, 0.f, 0.f);
    CHECK(sp->n > 0 && sp->n < 12 * 4);
    int over = 0;
    for (int c = 0; c < kPrintN * kPrintN; ++c) over += sp->cell[c][kPrintSlots - 1] != 0xffff;
    CHECK(over > 0);  // full cells: the rest left out
  }
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails ? 1 : 0;
}
