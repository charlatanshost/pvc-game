// Rigged glTF characters (tests/gltfchar_test.sh): each test model loaded at 1.75 m
#include "../gltfchar.hpp"
#define CGLTF_IMPLEMENTATION
#include <cgltf.h>
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#include <cstdio>
#include <cstring>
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
  {  // shared animations: the Knight's own clips, from a second copy of itself through "anims", match its own (to 1 cm);
     // a file with no matching bones adds none; bone names across rigs
    CHECK(gltfBoneKey("mixamorig:LeftArm") == "leftarm" && gltfBoneKey("Armature|mixamorig:Hips") == "hips" && gltfBoneKey("upperarm.l") == "upperarml", "bone keys");
    char dir[] = "/tmp/gltfchar_animXXXXXX";
    if (mkdtemp(dir)) {
      char cwd[PATH_MAX]; const std::string d = dir;
      if (getcwd(cwd, sizeof cwd)) {
        const std::string knight = std::string(cwd) + "/assets/characters/Knight.glb";
        CHECK(symlink(knight.c_str(), (d + "/K.glb").c_str()) == 0 && symlink(knight.c_str(), (d + "/lib.glb").c_str()) == 0, "links");
        symlink((std::string(cwd) + "/assets/characters/RobotExpressive.glb").c_str(), (d + "/R.glb").c_str());
        if (FILE *f = fopen((d + "/K.txt").c_str(), "w")) { fprintf(f, "anims lib.glb\n"); fclose(f); }
        if (FILE *f = fopen((d + "/R.txt").c_str(), "w")) { fprintf(f, "anims lib.glb\n"); fclose(f); }
        MaterialSet ms; GltfChar k, r;
        loadGltfChar(d + "/K.glb", ms, 1.75f, k); loadGltfChar(d + "/R.glb", ms, 1.75f, r);
        CHECK(k.clips.size() == 152, "the Knight with its own clips again: %zu clips", k.clips.size());
        CHECK(r.clips.size() == 14 + 76, "the robot given the Knight's clips (another humanoid: by role): %zu clips", r.clips.size());
        if (k.clips.size() == 152) {
          float worst = 0.f;
          for (const char *name : {"Walking_A", "Idle", "Cheer", "Sit_Chair_Idle"}) {
            const int a0 = k.findClip(name); int a1 = -1;
            for (size_t i = 76; i < k.clips.size(); ++i) if (k.clips[i].name == name) a1 = int(i);
            if (a0 < 0 || a1 < 0) { CHECK(false, "no %s", name); continue; }
            for (float t : {0.f, 0.37f, 0.8f}) {
              const std::vector<HBoneM> A = k.clipMats(a0, t), B = k.clipMats(a1, t);
              for (const HumanSkinVert &sv : k.mesh.sv) { V3 p, q, n; humanSkinVert(A.data(), sv, p, n); humanSkinVert(B.data(), sv, q, n); worst = std::fmax(worst, len(p - q)); }
            }
          }
          if (verbose) printf("shared animations: retargeted onto itself, the farthest vertex %.4f m off\n", worst);
          CHECK(worst < 0.01f, "the Knight's clips retargeted onto itself move a vertex %.3f m", worst);
        }
        for (const char *n : {"/K.glb", "/lib.glb", "/R.glb", "/K.txt", "/R.txt"}) unlink((d + n).c_str());
      }
      rmdir(dir);
    }
  }
  {  // a cubic spline key: Hermite (0 -> 1 over a second, flat ends: 0.5 halfway; a steep start: past the line early)
    GltfChar g; g.nodes.resize(1); g.lockXZ.assign(1, 0); g.order = {0};
    GltfChar::Clip c; c.len = 1.f;
    GltfChar::Chan h; h.node = 0; h.path = 2; h.interp = 2; h.times = {0.f, 1.f};
    h.vals = {0, 0, 0, 0, 0, 0, 0, 0, 0,  0, 0, 0, 1, 1, 1, 0, 0, 0};  // (each key: in-tangent, value, out-tangent)
    c.ch.push_back(h); g.clips.push_back(c);
    std::vector<GTrs> L(1); g.sample(0, 0.5f, L);
    CHECK(std::fabs(L[0].s.x - 0.5f) < 1e-5f, "cubic, flat: %.4f halfway", L[0].s.x);
    g.clips[0].ch[0].vals[6] = 3.f;  // (the first key's out-tangent x: 3 a second)
    L.assign(1, GTrs{}); g.sample(0, 0.25f, L);
    CHECK(L[0].s.x > 0.4f && std::fabs(L[0].s.y - 0.15625f) < 1e-5f, "cubic, steep: %.4f (flat %.4f) a quarter in", L[0].s.x, L[0].s.y);
  }
  {  // vertex colors: a red triangle (COLOR_0) on a white material comes out red
    static const float buf[18] = {0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0};
    static const char *b64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const unsigned char *u = (const unsigned char *)buf; std::string enc;
    for (size_t i = 0; i < sizeof buf; i += 3) {
      const uint32_t v = uint32_t(u[i]) << 16 | uint32_t(i + 1 < sizeof buf ? u[i + 1] : 0) << 8 | uint32_t(i + 2 < sizeof buf ? u[i + 2] : 0);
      enc += b64[v >> 18]; enc += b64[(v >> 12) & 63]; enc += i + 1 < sizeof buf ? b64[(v >> 6) & 63] : '='; enc += i + 2 < sizeof buf ? b64[v & 63] : '=';
    }
    char path[] = "/tmp/gltfchar_colXXXXXX.gltf"; const int fd = mkstemps(path, 5);
    if (fd >= 0) {
      FILE *f = fdopen(fd, "w");
      fprintf(f, "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"mesh\":0}],"
                 "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"COLOR_0\":1},\"material\":0}]}],"
                 "\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorFactor\":[1,1,1,1]}}],"
                 "\"buffers\":[{\"byteLength\":72,\"uri\":\"data:application/octet-stream;base64,%s\"}],"
                 "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},{\"buffer\":0,\"byteOffset\":36,\"byteLength\":36}],"
                 "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",\"min\":[0,0,0],\"max\":[1,1,0]},"
                 "{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"}]}", enc.c_str());
      fclose(f);
      MaterialSet ms; GltfChar g;
      CHECK(loadGltfChar(path, ms, 1.f, g), "the colored triangle: %s", g.error.c_str());
      if (!g.mesh.tris.empty()) {
        const V3 c = ms.mats[size_t(g.mesh.tris[0].mat)].baseColor;
        CHECK(c.x > 0.99f && c.y < 0.01f && c.z < 0.01f, "the triangle's color %.2f %.2f %.2f, not red", c.x, c.y, c.z);
      }
      unlink(path);
    }
  }
  {  // shape keys as face units: names; the robot's three (Angry, Surprised, Sad), on its head
    struct { const char *n; int u; } kNames[] = {{"mouthSmileLeft", 0}, {"eyeBlinkRight", 17}, {"jawOpen", 6}, {"Fcl_ALL_Joy", 0}, {"vrc.v_aa", 6}, {"Blink_R", 17},
                                                 {"Blink", 16}, {"Smile_R", 1}, {"Surprised", 7}, {"Angry", 14}, {"Sad", 4}, {"MouthOpen", 6}, {"A", 6}, {"Nose", -1}};
    for (auto &k : kNames) CHECK(gltfMorphUnit(k.n) == k.u, "shape key %s: unit %d, not %d", k.n, gltfMorphUnit(k.n), k.u);
    MaterialSet ms; GltfChar r;
    loadGltfChar("assets/characters/RobotExpressive.glb", ms, 1.75f, r);
    CHECK(r.morphs.size() == 3, "the robot's face: %zu shape keys", r.morphs.size());
    CHECK(!r.mesh.faceVerts.empty() && r.mesh.faceD.size() == size_t(kHumanUnitN) * r.mesh.faceVerts.size(), "the robot's face units: %zu vertices, %zu moves",
          r.mesh.faceVerts.size(), r.mesh.faceD.size());
    float most[kHumanUnitN] = {};
    for (int u = 0; u < kHumanUnitN; ++u) for (size_t f = 0; f < r.mesh.faceVerts.size(); ++f) most[u] = std::fmax(most[u], len(r.mesh.faceD[size_t(u) * r.mesh.faceVerts.size() + f]));
    CHECK(most[14] > 0.f && most[7] > 0.f && most[4] > 0.f && most[0] == 0.f && most[16] == 0.f, "the robot's units: frown %.3f wide %.3f browdown %.3f", most[4], most[7], most[14]);
    if (verbose) printf("the robot's face: %zu vertices; %s\n", r.mesh.faceVerts.size(), r.report().c_str());
    // paints: its three materials by size, by name; recoloured, a copy each (asked again: the same ones)
    std::string pn; for (auto &p : r.paints) pn += p.name + " ";
    CHECK(r.paints.size() == 3 && pn == "Main Grey Black ", "the robot's paints: %zu (%s)", r.paints.size(), pn.c_str());
    const V3 red{0.75f, 0.12f, 0.10f}, none{-1, -1, -1};
    const V3 t1[4] = {red, none, none, none};
    const size_t m0 = ms.mats.size();
    HumanMesh a = gltfPainted(r, ms, t1, 4);
    const size_t m1 = ms.mats.size();
    HumanMesh b = gltfPainted(r, ms, t1, 4);
    size_t moved = 0, wrong = 0;
    for (size_t k = 0; k < a.tris.size(); ++k) {
      if (a.tris[k].mat != r.mesh.tris[k].mat) { ++moved; if (!(ms.mats[size_t(a.tris[k].mat)].baseColor.x == red.x)) ++wrong; }
      else if (r.mesh.tris[k].mat == r.paints[0].mat) ++wrong;
    }
    CHECK(m1 == m0 + 1 && ms.mats.size() == m1 && moved > 0 && !wrong && b.tris[0].mat == a.tris[0].mat, "painting: %zu copies, %zu moved, %zu wrong", m1 - m0, moved, wrong);
    const V3 t0[4] = {none, none, none, none};
    HumanMesh c = gltfPainted(r, ms, t0, 4);
    CHECK(c.tris[0].mat == r.mesh.tris[0].mat, "as made: unchanged");
    if (verbose) printf("the robot's paints: %s\n", pn.c_str());
  }
  {  // by role: the Knight's clips put onto itself through the humanoid path (world turns), its bones where they were
    MaterialSet ms; GltfChar k;
    loadGltfChar("assets/characters/Knight.glb", ms, 1.75f, k);
    CHECK(gltfIsHumanoid(k.roles) && k.roles.size() >= 16, "the Knight's roles: %zu", k.roles.size());
    const std::vector<GltfChar::Node> an = k.nodes; std::vector<GltfChar::Clip> cl;
    for (const char *n : {"Walking_A", "Sit_Chair_Idle"}) cl.push_back(k.clips[size_t(k.findClip(n))]);
    const size_t c0 = k.clips.size();
    CHECK(gltfAddHumanoidClips(k, an, cl, k.roles, 0.f, "x", false) == 2, "two clips by role");
    float worst = 0.f;
    for (int c = 0; c < 2; ++c)
      for (float t : {0.f, 0.37f, 0.8f}) {
        std::vector<GTrs> A = k.restLocal(), B = k.restLocal();
        k.sample(k.findClip(cl[size_t(c)].name), t, A); k.sample(int(c0) + c, t, B);
        const std::vector<GAff> WA = k.worlds(A), WB = k.worlds(B);
        for (auto &[role, n] : k.roles) {  // (turns, and the hips' place: other bones' movement isn't carried over, as proportions differ)
          const GAff &a = WA[size_t(n)], &b = WB[size_t(n)];
          float d = std::fmax(len(a.r0 - b.r0), std::fmax(len(a.r1 - b.r1), len(a.r2 - b.r2))) / std::fmax(len(a.r0), 1e-6f);
          if (role == "hips") d = std::fmax(d, len(a.t - b.t));
          if (verbose && d > 0.005f) printf("  %s %d %.2f: %.4f\n", role.c_str(), c, t, d);
          worst = std::fmax(worst, d);
        }
      }
    CHECK(worst < 0.01f, "by role onto itself: turns %.4f off", worst);
    if (verbose) printf("by role onto itself: %.4f off\n", worst);
  }
  {  // VRM: the extension read (0.x and 1.0): its version, facing, title, bones by role, expressions as face units by weight
    static const float buf[18] = {0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0};  // (a triangle; its shape key moves it +x)
    static const char *b64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const unsigned char *u = (const unsigned char *)buf; std::string enc;
    for (size_t i = 0; i < sizeof buf; i += 3) {
      const uint32_t v = uint32_t(u[i]) << 16 | uint32_t(i + 1 < sizeof buf ? u[i + 1] : 0) << 8 | uint32_t(i + 2 < sizeof buf ? u[i + 2] : 0);
      enc += b64[v >> 18]; enc += b64[(v >> 12) & 63]; enc += i + 1 < sizeof buf ? b64[(v >> 6) & 63] : '='; enc += i + 2 < sizeof buf ? b64[v & 63] : '=';
    }
    auto vrmFile = [&](const char *ext, GltfChar &g, MaterialSet &ms) {
      char path[] = "/tmp/gltfchar_vrmXXXXXX.gltf"; const int fd = mkstemps(path, 5);
      if (fd < 0) return false;
      FILE *f = fdopen(fd, "w");
      fprintf(f, "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"name\":\"Root\",\"mesh\":0}],"
                 "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"targets\":[{\"POSITION\":1}]}]}],"
                 "\"buffers\":[{\"byteLength\":72,\"uri\":\"data:application/octet-stream;base64,%s\"}],"
                 "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},{\"buffer\":0,\"byteOffset\":36,\"byteLength\":36}],"
                 "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",\"min\":[0,0,0],\"max\":[1,1,0]},"
                 "{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",\"min\":[1,0,0],\"max\":[1,0,0]}],"
                 "\"extensionsUsed\":[\"%s\"],\"extensions\":{%s}}", enc.c_str(), strstr(ext, "VRMC") ? "VRMC_vrm" : "VRM", ext);
      fclose(f);
      const bool ok = loadGltfChar(path, ms, 1.f, g);
      unlink(path);
      return ok;
    };
    auto unitMove = [](const GltfChar &g, int unit) {
      float m = 0.f; const size_t n = g.mesh.faceVerts.size();
      for (size_t v = 0; v < n && size_t(unit + 1) * n <= g.mesh.faceD.size(); ++v) m = std::fmax(m, len(g.mesh.faceD[size_t(unit) * n + v]));
      return m;
    };
    {
      MaterialSet ms; GltfChar g;
      const bool ok = vrmFile("\"VRM\":{\"specVersion\":\"0.0\",\"meta\":{\"title\":\"Tri \\\"T\\\"\",\"licenseName\":\"CC0\"},"
                              "\"humanoid\":{\"humanBones\":[{\"bone\":\"hips\",\"node\":0}]},"
                              "\"blendShapeMaster\":{\"blendShapeGroups\":[{\"presetName\":\"joy\",\"binds\":[{\"mesh\":0,\"index\":0,\"weight\":50}]},"
                              "{\"presetName\":\"blink\",\"binds\":[{\"mesh\":0,\"index\":0,\"weight\":100}]},{\"presetName\":\"fun\",\"binds\":[]}]}}", g, ms);
      CHECK(ok && g.vrm == 0 && std::fabs(g.turn - 3.14159265f) < 1e-5f && g.vrmTitle == "Tri \"T\"" && g.vrmLicense == "CC0", "VRM 0.x: %d %d turn %.2f title %s",
            ok, g.vrm, g.turn, g.vrmTitle.c_str());
      CHECK(g.roles.size() == 1 && g.roles.count("hips") && g.roles["hips"] == 0, "VRM 0.x bones: %zu", g.roles.size());
      const float joy = unitMove(g, 0), blink = unitMove(g, 16);
      CHECK(g.mesh.faceVerts.size() == 3 && joy > 0.f && std::fabs(blink - 2.f * joy) < 1e-4f * blink, "VRM 0.x faces: %zu vertices, joy %.4f blink %.4f",
            g.mesh.faceVerts.size(), joy, blink);
    }
    {
      MaterialSet ms; GltfChar g;
      const bool ok = vrmFile("\"VRMC_vrm\":{\"specVersion\":\"1.0\",\"meta\":{\"name\":\"One\"},\"humanoid\":{\"humanBones\":{\"hips\":{\"node\":0}}},"
                              "\"expressions\":{\"preset\":{\"happy\":{\"morphTargetBinds\":[{\"node\":0,\"index\":0,\"weight\":1.0}]},"
                              "\"blinkLeft\":{\"morphTargetBinds\":[{\"node\":0,\"index\":0,\"weight\":1.0}]},\"blink\":{\"morphTargetBinds\":[{\"node\":0,\"index\":0,\"weight\":1.0}]}}}}", g, ms);
      CHECK(ok && g.vrm == 1 && g.turn == 0.f && g.vrmTitle == "One" && g.roles.count("hips"), "VRM 1.0: %d %d turn %.2f title %s", ok, g.vrm, g.turn, g.vrmTitle.c_str());
      CHECK(unitMove(g, 0) > 0.f && unitMove(g, 16) > 0.f && unitMove(g, 17) == 0.f, "VRM 1.0 faces: happy %.4f, blink (one-eyed only) %.4f %.4f", unitMove(g, 0), unitMove(g, 16), unitMove(g, 17));
    }
    {  // the JSON reader: nesting, escapes, numbers
      const GJson j = GJson::parse("{\"a\":[1,2.5,-3e2],\"b\":{\"c\":\"x\\\\y\\\"z\"},\"t\":true,\"n\":null}");
      CHECK(j["a"].size() == 3 && j["a"][1].f() == 2.5f && j["a"][2].f() == -300.f && j["b"]["c"].str == "x\\y\"z" && j["t"].type == GJson::kBool && !j["n"].has() && !j["zz"].has(),
            "the JSON reader");
    }
  }
  if (FILE *t = fopen("assets/characters/vroid/Vita.vrm", "rb")) {  // a real VRM (tools/get_vrm_samples.sh; skipped without it)
    fclose(t);
    MaterialSet ms; GltfChar g;
    const bool ok = loadGltfChar("assets/characters/vroid/Vita.vrm", ms, 1.6f, g);
    CHECK(ok && g.vrm == 0 && g.vrmLicense == "CC0" && gltfIsHumanoid(g.roles), "Vita: %s, VRM %d, licence %s", g.error.c_str(), g.vrm, g.vrmLicense.c_str());
    CHECK(g.borrowed == 76 && g.clipOf[kGIdle] >= 0 && g.clipOf[kGWalk] >= 0 && g.clipOf[kGSit] >= 0, "Vita's clips: %d borrowed", g.borrowed);
    CHECK(g.bones() <= 256, "Vita's bones: %zu (three skins, the same joints: once each)", g.bones());
    CHECK(g.morphs.size() == 7 && g.mesh.faceVerts.size() > 1000, "Vita's face: %zu expressions, %zu vertices", g.morphs.size(), g.mesh.faceVerts.size());
    CHECK(g.hand[0] >= 0 && g.nodes[size_t(g.hand[0])].name == "J_Bip_R_Hand" && g.hand[1] >= 0 && g.nodes[size_t(g.hand[1])].name == "J_Bip_L_Hand",
          "Vita's hands: %s %s", g.hand[0] >= 0 ? g.nodes[size_t(g.hand[0])].name.c_str() : "-", g.hand[1] >= 0 ? g.nodes[size_t(g.hand[1])].name.c_str() : "-");
    CHECK(std::fabs(g.mesh.hi.y - g.mesh.lo.y) > 1.5f && std::fabs(g.rhi.y - g.rlo.y) * g.scale > 1.59f && std::fabs(g.rhi.y - g.rlo.y) * g.scale < 1.61f, "Vita's height %.3f",
          (g.rhi.y - g.rlo.y) * g.scale);
    if (verbose) printf("Vita: %zu triangles, %zu bones; %s\n", g.mesh.tris.size(), g.bones(), g.report().c_str());
  } else printf("(no VRM samples: tools/get_vrm_samples.sh fetches them)\n");
  {  // a file that isn't there
    MaterialSet ms; GltfChar g;
    CHECK(!loadGltfChar("assets/characters/none.glb", ms, 1.75f, g) && !g.error.empty(), "a missing file loaded");
  }
  if (fails) { printf("%d failed\n", fails); return 1; }
  printf("all passed\n");
  return 0;
}
