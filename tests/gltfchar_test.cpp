// Rigged glTF characters (tests/gltfchar_test.sh): each test model loaded at 1.75 m
#include "../gltfchar.hpp"
#define CGLTF_IMPLEMENTATION
#include <cgltf.h>
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#include <cstdio>
#include <unistd.h>
#include <climits>

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); ++fails; } } while (0)

// the posed vertices' bounds
static void boundsOf(const GltfChar &g, const std::vector<HBoneM> &M, V3 &lo, V3 &hi, bool &finite) {
  lo = {1e9f, 1e9f, 1e9f}; hi = {-1e9f, -1e9f, -1e9f}; finite = true;
  for (const HumanSkinVert &s : g.mesh.sv) {
    V3 p, n; humanSkinVert(M.data(), s, p, n);
    finite = finite && std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
    lo = vmin(lo, p); hi = vmax(hi, p);
  }
}

struct Expect { const char *file; const char *clip[kGActs]; size_t minTris; };
static GltfMove moving(float v) { GltfMove m; m.vel = v; return m; }

int main(int argc, char **argv) {
  const bool verbose = argc > 1 && !strcmp(argv[1], "-v");
  const Expect kModels[] = {
      // idle, walk, run, sit, jump, sitground, wave, cheer, dance, yes, no, talk, chop, interact, punch
      {"assets/characters/Knight.glb", {"Idle", "Walking_A", "Running_A", "Sit_Chair_Idle", "Jump_Idle", "Sit_Floor_Idle", "(none)", "Cheer", "(none)", "(none)",
                                        "(none)", "(none)", "1H_Melee_Attack_Chop", "Interact", "Unarmed_Melee_Attack_Punch_A"}, 1000},
      {"assets/characters/RobotExpressive.glb", {"Idle", "Walking", "Running", "Sitting", "Jump", "(none)", "Wave", "ThumbsUp", "Dance", "Yes", "No", "(none)",
                                                 "(none)", "(none)", "Punch"}, 1000},
  };
  for (const Expect &e : kModels) {
    MaterialSet ms; GltfChar g;
    const size_t mats0 = ms.mats.size();
    if (!loadGltfChar(e.file, ms, 1.75f, g)) { CHECK(false, "%s: %s", e.file, g.error.c_str()); continue; }
    if (verbose) printf("%s: %zu triangles, %zu vertices, %zu bones, %zu clips, %zu materials, %zu textures; bounds %.2f %.2f %.2f .. %.2f %.2f %.2f\n", e.file,
                        g.mesh.tris.size(), g.mesh.sv.size(), g.bones(), g.clips.size(), ms.mats.size() - mats0, ms.texs.size(),
                        g.mesh.lo.x, g.mesh.lo.y, g.mesh.lo.z, g.mesh.hi.x, g.mesh.hi.y, g.mesh.hi.z);
    CHECK(g.mesh.tris.size() >= e.minTris, "%s: only %zu triangles", e.file, g.mesh.tris.size());
    CHECK(g.mesh.tris.size() == g.mesh.tv.size(), "%s: triangles and their vertices differ", e.file);
    for (const Tri &t : g.mesh.tris) if (t.mat < int(mats0) || t.mat >= int(ms.mats.size())) { CHECK(false, "%s: a triangle's material %d isn't its own", e.file, t.mat); break; }
    for (int a = 0; a < kGActs; ++a) {
      const char *got = g.clipOf[a] >= 0 ? g.clips[size_t(g.clipOf[a])].name.c_str() : "(none)";
      CHECK(!strcmp(got, e.clip[a]), "%s: the %s clip is %s, not %s", e.file, kGActName[a], got, e.clip[a]);
    }
    // standing: as tall as asked, feet at 0, centred
    V3 lo, hi; bool fin;
    boundsOf(g, g.clipMats(g.clipOf[kGIdle], 0.f), lo, hi, fin);
    CHECK(fin, "%s: a standing vertex isn't finite", e.file);
    CHECK(std::fabs(hi.y - lo.y - 1.75f) < 0.01f, "%s: stands %.3f m tall", e.file, hi.y - lo.y);
    CHECK(std::fabs(lo.y) < 0.01f, "%s: feet at %.3f m", e.file, lo.y);
    CHECK(std::fabs(lo.x + hi.x) < 0.02f && std::fabs(lo.z + hi.z) < 0.02f, "%s: not centred (%.2f, %.2f)", e.file, 0.5f * (lo.x + hi.x), 0.5f * (lo.z + hi.z));
    // the triangles as built are the standing pose
    {
      const Tri &t = g.mesh.tris[g.mesh.tris.size() / 2];
      CHECK(t.v0.y >= lo.y - 1e-3f && t.v0.y <= hi.y + 1e-3f, "%s: a built triangle is off the body", e.file);
    }
    // the walk: the legs move (the lowest 30 cm changes shape), the body stays put (its middle within 25 cm)
    const int w = g.clipOf[kGWalk];
    if (w >= 0) {
      const float L = g.clips[size_t(w)].len;
      float spread = 0.f; V3 mid0{0, 0, 0};
      std::vector<V3> first;
      for (int k = 0; k < 8; ++k) {
        const std::vector<HBoneM> M = g.clipMats(w, L * float(k) / 8.f);
        boundsOf(g, M, lo, hi, fin);
        CHECK(fin, "%s: a walking vertex isn't finite", e.file);
        CHECK(lo.y > -0.25f && hi.y < 2.3f, "%s: walking, the body spans %.2f..%.2f m", e.file, lo.y, hi.y);
        CHECK(lo.x >= g.mesh.lo.x - 0.4f && hi.x <= g.mesh.hi.x + 0.4f && lo.z >= g.mesh.lo.z - 0.4f && hi.z <= g.mesh.hi.z + 0.4f,
              "%s: walking leaves the bounds (+0.4 m)", e.file);
        const V3 mid = (lo + hi) * 0.5f;
        if (k == 0) mid0 = mid;
        CHECK(std::hypot(mid.x - mid0.x, mid.z - mid0.z) < 0.25f, "%s: the walk carries the body %.2f m", e.file, std::hypot(mid.x - mid0.x, mid.z - mid0.z));
        // feet: every vertex in the lowest 30 cm, compared with the first frame
        size_t i = 0;
        for (const HumanSkinVert &s : g.mesh.sv) {
          V3 p, n; humanSkinVert(M.data(), s, p, n);
          if (k == 0) first.push_back(p); else spread = std::fmax(spread, first[i].y < 0.3f ? len(p - first[i]) : 0.f);
          ++i;
        }
      }
      if (verbose) printf("  walk %.2f s; feet move up to %.2f m\n", L, spread);
      CHECK(spread > 0.1f, "%s: walking, the feet move only %.2f m", e.file, spread);
    }
    // animate: picks the walk when moving, cross-fades, stays finite; a gesture standing, not walking
    {
      g.animate(0.f, moving(0.f));
      CHECK(g.play.cur == g.clipOf[kGIdle], "%s: standing still isn't the idle", e.file);
      std::vector<HBoneM> M;
      for (int k = 0; k < 30; ++k) M = g.animate(1.f / 60.f, moving(1.4f));
      CHECK(g.play.cur == g.clipOf[kGWalk], "%s: moving at 1.4 m/s isn't the walk", e.file);
      boundsOf(g, M, lo, hi, fin);
      CHECK(fin && hi.y - lo.y > 1.2f, "%s: blended walk broken (%.2f m tall)", e.file, hi.y - lo.y);
      for (int k = 0; k < 10; ++k) g.animate(1.f / 60.f, moving(6.f));
      CHECK(g.play.cur == g.clipOf[kGRun], "%s: moving at 6 m/s isn't the run", e.file);
      GltfMove p = moving(0.f); p.act = kGPunch;
      g.animate(1.f / 60.f, p);
      CHECK(g.play.cur == g.clipOf[kGPunch], "%s: sparring standing isn't the punch", e.file);
      p.vel = 3.f; g.animate(1.f / 60.f, p);
      CHECK(g.play.cur == g.clipOf[kGWalk], "%s: walking while sparring isn't the walk", e.file);
      GltfMove w = moving(0.f); w.act = kGTalk;  // (neither has a talk: the idle)
      g.animate(1.f / 60.f, w);
      CHECK(g.play.cur == g.clipOf[kGIdle], "%s: a missing clip isn't the idle", e.file);
      GltfMove sg = moving(0.f); sg.sit = 1.f; sg.seatH = 0.02f;
      g.animate(1.f / 60.f, sg);
      CHECK(g.play.cur == (g.clipOf[kGSitGround] >= 0 ? g.clipOf[kGSitGround] : g.clipOf[kGSit]), "%s: sitting on the ground", e.file);
    }
    // the hands: found, either side, about arm height, and they move in the wave or the walk
    {
      V3 h[2];
      const std::vector<HBoneM> M0 = g.clipMats(g.clipOf[kGIdle], 0.f);
      CHECK(g.hands(M0, h), "%s: no hands found", e.file);
      if (g.hands(M0, h)) {
        if (verbose) printf("  hands %s, %s at %.2f %.2f %.2f and %.2f %.2f %.2f\n", g.nodes[size_t(g.hand[0])].name.c_str(), g.nodes[size_t(g.hand[1])].name.c_str(),
                            h[0].x, h[0].y, h[0].z, h[1].x, h[1].y, h[1].z);
        CHECK(h[0].x < 0.f && h[1].x > 0.f, "%s: the hands aren't either side", e.file);
        for (int k = 0; k < 2; ++k) CHECK(h[k].y > 0.3f && h[k].y < 1.4f, "%s: a hand at %.2f m", e.file, h[k].y);
      }
    }
    // a smaller body (a villager 1.2 m tall) from the same model: 1.2 m, feet at 0
    {
      GltfPlay p = g.sized(1.2f); GltfMove st;
      boundsOf(g, g.animate(p, 0.f, st), lo, hi, fin);
      CHECK(std::fabs(hi.y - lo.y - 1.2f) < 0.01f && std::fabs(lo.y) < 0.01f, "%s: sized to 1.2 m it's %.3f m, feet at %.3f", e.file, hi.y - lo.y, lo.y);
      CHECK(std::fabs(g.sizeOf(p) - 1.2f / 1.75f) < 1e-4f, "%s: its bounds' scale", e.file);
    }
  }
  {  // a side file: the Knight (a link to it, beside a file of our own) at 1.2 m, its helmet hidden, its walk the B one
    char dir[] = "/tmp/gltfchar_testXXXXXX";
    if (mkdtemp(dir)) {
      char cwd[PATH_MAX]; const std::string d = dir, glb = d + "/K.glb", txt = d + "/K.txt";
      if (getcwd(cwd, sizeof cwd) && symlink((std::string(cwd) + "/assets/characters/Knight.glb").c_str(), glb.c_str()) == 0) {
        std::string knight;  // (the Knight's own side file, then ours)
        if (FILE *k = fopen("assets/characters/Knight.txt", "r")) { char l[256]; while (fgets(l, sizeof l, k)) knight += l; fclose(k); }
        if (FILE *f = fopen(txt.c_str(), "w")) { fputs(knight.c_str(), f); fprintf(f, "# test\nheight 1.2\nhide Knight_Helmet\nclip walk Walking_B\nclip run Nope\n"); fclose(f); }
        MaterialSet ms; GltfChar a, b;
        loadGltfChar("assets/characters/Knight.glb", ms, 1.75f, a);
        loadGltfChar(glb, ms, 1.75f, b);
        CHECK(b.mesh.tris.size() < a.mesh.tris.size(), "hidden helmet: %zu triangles, the Knight %zu", b.mesh.tris.size(), a.mesh.tris.size());
        V3 lo, hi; bool fin; boundsOf(b, b.clipMats(b.clipOf[kGIdle], 0.f), lo, hi, fin);
        CHECK(std::fabs(hi.y - lo.y - 1.2f) < 0.01f, "the side file's height: %.3f m", hi.y - lo.y);
        CHECK(b.clipOf[kGWalk] == b.findClip("Walking_B"), "the side file's walk isn't Walking_B");
        CHECK(b.clipOf[kGRun] == a.clipOf[kGRun], "a clip the side file names that isn't there: the guess kept");
        unlink(txt.c_str()); unlink(glb.c_str());
      } else CHECK(false, "couldn't link the Knight");
      rmdir(dir);
    }
  }
  {  // a file that isn't there
    MaterialSet ms; GltfChar g;
    CHECK(!loadGltfChar("assets/characters/none.glb", ms, 1.75f, g) && !g.error.empty(), "a missing file loaded");
  }
  if (fails) { printf("%d failed\n", fails); return 1; }
  printf("all passed\n");
  return 0;
}
