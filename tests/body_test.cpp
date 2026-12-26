// The customizer's sliders on a MakeHuman body: for each slider (from customizer.hpp, tests/body_test.sh)
// on a woman and a man, the body blended at its two ends; how far the vertices move (the most, in cm).
// A slider that moves nothing on either is reported: it does nothing on MakeHuman people (unless it isn't
// a shape: HEIGHT scales the body, FRECKLES and BLUSH paint the skin, BROWS colors and thickens the brows).
// Then every wardrobe item fitted to the body: it must land on it (finite, within 2 m of the body's box).
#include "../humanshape.hpp"
#include "../wardrobe.hpp"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <unistd.h>
#include <cstdlib>

struct Slider { const char *name; float CharacterParams::*p; float lo, hi; };
static const Slider kSliders[] = {
#include "sliders.inc"
};

int main(int argc, char **argv) {
  HumanPack pack;
  if (!pack.load("third_party/makehuman2/hm08.pvch")) { printf("no MakeHuman pack (tools/get_makehuman.sh): skipped\n"); return 0; }
  const bool verbose = argc > 1 && !strcmp(argv[1], "-v");
  float ylo = 1e9f, yhi = -1e9f;
  for (V3 v : humanMorph(pack, humanShapeOf(CharacterParams{}))) { ylo = std::fmin(ylo, v.y); yhi = std::fmax(yhi, v.y); }
  const float toCm = 175.f / (yhi - ylo);  // (the default body as 1.75 m tall: the pack's units to cm)
  if (verbose) printf("default body %.2f units tall: 1 unit = %.1f cm\n", yhi - ylo, toCm);
  static const char *kNotShape[] = {"HEIGHT", "FRECKLES", "BLUSH", "BROWS"};
  int fails = 0;
  for (const Slider &s : kSliders) {
    bool notShape = false;
    for (const char *n : kNotShape) notShape = notShape || !strcmp(n, s.name);
    float most[2] = {0.f, 0.f};
    for (int sex = 0; sex < 2; ++sex) {
      CharacterParams c; c.sex = float(sex); c.chest = sex ? 1.15f : 1.f;
      CharacterParams a = c, b = c; a.*s.p = s.lo; b.*s.p = s.hi;
      const std::vector<V3> va = humanMorph(pack, humanShapeOf(a)), vb = humanMorph(pack, humanShapeOf(b));
      for (size_t i = 0; i < va.size(); ++i) most[sex] = std::fmax(most[sex], len(vb[i] - va[i]));
    }
    const float cm[2] = {most[0] * toCm, most[1] * toCm};
    const bool dead = cm[0] < 0.2f && cm[1] < 0.2f;
    if (dead && !notShape) ++fails;
    if (verbose || (dead && !notShape))
      printf("%-12s man %6.2f cm  woman %6.2f cm%s\n", s.name, cm[0], cm[1], dead ? (notShape ? "  (not a shape)" : "  NO EFFECT") : "");
  }
  // the wardrobe's items fitted to MakeHuman's default body. Each must land on the body; and (-v, for looking
  // into a fit) how far it is from where its own obj has it, which is only a hint: items are made on other bodies
  {
    const std::vector<V3> base = humanMorph(pack, HumanShape{});
    V3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (V3 p : base) { lo = {std::fmin(lo.x, p.x), std::fmin(lo.y, p.y), std::fmin(lo.z, p.z)}; hi = {std::fmax(hi.x, p.x), std::fmax(hi.y, p.y), std::fmax(hi.z, p.z)}; }
    const float m = 200.f / toCm;  // (big wings span 3 m)
    const Wardrobe &W = wardrobe();
    const std::string root = "third_party/makehuman_assets/system/";
    int n = 0, bad = 0;
    for (int sl = 0; sl < kNumWear; ++sl)
      for (const WearItem &it : W.slot[sl]) {
        if (sl == kWSkin) continue;
        const std::string rel = it.path + ".mhclo";
        HumanProxy px;
        if (!px.load(root + rel)) continue;
        std::vector<V3> obj;
        if (FILE *o = fopen((px.dir + [&] { FILE *f = fopen((root + rel).c_str(), "r"); char ln[600], v[512] = ""; while (f && fgets(ln, sizeof ln, f)) if (sscanf(ln, "obj_file %511s", v) == 1) break; if (f) fclose(f); return std::string(v); }()).c_str(), "r")) {
          char ln[256]; float x, y, z;
          while (fgets(ln, sizeof ln, o)) if (ln[0] == 'v' && ln[1] == ' ' && sscanf(ln + 2, "%f %f %f", &x, &y, &z) == 3) obj.push_back({x, y, z});
          fclose(o);
        }
        std::vector<V3> pos; std::vector<HumanInfl> infl;
        px.fit(pack, base, pos, infl);
        bool lands = !pos.empty();
        for (V3 p : pos) lands = lands && std::isfinite(p.x + p.y + p.z) && p.x > lo.x - m && p.x < hi.x + m && p.y > lo.y - m && p.y < hi.y + m && p.z > lo.z - m && p.z < hi.z + m;
        ++n;
        if (!lands) { ++bad; printf("%-8s %-44s does not land on the body\n", kWearKey[sl], it.name.c_str()); }
        if (!verbose || obj.size() != px.refs.size()) continue;
        V3 mean{};  // (the pack's origin is at the feet, MakeHuman's lower: the shift every item shares, taken out)
        for (size_t i = 0; i < pos.size(); ++i) mean = mean + (pos[i] - obj[i] * 0.1f);
        mean = mean * (1.f / float(pos.size()));
        float worst = 0.f; V3 wd{};
        for (size_t i = 0; i < pos.size(); ++i) { const V3 d = pos[i] - obj[i] * 0.1f - mean; if (len(d) > worst) { worst = len(d); wd = d; } }
        printf("%-8s %-44s from its obj %6.1f cm (%+.1f %+.1f %+.1f)\n", kWearKey[sl], it.name.c_str(), worst * toCm, wd.x * toCm, wd.y * toCm, wd.z * toCm);
      }
    printf("%d items fitted, %d not on the body\n", n, bad);
    fails += bad;
  }
  {  // a model's paints, saved with the character: set ones kept, the rest as made
    CharacterParams c; c.modelTint[1] = V3{0.75f, 0.12f, 0.10f};
    char path[] = "/tmp/body_tintXXXXXX"; const int fd = mkstemp(path); if (fd >= 0) close(fd);
    CharacterParams d;
    const bool ok = saveCharacter(c, path) && loadCharacter(d, path);
    unlink(path);
    const bool same = ok && d.modelTint[0].x < 0.f && std::fabs(d.modelTint[1].x - 0.75f) < 1e-3f && std::fabs(d.modelTint[1].z - 0.10f) < 1e-3f && d.modelTint[3].x < 0.f;
    CharacterParams e; setCharacterKey(e, "tint4 0.1 0.2 0.3");
    if (!same || std::fabs(e.modelTint[3].y - 0.2f) > 1e-4f) { printf("FAIL: paints saved %d, read %.2f %.2f\n", ok, d.modelTint[1].x, e.modelTint[3].y); ++fails; }
    else printf("paints saved and read\n");
  }
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails ? 1 : 0;
}
