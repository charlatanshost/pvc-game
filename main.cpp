#include <queue>
// PVC compute-rendered game: the renderer runs entirely as SYCL kernels on the
// Intel Data Center GPU Max; finished frames are shown by the display GPU
// (Vulkan zero-copy, on its own thread).
//
// This file: window, input, the main loop, and wiring of all systems.
// See README.md for controls and options, docs/ARCHITECTURE.md for the design.

#include <sycl/sycl.hpp>

#include <set>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <array>
#include <cstring>
#include <strings.h>

using namespace sycl;



#include "vecmath.hpp"
#include "mesh.hpp"

#include "scene.hpp"
#include "gltf.hpp"
#include "wavefront.hpp"
#include "portrait.hpp"
#include "game.hpp"
#include "savegame.hpp"
#include "menu.hpp"
#include "character.hpp"
#include "npc.hpp"
#include "lake.hpp"
#include "errand.hpp"
#include "forage.hpp"
#include "creatures.hpp"
#include "pet.hpp"
#include "footprints.hpp"
#include "llm.hpp"
#include "world.hpp"
#include "customizer.hpp"
#include "human.hpp"
#include "gltfchar.hpp"
#include "upscale.hpp"
#include "post.hpp"
#include "vkpresent.hpp"
#include "displaythread.hpp"
#include <memory>
#include <future>
#include <functional>

#include "humanshape.hpp"

// What a character wears and looks like as a MakeHuman person (the system assets, CC0)
static HumanLook humanLookOf(const CharacterParams &c) {
  HumanLook L;
  L.shape = humanShapeOf(c);
  L.glow = c.glow;
  L.height = c.height;
  const bool female = c.sex > 0.5f;
  const Wardrobe &W = wardrobe();
  auto item = [&](int s) { return W.item(s, c.wear[s]); };  // the catalogue item worn in a slot (wardrobe.hpp), or null
  const char *age = c.age < 35.f ? "young" : c.age < 60.f ? "middleage" : "old";
  // skin: the texture nearest in tone (the dark ones average 0.06 in brightness, the others 0.43: split
  // between), tinted to the chosen color (by the texture's own mean: human.hpp); or a skin from the
  // catalogue (an everyday one tinted the same way; an odd one, fur or a painted suit, as made)
  const V3 sk = c.colors[kPartSkin];
  const float lum = 0.3f * sk.x + 0.59f * sk.y + 0.11f * sk.z;
  const char *tone = lum > 0.4f ? "caucasian" : lum > 0.165f ? "asian" : "african";
  L.skin = std::string(age) + "_" + tone + "_" + (female ? "female" : "male");
  L.skinColor = sk;
  if (const WearItem *it = item(kWSkin)) {
    L.skin = it->path;
    if (it->unusual || c.asMade) L.skinColor = {-1, -1, -1};
  }
  if (getenv("PVC_HUMAN_RAW")) { L.skinTint = {1, 1, 1}; L.skinColor = {-1, -1, -1}; }
  // eyes: the nearest of MakeHuman's colors
  static const struct { const char *n; V3 c; } kEyes[] = {{"brown", {0.25f, 0.12f, 0.05f}}, {"brownlight", {0.4f, 0.25f, 0.1f}}, {"blue", {0.2f, 0.35f, 0.6f}},
                                                          {"lightblue", {0.4f, 0.55f, 0.75f}}, {"green", {0.25f, 0.4f, 0.2f}}, {"grey", {0.45f, 0.47f, 0.5f}}};
  float best = 1e9f;
  for (auto &k : kEyes) { const V3 d = c.colors[kPartEyes] - k.c; if (dot(d, d) < best) { best = dot(d, d); L.eyes = k.n; } }
  // hair, brows, lashes
  static const char *kHairAsset[kNumHair] = {"", "short02", "long01", "../packs/hair02/hair/elvs_braid_bun/elvs_braid_bun", "ponytail01", "afro01", "short04", "short01"};  // (the bun: Hair 02, CC-BY, CREDITS.md)
  L.hair = kHairAsset[c.hairStyle];
  if (c.hat != kHatNone && c.hairStyle != kHairNone && c.hairStyle != kHairLong && c.hairStyle != kHairPony && c.hairStyle != kHairBun) L.hair = "short01";  // (under a hat)
  if (c.hairStyle == kHairLong && !female) L.hair = "bob01";
  if (const WearItem *it = item(kWHair)) L.hair = it->path;
  if (const WearItem *it = item(kWBrows)) L.brows = it->path;
  if (const WearItem *it = item(kWLashes)) L.lashes = it->path;
  V3 pc[kNumParts]; partColors(c, pc);  // (hair greyed with age, the hat's color, a dress in the shirt's)
  L.hairColor = pc[kPartHair];
  L.browDense = c.brows; L.freckles = c.freckles; L.blush = c.blush; L.mole = c.mole;
  // clothes: a top and a bottom (or an outfit, both), each tinted to its color (the shirt's, the trousers'). Some
  // are half of a system outfit (part 1: its top, 2: its bottom), some from the packs (flat: a printed pattern);
  // from the catalogue: tinted by the texture's brightness, or as made (asMade, and the unusual things)
  const bool tint = !getenv("PVC_HUMAN_RAW"), tintCat = tint && !c.asMade;
  const std::string P = "../packs/";
  using W_ = HumanLook::Wear;
  auto cat = [&](const WearItem *it, V3 top, V3 bottom, bool over = false) {
    const bool t = tintCat && !it->unusual;
    L.clothes.push_back(W_{it->path, top, bottom, t, 0, false, over});
  };
  if (const WearItem *it = item(kWUnder)) L.clothes.push_back(W_{it->path, V3{1, 1, 1}, V3{1, 1, 1}, false});
  if (const WearItem *it = item(kWOutfit)) cat(it, pc[kPartShirt], pc[kPartPants]);
  else {
    if (const WearItem *it = item(kWBottom)) cat(it, pc[kPartPants], pc[kPartPants]);
    else switch (c.bottom) {
      case kBottomShorts: L.clothes.push_back(W_{P + "pants01/clothes/cortu_jeans_shorts/cortu_jeans_shorts", pc[kPartPants], pc[kPartPants], tint}); break;
      case kBottomSkirt: L.clothes.push_back(W_{P + "skirts01/clothes/toigo_skirt_with_lace_ruffle/toigo_skirt_with_lace_ruffle", pc[kPartPants], pc[kPartPants], tint, 0, true}); break;
      case kBottomDress: L.clothes.push_back(W_{P + "skirts01/clothes/toigo_long_full_skirt/toigo_long_full_skirt", pc[kPartPants], pc[kPartPants], tint, 0, true}); break;
      default: L.clothes.push_back(W_{female ? "female_casualsuit01" : "male_casualsuit06", pc[kPartPants], pc[kPartPants], tint, 2}); break;
    }
    if (const WearItem *it = item(kWTop)) cat(it, pc[kPartShirt], pc[kPartShirt], true);
    else switch (c.top) {
      case kTopTee: L.clothes.push_back(W_{female ? "female_casualsuit01" : "male_casualsuit06", pc[kPartShirt], pc[kPartShirt], tint, 1, false, true}); break;
      case kTopLong: L.clothes.push_back(W_{"male_casualsuit02", pc[kPartShirt], pc[kPartShirt], tint, 1, false, true}); break;
      case kTopTank: L.clothes.push_back(female ? W_{"female_sportsuit01", pc[kPartShirt], pc[kPartShirt], tint, 1, false, true}
                                                : W_{P + "shirts01/clothes/toigo_camisole_top/toigo_camisole_top", pc[kPartShirt], pc[kPartShirt], tint, 0, true, true}); break;
      case kTopHoodie: L.clothes.push_back(W_{P + "shirts01/clothes/toigo_fisherman_sweater/toigo_fisherman_sweater", pc[kPartShirt], pc[kPartShirt], tint, 0, true, true}); break;
      default: L.clothes.push_back(W_{"male_casualsuit05", pc[kPartShirt], pc[kPartShirt], tint, 1, false, true}); break;  // the jacket
    }
  }
  if (c.shoes != kShoeBare) {
    if (const WearItem *it = item(kWShoes)) cat(it, pc[kPartShoes], pc[kPartShoes]);
    else L.clothes.push_back({c.shoes == kShoeBoot ? "shoes03" : "shoes06", V3{1, 1, 1}, V3{1, 1, 1}, false});
  }
  if (c.hat != kHatNone) {
    if (const WearItem *it = item(kWHat)) cat(it, pc[kPartHat], pc[kPartHat]);
    else if (c.hat == kHatBeanie) L.clothes.push_back(W_{P + "hats03/clothes/elvs_slouchy_beanie1/elvs_slouchy_beanie1", pc[kPartHat], pc[kPartHat], tint});
    else if (c.hat == kHatCap) L.clothes.push_back(W_{P + "hats01/clothes/jujube_newsboy_cap/jujube_newsboy_cap", pc[kPartHat], pc[kPartHat], tint});
    else L.clothes.push_back(W_{"fedora01", pc[kPartHat], pc[kPartHat], tint});
  }
  // the face's own: a beard in the hair's color (the basic choices: a moustache, a full beard, a goatee), glasses
  {
    auto find = [&](int s, const char *name) { return W.item(s, W.find(s, name)); };
    const WearItem *b = item(kWBeard);
    if (!b && c.facialHair == kFaceMustache) b = find(kWBeard, "grinsegold_moustache");
    if (!b && c.facialHair == kFaceBeard) b = find(kWBeard, "grinsegold_full_beard");
    if (!b && c.facialHair == kFaceGoatee) b = find(kWBeard, "culturalibre_faun_beard");
    if (b) L.clothes.push_back(W_{b->path, L.hairColor, L.hairColor, tint});
    const WearItem *g = item(kWGlasses);
    if (!g && c.glasses == kGlassesRound) g = find(kWGlasses, "kwnet_at_optical_glasses");
    if (!g && c.glasses == kGlassesShades) g = find(kWGlasses, "punkduck_sport-sunglasses");
    if (g) L.clothes.push_back(W_{g->path, V3{1, 1, 1}, V3{1, 1, 1}, false});
  }
  // the rest, as made: a mask, gloves, nails, horns or wings or a tail, something carried, an extra (a bag, an apron)
  for (int s : {int(kWMask), int(kWGloves), int(kWNails), int(kWBody), int(kWHorns), int(kWWings), int(kWTail), int(kWCarry), int(kWExtra)})
    if (const WearItem *it = item(s)) {
      W_ w{it->path, V3{1, 1, 1}, V3{1, 1, 1}, false};
      w.rigid = rigidWear(s);  // (a tail, horns, wings: one piece, moving with the trunk or the head)
      L.clothes.push_back(w);
    }
  // shape targets: an animal's ears or head, a nose, cheeks... at their strength
  for (int s = 0; s < kNumShape; ++s)
    if (const WearItem *it = W.item(kNumWear + s, c.shape[s]); it && c.shapeAmt[s] > 0.f) L.targets.push_back({it->path, c.shapeAmt[s]});
  return L;
}
// What the items you have on are good for (wardrobe.hpp itemUse): the Village's kGear bits, and what's in your hands
static int carryUse(const CharacterParams &c) {
  const WearItem *it = wardrobe().item(kWCarry, c.wear[kWCarry]);
  const int u = it ? itemUse(kWCarry, it->name) : kUseNone;
  if (u != kUseNone) return u;
  const WearItem *g = wardrobe().item(kWGloves, c.wear[kWGloves]);  // (empty hands: claws on them are a weapon)
  return g && itemUse(kWGloves, g->name) == kUseMelee ? kUseMelee : kUseNone;
}
// What villagers call what's in your hands (Village::reactLine): "guitar"; something strange (a gun): "contraption"
static std::string carryWord(const CharacterParams &c) {
  const WearItem *it = wardrobe().item(kWCarry, c.wear[kWCarry]);
  if (!it) return "";
  const std::string &n = it->name;
  static const std::pair<const char *, const char *> kW[] = {{"guitar", "guitar"}, {"microphone", "microphone"}, {"sword", "sword"}, {"dagger", "dagger"},
      {"claws", "claws"}, {"kalistick", "fighting stick"}, {"war_hammer", "war hammer"}, {"hammer", "hammer"}, {"bow", "bow"}, {"suitcase", "suitcase"},
      {"sceptre", "sceptre"}, {"racket", "racket"}};
  for (const auto &[k, w] : kW) if (n.find(k) != std::string::npos) return w;
  return "contraption";
}
static int gearOf(const CharacterParams &c) {
  const Wardrobe &W = wardrobe();
  int g = 0;
  for (int s : {int(kWCarry), int(kWExtra), int(kWHat), int(kWGlasses), int(kWGloves), int(kWMask)}) {
    const WearItem *it = W.item(s, c.wear[s]);
    if (!it || (s == kWHat && c.hat == kHatNone)) continue;  // (a hat from the catalogue shows only with a hat on)
    switch (itemUse(s, it->name)) {
      case kUseBag: g |= kGearBag; break;
      case kUseCook: g |= kGearCook; break;
      case kUseMagic: g |= kGearSceptre; break;
      case kUseMagicHat: g |= kGearMagicHat; break;
      case kUseHammer: g |= kGearHammer; break;
      case kUseFish: g |= kGearFish; break;
      case kUseGather: g |= kGearGloves; break;
      case kUseRacket: g |= kGearRacket; break;
      case kUseHealer: g |= kGearHealer; break;
      case kUseDive: g |= kGearDive | (s == kWExtra ? kGearRig : 0); break;  // (the diving rig: air with you; goggles: a breath at a time)
      default: break;
    }
  }
  return g;
}

// Rigged glTF characters to be (gltfchar.hpp): the ones that come with the game (assets/characters) and
// your own (characters/, not in git), by path, sorted
static std::vector<std::string> characterFiles() {
  std::vector<std::string> out;
  for (const char *dir : {"assets/characters", "assets/characters/vroid", "characters"}) {
    std::vector<std::string> here;
    if (DIR *d = opendir(dir)) {
      while (dirent *e = readdir(d)) {
        const std::string n = e->d_name; const size_t dot = n.find_last_of('.');
        if (n[0] == '.' || dot == std::string::npos) continue;
        std::string ext = n.substr(dot); for (char &c : ext) c = char(std::tolower((unsigned char)c));
        if (ext == ".glb" || ext == ".gltf" || ext == ".vrm") here.push_back(std::string(dir) + "/" + n);
      }
      closedir(d);
    }
    std::sort(here.begin(), here.end());
    out.insert(out.end(), here.begin(), here.end());
  }
  return out;
}
static std::string characterName(const std::string &path) {
  const size_t a = path.find_last_of('/') + 1, b = path.find_last_of('.');
  return path.substr(a, b == std::string::npos || b < a ? std::string::npos : b - a);
}

// The MakeHuman bodies (PVC_HUMAN=1): the player's, and the nearest villagers' (PVC_HUMAN_NPCS, default 6).
// A villager's body is built on a worker thread (about half a second each), kept while they're near
// (a cache of the most recently drawn), posed on the GPU every frame as their figure is.
struct HumanSys {
  struct Built { HumanGPU::Prepared prep; HumanBody body; };
  struct Npc {
    std::unique_ptr<HumanGPU> gpu; HumanBody body; CharRig rig0{}; CharacterParams params{};
    HumanView view{}; long used = 0; bool ready = false, skinned = false;  // (skinned: posed on the GPU at least once since built)
    GltfChar *g = nullptr; GltfPlay play; std::string gPath;  // a glTF character's body instead (gltfchar.hpp), and its clips playing
  };
  // glTF characters (gltfchar.hpp), each loaded once (its materials in the shared set): the player's, the villagers'
  std::map<std::string, std::unique_ptr<GltfChar>> models;
  GltfChar *model(const std::string &path, float h) {  // (nullptr: it won't load; said once)
    auto &m = models[path];
    if (!m) {
      m = std::make_unique<GltfChar>();
      stamps[path] = stampOf(path);
      if (!loadGltfChar(path, assets->mats.set, h, *m)) {
        fprintf(stderr, "Character %s: %s (a MakeHuman body instead)\n", path.c_str(), m->error.c_str());
        loadError = characterName(path) + ": " + m->error;
      } else printf("Character %s: %zu triangles, %zu bones, %zu clips: %s\n", path.c_str(), m->mesh.tris.size(), m->bones(), m->clips.size(), m->report().c_str());
    }
    return m->error.empty() ? m.get() : nullptr;
  }
  std::function<std::string(int)> gltfOf;  // the glTF character villager i is drawn as ("": theirs, MakeHuman)
  std::string loadError;  // a model that wouldn't load, to say (main.cpp)
  // a model's files when loaded (the .glb and its side file): changed since, it's loaded again (edit in Blender, see it in the game)
  std::map<std::string, long long> stamps;
  static long long stampOf(const std::string &path) {
    struct stat a {}, b {}; long long t = 0;
    if (stat(path.c_str(), &a) == 0) t += a.st_mtim.tv_sec * 1000000000LL + a.st_mtim.tv_nsec + a.st_size;
    if (stat((path.substr(0, path.find_last_of('.')) + ".txt").c_str(), &b) == 0) t += 7 * (b.st_mtim.tv_sec * 1000000000LL + b.st_mtim.tv_nsec + b.st_size);
    return t;
  }
  // The models whose files changed: dropped (the villagers drawn with them rebuilt), their paths returned
  std::vector<std::string> reloadChanged(sycl::queue &q) {
    std::vector<std::string> out;
    for (auto &[path, st] : stamps) if (stampOf(path) != st) out.push_back(path);
    if (out.empty()) return out;
    finishJob(); q.wait();  // (nothing in flight reads a body that goes)
    for (const std::string &p : out) {
      for (auto &[i, e] : npcs) if (e.gPath == p) { e.ready = false; e.g = nullptr; e.gPath.clear(); }
      models.erase(p); stamps.erase(p);
    }
    return out;
  }
  std::unique_ptr<HumanAssets> assets; std::unique_ptr<HumanShared> shared; std::unique_ptr<HumanPoser> poser;
  std::unique_ptr<HumanGPU> player; HumanBody playerBody; CharRig playerRig0{}; HumanView playerView{};
  std::unordered_map<int, Npc> npcs;
  std::future<Built> job; int jobNpc = -1; CharacterParams jobParams{};
  // pinned buffers the worker stages a body into (two: one may still be copying)
  struct Blob { uint8_t *p = nullptr; size_t cap = 0; sycl::event ev; bool hasEv = false; };
  Blob blobs[2]; int jobBlob = -1; sycl::queue *qp = nullptr;
  ~HumanSys() {
    if (job.valid()) job.wait();
    if (qp) { qp->wait(); for (Blob &b : blobs) if (b.p) sycl::free(b.p, *qp); }
  }
  int maxNpcs = 0; size_t cacheMax = 12; long frame = 0; bool sync = false, prebuild = false; int built = 0;
  HumanView views[kHumanSlots]{}; int n = 0;
  bool tried = false;
  bool on() const { return assets != nullptr; }
  void init(sycl::queue &q, bool wavefront) {
    if (tried) return;
    tried = true;
    // on by default when the MakeHuman data is there (tools/get_makehuman.sh); PVC_HUMAN=0: the SDF figures
    const char *e = getenv("PVC_HUMAN");
    if ((e && !atoi(e)) || !wavefront) return;
    const char *packPath = "third_party/makehuman2/hm08.pvch";
    if (FILE *f = fopen(packPath, "rb")) fclose(f);
    else { if (e) fprintf(stderr, "PVC_HUMAN: no %s (tools/get_makehuman.sh)\n", packPath); else printf("MakeHuman data not fetched (tools/get_makehuman.sh): the figures instead\n"); return; }
    assets = std::make_unique<HumanAssets>();
    const auto t0 = std::chrono::steady_clock::now();
    if (!assets->load(packPath, "third_party/makehuman_assets/system/")) {
      fprintf(stderr, "PVC_HUMAN: couldn't load %s\n", packPath); assets.reset(); return;
    }
    sync = getenv("PVC_HUMAN_SYNC") != nullptr;
    shared = std::make_unique<HumanShared>(q); qp = &q;
    player = std::make_unique<HumanGPU>(q);
    poser = std::make_unique<HumanPoser>(q);
    maxNpcs = std::clamp(getenv("PVC_HUMAN_NPCS") ? atoi(getenv("PVC_HUMAN_NPCS")) : kHumanSlots - 1, 0, kHumanSlots - 1);
    // every villager drawn: everyone's body built ahead (nearest first) and kept (about 12 MB of GPU memory each),
    // so a villager coming near already has one; fewer: the nearest, and a few just gone by
    prebuild = maxNpcs >= kMaxNpcs;
    cacheMax = prebuild ? 4096 : size_t(maxNpcs) + 6;
    printf("MakeHuman body: %zu targets, %zu bones, loaded in %.0f ms\n", assets->pack.targets.size(), assets->pack.bones.size(),
           std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
  }
  void finishJob() { if (jobNpc >= 0 || job.valid()) { if (job.valid()) job.wait(); } }
  // villagers' standing pose (what their poses are measured from)
  static CharRig standingRig(const CharacterParams &p) { static thread_local CharPose st; buildCharacter(p, CharacterAnim{}, st); return st.rig; }
  // the finished build (if any) to the GPU; at most one new build started a frame, the nearest wanted first
  // sync (PVC_HUMAN_SYNC, for repeatable test images): every wanted body built now, the frame waits
  void serviceNpcs(sycl::queue &q, const std::vector<int> &wanted, long frame) {
    for (;;) {
      if (job.valid()) {
        if (sync) job.wait();
        if (job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        Built b = job.get();
        Npc &e = npcs[jobNpc];
        if (e.gpu) q.wait();  // (a body being replaced may still be traced; a new one: nothing in flight reads it)
        else e.gpu = std::make_unique<HumanGPU>(q);
        const auto t0 = std::chrono::steady_clock::now();
        e.view = e.gpu->upload(b.prep, assets->mats.set, *shared);
        blobs[jobBlob].ev = q.ext_oneapi_submit_barrier(); blobs[jobBlob].hasEv = true;  // (free again once its copies are done)
        if (getenv("PVC_PROFILE")) printf("  MakeHuman villager %d: %zu triangles, bounds %.2f %.2f %.2f .. %.2f %.2f %.2f, uploaded in %.1f ms\n", jobNpc, b.prep.tp.size(),
                                          e.view.lo.x, e.view.lo.y, e.view.lo.z, e.view.hi.x, e.view.hi.y, e.view.hi.z, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        e.body = std::move(b.body); e.params = jobParams; e.rig0 = standingRig(jobParams); e.ready = true; e.skinned = false; e.used = frame;
        e.g = nullptr; e.gPath.clear();
        refreshMaterials();
        jobNpc = -1; ++built;
      }
      int next = -1;
      for (int i : wanted) { auto it = npcs.find(i); if (it == npcs.end() || !it->second.ready) { next = i; break; } }
      if (next < 0) return;
      while (npcs.size() >= cacheMax) {  // room: the least recently drawn goes
        auto old = npcs.end();
        for (auto o = npcs.begin(); o != npcs.end(); ++o)
          if (std::find(wanted.begin(), wanted.end(), o->first) == wanted.end() && o->second.used < frame - 1 &&  // (not drawn last frame either)
              (old == npcs.end() || o->second.used < old->second.used)) old = o;
        if (old == npcs.end()) break;
        q.wait(); npcs.erase(old);
      }
      if (gltfOf) {  // a glTF character: its model (loaded once) uploaded now, its BVH built (a ms or two), no worker
        const std::string gp = gltfOf(next);
        GltfChar *gm = gp.empty() ? nullptr : model(gp, 1.75f);
        if (gm && gm->bones() <= size_t(HumanPoser::kBones)) {
          Npc &e = npcs[next];
          if (e.gpu) q.wait(); else e.gpu = std::make_unique<HumanGPU>(q);
          e.view = e.gpu->upload(gm->mesh, assets->mats.set, *shared);
          const CharacterParams pr = paramsOf(next);
          e.g = gm; e.gPath = gp; e.play = gm->sized(pr.height);
          const float k = gm->sizeOf(e.play); e.view.lo = e.view.lo * k; e.view.hi = e.view.hi * k;
          e.params = pr; e.ready = true; e.skinned = false; e.used = frame;
          refreshMaterials(); ++built;
          continue;
        }
      }
      if (sync) q.wait();  // (both buffers free)
      int bl = -1;
      for (int k = 0; k < 2 && bl < 0; ++k)
        if (!blobs[k].hasEv || blobs[k].ev.get_info<sycl::info::event::command_execution_status>() == sycl::info::event_command_status::complete) bl = k;
      if (bl < 0) return;  // (both still copying: next frame)
      jobNpc = next; jobParams = paramsOf(next); jobBlob = bl;
      HumanAssets *A = assets.get(); const HumanLook look = humanLookOf(jobParams); Blob *B = &blobs[bl];
      job = std::async(std::launch::async, [A, look, B, &q] {
        Built b; const size_t tex0 = A->mats.set.texels.size();
        b.prep = HumanGPU::prepare(A->build(look, b.body), A->mats.set);
        HumanGPU::stagePinned(b.prep, A->mats.set, tex0, q, B->p, B->cap);
        return b;
      });
      if (!sync) return;
    }
  }
  std::function<CharacterParams(int)> paramsOf;
  // the textures may have moved (re-sent when they grew): every body's view points at the new copy
  void refreshMaterials() {
    shared->into(playerView);
    for (auto &[i, e] : npcs) if (e.ready) shared->into(e.view);
  }
};

// ---- main ------------------------------------------------------------------
struct FrameParams {
  Camera cam; float t; int w, h; int pathTrace; int spp; uint32_t frameSeed; float blend; float exposure;
  float rain;  // 0..1: rain streaks drawn over the image
  float snowfall;  // 0..1: falling snow instead (winter)
  float night;  // 0..1: for grading
  float scope;  // 0..1: looking through your telescope: the round eyepiece, black about it
  float underwater;  // 0..1: the camera under the lake's surface (green-blue, dim, hazy at the edges)
};

// The compass word for a direction on the map (dx, dz: -z is north): "north", "south-east", ...
static const char *compassWord(float dx, float dz) {
  static const char *kDir[8] = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};
  const float a = std::atan2(dx, -dz);  // (0: north; clockwise)
  return kDir[(int(std::lround(a / 0.785398f)) % 8 + 8) % 8];
}

// What a body's doing, for a glTF model's clips (gltfchar.hpp): moving, sitting, and the gesture, work or
// talk it shows
static GltfMove gltfMoveOf(const CharacterAnim &a) {
  GltfMove m; m.vel = a.vel; m.air = a.air; m.sit = a.sitAmt; m.seatH = a.seatH;
  if (a.gestAmt > 0.5f) switch (a.gestKind) {
    case kGestWave: case kGestBeckon: case kGestHighFive: m.act = kGWave; break;
    case kGestCheer: case kGestClap: case kGestLaugh: m.act = kGCheer; break;
    case kGestDance: case kGestSlow: case kGestSing: m.act = kGDance; break;
    case kGestNod: m.act = kGYes; break;
    case kGestShrug: case kGestArgue: m.act = kGNo; break;
    case kGestThink: case kGestTell: m.act = kGTalk; break;
    case kGestSpar: case kGestShove: m.act = kGPunch; break;
    default: break;
  }
  if (m.act < 0 && a.workAmt > 0.5f) switch (a.workKind) {
    case kWorkChop: case kWorkSplit: case kWorkPick: case kWorkHammer: case kWorkHoe: case kWorkShovel: m.act = kGChop; break;
    case kWorkSweep: case kWorkSow: case kWorkHarvest: case kWorkTend: m.act = kGInteract; break;
    default: break;
  }
  if (m.act < 0 && a.talkT > 0.f) m.act = kGTalk;
  return m;
}
// Keycaps in the player's own keys (settings, Controls), not in the game menu (its keys don't change)
static const KeyMap *gUiKeys = nullptr;
static bool gUiInMenu = false;
static std::string uiKeyLabel(const char *k) { return gUiKeys && !gUiInMenu ? gUiKeys->shown(k) : std::string(k); }

int main(int argc, char **argv) {
  // the game's resolution: the command line's, else the settings screen's (saves/settings.txt), else 1280x720
  // Test runs (PVC_DUMP) read no settings file unless PVC_SETTINGS names one, so images don't depend on it.
  const std::string settingsPath = getenv("PVC_SETTINGS") ? getenv("PVC_SETTINGS") : getenv("PVC_DUMP") ? std::string() : std::string("saves/settings.txt");
  GameSettings settings = loadSettings(settingsPath);
  gUiKeys = &settings.keys; UiList::keyLabel = uiKeyLabel;
  const bool sizeGiven = argc > 2;
  int W = sizeGiven ? atoi(argv[1]) : settings.resW > 0 ? settings.resW : 1280;
  int H = sizeGiven ? atoi(argv[2]) : settings.resH > 0 ? settings.resH : 720;
  // PVC_BEAUTY=n: a converged still. n frames averaged at full resolution, no denoiser,
  // animation paused, then dumped (PVC_DUMP, default beauty.ppm) and quit.
  if (const char *b = getenv("PVC_BEAUTY")) {
    setenv("PVC_DENOISE", "0", 1); setenv("PVC_RENDER_SCALE", "1", 1); setenv("PVC_PAUSE", "1", 1);
    setenv("PVC_DUMP_FRAMES", b, 1);
    if (!getenv("PVC_DUMP")) setenv("PVC_DUMP", "beauty.ppm", 1);
  }
  // PVC_DUMP_FRAMES=n: dump after n frames instead of after PVC_DUMP_AFTER seconds, with a fixed
  // 1/30 s time step, so every run renders exactly the same frames (golden-image tests).
  const int dumpFrames = getenv("PVC_DUMP_FRAMES") ? atoi(getenv("PVC_DUMP_FRAMES")) : 0;

  // PVC_PROFILE=1: time every kernel/copy on the GPU and report GPU busy %.
  const bool profile = getenv("PVC_PROFILE") != nullptr;
  queue q = profile ? queue{gpu_selector_v, property_list{property::queue::in_order{}, property::queue::enable_profiling{}}}
                    : queue{gpu_selector_v, property::queue::in_order{}};
  queue copyQ = profile ? queue{q.get_context(), q.get_device(), property_list{property::queue::in_order{}, property::queue::enable_profiling{}}}
                        : queue{q.get_context(), q.get_device(), property::queue::in_order{}};
  // game physics: its own queue, so the tiny per-frame tick doesn't wait behind rendering
  queue gameQ{q.get_context(), q.get_device(), property::queue::in_order{}};
  printf("Rendering on: %s\n", q.get_device().get_info<info::device::name>().c_str());
  HostStage hostStage(q); gStage = &hostStage;  // pinned staging for per-frame uploads (staging.hpp)
#ifdef PVC_STEPSTATS
  unsigned long long *stepBuf = sycl::malloc_shared<unsigned long long>(24, q);
  std::fill(stepBuf, stepBuf + 24, 0ull);
  q.memcpy(gStepBuf, &stepBuf, sizeof stepBuf).wait();
#endif
  fflush(stdout);

  XInitThreads();  // the display thread drives Vulkan WSI on this X connection
  Display *dpy = XOpenDisplay(nullptr);
  if (!dpy) { fprintf(stderr, "no X display\n"); return 1; }
  int scr = DefaultScreen(dpy);
  const int screenW = DisplayWidth(dpy, scr), screenH = DisplayHeight(dpy, scr);
  if (!sizeGiven && settings.resW < 0) { W = screenW; H = screenH; }  // "fit the screen": its own size
  // Open inside the desktop's work area (_NET_WORKAREA: the screen minus its panels and dock), and
  // say so in the size hints: at (0, 0) a desktop's top bar could cover the window's top strip,
  // where the compass is.
  int wx = 0, wy = 0;
  {
    Atom wa = XInternAtom(dpy, "_NET_WORKAREA", True), type; int fmt; unsigned long n = 0, rest = 0;
    unsigned char *data = nullptr;
    if (wa != None && XGetWindowProperty(dpy, RootWindow(dpy, scr), wa, 0, 4, False, XA_CARDINAL, &type, &fmt, &n,
                                         &rest, &data) == Success && data && n >= 4 && fmt == 32) {
      const long *v = reinterpret_cast<const long *>(data);  // x, y, width, height
      wx = int(v[0]) + std::max(0, int(v[2] - W) / 2); wy = int(v[1]) + std::max(0, int(v[3] - H) / 2);
    }
    if (data) XFree(data);
  }
  int ww0 = W, wh0 = H;  // PVC_WINDOW=WxH (test): open the window at another size than the game's (the picture scales)
  if (const char *pw = getenv("PVC_WINDOW")) sscanf(pw, "%dx%d", &ww0, &wh0);
  Window win = XCreateSimpleWindow(dpy, RootWindow(dpy, scr), wx, wy, ww0, wh0, 0, 0, 0);
  {
    XSizeHints hints{}; hints.flags = PPosition | PSize; hints.x = wx; hints.y = wy; hints.width = ww0; hints.height = wh0;
    XSetWMNormalHints(dpy, win, &hints);
  }
  XStoreName(dpy, win, "PVC compute renderer");
  XSelectInput(dpy, win, KeyPressMask | KeyReleaseMask | ButtonPressMask | ButtonReleaseMask |
                         PointerMotionMask | StructureNotifyMask);
  Atom wmDelete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
  XSetWMProtocols(dpy, win, &wmDelete, 1);
  // fullscreen (the settings screen): asked of the window manager before the window shows; the picture scales to fit
  const Atom netState = XInternAtom(dpy, "_NET_WM_STATE", False), netFull = XInternAtom(dpy, "_NET_WM_STATE_FULLSCREEN", False);
  bool fullscreen = settings.fullscreen && !getenv("PVC_DUMP");
  if (fullscreen) XChangeProperty(dpy, win, netState, XA_ATOM, 32, PropModeReplace, reinterpret_cast<const unsigned char *>(&netFull), 1);
  XMapWindow(dpy, win);
  int winW = ww0, winH = wh0;  // the window's size now (ConfigureNotify): the picture fits it, and the mouse is mapped back

  // Presentation: zero-copy Vulkan on the display GPU by default.
  // PVC_PRESENT=x11 forces the old XPutImage path; PVC_VSYNC=1 caps to refresh rate.
  std::unique_ptr<VkPresenter> vk;
  Display *vkDpy = nullptr;
  if (!(getenv("PVC_PRESENT") && !strcmp(getenv("PVC_PRESENT"), "x11"))) {
    try {
      // Vulkan gets its OWN X connection: vkQueuePresentKHR blocks for a long time
      // inside the WSI, and on a shared connection that also stalls the main
      // thread's Xlib event handling (render loop dropped from ~235 to ~84 fps).
      vkDpy = XOpenDisplay(nullptr);
      if (!vkDpy) throw std::runtime_error("cannot open second X connection");
      vk = std::make_unique<VkPresenter>(vkDpy, win, W, H, getenv("PVC_VSYNC") != nullptr);
      printf("Presenting on: %s (Vulkan, %s, zero-copy host import)\n", vk->deviceName(), vk->presentModeName());
    } catch (std::exception &ex) {
      fprintf(stderr, "Vulkan presenter unavailable (%s); falling back to XPutImage\n", ex.what());
    }
  }
  if (!vk) printf("Presenting via XPutImage\n");
  fflush(stdout);
  GC gc = DefaultGC(dpy, scr);

  // two device buffers + two pinned host buffers -> render N+1 while copying/presenting N
  uint32_t *dev[2] = {malloc_device<uint32_t>(W * H, q), malloc_device<uint32_t>(W * H, q)};
  // Host frame buffers shared by both GPUs. They are plain page-aligned process
  // memory: the NVIDIA driver can only import ordinary pages (importing SYCL host
  // USM fails with VK_ERROR_OUT_OF_DEVICE_MEMORY). The same pages are then
  // registered with Level Zero (prepare_for_device_copy) so the PVC's copy into
  // them is still a fast pinned DMA.
  const size_t hostAlign = vk ? vk->importAlignment() : 4096;
  const size_t hostBytes = (sizeof(uint32_t) * W * H + hostAlign - 1) / hostAlign * hostAlign;
  constexpr int NH = DisplayThread::kBuffers;
  uint32_t *host[NH];
  for (int i = 0; i < NH; ++i) {
    host[i] = (uint32_t *)std::aligned_alloc(hostAlign, hostBytes);
    memset(host[i], 0, hostBytes);  // fault the pages in before pinning
    if (vk) vk->importHostBuffer(i, host[i], hostBytes);
    sycl::ext::oneapi::experimental::prepare_for_device_copy(host[i], hostBytes, q);
  }
  V3 *accum = malloc_device<V3>(W * H, q);  // HDR accumulation buffer for path tracing
  q.memset(accum, 0, sizeof(V3) * W * H);

  // ---- world: models from the scene file (see world.hpp), baked SDFs, one merged traced mesh
  int bakeRes = getenv("PVC_BAKE") ? atoi(getenv("PVC_BAKE")) : 128;
  std::vector<SceneEntry> entries = chooseScene();
  // Open world: a "terrain" line in the scene file (./play.sh open)
  const SceneEntry *terrainEntry = nullptr;
  for (auto &e : entries) if (e.terrain) terrainEntry = &e;
  const bool openWorld = terrainEntry != nullptr;
  // orbs: a 5x5 lattice; in the open world spread over ~180 m in front of the start
  const V3 orbOrigin = openWorld ? V3{0.f, 0.f, 75.f} : V3{0.f, 0.f, 3.f};
  const float orbSpacing = openWorld ? 40.f : 6.f;
  std::unique_ptr<Terrain> terrain;
  if (openWorld) {
    std::vector<V3> clear{{0.f, 14.f, 0.f}};  // xz + radius: no trees at the start or on the orbs
    for (int i = -kOrbGrid / 2; i <= kOrbGrid / 2; ++i)
      for (int j = -kOrbGrid / 2; j <= kOrbGrid / 2; ++j)
        clear.push_back({orbOrigin.x + orbSpacing * i, 4.f, orbOrigin.z + orbSpacing * j});
    for (auto &e : entries) if (e.npc) clear.push_back({e.pos.x, e.radius + 3.f, e.pos.z});  // room to walk around
    int res = std::max(256, std::min(terrainEntry->res, 16384));
    std::vector<std::vector<V3>> paths;
    for (auto &e : entries) if (e.path) paths.push_back(e.points);
    // houses: level the ground, bare earth inside, no trees on or over them
    std::vector<TerrainPad> pads;
    for (auto &e : entries)
      if (e.house) {
        HouseInfo hi = houseInfo(e.seed);
        float a = e.yaw * 3.14159265f / 180.f;
        TerrainPad pad{e.pos.x, e.pos.z, hi.w * 0.5f, hi.d * 0.5f, std::cos(a), std::sin(a)};
        if (e.home) { pad.lx = kHomeReachX; pad.lz = kHomeReachZ; hi.w = std::max(hi.w, 2.f * kHomeReachX); hi.d = std::max(hi.d, 2.f * kHomeReachZ); }
        if (e.plot) { pad.lx = kHomeMaxW * 0.5f + 0.4f; pad.lz = kHomeMaxD * 0.5f + 0.4f; hi.w = std::max(hi.w, 2.f * pad.lx); hi.d = std::max(hi.d, 2.f * pad.lz + 2.f); }
        pads.push_back(pad);
        clear.push_back({e.pos.x, std::hypot(hi.w * 0.5f + 0.3f, hi.d * 0.5f + 0.45f) + 3.f, e.pos.z});
      }
    terrain = std::make_unique<Terrain>(q, terrainEntry->seed, res, 2048.f / res, clear, paths, pads);  // always a 2 km island
  }
  World world(q, entries, bakeRes, terrain ? std::function<float(float, float)>([&](float x, float z) { return terrain->heightAt(x, z); }) : nullptr);
  const MaterialSet &materials = world.materials;
  // points of interest (poi lines): on the compass, "discovered" when the player comes close
  if (terrain && getenv("PVC_LIST_OBJ")) {  // test aid: a coarse height map (rows: z, columns: x, every 64 m) and the summit
    float best = -1e30f; V3 top{};
    for (float z = -960.f; z <= 960.f; z += 4.f)
      for (float x = -960.f; x <= 960.f; x += 4.f) { float hh = terrain->heightAt(x, z); if (hh > best) { best = hh; top = {x, hh, z}; } }
    printf("summit %.0f %.0f height %.0f\n", top.x, top.z, top.y);
    for (float z = -960.f; z <= 960.f; z += 64.f) {
      printf("z %5.0f:", z);
      for (float x = -960.f; x <= 960.f; x += 64.f) printf("%4.0f", terrain->heightAt(x, z) - terrain->view.water);
      printf("\n");
    }
  }
  struct Poi { V3 p; std::string name; };
  std::vector<Poi> pois;
  for (auto &e : entries)
    if (e.poi && pois.size() < 32) pois.push_back({V3{e.pos.x, terrain ? terrain->heightAt(e.pos.x, e.pos.z) : -1.f, e.pos.z}, e.file});
  MeshHost meshHost;
  meshHost.tris = world.tracedTris;
  const bool haveMesh = !meshHost.tris.empty();
#ifdef PVC_HAVE_EMBREE
  const std::vector<Tri> &meshTrisOriginal = world.tracedTris;  // Embree builds its own BVH from the unsorted mesh
#endif
  MeshView meshView;
  meshView.mats = world.matView;
  BVHNode *devNodes = nullptr; Tri *devTris = nullptr; TriPos *devPos = nullptr;
  if (haveMesh) {
    auto tb = std::chrono::steady_clock::now();
    buildBVH(meshHost);
    float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - tb).count();
    printf("Mesh: %zu triangles, %zu BVH nodes, built in %.1f ms\n", meshHost.tris.size(), meshHost.nodes.size(), ms);
    devNodes = malloc_device<BVHNode>(meshHost.nodes.size(), q);
    devTris = malloc_device<Tri>(meshHost.tris.size(), q);
    std::vector<TriPos> triPos = makeTriPos(meshHost.tris, materials.mats);
    devPos = malloc_device<TriPos>(triPos.size(), q);
    q.memcpy(devPos, triPos.data(), sizeof(TriPos) * triPos.size());
    q.memcpy(devNodes, meshHost.nodes.data(), sizeof(BVHNode) * meshHost.nodes.size());
    q.memcpy(devTris, meshHost.tris.data(), sizeof(Tri) * meshHost.tris.size());
    q.wait();
    meshView = {devNodes, devPos, devTris, 1, world.matView};
  }
  world.state.orbAlive = (1u << kOrbs) - 1;
  world.state.orbOrigin = orbOrigin; world.state.orbSpacing = orbSpacing;
  world.state.orbRadius = openWorld ? 0.45f : 0.28f;
  for (int i = 0; i < kOrbGrid; ++i)
    for (int j = 0; j < kOrbGrid; ++j) {
      float x = orbOrigin.x + orbSpacing * (i - kOrbGrid / 2), z = orbOrigin.z + orbSpacing * (j - kOrbGrid / 2);
      world.state.orbBaseY[i * kOrbGrid + j] = openWorld ? std::max(terrain->heightAt(x, z), 0.f) + 1.3f : 0.2f;
    }
  // sampled lights: lamps from the scene file first (drawn analytically), then the orbs
  int homeLight = -1;  // the lantern inside your home (lights[homeLight]), -1: none
  int homeLightUp = -1;  // and upstairs (lights[homeLight + 1]), -1: no room for it
  int houseLight0 = -1;  // the lanterns inside the villagers' houses: lights[houseLight0 + h] for house h (off by day)
  int doorLantern0 = -1;  // the lanterns beside the doors: lights[doorLantern0 + h] for house h
  int handLight = -1;  // the lantern you carry after dark (lights[handLight]; emit 0 while not carried)
  constexpr int kFestLanterns = 12;
  constexpr int kNpcLanterns = 4;  // villagers' lanterns lit as lights: the nearest ones (each lamp costs every ray)
  int npcLight0 = -1;  // lights[npcLight0, +kNpcLanterns), -1: none
  int lampFirst = 0;   // the first lamp always lit at night: lantern night's and the villagers' come before it
  bool festLit = false, npcLit = false;  // (lamp0 skips them while they're out: setLamp0)
  int festLight0 = -1;  // lantern night's lanterns: lights[festLight0, +kFestLanterns), -1: none
  constexpr int kYardLamps = 4;  // = kPieceMax[kPieceLamp]
  int yardLight0 = -1;  // your yard's lamp posts: lights[yardLight0, +kYardLamps), -1: none
  bool yardLit = false; // one's put up
  // The tinker's lamp posts along the footpaths (errand.hpp kPathLamps): spots picked here, along the paths near the
  // first village, kPathLampSpacing apart and well away from the scene's own lamps; their lights (lamps with posts,
  // lit at dusk like the rest) stay off, far below the ground, until the lamps go up (applyPathLamps).
  constexpr float kPathLampSpacing = 11.f, kPathLampSide = 1.45f;
  std::vector<V3> pathLampAt;  // (the ground under each post)
  int pathLight0 = -1;         // lights[pathLight0, +pathLampAt.size()), -1: none
  bool pathLampsOn = false;
  {
    WorldState &ws = world.state;
    ws.nLights = ws.nLamps = ws.lamp0 = 0; ws.homeLight = -1; ws.fireLight = -1;
    if (openWorld && std::any_of(entries.begin(), entries.end(), [](const SceneEntry &e) { return e.home; })) {
      // the lamp posts in your yard (errand.hpp kPieceLamp): first, so that lamp0 skips them while none is put up
      yardLight0 = ws.nLights;
      for (int k = 0; k < kYardLamps; ++k) { PointLight L{}; L.orb = -1; L.radius = 0.03f; L.pos = {0.f, -1000.f, 0.f}; L.postY = L.pos.y; ws.lights[ws.nLights++] = L; }  // (off)
    }
    for (const SceneEntry &e : entries) {  // lantern night: paper lanterns over the fire, first so that lamp0
      // can skip them all while they're off (12 more lamps cost every ray 0.16 ms at 1080p)
      if (!e.fire || !openWorld || festLight0 >= 0 || ws.nLights + kFestLanterns > kMaxLights) continue;
      festLight0 = ws.nLights;
      for (int k = 0; k < kFestLanterns; ++k) {
        PointLight L{};
        L.pos = {e.pos.x, terrain->heightAt(e.pos.x, e.pos.z), e.pos.z};
        L.orb = -3; L.postY = L.pos.y + 100.f;  // (lit by their own schedule, not the lamps'; no post)
        ws.lights[ws.nLights++] = L;
      }
    }
    if (openWorld && std::any_of(entries.begin(), entries.end(), [](const SceneEntry &e) { return e.npc; }) &&
        !(getenv("PVC_NPCS") && !atoi(getenv("PVC_NPCS"))) && ws.nLights + kNpcLanterns <= kMaxLights) {
      // the villagers' lanterns (moved every frame), after lantern night's so that lamp0 can skip them too while none is lit
      npcLight0 = ws.nLights;
      for (int k = 0; k < kNpcLanterns; ++k) {
        PointLight L{}; L.orb = -3; L.radius = 0.03f;  // (off till they're out with them)
        ws.lights[ws.nLights++] = L;
      }
    }
    for (const SceneEntry &e : entries) {
      if (!e.lamp || ws.nLights >= kMaxLights) continue;
      float ground = !e.onGround ? e.pos.y : openWorld ? std::max(terrain->heightAt(e.pos.x, e.pos.z), 0.f) : -1.f;
      PointLight L{};
      L.pos = {e.pos.x, e.onGround ? ground + e.pos.y : e.pos.y, e.pos.z};
      L.radius = e.radius;
      L.emit = e.color * (60.f * e.power);
      L.orb = -1;
      L.postY = e.onGround ? ground : L.pos.y;
      ws.lights[ws.nLights++] = L;
    }
    if (openWorld) {  // the path lamps' spots (off till the tinker puts them up)
      V3 green{}; bool haveGreen = false;
      for (const SceneEntry &e : entries) if (e.npc && !haveGreen) { green = e.pos; haveGreen = true; }
      const float water = terrain->waterLevel();
      auto spotOk = [&](V3 p) {
        if (std::hypot(p.x - green.x, p.z - green.z) > 75.f) return false;
        const float h = terrain->heightAt(p.x, p.z);
        if (h < water + 0.25f || !terrain->clearSpot(p.x, p.z, 0.3f, 0.5f) || !terrain->trunkClear(p.x, p.z, 0.6f)) return false;
        for (const SceneEntry &e : entries) {
          if (e.lamp && std::hypot(p.x - e.pos.x, p.z - e.pos.z) < 8.f) return false;  // (the scene's own lamps light it already)
          if (e.fire && std::hypot(p.x - e.pos.x, p.z - e.pos.z) < 3.5f) return false;
          if (e.path) for (size_t k = 0; k + 1 < e.points.size(); ++k) {  // (beside a path, never on one: they cross)
            const V3 a = e.points[k], b = e.points[k + 1];
            const float bx = b.x - a.x, bz = b.z - a.z, l2 = std::max(bx * bx + bz * bz, 1e-4f);
            const float t = std::clamp(((p.x - a.x) * bx + (p.z - a.z) * bz) / l2, 0.f, 1.f);
            if (std::hypot(p.x - a.x - bx * t, p.z - a.z - bz * t) < kPathLampSide - 0.1f) return false;
          }
        }
        for (const HousePlaced &h : world.houses)
          if (std::hypot(p.x - h.center.x, p.z - h.center.z) < std::hypot(h.info.w, h.info.d) * 0.5f + 2.f) return false;
        for (int k = 0; k < world.state.nProps; ++k) {
          const PropInstance &pr = world.state.props[k];
          if (std::hypot(p.x - pr.pos.x, p.z - pr.pos.z) < pr.radius + 0.5f) return false;
        }
        for (const V3 &q : pathLampAt) if (std::hypot(p.x - q.x, p.z - q.z) < kPathLampSpacing * 0.8f) return false;
        return true;
      };
      for (const SceneEntry &e : entries) {
        if (!e.path || !haveGreen) continue;
        float along = kPathLampSpacing * 0.5f; int side = 1;
        for (size_t k = 0; k + 1 < e.points.size() && int(pathLampAt.size()) < kPathLampsMax; ++k) {
          const V3 a = e.points[k], b = e.points[k + 1];
          const float bx = b.x - a.x, bz = b.z - a.z, l = std::hypot(bx, bz);
          if (l < 1e-3f) continue;
          const float ux = bx / l, uz = bz / l;
          for (; along < l && int(pathLampAt.size()) < kPathLampsMax; along += 1.f) {
            bool put = false;
            for (int sd : {side, -side}) {
              V3 p{a.x + ux * along - uz * kPathLampSide * float(sd), 0.f, a.z + uz * along + ux * kPathLampSide * float(sd)};
              if (!spotOk(p)) continue;
              p.y = terrain->heightAt(p.x, p.z); pathLampAt.push_back(p); side = -sd; put = true; break;
            }
            if (put) along += kPathLampSpacing - 1.f;
          }
          along -= l;
        }
      }
      if (!pathLampAt.empty() && ws.nLights + int(pathLampAt.size()) <= kMaxLights) {
        pathLight0 = ws.nLights;
        for (size_t k = 0; k < pathLampAt.size(); ++k) { PointLight L{}; L.orb = -1; L.radius = 0.03f; L.pos = {0.f, -1000.f, 0.f}; L.postY = L.pos.y; ws.lights[ws.nLights++] = L; }  // (off)
        printf("Path lamps: %zu spots:", pathLampAt.size());
        for (const V3 &q : pathLampAt) printf(" (%.1f %.1f)", q.x, q.z);
        printf("\n");
      } else pathLampAt.clear();
    }
    for (const SceneEntry &e : entries) {  // the cooking fire: flames in the logs (scene.hpp orb -4), no post
      if (!e.fire || !openWorld || ws.nLights >= kMaxLights) continue;
      PointLight L{};
      L.pos = {e.pos.x, terrain->heightAt(e.pos.x, e.pos.z) + 0.26f, e.pos.z};
      L.radius = 0.11f; L.emit = V3{1.f, 0.42f, 0.1f} * (60.f * 0.8f); L.orb = -4; L.postY = L.pos.y;  // (flickers: scene.hpp fireFlicker)
      if (ws.fireLight < 0) ws.fireLight = ws.nLights;  // (smoke: the first fire's)
      ws.lights[ws.nLights++] = L;
    }
    doorLantern0 = ws.nLights;
    for (const HousePlaced &h : world.houses) {  // a lantern on the wall beside each door
      if (ws.nLights >= kMaxLights) break;
      V3 side{h.out.z, 0.f, -h.out.x}, lp = houseLantern(h.info);  // local: x along side, z along out
      PointLight L{};
      L.pos = h.door + side * (lp.x - h.info.doorX) + h.out * (lp.z - h.info.d * 0.5f) + V3{0.f, lp.y, 0.f};
      L.radius = 0.09f; L.emit = V3{1.f, 0.62f, 0.3f} * (60.f * 0.35f); L.orb = -1; L.postY = L.pos.y;
      ws.lights[ws.nLights++] = L;
    }
    for (const HousePlaced &h : world.houses) {  // your home: a lantern hanging inside, day and night (off until it's yours)
      if (!h.home || homeLight >= 0 || ws.nLights >= kMaxLights) continue;
      homeLight = ws.nLights;
      // the inside, a little inside the outer walls so their outer faces count as outside
      ws.homeLight = -1;  // (set once it's yours: the box test costs every ray 0.1 ms at 1080p)
      ws.homeOut = h.out; ws.homeSide = V3{h.out.z, 0.f, -h.out.x}; ws.homeC = h.center;
      ws.homeHW = h.info.w * 0.5f - 0.08f; ws.homeHD = h.info.d * 0.5f - 0.08f; ws.homeH = h.info.h + 2.5f;
      PointLight L{};
      L.pos = h.center + V3{h.out.z, 0.f, -h.out.x} * (0.5f * (h.info.midX0 + h.info.midX1)) + V3{0.f, h.info.h1 - 0.55f, 0.f};
      L.orb = -3; L.postY = L.pos.y;  // (radius and emit 0: off; homeLantern() lights it)
      ws.lights[ws.nLights++] = L;
      if (ws.nLights < kMaxLights) { homeLightUp = ws.nLights; ws.lights[ws.nLights++] = L; }  // and upstairs (lights[homeLight + 1]: off without an upper floor)
    }
    ws.houseLight0 = ws.houseLightN = 0;
    if (ws.nLights + int(world.houses.size()) <= kMaxLights) {  // a lantern hanging inside each house, lit while someone's home
      houseLight0 = ws.nLights;                                 // and awake (your home's stays dark: it has homeLight, above)
      for (const HousePlaced &h : world.houses) {
        PointLight L{};
        L.pos = h.center + V3{h.out.z, 0.f, -h.out.x} * (0.5f * (h.info.midX0 + h.info.midX1)) + V3{0.f, h.info.h1 - 0.55f, 0.f};
        L.orb = -3; L.postY = L.pos.y;  // (radius and emit 0: off)
        ws.lights[ws.nLights++] = L;
      }
      ws.houseLight0 = houseLight0; ws.houseLightN = int(world.houses.size());
    } else if (openWorld) printf("warning: no room for the house lanterns (%d lights + %d houses > %d)\n", ws.nLights, int(world.houses.size()), kMaxLights);
    if (openWorld && ws.nLights < kMaxLights) {  // the lantern you carry: moved to your hand every frame
      handLight = ws.nLights;
      PointLight L{}; L.orb = -3; L.radius = 0.03f;  // (lit on its own schedule: off for now)
      ws.lights[ws.nLights++] = L;
    }
    ws.nLamps = ws.nLights;
    for (int k = 0; k < kOrbs && ws.nLights < kMaxLights; ++k) {
      PointLight L{}; L.emit = kOrbEmit; L.orb = k;
      ws.lights[ws.nLights++] = L;
    }
    if (!openWorld && ws.nLights < kMaxLights) {  // the gallery's orbiting red sphere
      PointLight L{}; L.radius = 0.6f; L.emit = kEmitRed; L.orb = -2;
      ws.lights[ws.nLights++] = L;
    }
    lampFirst = npcLight0 >= 0 ? npcLight0 + kNpcLanterns : festLight0 >= 0 ? festLight0 + kFestLanterns : yardLight0 >= 0 ? yardLight0 + kYardLamps : 0;
    ws.lamp0 = lampFirst;  // (both off)
    if (getenv("PVC_NOLIGHTS")) ws.nLights = ws.nLamps = ws.lamp0 = 0, ws.homeLight = -1;  // A/B: no light sampling
    printf("Lights: %d sampled (%d lamps)\n", ws.nLights, ws.nLamps);
    static_assert(kMaxLights <= 256, "WorldState::near holds uint8 indices");
    ws.nNear = ws.nLights;  // (all until the camera's known: lightMask)
    for (int k = 0; k < ws.nLights; ++k) ws.near[k] = uint8_t(k);
  }
  // lights far from the camera are skipped by every ray: none reaches more than ~30 m (lum*rad^2/d^2 over
  // kLightCutoff), so one more than kLightFar from the camera can only light what's kLightFar - 30 m away,
  // a few pixels at most. Each light costs every ray ~0.01 ms at 1080p, so a second village's dozen lamps
  // only cost while you're near it. Moving ones (the villagers' lanterns and yours) are always on; the orbs
  // only bob, so they're culled from their grid spots, by day and once collected.
  constexpr float kLightFar = 230.f;
  const uint32_t *orbAliveHost = nullptr;  // (the game's orbs left: set once gameHost is made)
  std::vector<V3> lightAnchor(world.state.nLights);
  std::vector<char> lightAlways(world.state.nLights, 0);
  for (int k = 0; k < world.state.nLights; ++k) {
    const PointLight &L = world.state.lights[k];
    lightAnchor[k] = L.pos;
    if (L.orb >= 0) {  // an orb: it only bobs about its spot in the grid (orbCenter), so it's culled like a lamp
      const int hg = kOrbGrid / 2, i = L.orb / kOrbGrid - hg, j = L.orb % kOrbGrid - hg;
      lightAnchor[k] = {orbOrigin.x + orbSpacing * float(i), world.state.orbBaseY[L.orb], orbOrigin.z + orbSpacing * float(j)};
    }
    lightAlways[k] = L.orb == -2 || k == handLight || (npcLight0 >= 0 && k >= npcLight0 && k < npcLight0 + kNpcLanterns);
  }
  const bool lightCullOn = openWorld && !(getenv("PVC_LIGHTCULL") && !atoi(getenv("PVC_LIGHTCULL")));
  // Dark ones are left out too: the lamps and fires by day (lamps == sky.lamps, 0 by day) and the
  // lanterns that are out (emit 0): lightAt() would only turn them down, after a loop step each.
  auto lightMask = [&](V3 camPos, float lamps) {
    if (!lightCullOn) return;
    WorldState &ws = world.state;
    uint8_t near[kMaxLights]; int n = 0;
    for (int k = 0; k < ws.nLights; ++k) {
      const PointLight &L = ws.lights[k];
      if ((L.orb == -1 || L.orb == -4) && !(lamps > 0.f)) continue;
      if (L.orb == -3 && !(L.emit.x + L.emit.y + L.emit.z > 0.f)) continue;
      // orbs: not once collected, nor by day. Their glow is lost in daylight, but a light near the camera
      // still costs shadow rays from it everywhere, the probes' too: one orb 12 m away, 0.4 ms by day.
      if (L.orb >= 0 && (!(lamps > 0.f) || (orbAliveHost && !(*orbAliveHost >> L.orb & 1u)))) continue;
      if (lightAlways[k] || len(lightAnchor[k] - camPos) < kLightFar) near[n++] = uint8_t(k);
    }
    if (n != ws.nNear || memcmp(near, ws.near, size_t(n))) {
      ws.nNear = n; memcpy(ws.near, near, size_t(n));
      static_assert(offsetof(WorldState, near) == offsetof(WorldState, nNear) + sizeof(int), "nNear, near adjacent");
      const size_t bytes = sizeof(int) + size_t(n);
      q.memcpy(gWorld, stage(&ws.nNear, bytes), bytes, offsetof(WorldState, nNear));
    }
  };
  // lamp0: lantern night's lanterns and the villagers' are skipped by every ray while they're out
  auto setLamp0 = [&]() {
    const int lamp0 = yardLit ? yardLight0 : festLit ? festLight0 : npcLit ? npcLight0 : lampFirst;
    if (lamp0 != world.state.lamp0 && !getenv("PVC_NOLIGHTS")) {
      world.state.lamp0 = lamp0;
      q.memcpy(gWorld, stage(&world.state.lamp0, sizeof(int)), sizeof(int), offsetof(WorldState, lamp0));
    }
  };
  // the tinker's path lamps: lit (lamps on posts, 2.4 m, like the scene's) once they're up, off again if not
  auto applyPathLamps = [&](bool up) {
    if (pathLight0 < 0 || up == pathLampsOn) return;
    pathLampsOn = up;
    const SceneEntry lampDefault{};
    for (size_t k = 0; k < pathLampAt.size(); ++k) {
      PointLight &L = world.state.lights[size_t(pathLight0) + k];
      L = PointLight{}; L.orb = -1;
      if (up) {
        L.pos = pathLampAt[k] + V3{0.f, 2.4f, 0.f}; L.radius = lampDefault.radius; L.emit = lampDefault.color * (60.f * lampDefault.power);
        L.postY = pathLampAt[k].y;
      } else { L.radius = 0.03f; L.pos = {0.f, -1000.f, 0.f}; L.postY = L.pos.y; }
      lightAnchor[size_t(pathLight0) + k] = L.pos;
    }
    const size_t bytes = sizeof(PointLight) * pathLampAt.size();
    q.memcpy(gWorld, stage(&world.state.lights[pathLight0], bytes), bytes, offsetof(WorldState, lights) + sizeof(PointLight) * size_t(pathLight0));
    if (getenv("PVC_TALKLOG")) printf("path lamps: %s\n", up ? "up" : "down");
  };
  // highest drawn SDF prop: rays above everything and climbing stop early
  float worldTop = -1e30f;
  for (int i = 0; i < world.state.nRender; ++i) worldTop = std::max(worldTop, world.state.props[i].pos.y + world.state.props[i].radius);
  std::unique_ptr<SkyLUT> skyLut;
  std::unique_ptr<CloudMap> cloudMap;
  if (openWorld) {
    world.state.open = 1;
    world.state.terrain = terrain->view;
    worldTop = std::max(worldTop, terrain->view.top);
    skyLut = std::make_unique<SkyLUT>(q);
    cloudMap = std::make_unique<CloudMap>(q);
  }
  // gallery: fixed sun and gradient sky
  world.state.sky = SkyState{};
  world.state.sky.lightDir = norm(kSunDir); world.state.sky.lightCol = kSunCol;
  world.state.sky.rayTop = 1e30f; world.state.sky.exposure = 0.6f; world.state.sky.lamps = 1.f;
  q.memcpy(gWorld, &world.state).wait();
  // time of day (open world): PVC_TIME=hour to start, [ ] change it, L stops the clock
  float hour = getenv("PVC_TIME") ? atof(getenv("PVC_TIME")) : 9.5f;
  bool dayCycle = true;
  // grass radius around the camera in meters (PVC_GRASS=0 turns grass off)
  // weather: cloud cover 0..1 (PVC_CLOUDS to start, G cycles clear / fair / cloudy / overcast)
  const float kWeather[4] = {0.f, 0.45f, 0.7f, 0.95f};
  const char *kWeatherName[4] = {"CLEAR", "FAIR", "CLOUDY", "OVERCAST"};
  int weather = 1;
  float rain = 0.f, wetness = 0.f, snowCover = 0.f;  // snowCover: the season's (SkyState::snow): winter's rain falls as snow
  float cover = getenv("PVC_CLOUDS") ? atof(getenv("PVC_CLOUDS")) : kWeather[weather];
  const float grassR = getenv("PVC_GRASS") ? atof(getenv("PVC_GRASS")) : 40.f;
  // real seconds per 24 game hours: this game's Day length setting (20 minutes unless changed); PVC_DAY_MINUTES overrides it
  // (the golden tests pin 12). Kept up to date at the top of each frame.
  const float envDayMinutes = getenv("PVC_DAY_MINUTES") && atof(getenv("PVC_DAY_MINUTES")) > 0.0 ? std::fmax(1.f, float(atof(getenv("PVC_DAY_MINUTES")))) : 0.f;  // (unset, empty or 0: the setting)
  float dayLength = 60.f * (envDayMinutes > 0.f ? envDayMinutes : 20.f);
  static SkyState skyRing[8];
  uint32_t skySlot = 0;
  MarchLimits marchLimits;
  if (openWorld) {
    marchLimits.primarySteps = 320; marchLimits.primaryRange = 4000.f;
    // Bounce rays: 60 m and 64 steps (were 300 m, 128). What lies further only adds a little
    // soft light; beyond the range a ray takes the sky. 1.5-2 ms faster at 1080p, image
    // means within 0.3/255 in tests (FINDINGS.md "Bounce rays").
    marchLimits.bounceSteps = 64; marchLimits.bounceRange = 60.f;
    marchLimits.mirrorSteps = 128; marchLimits.mirrorRange = 300.f;
    marchLimits.shadowSteps = 160; marchLimits.shadowRange = 400.f;
    // sun shadows from camera hits: 20 m marched, the sun shadow maps beyond (with the far map:
    // sunrise 14.8 -> 11.2 ms, 0.4-1 ms elsewhere; FINDINGS.md "Distant sun shadows")
    marchLimits.mapNear = 20.f;
    marchLimits.offset = 0.01f;
  }
  if (const char *e = getenv("PVC_STEPS")) marchLimits.primarySteps = atoi(e);  // experiments
  if (const char *e = getenv("PVC_BOUNCE_RANGE")) marchLimits.bounceRange = atof(e);
  if (const char *e = getenv("PVC_BOUNCE_STEPS")) marchLimits.bounceSteps = atoi(e);
  if (const char *e = getenv("PVC_PRIMARY_RANGE")) marchLimits.primaryRange = atof(e);
  if (const char *e = getenv("PVC_SHADOW_RANGE")) marchLimits.shadowRange = atof(e);
  if (const char *e = getenv("PVC_SHADOW_STEPS")) marchLimits.shadowSteps = atoi(e);
  if (const char *e = getenv("PVC_MAP_NEAR")) marchLimits.mapNear = atof(e);
  // Path tracer + denoiser run at the internal resolution; with a render scale
  // below 1 the upscaler reconstructs the window resolution (U toggles).
  // PVC_RENDER_SCALE=0.5..1; default: 0.67 for windows above ~1.3 Mpixels.
  // The settings screen's choice (saves/settings.txt) wins over the default; PVC_RENDER_SCALE over both.
  // Test runs (PVC_DUMP) read no settings file unless PVC_SETTINGS names one, so images don't depend on it.
  const float savedScale = settings.renderScale;
  float renderScaleSetting = getenv("PVC_RENDER_SCALE") ? std::fmin(std::fmax(atof(getenv("PVC_RENDER_SCALE")), 0.4f), 1.f)
                           : savedScale > 0.f ? std::fmin(std::fmax(savedScale, 0.4f), 1.f)
                                              : (W * H > 1300000 ? 0.67f : 1.f);
  bool upscaleOn = renderScaleSetting < 0.999f;
  int RW = W, RH = H;
  std::unique_ptr<WavefrontPT> wf;
  std::unique_ptr<Denoiser> denoiser;
  std::unique_ptr<Upscaler> upscaler;
  // bloom + auto exposure + grading (X toggles; PVC_POST=0 starts with it off)
  std::unique_ptr<PostFX> post;
  bool postOn = !(getenv("PVC_POST") && atoi(getenv("PVC_POST")) == 0);
  const bool autoExpo = !(getenv("PVC_AUTOEXPO") && atoi(getenv("PVC_AUTOEXPO")) == 0);
  auto buildRenderTargets = [&]() {  // (re)create everything sized by the internal resolution
    q.wait();
    bool useRT = wf ? wf->useEmbree : false;
    float sc = upscaleOn ? (renderScaleSetting < 0.999f ? renderScaleSetting : 0.67f) : 1.f;
    RW = std::max(64, int(W * sc + 0.5f)); RH = std::max(64, int(H * sc + 0.5f));
    if (!upscaleOn) { RW = W; RH = H; }
    wf = std::make_unique<WavefrontPT>(q, RW, RH);
    denoiser = std::make_unique<Denoiser>(q, RW, RH);
    denoiser->motion = !(getenv("PVC_MOTION") && atoi(getenv("PVC_MOTION")) == 0);
    denoiser->showHist = getenv("PVC_SHOWHIST") != nullptr;
    denoiser->rawOut = getenv("PVC_RAWOUT") != nullptr;
    upscaler = upscaleOn ? std::make_unique<Upscaler>(q, W, H, RW, RH) : nullptr;
    if (upscaler && getenv("PVC_VCLIP")) upscaler->vclip = float(atof(getenv("PVC_VCLIP")));
    post = std::make_unique<PostFX>(q, W, H);
    wf->useEmbree = useRT;
    wf->grassUp = !(getenv("PVC_GRASSUP") && atoi(getenv("PVC_GRASSUP")) == 0);
    wf->restir = getenv("PVC_RESTIR") && atoi(getenv("PVC_RESTIR")) != 0;
    if (getenv("PVC_RESTIR_M")) wf->restirMaxM = std::max(1, atoi(getenv("PVC_RESTIR_M")));
    wf->restirDebug = getenv("PVC_RESTIR_DEBUG") != nullptr;
    wf->limits = marchLimits;
    // light probes (probes.hpp): diffuse bounce light from a probe grid, on by default in the open world.
    // PVC_GI=off traces every bounce; probe1 takes the probes' light only from the second hit on.
    {
      const char *g = getenv("PVC_GI");
      const bool off = g && (!strcmp(g, "off") || !strcmp(g, "0"));
      if (g && !strncmp(g, "probe", 5)) wf->enableProbes(g[5] == '1' ? 1 : 0);
      else if (openWorld && !off) wf->enableProbes(0);
    }
    printf("Render resolution %dx%d -> window %dx%d%s\n", RW, RH, W, H, upscaleOn ? " (temporal upscaling)" : "");
  };
  buildRenderTargets();
#ifdef PVC_HAVE_EMBREE
  // Hardware-RT backend for the wavefront path tracer. PVC_MESH_BACKEND=bvh
  // starts on our own BVH instead; B switches at runtime.
  std::unique_ptr<EmbreeScene> embree;
  if (haveMesh) {
    try {
      auto tb = std::chrono::steady_clock::now();
      embree = std::make_unique<EmbreeScene>(q, meshTrisOriginal, meshView.mats, materials.mats);
      float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - tb).count();
      printf("Embree: hardware-RT scene built in %.1f ms\n", ms);
      wf->setEmbree(embree->view());
      const char *be = getenv("PVC_MESH_BACKEND");
      wf->useEmbree = !(be && !strcmp(be, "bvh"));
    } catch (std::exception &ex) {
      fprintf(stderr, "Embree unavailable: %s (using own BVH)\n", ex.what());
    }
  }
#endif
  // villagers' portraits for the book (portrait.hpp), taken while you talk; PVC_PORTRAITS=0: initials only
  std::unique_ptr<PortraitStudio> studio;
  if (openWorld && !(getenv("PVC_PORTRAITS") && atoi(getenv("PVC_PORTRAITS")) == 0)) {
    studio = std::make_unique<PortraitStudio>(q);
    studio->tracer().limits = marchLimits;
#ifdef PVC_HAVE_EMBREE
    if (embree) { studio->tracer().setEmbree(embree->view()); studio->tracer().useEmbree = wf->useEmbree; }
#endif
  }
  const float *lastAutoExpo = nullptr;  // (the auto exposure factor on the GPU, from the post pass)
  int portraitWait = 0, portraitWho = -1;
  fflush(stdout);
  XImage *img[NH];
  for (int i = 0; i < NH; ++i)
    img[i] = XCreateImage(dpy, DefaultVisual(dpy, scr), DefaultDepth(dpy, scr), ZPixmap, 0,
                          (char *)host[i], W, H, 32, 0);
  // Vulkan: presented from a separate thread (vkQueuePresentKHR blocks ~11 ms here).
  // XPutImage fallback: shown inline on the main thread (Xlib event handling lives there).
  auto display = std::make_unique<DisplayThread>(
      [&](int i) {
        if (vk) { vk->present(i); vk->waitBufferFree(i); return; }
        XPutImage(dpy, win, gc, img[i], 0, 0, 0, 0, W, H);
        XFlush(dpy);
      },
      vk != nullptr);

  // optional start mode from env: PVC_MODE=pt, PVC_SPP=n, PVC_PAUSE=1 (handy for benchmarks)
  // PVC_MODE=rm (raymarch), pt (wavefront path tracer), ptmega (single-kernel path tracer)
  const char *modeEnv = getenv("PVC_MODE");
  bool pathTrace = modeEnv && (!strcmp(modeEnv, "pt") || !strcmp(modeEnv, "ptmega"));
  bool wavefront = !(modeEnv && !strcmp(modeEnv, "ptmega"));
  auto meshBackendName = [&]() -> const char * {
    if (!wavefront) return "megakernel";
#ifdef PVC_HAVE_EMBREE
    if (wf->useEmbree && embree) return "wavefront+RT";
#endif
    return "wavefront+BVH";
  };

  int spp = getenv("PVC_SPP") ? atoi(getenv("PVC_SPP")) : 1;
  bool animPaused = getenv("PVC_PAUSE") && atoi(getenv("PVC_PAUSE")) != 0;  // (PVC_PAUSE=0: not paused)
  // PVC_EXPR=e,g,t (test views): everyone's expression (kExpr), gesture (kGest) and its time (s)
  float exprTest[3] = {-1.f, 0.f, 0.f};
  if (const char *e = getenv("PVC_EXPR")) sscanf(e, "%f,%f,%f", &exprTest[0], &exprTest[1], &exprTest[2]);
  // SVGF-style denoiser for the wavefront path tracer: on by default, N toggles, PVC_DENOISE=0 starts off
  bool denoise = !(getenv("PVC_DENOISE") && !atoi(getenv("PVC_DENOISE")));
  bool denoiseReset = true;
  Camera denoiseCam{};
  // Game: on by default (PVC_GAME=0: free-flying camera, for benchmarks)
  const bool game = !(getenv("PVC_GAME") && !atoi(getenv("PVC_GAME")));
  GameState *gameDev = malloc_device<GameState>(1, gameQ);
  GameState *gameHost = malloc_host<GameState>(1, gameQ);
  // The game step for frame k+1 is queued in the middle of frame k, after its path tracing and
  // before its denoise, upscale, post and HUD, so the step's result is back while those run and
  // the CPU readies frame k+1 meanwhile (one compute engine: a step queued after the whole frame
  // waited for all of it, and the GPU idled while the CPU caught up). Its result lands in
  // gameNext; anything that rewrites the game state (load, restart) drops a pending step.
  GameState *gameNext = malloc_host<GameState>(1, gameQ);
  event tickEv; bool tickPending = false;
  static const bool tickEarly = !(getenv("PVC_TICK_EARLY") && atoi(getenv("PVC_TICK_EARLY")) == 0);  // 0: the old order (A/B)
  auto dropTick = [&]() { if (tickPending) { tickEv.wait(); tickPending = false; } };
  const V3 spawn = openWorld ? V3{0.f, terrain->heightAt(0.f, 0.f) + 0.1f, 0.f} : V3{0.f, -1.f, -10.5f};
  GameState gameStart{spawn, {0, 0, 0}, 1, 0, 0, 0.f};
  gameStart.camPos = spawn; gameStart.alive = (1u << kOrbs) - 1;
  gameQ.memcpy(gameDev, &gameStart, sizeof(GameState)).wait();
  *gameHost = gameStart;
  orbAliveHost = &gameHost->alive;
  bool fly = false, jumpPressed = false, restart = false, shiftDown = false, talkPressed = false;
  bool mendKey = false;  // M at the workbench: mend worn-out tools
  int giveKey = -1;  // 1-9 pressed: give that slot of the bag to the villager you're talking to (0-8)
  // the villages' cooking fires ("fire" lines): E beside one opens the recipes, 1-5 cooks one. The first is
  // the home village's (fireP): lantern night's lanterns, the feast's tables and the woodpile are there
  bool fireOn = false, nearFire = false, cookOpen = false; V3 fireP{};
  bool brewPage = false;   // the cook menu's other page: brews and charms (0 turns it)
  bool charmOpen = false;  // C: the charms in your bag, to use
  int brewPg = 0, charmPg = 0, cookPg = 0;  // the brew, charm and cook menus' pages (8 to a page; 9 turns)
  int charmPick = -1;           // the charm chosen (a brew's number), to use this frame
  bool spellOpen = false;  // M: your spells
  float lightT = 0.f; V3 lightAt{};  // the light spell's orb: seconds left, where it hangs
  float sparkT = 0.f; V3 sparkAt{};  // the sparks spell: seconds left, where they rise from
  float floatT = 0.f;                // the float spell: seconds left
  // The body swap spell: the villager wearing your looks (you theirs) until dawn after swapDay, else -1.
  // Neither look is saved: charParams stays yours (the save, the customizer), swapTheirs is what you show.
  int swapNpc = -1, swapDay = -1; CharacterParams swapTheirs{}, swapSet{}, youWear{};  // swapSet: the look last given them; youWear: yours as worn now
  int callWho = -1; float callT = 0.f;
  int ballAt = -1, mirrorAt = -1;  // the crystal ball and the magic mirror: who they showed last (gazeList's order)  // the come hither spell: who's on their way to you, and for how long
  bool warp = false; V3 warpTo{};    // homeward: the player moved there before the next game step
  int spellOn = -1, spellAim = -1, aimTarget = -1;  // a spell on someone: the one you were talking to (M while talking); a spell waiting for its target; the one picked
  std::vector<int> aimList;          // who it could be cast on (1-8), the one you face first
  int spellPg = 0, spellPick = -1;   // the spells menu's page; the spell chosen (its number), to cast this frame
  bool enchPage = false; int enchPg = 0, enchPick = -1;  // the spells menu's 0 page: enchanting (its page; the enchantment chosen, this frame)
  // the spirits (errand.hpp kSpirits): each one's place (found at start; the hearth's is your stove),
  // gone for the night (you ran at it); the one out by you now (spiritK), where it is, within reach of E
  bool spiritOk[kSpirits] = {}; V3 spiritHome[kSpirits] = {}; int spiritGone[kSpirits] = {-99, -99, -99, -99, -99, -99};
  float windT = 0.f;  // the tailwind spell: seconds left
  bool spiritOut = false, nearSpirit = false, spiritShown = false; int spiritK = -1; V3 spiritPos{};  // (spiritShown: as a person)
  std::vector<V3> fires;
  for (const SceneEntry &e : entries)
    if (e.fire && terrain) fires.push_back({e.pos.x, terrain->heightAt(e.pos.x, e.pos.z), e.pos.z});
  if (!fires.empty()) { fireOn = true; fireP = fires[0]; }
  auto nearFireAt = [&](float x, float z, float r) {
    for (const V3 &f : fires) if (std::hypot(x - f.x, z - f.z) < r) return true;
    return false;
  };
  auto nearestFire = [&](float x, float z, float maxD, V3 &out) {  // the fire nearest (x, z) within maxD
    float bd = maxD; bool ok = false;
    for (const V3 &f : fires) { const float d = std::hypot(x - f.x, z - f.z); if (d < bd) { bd = d; out = f; ok = true; } }
    return ok;
  };
  // a place of your own (a "home" line): the villagers give it to you once you're friendly
  // with enough of them (errand.hpp). Then it's furnished: a bed (E: sleep till morning, the
  // game saves), a stove (cook as at the fire), a chest (E: open; 1-9 put away, Shift+1-9 take out)
  // a workbench by the side window (E: what it makes; 1-4 make one, errand.hpp kCrafts) and a shelf
  // on the other side wall (E: 1-4 put something you made on show, or take it down; the wreath
  // hangs beside the door outside, wreathP) and a wardrobe on the back wall between the bed and the stove
  // (E: your clothes, errand.hpp Garment: wear, dye, sew; the customizer's CLOTHES tab, wardrobeOpen).
  enum { kFurnBed = 0, kFurnStove = 1, kFurnChest = 2, kFurnBench = 3, kFurnShelf = 4, kFurnWardrobe = 5, kFurnN = 6 };
  struct Furniture { V3 p; float yaw; int shape; float reach; };
  Furniture furn[kFurnN];
  // the villagers' work, to be seen (scene.hpp shapes 17-19), placed with the jobs below:
  // crop beds beside the farmer's furrow that ripen over kGrowDays and are harvested (and sown
  // again) by the farmer's next spell of work there; a woodpile by the fire that each spell of
  // the woodcutter's adds to and the fire uses (overnight and for each dish); a rack the fisher
  // hangs the day's catch on, a fish a spell, empty again the next day. Saved (`work` lines).
  struct WorkThing { V3 p; float yaw; int shape; float amt; int who; float sown; };
  std::vector<WorkThing> workThings;
  // the seasons' work (errand.hpp jobPose, jobDoing): each worker's own spots, kept, since the
  // season sends some elsewhere (the farmer to the woodpile in winter; applySeason below), and
  // the keepers' heaps (scene.hpp shape 33), one ahead of each of their spots: swept-up leaves in
  // autumn, shoveled snow in winter, growing with each spell there, gone when the season turns
  struct JobPlace { V3 sp[4], fc[4]; int n = 0; };
  std::vector<JobPlace> jobPlace;
  std::vector<V3> memSite, memDir;  // each village's remembrance stones: where the row starts (y -1e9: nowhere), and along it
  std::vector<WorkThing> piles;
  int workSeason = -1;
  // what each villager's story leaves (errand.hpp kStory, scene.hpp shapes 23-26, 35-40), placed with the
  // jobs and drawn once the story is done: the fisher's boat on the water off their spot, the
  // farmer's scarecrow past the crop beds, the keeper's bench by the fire, flowers by the door,
  // the woodcutter's signpost; their second stories' jetty, beehive, well, bird table and carved bear.
  struct StoryThing { V3 p; float yaw; int shape; int who; float keepOut; bool avoided; float amt = 0.f; bool second = false; bool decked = false;
                     V3 board{}; bool boardOk = false, boatSet = false;  // (the boat: where it's got into from ashore; crowd told it's there;
                     std::vector<std::vector<V3>> routes; };             //  ways out to open water, lake.hpp)
  Decks decksUp{};  // the jetties' decks walked on (game.hpp; gWorld.decks): added as each jetty is built
  std::vector<StoryThing> storyThings;
  std::vector<StoryThing> feastThings;  // the harvest feast's tables by the fire (scene.hpp shape 27), out on its day
  std::vector<std::vector<StoryThing>> stallThings;  // market stalls round each village's green (scene.hpp shape 45; who: today's keeper, amt: the goods' look)
  std::vector<StoryThing> gardenBeds;   // your garden (errand.hpp GardenBed; scene.hpp shape 28), in front of your house
  int nearBed = -1;                     // the garden bed in reach (-1: none)
  // fishing (errand.hpp kCastTime...): off, casting, waiting for a bite, a bite (E now!); where the float is
  enum { kFishOff, kFishCast, kFishWait, kFishBite };
  int fishState = kFishOff, fishCasts = 0;
  float fishT = 0.f, fishWaitT = 0.f, fishYaw = 0.f, fishStrike = 0.f;  // (strike: the rod lifted, after a catch)
  V3 fishAt{0, 0, 0}; bool fishIce = false, fishJetty = false;
  bool fishCan = false; V3 fishSpot{0, 0, 0}; bool fishSpotIce = false;  // facing water now: where a cast would land
  // lending a worker a hand (talk choice 6 while they're at work, errand.hpp lendOffer): kLendTime of their
  // work beside them (you're drawn at lendAt in their pose, lendAmt blends it in); a move key stops it
  int lendWho = -1, lendPose = 0; float lendT = 0.f, lendYaw = 0.f, lendAmt = 0.f; V3 lendAt{0, 0, 0};
  // deadwood (forage.hpp, kind kItemFirewood): E beside a fallen branch, with the woodcutter's axe, splits it
  // for kChopTime (you're drawn beside it, lendAt / lendYaw, in the kWorkSplit pose), then a bundle of firewood
  constexpr float kChopTime = 6.f;
  int nearWood = -1, chopSpot = -1; float chopT = 0.f;
  constexpr int kSiteSpot = 1 << 20;  // chopSpot while you lend a hand at the village project (the bridge)
  bool nearSite = false;              // by the bridge's building site: E brings it what it wants, or lends a hand
  // The tinker's water mill (errand.hpp kMill): on the lake shore by the first village, found at the start. o: the
  // item's origin, at the water level on the shore line; n: out over the water (its local +z); side: its local +x
  // (the wheel's side); site: the notice board on the land behind it, where you bring what it wants.
  struct Mill { bool on = false; V3 o{}, n{}, side{}, site{}, work{}, face{}; float yaw = 0.f, siteYaw = 0.f; bool workOk = false; };
  Mill mill;
  bool nearMill = false;              // by the mill's site: E brings it what it wants
  bool nearMillDoor = false;          // by the finished mill's door: E takes the day's flour
  bool nearShopGive = false;          // at the tinker's workshop with the path lamps or the forge asked for: E brings what they want
  bool nearForge = false;             // at the forge: E forges an iron tool
  bool nearPump = false;              // at the village pump: E waters your garden
  // The tinker's workshop (scene.hpp shape 66): an open-fronted timber shop beside their house, its front
  // (local +z) the way the house's door faces; up the morning after the mill's done (Village::shopDay). By
  // day the tinker hammers at its bench (kWorkHammer, at `work`, facing `face`).
  struct Shop { bool on = false; int house = -1, who = -1; V3 c{}, ax{}, az{}, work{}, face{}; float yaw = 0.f;
                bool forgeOk = false; V3 forge{}; };  // (the forge's spot: beside the workshop, away from the house; scene.hpp shape 67)
  struct Pump { bool on = false; V3 p{}; float yaw = 0.f; V3 fwd{}; };  // the village pump's spot on the first green (scene.hpp shape 68; trough to +z)
  Pump pump;
  bool pumpCrowdOn = false;  // (what the crowd's been told: Crowd::setPump)
  Shop shop;
  // The lab (scene.hpp shape 71; errand.hpp kLabStaff): white walls and glass on clear level ground out past the first
  // village, its doorway toward that green. ax, az: its local +x and +z (the doorway's way); work, face: where each of
  // its staff stands by day and what they face (the console, the left tank, the right tank).
  struct Lab { bool on = false; V3 c{}, ax{}, az{}, door{}; float yaw = 0.f; V3 work[kLabStaff] = {}, face[kLabStaff] = {}; };
  Lab lab;
  constexpr float kGrowDays = 2.5f, kPileMax = 15.f, kRackMax = 6.f;
  int workDay = 0;
  int homeIdx = -1, nearFurn = -1;
  bool chestOpen = false, craftOpen = false, shelfOpen = false, wardrobeOpen = false;
  bool craftYard = false;  // the workbench's page for the yard (0 turns to it and back)
  bool craftTinker = false;  // its inventions page (0 after the yard's, once the tinker has taught you)
  constexpr float kScopeTime = 14.f;  // (s at the eyepiece)
  float scopeT = 0.f; V3 scopeAt{}; float scopeYaw = 0.f, scopeYaw0 = 0.f, scopePitch0 = 0.f; int scopeLine = 0;  // looking through the telescope: the view, and yours to go back to
  float musicT = 0.f;      // the music box playing (seconds left)
  int wardSlot = kWearTop;  // the slot the wardrobe's DYE and SEW work on
  V3 wreathP{}; float wreathYaw = 0.f;
  V3 porch{};  // where a friend calling on you waits
  // furniture you make at the workbench (errand.hpp HomePiece, kPieceRecipe; scene.hpp shapes 30-32):
  // made into your arms, carried in front of you (turned to face you, in eighths of a turn from the
  // walls), E puts it down where it fits inside: within the walls, clear of the furniture, the other
  // pieces and the doorway (a rug only clear of other rugs: it goes under things). E beside a piece
  // picks it up again. The house's frame: x along the door wall (homeSide), z out (homeOut).
  V3 homeC{}, homeSide{}, homeOut{}, homeDoor{}; float homeW = 0.f, homeD = 0.f, homeYaw = 0.f, homeDoorX = 0.f;
  // the home's rooms, inside their walls (the home frame): the house's (its middle room, if it has inner walls), its
  // wing if it has one (homeWingRoom), the bedroom and the workroom. ex0/ex1: how far it reaches on -x/+x into an
  // inner wall, to its middle (where it's in a room at all: the doorways)
  struct HomeRoom { float x, z, hw, hd, ex0 = 0.f, ex1 = 0.f; };
  std::vector<HomeRoom> homeRooms;
  int homeWingRoom = -1;
  auto roomAt = [&](float x, float z, float m = 0.f) {  // which room (x, z) is in, m beyond (or, < 0, within) its walls; -1 none
    for (int r = 0; r < int(homeRooms.size()); ++r) {
      const HomeRoom &R = homeRooms[size_t(r)];
      const float dx = x - R.x;
      if (dx > -R.hw - R.ex0 - m && dx < R.hw + R.ex1 + m && std::fabs(z - R.z) < R.hd + m) return r;
    }
    return -1;
  };
  auto inHomeWorld = [&](V3 p, float m = 0.f) { return roomAt(dot(p - homeC, homeSide), dot(p - homeC, homeOut), m) >= 0; };
  struct Rect { float x, z, yaw, hx, hz; };  // a footprint in the house's frame (yaw from the house's)
  std::vector<Rect> homeFixed;               // the furniture that came with it, and the doorway
  std::vector<float> gateSwing;              // per piece: a gate's swing open (0-1), while you or a villager is at it
  int nearPiece = -1;                        // a piece of yours in reach (to pick up)
  bool carryOk = false, carryIn = false;     // the carried one fits where it is; it's inside the house
  int carryWhy = 0;                          // a yard piece: why it doesn't fit (yardFits)
  float carryY = 0.f;
  // sitting on a chair of yours: E beside it (Q picks a chair up); moving, or E with nobody in reach,
  // stands you up. You're drawn on the seat (sliding onto it, like a guest); your feet stay where you were.
  // A meal: sitting at the table your guest sits at, 1-5 puts a dish of yours on it; it's eaten while
  // you both sit there (kMealSecs), then the guest thanks you (kFriendMeal), and it's cleared when they go.
  int sitPiece = -1; V3 sitAt{}; float sitYaw = 0.f;
  bool pickPressed = false, seatFirst = false, mealOpen = false;
  int nearSeat = -1;
  int guestWho = -1, guestChair = -1;  // a friend sitting a while (the guest block)
  int mealDish = -1, mealTable = -1, mealChair = -1, mealDay = -1; float mealEaten = 0.f; bool mealDone = false;
  constexpr float kMealSecs = 40.f;
  // a walk with a close friend (talk choice 6, at CLOSE FRIEND): they come along (npc.hpp
  // setCompanion) till you send them home, go into your house, or it's getting dark (19:30);
  // now and then a word about where you are, and sometimes something they found for you
  int walkWho = -1; float walkT = 0.f, walkSayT = 0.f, walkFindT = 0.f; uint32_t walkPois = 0; uint64_t walkMet = 0; int walkLine = 0;
  bool walkHands = false;      // the walk is hand in hand (your sweetheart: HOLD HANDS), close beside you, till 11 pm
  float nightT = -1.f; int nightWho = -1, nightKind = 0; bool nightDone = false;  // (nightKind 1: a supper or a party at theirs, an evening's fade)
  int supperToldDay = -1;  // SPEND THE NIGHT: the fade to black (s), then morning
  int walkEnd = 0;             // 1: sent home (talk choice 6), said already
  // a date or outing (errand.hpp kDate*): the place menu, then going (1: they walk with you to dateSpot),
  // a moment's choice (2), their reaction to it (3); dateScore sums the moments
  int dateWho = -1, datePlace = 0, dateStage = 0, dateK = 0, dateScore = 0; bool dateMenu = false; V3 dateSpot{}; float dateT = 0.f;
  int countAct = -1, countPick = -1;  // a clone: its sample chosen, now how many (1-4; -1 not asking)
  bool labMenu = false, labKeysPending = false;  // the lab's baby care: its choices (1-5 change one; E done)
  int topicAct = -1;  // a compliment or a tease chosen: on what? (1-4, kTopic; -1 not asking)
  std::vector<int> walkedDay;  // per villager: the day of your last walk together
  // your home's layout from its walls: the furniture that came with it, the wreath, the porch, its frame (again when
  // the home designer rebuilds it)
  auto layoutHome = [&]() {
    if (homeIdx < 0 || !terrain) return;
    const HousePlaced &hp = world.houses[size_t(homeIdx)];
    homeFixed.clear();
    const V3 side{hp.out.z, 0.f, -hp.out.x};
    const float W = hp.info.w * 0.5f - kHouseWall, D = hp.info.d * 0.5f - kHouseWall;  // inside the walls
    auto at = [&](float lx, float lz) { return hp.center + side * lx + hp.out * lz; };  // house-local x (along the door wall), z (out)
    furn[kFurnBed] = {at(-W + 1.f, -D + 0.5f), hp.yaw, 14, 1.8f};                       // along the back wall: the bed in one corner,
    furn[kFurnChest] = {at(W - 0.5f, -D + 0.32f), hp.yaw, 15, 1.5f};                    // the chest in the other,
    const HouseInfo &hin = hp.info;
    if (hin.upper) {  // an upper floor: the stove between the stairs and the chest (or the workroom's wall); upstairs the bed in the
                      // back corner away from the stairs, the wardrobe beside it, the shelf on that side wall toward the front
      const float L = hin.stairX1 + 0.3f, R = hin.workroom ? hin.midX1 : W - 1.f;
      furn[kFurnStove] = {at(0.5f * (L + R), -D + 0.35f), hp.yaw, 16, 1.5f};
      const V3 up{0.f, hin.upY, 0.f};
      furn[kFurnBed] = {at(W - 1.f, -D + 0.5f) + up, hp.yaw, 14, 1.8f};
      furn[kFurnWardrobe] = {at(W - 2.56f, -D + 0.3f) + up, hp.yaw, 47, 1.4f};
    } else if (!hin.bedroom && !hin.workroom) {
      furn[kFurnStove] = {at(0.5f * ((-W + 2.f) + (W - 1.f)), -D + 0.35f), hp.yaw, 16, 1.5f};  // the stove between them
      furn[kFurnWardrobe] = {at(0.5f * ((-W + 1.96f) + (0.5f * ((-W + 2.f) + (W - 1.f)) - 0.33f)), -D + 0.3f), hp.yaw, 47, 1.4f};  // the wardrobe between the bed and the stove
    } else {  // inner walls: the stove in the middle room; the wardrobe against the bedroom's wall, inside it (else beside the stove)
      const float L = hin.bedroom ? hin.midX0 : -W + 2.f, R = hin.workroom ? hin.midX1 : W - 1.f, sx = 0.5f * (L + R);
      furn[kFurnStove] = {at(sx, -D + 0.35f), hp.yaw, 16, 1.5f};
      if (hin.bedroom) furn[kFurnWardrobe] = {at(hin.bedWallX - 0.5f * kInnerWall - 0.31f, -D + 1.6f), std::atan2(-side.x, -side.z), 47, 1.4f};
      else furn[kFurnWardrobe] = {at(0.5f * ((-W + 1.96f) + (sx - 0.33f)), -D + 0.3f), hp.yaw, 47, 1.4f};
    }
    // (a wing's doorway in that wall: the shelf or the workbench along it in front of the doorway)
    const float wingDoor = hp.info.wing ? hp.info.wingDoorZ + 0.45f + 0.1f : -1e9f;
    const float shelfZ = hp.info.wing == -1 ? std::max(1.15f, wingDoor + 0.45f) : world.homeDesign.winSide == 2 ? 0.f : 1.15f;
    furn[kFurnShelf] = {at(-W + 0.15f, std::min(shelfZ, D - 0.75f)), std::atan2(side.x, side.z), 21, 1.4f};             // the shelf on the other side wall (towards the door, clear of its window), facing in
    if (hin.upper) furn[kFurnShelf] = {at(W - 0.15f, D - 0.75f) + V3{0.f, hin.upY, 0.f}, std::atan2(-side.x, -side.z), 21, 1.4f};
    float wx;  // the wreath: beside the door at eye height (else over the doorway), outside
    wreathP = houseWreathX(hp.info, wx) ? at(wx, hp.info.d * 0.5f + 0.06f) + V3{0.f, 1.3f, 0.f} : hp.door + hp.out * 0.06f + V3{0.f, 2.15f, 0.f};
    wreathYaw = hp.yaw;
    furn[kFurnBench] = {at(W - 0.34f, hp.info.wing == 1 ? std::min(std::max(0.5f, wingDoor + 0.68f), D - 0.75f) : 0.5f), std::atan2(-side.x, -side.z), 20, 1.3f};         // the workbench by the side window (towards the door, clear of the chest), facing in
    if (getenv("PVC_LIST_OBJ"))
      for (int k = 0; k < kFurnN; ++k) printf("furniture %d (shape %d) at %.2f %.2f %.2f yaw %.2f\n", k, furn[k].shape, furn[k].p.x, furn[k].p.y, furn[k].p.z, furn[k].yaw);
    if (getenv("PVC_LIST_OBJ")) printf("wreath at %.2f %.2f %.2f, door out %.2f %.2f, house middle %.2f %.2f, side %.2f %.2f\n", wreathP.x, wreathP.y, wreathP.z, hp.out.x, hp.out.z,
                                       hp.center.x, hp.center.z, side.x, side.z);
    porch = hp.door + hp.out * (1.8f + (hp.info.porch ? hp.info.porchD : 0.f));
    porch.y = terrain->heightAt(porch.x, porch.z);
    homeC = hp.center; homeSide = side; homeOut = hp.out; homeDoor = hp.door; homeW = W; homeD = D; homeYaw = hp.yaw;
    const float hk = 0.5f * kInnerWall;
    homeRooms.assign(1, HomeRoom{0.5f * (hin.midX0 + hin.midX1), 0.f, 0.5f * (hin.midX1 - hin.midX0), D, hin.bedroom ? hk : 0.f, hin.workroom ? hk : 0.f});
    homeWingRoom = -1;
    if (hp.info.wing) {
      const float ww = hp.info.wingW - kHouseWall, wd = hp.info.wingD - 2.f * kHouseWall;
      homeWingRoom = int(homeRooms.size());
      homeRooms.push_back({float(hp.info.wing) * (hp.info.w * 0.5f + 0.5f * ww), -hp.info.d * 0.5f + kHouseWall + 0.5f * wd, 0.5f * ww, 0.5f * wd});
    }
    if (hin.bedroom) { const float x0 = -W, x1 = hin.bedWallX - hk; homeRooms.push_back({0.5f * (x0 + x1), 0.f, 0.5f * (x1 - x0), D, 0.f, hk}); }
    if (hin.workroom) { const float x0 = hin.workWallX + hk, x1 = W; homeRooms.push_back({0.5f * (x0 + x1), 0.f, 0.5f * (x1 - x0), D, hk, 0.f}); }
    homeDoorX = dot(hp.door - hp.center, side);
    auto fixed = [&](const Furniture &f, float hx, float hz) {
      homeFixed.push_back({dot(f.p - hp.center, side), dot(f.p - hp.center, hp.out), std::remainder(f.yaw - hp.yaw, 6.2831853f), hx, hz});
    };
    if (!hin.upper) fixed(furn[kFurnBed], 0.96f, 0.48f);
    fixed(furn[kFurnChest], 0.47f, 0.29f);
    fixed(furn[kFurnStove], 0.33f, 0.3f); fixed(furn[kFurnBench], 0.68f, 0.34f);
    if (!hin.upper) fixed(furn[kFurnWardrobe], 0.5f, 0.31f);
    else homeFixed.push_back({0.5f * (hin.stairX0 + hin.stairX1), 0.5f * (hin.stairEdgeZ + hin.stairRampZ), 0.f,  // the stairs, and the way onto them
                              0.5f * (hin.stairX1 - hin.stairX0) + 0.05f, 0.5f * (hin.stairRampZ - hin.stairEdgeZ) + 0.4f});
    if (hp.info.wing) homeFixed.push_back({float(hp.info.wing) * (W - 0.45f), hp.info.wingDoorZ, 0.f, 0.45f, 0.55f});  // and the way into the wing
    if (hin.bedroom) homeFixed.push_back({hin.bedWallX, hin.bedDoorZ, 0.f, 0.55f, 0.5f});    // and through the inner walls
    if (hin.workroom) homeFixed.push_back({hin.workWallX, hin.workDoorZ, 0.f, 0.55f, 0.5f});
    homeFixed.push_back({homeDoorX, D - 0.5f, 0.f, 0.6f, 0.5f});  // keep the doorway clear (last: guestSeat skips it)
    if (getenv("PVC_LIST_OBJ")) printf("home frame: center %.2f %.2f %.2f, inside %.2f x %.2f, door at x %.2f\n", homeC.x, homeC.y, homeC.z, 2.f * W, 2.f * D, homeDoorX);
  };
  for (int h = 0; h < int(world.houses.size()); ++h)
    if (world.houses[size_t(h)].home && homeIdx < 0 && terrain) homeIdx = h;
  layoutHome();
  // the villagers' houses, furnished (seen through the windows and the door): a bed and a stove along the back
  // wall, a table and a chair under the front window, on the side away from the door (the open door swings
  // in on its other side). Drawn as items, the nearest few houses only (main.cpp uploadItems).
  struct HouseFurn { V3 c; Furniture f[5]; int h; HomeSeat seat[2]; };
  std::vector<HouseFurn> houseFurn;
  auto furnishHouse = [&](const HousePlaced &hp) {
    const V3 side{hp.out.z, 0.f, -hp.out.x};
    const float W = hp.info.w * 0.5f - kHouseWall, D = hp.info.d * 0.5f - kHouseWall, s = hp.info.doorX >= 0.f ? -1.f : 1.f;
    auto at = [&](float lx, float lz) { return hp.center + side * lx + hp.out * lz; };
    HouseFurn hf; hf.c = hp.center; hf.h = int(&hp - world.houses.data());
    const float tx = s * (W - 0.75f), tz = D - 0.62f, endYaw = hp.yaw + s * 1.5707963f;
    hf.f[0] = {at(s * (W - 1.f), -D + 0.5f), hp.yaw, 14, 0.f};                  // the bed in the back corner on the table's side,
    hf.f[1] = {at(-s * (W - 0.45f), -D + 0.35f), hp.yaw, 16, 0.f};              // the stove in the other
    hf.f[2] = {at(tx, tz), hp.yaw, 31, 0.f};                                    // the table under the front window,
    hf.f[3] = {at(tx, tz - 0.68f), hp.yaw, 30, 0.f};                            // a chair facing it from the room
    hf.f[4] = {at(tx - s * 0.88f, tz), endYaw, 30, 0.f};                        // and one at its end (the residents sit there in the evening)
    hf.seat[0] = {at(tx, tz - 1.3f), hf.f[3].p, hp.yaw, 0.49f};                 // (sat on from behind the chair)
    hf.seat[1] = {at(tx - s * 1.5f, tz), hf.f[4].p, endYaw, 0.49f};
    return hf;
  };
  for (const HousePlaced &hp : world.houses)
    if (!hp.home && !hp.plot && terrain) houseFurn.push_back(furnishHouse(hp));  // (the plot's once it's built: applyPlot)
  // the village project (errand.hpp kProj): a bridge across the lake's narrows (a `bridge` line: its ends,
  // on land either side). Laid out from the terrain: a flat deck kBridgeAbove the water, from where the
  // bank reaches its height on one side to the other, in 8 m sections (scene.hpp shape 48, centered on
  // the crossing); the building site (shape 49: a notice board, the timber) beside the near end, where E
  // brings what it wants and, while the work's on, lends a hand. Its deck is walked on once laid, and
  // when it's finished the villagers' road to the next village goes over it (npc.hpp setRoads).
  struct Bridge { bool on = false; V3 a{}, b{}, u{}, mid{}, site{}; float y = 0.f, yaw = 0.f, siteYaw = 0.f, half = 0.f; int n = 0;
                  bool decked = false, roaded = false; V3 work[2], face[2], lend, lendFace; std::vector<V3> from, to; };
  Bridge bridge;
  int bridgeCrew[2] = {-1, -1}; bool bridgeReady = false;  // who works at it (while everything's there: applySeason)
  auto upperS = [](std::string m) { for (char &ch : m) ch = char(std::toupper((unsigned char)ch)); return m; };
  auto projDoneSaid = [&](int st) {  // a stage done: the news
    return st + 1 >= kProjStages ? std::string("THE BRIDGE IS FINISHED - A SHORT WAY TO THE NEXT VILLAGE")
                                 : upperS(kProj[st].name) + (st == 1 ? " IS LAID - YOU CAN WALK OUT ON IT" : " ARE IN AT THE NARROWS");
  };
  constexpr float kBridgeAbove = 0.55f;
  for (const SceneEntry &e : entries) {
    if (!e.bridge || !terrain || bridge.on) continue;
    Bridge &br = bridge;
    const V3 A = e.points[0], B = e.points[1];
    const float L0 = std::hypot(B.x - A.x, B.z - A.z);
    if (L0 < 4.f) continue;
    br.u = V3{(B.x - A.x) / L0, 0.f, (B.z - A.z) / L0};
    const float top = terrain->waterLevel() + kBridgeAbove;
    const V3 m0 = (A + B) * 0.5f;
    auto bank = [&](float dir) {  // from the middle toward one end: where the ground reaches the deck
      float t = 0.f;
      while (t < L0 * 0.5f && terrain->heightAt(m0.x + br.u.x * t * dir, m0.z + br.u.z * t * dir) < top - 0.05f) t += 0.25f;
      return t;
    };
    const float ta = bank(-1.f), tb = bank(1.f), L = ta + tb + 1.f;  // (half a meter onto each bank)
    br.n = std::max(1, int(std::ceil(L / 8.f)));
    br.half = 4.f * float(br.n);
    br.mid = m0 + br.u * (0.5f * (tb - ta));
    br.a = br.mid - br.u * br.half; br.b = br.mid + br.u * br.half;
    br.y = top - 0.404f;  // (the item: the planks' top 0.404 m above it)
    br.yaw = std::atan2(-br.u.z, br.u.x);
    const V3 side{-br.u.z, 0.f, br.u.x};
    const V3 nearEnd = br.mid - br.u * (ta + 0.5f);  // (the bank toward A: the way from the first village)
    br.site = nearEnd - br.u * 3.5f + side * 2.6f;  // (beside the way onto it, on clear ground: one side, else the other, farther back)
    for (int k = 0; k < 16; ++k) {
      static const float kSide[4] = {2.6f, -2.6f, 4.f, -4.f};
      const V3 c = nearEnd - br.u * (3.5f + 1.5f * float(k / 4)) + side * kSide[k & 3];
      if (terrain->clearSpot(c.x, c.z, 1.2f, 0.6f)) { br.site = c; break; }
    }
    br.site.y = terrain->heightAt(br.site.x, br.site.z);
    br.siteYaw = std::atan2(-br.u.x, -br.u.z);  // (the board faces back along the way: local +z = -u)
    const float away = dot(br.site - nearEnd, side) > 0.f ? -1.f : 1.f;  // (the side the site isn't)
    for (int k = 0; k < 2; ++k) {  // where a builder works: on the bank beside the end, facing the posts
      br.work[k] = nearEnd - br.u * (k ? -0.3f : 1.1f) + side * (away * (k ? 2.3f : 1.4f));
      br.work[k].y = terrain->heightAt(br.work[k].x, br.work[k].z);
      br.face[k] = nearEnd + br.u * 1.5f + side * (away * 1.f); br.face[k].y = br.work[k].y;
    }
    br.lend = nearEnd - br.u * 1.f - side * (away * 1.6f); br.lend.y = terrain->heightAt(br.lend.x, br.lend.z);  // (yours: the site's side)
    br.lendFace = nearEnd + br.u * 1.5f - side * away;
    br.from.assign(e.points.begin() + 2, e.points.begin() + 2 + e.bridgeFrom);
    br.to.assign(e.points.begin() + 2 + e.bridgeFrom, e.points.end());
    br.on = true;
    if (getenv("PVC_LIST_OBJ"))
      printf("bridge: %d sections, %.1f m (banks %.1f, %.1f from the middle), deck %.2f, from %.1f %.1f to %.1f %.1f, site %.1f %.1f\n",
             br.n, 2.f * br.half, ta, tb, top, br.a.x, br.a.z, br.b.x, br.b.z, br.site.x, br.site.z);
  }
  auto bridgeDeck = [&]() { return Deck{{bridge.mid.x, bridge.y + 0.404f, bridge.mid.z}, bridge.u.x, bridge.u.z, bridge.half, 1.08f, 0.f}; };
  auto pieceHalf = [](int kind, float &hx, float &hz) {  // (a fence's or gate's to just short of its end posts' middles: they meet end to end)
    static const float kHalf[kPieceKinds][2] = {{0.24f, 0.24f}, {0.58f, 0.38f}, {0.9f, 0.55f}, {0.93f, 0.03f}, {0.62f, 0.03f},
                                                {0.78f, 0.28f}, {0.12f, 0.12f}, {0.46f, 0.19f}, {0.78f, 0.38f}, {0.26f, 0.2f}, {0.34f, 0.34f},
                                                {0.26f, 0.17f}, {0.2f, 0.2f}, {0.62f, 0.98f},  // (the clock, the weathervane, the cart: handles and all)
                                                {0.22f, 0.22f}, {0.42f, 0.24f}};               // (the crystal ball, the magic mirror)
    hx = kHalf[kind][0]; hz = kHalf[kind][1];
  };
  // Do two footprints overlap? (separating axes; a little gap allowed)
  auto rectsOverlap = [](const Rect &a, const Rect &b) {
    const float ca = std::cos(a.yaw), sa = std::sin(a.yaw), cb = std::cos(b.yaw), sb = std::sin(b.yaw);
    const float ax[4][2] = {{ca, -sa}, {sa, ca}, {cb, -sb}, {sb, cb}};  // each one's x and z axes (the item convention)
    const float dx = b.x - a.x, dz = b.z - a.z;
    for (const auto &n : ax) {
      const float ra = a.hx * std::fabs(ax[0][0] * n[0] + ax[0][1] * n[1]) + a.hz * std::fabs(ax[1][0] * n[0] + ax[1][1] * n[1]);
      const float rb = b.hx * std::fabs(ax[2][0] * n[0] + ax[2][1] * n[1]) + b.hz * std::fabs(ax[3][0] * n[0] + ax[3][1] * n[1]);
      if (std::fabs(dx * n[0] + dz * n[1]) >= ra + rb - 0.01f) return false;
    }
    return true;
  };
  // Does piece k fit where it is (inside the walls, clear of the rest)? inside: its middle's in the house
  auto pieceFits = [&](const std::vector<HomePiece> &ps, int k, bool &inside) {
    const HomePiece &pc = ps[size_t(k)];
    Rect r{pc.x, pc.z, pc.yaw, 0.f, 0.f}; pieceHalf(pc.kind, r.hx, r.hz);
    const int room = roomAt(pc.x, pc.z);
    inside = room >= 0;
    if (!inside) return false;
    const float c = std::cos(pc.yaw), s = std::sin(pc.yaw);
    for (int cx = -1; cx <= 1; cx += 2)
      for (int cz = -1; cz <= 1; cz += 2) {  // (all of it in one room: not through the doorway)
        const float x = pc.x + c * r.hx * cx + s * r.hz * cz, z = pc.z - s * r.hx * cx + c * r.hz * cz;
        const HomeRoom &R = homeRooms[size_t(room)];
        if (std::fabs(x - R.x) > R.hw - 0.03f || std::fabs(z - R.z) > R.hd - 0.03f) return false;
      }
    const bool rug = pc.kind == kPieceRug;
    if (!rug)
      for (const Rect &f : homeFixed) if (rectsOverlap(r, f)) return false;
    for (int j = 0; j < int(ps.size()); ++j) {
      if (j == k || !ps[size_t(j)].placed || (ps[size_t(j)].kind == kPieceRug) != rug) continue;
      Rect o{ps[size_t(j)].x, ps[size_t(j)].z, ps[size_t(j)].yaw, 0.f, 0.f}; pieceHalf(ps[size_t(j)].kind, o.hx, o.hz);
      if (rectsOverlap(r, o)) return false;
    }
    return true;
  };
  // The yard (pieceYard kinds): round the house within kYardR of its middle, clear of the house, the way to
  // its door, the garden beds, the other pieces, trees, rocks, props and the water, on ground no steeper
  // than a fence's posts take up (they reach 0.5 m down). 0: it fits; 1 it's not in the yard; 2 something's in the way.
  constexpr float kYardR = 13.f;
  auto yardFits = [&](const std::vector<HomePiece> &ps, int k) {
    const HomePiece &pc = ps[size_t(k)];
    Rect r{pc.x, pc.z, pc.yaw, 0.f, 0.f}; pieceHalf(pc.kind, r.hx, r.hz);
    if (std::hypot(pc.x, pc.z) > kYardR || !terrain) return 1;
    const float ew = homeW + kHouseWall + 0.25f, ed = homeD + kHouseWall + 0.25f;
    if (rectsOverlap(r, Rect{0.f, 0.f, 0.f, ew, ed})) return std::fabs(pc.x) < ew && std::fabs(pc.z) < ed ? 1 : 2;
    const HouseInfo &hinf = world.houses[size_t(homeIdx)].info;
    if (homeWingRoom >= 0) {  // the wing, and the porch
      const HomeRoom &R = homeRooms[size_t(homeWingRoom)];
      const Rect o{R.x, R.z, 0.f, R.hw + kHouseWall + 0.25f, R.hd + kHouseWall + 0.25f};
      if (rectsOverlap(r, o)) return std::fabs(pc.x - o.x) < o.hx && std::fabs(pc.z - o.z) < o.hz ? 1 : 2;
    }
    const float pd = hinf.porch ? hinf.porchD : 0.f;
    if (hinf.porch) {
      const Rect o{0.5f * (hinf.porchX0 + hinf.porchX1), hinf.d * 0.5f + 0.5f * pd, 0.f, 0.5f * (hinf.porchX1 - hinf.porchX0) + 0.25f, 0.5f * pd + 0.25f};
      if (rectsOverlap(r, o)) return 2;
    }
    if (rectsOverlap(r, Rect{homeDoorX, ed + pd + 1.2f, 0.f, 0.75f, 1.2f})) return 2;  // the way to the door
    for (const StoryThing &b : gardenBeds)
      if (rectsOverlap(r, Rect{dot(b.p - homeC, homeSide), dot(b.p - homeC, homeOut), 0.f, 0.75f, 0.45f})) return 2;
    for (int j = 0; j < int(ps.size()); ++j) {
      const HomePiece &o = ps[size_t(j)];
      if (j == k || !o.placed || !pieceYard(o.kind)) continue;
      Rect ro{o.x, o.z, o.yaw, 0.f, 0.f}; pieceHalf(o.kind, ro.hx, ro.hz);
      if (rectsOverlap(r, ro)) return 2;
    }
    const float c = std::cos(pc.yaw), sn = std::sin(pc.yaw), water = terrain->waterLevel();
    float lo = 1e30f, hi = -1e30f;
    for (int a = -1; a <= 1; ++a)  // the ground under it: its corners, the middles of its sides, its middle
      for (int b = -1; b <= 1; ++b) {
        const float lx = pc.x + c * r.hx * a + sn * r.hz * b, lz = pc.z - sn * r.hx * a + c * r.hz * b;
        const V3 w = homeC + homeSide * lx + homeOut * lz;
        const float h = terrain->heightAt(w.x, w.z);
        lo = std::min(lo, h); hi = std::max(hi, h);
        if (h < water + 0.05f || !terrain->trunkClear(w.x, w.z, 0.12f)) return 2;
        for (int q = 0; q < world.state.nProps; ++q) {  // (a fence, a cart, another house; not your own)
          const PropInstance &pr = world.state.props[q];
          if (std::hypot(pr.pos.x - homeC.x, pr.pos.z - homeC.z) < 0.5f) continue;
          if (std::hypot(w.x - pr.pos.x, w.z - pr.pos.z) < pr.radius + 0.1f) return 2;
        }
      }
    return hi - lo > 0.45f ? 2 : 0;
  };
  // A fence or gate being carried: if one of its ends comes within 0.7 m of a placed one's, moved so they meet
  auto yardSnap = [&](std::vector<HomePiece> &ps, int k) {
    HomePiece &pc = ps[size_t(k)];
    if (pc.kind != kPieceFence && pc.kind != kPieceGate) return false;
    auto endOf = [](const HomePiece &p, float sg) {
      const float h = p.kind == kPieceFence ? 0.96f : 0.65f;
      return std::array<float, 2>{p.x + std::cos(p.yaw) * h * sg, p.z - std::sin(p.yaw) * h * sg};
    };
    float best = 0.7f, mx = 0.f, mz = 0.f;
    for (int j = 0; j < int(ps.size()); ++j) {
      const HomePiece &o = ps[size_t(j)];
      if (j == k || !o.placed || (o.kind != kPieceFence && o.kind != kPieceGate)) continue;
      for (float so : {-1.f, 1.f})
        for (float sc : {-1.f, 1.f}) {
          const auto eo = endOf(o, so), ec = endOf(pc, sc);
          const float dd = std::hypot(eo[0] - ec[0], eo[1] - ec[1]);
          if (dd < best) { best = dd; mx = eo[0] - ec[0]; mz = eo[1] - ec[1]; }
        }
    }
    if (best >= 0.7f) return false;
    pc.x += mx; pc.z += mz;
    return true;
  };
  auto pieceWord = [](int kind) { std::string w = kPieceName[kind]; for (char &ch : w) ch = char(std::toupper((unsigned char)ch)); return w; };
  // talking to NPCs (E): who is in the conversation, what they said, for how much longer
  int talkNpc = -1, nearNpc = -1, talkLine = 0; std::string talkText; float talkT = 0.f;
  bool talkBye = false;  // their goodbye is showing (no choices; the talk ends with it)
  int talkNormal = 0;           // the usual topics' counter within this conversation (orb, place, small talk)
  Village village;             // errands, what each villager remembers (errand.hpp); saved with the game
  // Optional: villagers' lines from a 1-bit language model on the CPU (llm.hpp, dialogue.hpp).
  // PVC_LLM=0 turns it off; PVC_LLM_MODEL picks the file. Without it, the hand-written lines.
  std::unique_ptr<DialogueLLM> llm;
  TalkInfo talkInfo{};
  bool giftMode = false;               // talking: "Give a gift..." chosen, 1-9 give from the bag
  float youCarry = 0.f; bool youEased = false;  // carrying: how far along (your slower step near the end), and the lab's eased it
  int bagPage = 0;                     // the bag's page of 9 kinds shown (giving: 0 the next page)
  int swapK = -1;                      // talking at a market stall: swapping for their good k (errand.hpp stallGood), 1-9 from the bag
  bool socialMode = false;             // talking: "Do something..." chosen, 1-8 a social action (errand.hpp kSoc)
  bool zeroKey = false;                // 0 pressed (talking: ask them to your party)
  bool partyPick = false;              // talking: 0 pressed with no party planned - choosing what kind (1-4)
  bool partyNow = false; V3 partyAt{};  // your party: on now (18:00-22:00 that evening), and where (your yard, before the door)
  bool askMode = false;                // talking: "Ask about..." chosen, 1-5 what to ask (errand.hpp kAsk), 6 say something
  // talking: typing your own words (6 under "Ask about..."; the language model answers, dialogue.hpp chatTask)
  bool typing = false, chatSend = false; std::string typeBuf, chatLine; int chatToneNow = kToneNone;
  std::vector<std::pair<std::string, std::string>> chatLog;  // this conversation's typed lines and their answers (the last two go with the next)
  int chatWho = -1;                    // who chatLog is with
  int playerExpr = 0, playerGest = 0; float playerReactT = 0.f;
  float useT = 0.f; bool useKey = false; int pickN = 0;  // I: using what's in your hands (the hammer's pose for useT); picks (gloves: two now and then)  // your face and gesture from one (expr.hpp), for a while
  // in the water: swimming (deep), under (your head below the surface), breath left with goggles (the rig: no limit),
  // out of breath (up you come); the lake bed's spots searched (by a 4 m cell: the day), pearls found today
  bool swimming = false, underwater = false, outOfBreath = false; float breath = 1.f;
  float wetT = 0.f;  // soaked from the lake: seconds till you're dry (villagers notice: Village::reactLine)
  std::unordered_map<int64_t, int> bedSearched; int pearlsToday = 0, pearlDay = -1;
  int socialWho = -1;                  // who it was with (a hug or a pat: you step in close)
  float socialClose = 0.f;             // how far in (0..1, eased)
  std::vector<int> moods;              // each villager's mood (errand.hpp kMood), every half second
  int socialPage = 0;                  // the social menu's page: 0 acts 0-7, 1 the next 8, 2 the deeper talks (9: the next page)
  constexpr int kSocPages = (kSocKinds + kSocPage - 1) / kSocPage;
  bool emoteMode = false;              // Z: the emote menu; 1-8 a gesture, and the villagers about answer it
  int emotePage = 0;                   // (9: its second page)
  int waveWho = -1; float waveT = 0.f; // the last who waved at you (or blew a kiss), a moment to answer with an emote
  bool callBeckon = false;             // the one on their way was beckoned over (an emote), not called by the spell
  // villagers come to you (errand.hpp Village::propose): who's on the way over, and what they have in mind
  int approachWho = -1, proposeAct = -1, proposeWho = -1; float approachT = 0.f, approachCool = 30.f; std::string proposeLine;
  bool proposing = false;              // talking: their suggestion, 1 yes, 2 no thanks
  std::vector<float> proposeAt;        // per villager: when they last came over (game hours since the start)
  // something together that takes a while (catch, a picnic, a song: errand.hpp socialSecs). ready: they're in place.
  struct Together { int act = -1, who = -1, spirit = -1, said = 0, won = -1, extra[3] = {-1, -1, -1}, orig = -1; float t = 0.f, dur = 0.f, wait = 0.f; bool ready = false; V3 from{}, spot{}, rug{}, face{}; float rugYaw = 0.f; };  // (spirit: a spirit's own thing, kSpiritAct; said: how many of its lines so far)
  Together together;
  // the children's games on the green (tag, hide and seek): who's in it, where, how far along (one at a time)
  struct KidGame { int kind = kKidGameNone; V3 c{}; std::vector<int> kids; std::vector<V3> spot; float t = 0.f, step = 0.f, phase = 0.f, cool = 12.f; int it = 0, seekK = 0; };
  KidGame kidGame;
  V3 handW[2]{};                       // your palms in the world, last frame (the ball)
  V3 ballP{}, ballFrom{}; int ballLeg = -1;  // the ball: where, where its flight began, which leg of the throw
  // the villager book (J): your errands (E on one: it's the one you're on, the compass follows it) and
  // the villagers you've met (E: follow them on the compass, `trackNpc`). W/S or the arrows choose.
  bool bookOpen = getenv("PVC_BOOK") && atoi(getenv("PVC_BOOK")), bookPick = false;
  int bookSort = getenv("PVC_BOOKSORT") ? atoi(getenv("PVC_BOOKSORT")) & 3 : 0;  // the book's villagers: by friendship, who needs you, not seen lately, by name (Q)
  int bookSel = getenv("PVC_BOOKSEL") ? atoi(getenv("PVC_BOOKSEL")) : 0, bookMove = 0;
  // the book's pages (A/D): 0 the villagers and errands, 1 your life goals (errand.hpp kGoals; W/S choose, E: pursue it)
  int bookPage = getenv("PVC_BOOKPAGE") ? atoi(getenv("PVC_BOOKPAGE")) : 0, bookTurn = 0, goalSel = 0;
  std::vector<std::string> goalNews;  // milestones reached, said one after another
  if (getenv("PVC_GOALSEL")) goalSel = atoi(getenv("PVC_GOALSEL"));  // (test aid)
  int trackNpc = getenv("PVC_TRACK") ? atoi(getenv("PVC_TRACK")) : -1;  // (PVC_BOOK, PVC_BOOKSEL, PVC_TRACK: test aids)
  constexpr float kTalkHold = 20.f;    // a conversation ends after this long without a word (time to read the choices)
  int talkReq = 0;                     // model request in flight (0 none): the box shows "..."
  std::chrono::steady_clock::time_point talkAsked;
  std::string talkFallback;            // the hand-written line, if the model is late or its reply fails the checks
  // UI (HUD, customizer): drawn by a GPU kernel from a per-frame draw list
  UiRenderer uiRenderer(q);
  if (studio) uiRenderer.setImages(studio->atlas(), PortraitStudio::kSize);
  // F3 (or PVC_GRAPH=1): frame-time graph, top right. Its own draw list, so the
  // UI kernel only loops over its bars inside the graph's small box.
  UiRenderer graphRenderer(q);
  bool showGraph = getenv("PVC_GRAPH") && atoi(getenv("PVC_GRAPH"));
  constexpr int kGraphN = 120;
  float frameMs[kGraphN] = {};
  int frameMsAt = 0;
  int uiUnit = H >= 1000 ? 3 : 2;  // font pixel size (the Interface page's text size: set each frame)
  const int uiUnitBase = uiUnit;
  UiMouse mouse;
  int uiActive = -1;                     // widget being dragged
  struct { int x0 = 0, y0 = 0, x1 = 0, y1 = 0; } lastUi;  // previous frame's UI box: clicks there don't move the camera
  bool customizing = false;              // Tab: character customizer (PVC_CUSTOMIZE=1 starts there)
  float previewSpin = 0.f, custCamYaw = 0.f;
  int custTab = kTabBody;   // open customizer tab
  float custZoom = 0.f;     // 0 whole body .. 1 face close-up (FACE and HAIR tabs)
  bool modelBody = getenv("PVC_CHAR") || !settings.character.empty();  // a rigged model is your body (no face close-up: its head is its own)
  std::string custStatus = "TAB OR DONE: BACK TO THE GAME";
  std::string charPath = getenv("PVC_CHARACTER") ? getenv("PVC_CHARACTER") : "saves/character.txt";  // also where SAVE writes (a save of the game menu's: its own)
  // The player character: K randomizes it, V switches first/third person.
  CharacterParams charParams;
  if (loadCharacter(charParams, charPath)) printf("Character: loaded %s\n", charPath.c_str());
  if (const char *cs = getenv("PVC_CHAR_SEED")) {  // test views
    charParams = randomCharacter(uint32_t(atoi(cs)) * 2654435761u);
    printf("Character: seed %s sex %.2f age %.0f height %.2f hair %d facial %d\n", cs, charParams.sex, charParams.age, charParams.height,
           charParams.hairStyle, charParams.facialHair);
  }
  if (const char *bt = getenv("PVC_BODYTYPE")) applyBodyType(charParams, atoi(bt));  // test views: a body type (kBody)
  if (const char *cs = getenv("PVC_CHARSET")) {  // test views: "key value;key value" as in a character file, or "key:value,key:value" (no spaces)
    std::string all = cs;
    for (char &c : all) c = c == ':' ? ' ' : c == ',' ? ';' : c;
    for (size_t a = 0; a < all.size();) {
      size_t b = all.find(';', a); if (b == std::string::npos) b = all.size();
      setCharacterKey(charParams, all.substr(a, b - a));
      a = b + 1;
    }
  }
  if (const char *ca = getenv("PVC_CHILD")) {  // test views: a child of this character and seed 2's, at that age
    charParams = childAt(childLook(charParams, randomCharacter(2u * 2654435761u), uint32_t(atoi(getenv("PVC_CHILDSEED") ? getenv("PVC_CHILDSEED") : "7"))), float(atof(ca)));
    printf("Character: a child of %.0f, height %.2f, head %.2f\n", charParams.age, charParams.height, charParams.headSize);
  }
  CharacterAnim charAnim;
  bool thirdPerson = true;
  uint32_t charSeed = 1;
  // host copies stay alive until their async uploads have run (at most 2 frames in flight)
  static CharPose poseRing[8];
  static CharacterSDF charRing[8];
  uint32_t poseSlot = 0;
  CharacterBaker charBaker(q);
  // NPCs ("npc" lines; PVC_NPCS=0: none)
  std::unique_ptr<NpcCrowd> crowd;
  // what a villager looks like, for their portrait (FNV-1a of their looks): a new look, or someone
  // else in their place (a new village), and the old one isn't theirs
  auto portraitKey = [&](int i) {
    const CharacterParams &pp = crowd->params(i);
    uint32_t key = 2166136261u;
    for (size_t k = 0; k < sizeof(pp); ++k) key = (key ^ reinterpret_cast<const uint8_t *>(&pp)[k]) * 16777619u;
    return key;
  };
  HumanSys hsys;  // MakeHuman bodies (PVC_HUMAN=1); after crowd: freed first
  Families families;  // who's related (built with the crowd)
  std::vector<int> npcHouse0;  // each villager's house at the start (a parting: back home from yours)
  std::vector<Child> islandKids;  // the island's own young (errand.hpp islandChildren; added to the crowd by syncKids)
  static_assert(Village::kVillagerCap == kMaxVillagers, "room for the children");
  auto jettyDeck = [](V3 p, float yaw) {  // a jetty's deck (scene.hpp shape 36: planks 0.356 m above the item, local +x out)
    return Deck{{p.x, p.y + 0.356f, p.z}, std::cos(yaw), -std::sin(yaw), 2.3f, 0.52f, 0.f};
  };
  auto jettyEnd = [](const StoryThing &t) {  // where a fisher works on their jetty: by the mooring posts (the rope's on the other side)
    return V3{t.p.x + std::cos(t.yaw) * 1.75f, t.p.y + 0.356f, t.p.z - std::sin(t.yaw) * 1.75f};
  };
  auto jettyWork = [&](const StoryThing &t) {  // a fisher's jetty built: they work at its end too
    const V3 end = jettyEnd(t);
    if (crowd) crowd->addWorkSpot(t.who, end, end + V3{std::cos(t.yaw), 0.f, -std::sin(t.yaw)} * 8.f);
  };
  if (!(getenv("PVC_NPCS") && !atoi(getenv("PVC_NPCS")))) {
    std::vector<NpcGroup> groups;
    for (auto &e : entries) if (e.npc) groups.push_back({V3{e.pos.x, -1.f, e.pos.z}, e.count, e.radius, e.file});
    if (!groups.empty()) {
      std::vector<NpcHome> homes;
      for (const HousePlaced &h : world.houses) homes.push_back({h.door, h.out, h.home, h.vacant});
      NpcCrowd::secPerHour = dayLength / 24.f;
      crowd = std::make_unique<NpcCrowd>(q, gameQ, groups,
                                         terrain ? std::function<float(float, float)>([&](float x, float z) {
                                           float h = terrain->heightAt(x, z);
                                           for (int k = 0; k < decksUp.n; ++k) {  // (on a jetty: its deck)
                                             const Deck &e = decksUp.d[k]; const float dx = x - e.c.x, dz = z - e.c.z;
                                             if (std::fabs(dx * e.ux + dz * e.uz) < e.hl + 0.15f && std::fabs(dz * e.ux - dx * e.uz) < e.hw + 0.15f) h = std::max(h, e.c.y);
                                           }
                                           return h;
                                         }) : nullptr,
                                         terrainEntry ? terrainEntry->seed : 1u, homes);
      printf("NPCs: %d\n", crowd->count());
      {  // families (family.hpp): worked out from who shares a house, their ages, the island's seed
        std::vector<FamilyIn> fin;
        for (int i = 0; i < crowd->count(); ++i) fin.push_back({crowd->name(i), crowd->woman(i), crowd->age(i), crowd->house(i), crowd->groupOf(i)});
        families.build(terrainEntry ? terrainEntry->seed : 1u, fin);
        for (int i = 0; i < crowd->count(); ++i) npcHouse0.push_back(crowd->house(i));
        {  // the island's children: with couples young enough, in their house
          std::vector<float> ages; std::vector<int> hs, gs; std::vector<std::string> nms;
          for (const FamilyIn &f : fin) { ages.push_back(f.age); hs.push_back(f.house); gs.push_back(f.group); nms.push_back(f.name); }
          if (!getenv("PVC_NOKIDS")) islandKids = islandChildren(terrainEntry ? terrainEntry->seed : 1u, families, ages, hs, gs, nms);
        }
        if (getenv("PVC_LIST_FAMILY")) families.print(fin);
      }
      for (const HouseFurn &hf : houseFurn) {
        crowd->setHomeSeats(hf.h, {hf.seat[0], hf.seat[1]});  // (an evening at the table)
        if (getenv("PVC_LIST_OBJ")) printf("house %d seats at %.2f %.2f and %.2f %.2f\n", hf.h, hf.seat[0].seat.x, hf.seat[0].seat.z, hf.seat[1].seat.x, hf.seat[1].seat.z);
      }
      if (getenv("PVC_ATHOME")) crowd->startAtHome();  // test aid: everyone at home at their table
      if (terrain) {  // the roads between the villages: the footpaths
        std::vector<std::vector<V3>> paths;
        for (auto &e : entries) if (e.path) paths.push_back(e.points);
        crowd->setRoads(paths);
      }
      int ti, tg; float tf = 0.f, tu = 24.f;  // PVC_TRIP=i,village[,from,until]: villager i spends those hours there (test aid)
      if (getenv("PVC_TRIP") && sscanf(getenv("PVC_TRIP"), "%d,%d,%f,%f", &ti, &tg, &tf, &tu) >= 2) crowd->setTrip(ti, tg, tf, tu);
    }
  }
  // (the Interface page's Talking villagers turns it on and off; PVC_LLM, when set, wins)
  const bool llmEnvSet = getenv("PVC_LLM") != nullptr, llmEnvOn = llmEnvSet && atoi(getenv("PVC_LLM")) != 0;
  const std::string llmPath = getenv("PVC_LLM_MODEL") ? getenv("PVC_LLM_MODEL") : "third_party/models/bonsai-8b/Bonsai-8B-Q1_0.gguf";
  bool llmFound = false;  // (the model's file is there and the game was built with it)
#ifdef PVC_HAVE_LLM
  if (FILE *f = fopen(llmPath.c_str(), "rb")) { fclose(f); llmFound = true; }
#endif
  auto startLlm = [&](bool on) {
    if (!on) { if (llm) printf("Dialogue model: off\n"); llm.reset(); return; }
    if (llm || !llmFound || !crowd || crowd->count() <= 0 || !game) return;
    TalkInfo w{}; w.name = "Ann"; w.age = 40; w.trait = npcTrait(0); w.hour = 12.f;
    llm = std::make_unique<DialogueLLM>(llmPath, getenv("PVC_LLM_THREADS") ? atoi(getenv("PVC_LLM_THREADS")) : 24, npcPrompt(w));
    printf("Dialogue model: %s (loading on a CPU thread)\n", llmPath.c_str());
  };
#ifdef PVC_HAVE_LLM
  if (!llmFound && crowd && crowd->count() > 0 && game && (llmEnvSet ? llmEnvOn : settings.talkModel)) printf("Dialogue model: %s not found, villagers use their written lines\n", llmPath.c_str());
#endif
  startLlm(llmEnvSet ? llmEnvOn : settings.talkModel);

  Camera cam{openWorld ? spawn + V3{0.f, 1.7f, 0.f} : V3{0.f, 0.5f, -8.f}, 0.f, game ? -0.25f : 0.f}, lastCam = cam;
  // PVC_CAM=x,y,z,yaw,pitch (degrees): start pose of the free camera (with PVC_GAME=0), for test views
  if (const char *c = getenv("PVC_CAM")) {
    float v[5] = {cam.pos.x, cam.pos.y, cam.pos.z, 0.f, 0.f};
    sscanf(c, "%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4]);
    cam = {{v[0], v[1], v[2]}, v[3] * 0.0174533f, v[4] * 0.0174533f};
    lastCam = cam;
  }
  if (const char *t = getenv("PVC_CUSTOMIZE_TAB")) {  // 0 body, 1 face, 2 hair, 3 clothes (test views)
    custTab = std::min(std::max(atoi(t), 0), kNumTabs - 1);
    custZoom = !modelBody && (customizerFaceTab(custTab) || (custTab == kTabShape && !charParams.shape[kSBody] && !charParams.wear[kWWings] && !charParams.wear[kWTail])) ? 1.f : 0.f;
  }
  if (const char *sp = getenv("PVC_SPIN")) previewSpin = float(atof(sp));  // test views: the character screen's figure turned (radians)
  if (game && getenv("PVC_CUSTOMIZE")) { customizing = true; wardrobeOpen = getenv("PVC_WARDROBE") != nullptr; custCamYaw = cam.yaw;
    custStatus = wardrobeOpen ? "CLICK WHAT YOU WANT TO WEAR" : "DRAG THE CHARACTER TO TURN IT"; }  // game: look slightly down at the character
  // saved games (savegame.hpp): F5 saves, F9 loads; saved on exit, loaded at start (PVC_NEWGAME=1: fresh)
  // PVC_SAVE=path: use that file instead (also in test runs, which otherwise never touch saves)
  const bool saveOn = game && (!getenv("PVC_DUMP") || getenv("PVC_SAVE"));
  // The game menu (menu.hpp): a title screen at the start, a pause menu on Esc, named saves (a folder each: the
  // world, your look, the portraits). Real play only: test runs keep PVC_SAVE's one file. PVC_MENU=title, load,
  // name, pause or controls shows one in a test run (PVC_SAVES: the folder of saves it lists).
  const char *menuTest = getenv("PVC_MENU");
  const bool menusOn = saveOn && openWorld && ((!getenv("PVC_SAVE") && !getenv("PVC_DUMP") && !getenv("PVC_NOMENU")) || menuTest);
  enum { kMenuNone = 0, kMenuTitle, kMenuLoad, kMenuName, kMenuPause, kMenuControls, kMenuDelete, kMenuSettings };
  // the settings screen's pages: Display (render resolution, game resolution, display: kept in settings.txt), and this
  // game's own options (kept with its save): Pace, Life, Play style
  enum { kSetDisplay = 0, kSetControls, kSetInterface, kSetPace, kSetLife, kSetPlay, kSetChallenge, kSetTabs };
  static const char *kSetTabName[kSetTabs] = {"Display", "Controls", "Interface", "Pace", "Life", "Play style", "Challenge"};
  auto setEvery = [](int t) { return t == kSetDisplay || t == kSetControls || t == kSetInterface; };  // (kept for every game: settings.txt)
  int bindWait = -1;        // the Controls page: the action waiting for its new key (-1: none)
  std::string bindMsg;      // ... and what the last key press did (shown under the rows)
  int setTab = 0;
  int menu = kMenuNone, menuSel = 0, menuBack = kMenuNone, autoSaveDay = -1;
  bool menuScenic = false;       // the title's own view (no game going behind it)
  bool menuReset = false;        // (a load or new game from the menu: the picture starts over)
  bool menuRename = false;       // the name screen for the game going (a save from before names, or the pause menu's Your name)
  bool inSlot = false;           // playing one of the menu's saves (its folder has your look too)
  bool newGameChar = false;      // a new game: making your character (TAB or Esc: done, and saved)
  std::string menuName;          // the name being typed for a new game
  std::vector<SaveSlot> slots;   // the saves, most recently played first
  std::string playerName;        // yours (in the save)
  const std::string slotRoot = savesDir(getenv("PVC_SCENE") ? getenv("PVC_SCENE") : "");
  std::string savePath = getenv("PVC_SAVE") ? getenv("PVC_SAVE") : menusOn ? std::string() : saveGamePath();  // ("": no game chosen yet)
  uint32_t discovered = 0;          // points of interest found (bit per poi)
  int day = 0;                      // days since the game started (the clock passing midnight)
  int weatherDay = 0;               // the day the weather was last chosen (errand.hpp dayWeather: a new day's each morning)
  std::string toast; float toastT = 0.f;  // short message under the compass
  static const float kMsgMul[4] = {0.6f, 1.f, 1.6f, 2.5f};  // (the Interface page's message time)
  auto say = [&](const std::string &s, float secs = 2.5f) { toast = s; toastT = secs * kMsgMul[settings.msgTime]; };
  Forage forage;  // things growing wild to pick (built below)
  Creatures creatures; CreatureWorld creatureWorld;  // the animals (creatures.hpp; built below, drawn as items)
  PetPack pets; PetWorld petWorld; bool petsOn = false;  // your pets (pet.hpp): the stray dog and cat, till they're yours
  // where each sleeps at home: the dog before the stove, the cat at the foot of your bed (with the bed upstairs: beside
  // the stove too; pets keep to the ground floor). Again when the home designer rebuilds it.
  auto petBeds = [&]() {
    if (homeIdx < 0) return;
    PetWorld &pw = petWorld;
    pw.homeX = homeC.x; pw.homeZ = homeC.z; pw.homeR = kYardR;
    const bool up = world.houses[size_t(homeIdx)].info.upper;
    const V3 db = furn[kFurnStove].p + homeOut * 0.85f;
    const V3 cb = up ? furn[kFurnStove].p + homeOut * 0.7f + homeSide * 0.95f : furn[kFurnBed].p + homeSide * 0.5f;  // (on the quilt, 0.52 m up)
    pw.bedX[kPetDog] = db.x; pw.bedY[kPetDog] = furn[kFurnStove].p.y; pw.bedZ[kPetDog] = db.z; pw.bedYaw[kPetDog] = homeYaw + 1.3f;
    pw.bedX[kPetCat] = cb.x; pw.bedY[kPetCat] = up ? furn[kFurnStove].p.y : furn[kFurnBed].p.y + 0.52f; pw.bedZ[kPetCat] = cb.z; pw.bedYaw[kPetCat] = homeYaw - 0.6f;
  };
  float petStrayAt[6] = {};                             // the strays' haunts (a new game puts them back)
  int nearPet = -1, petOpen = -1, petDay = -1;          // the pet in reach; the one whose menu is open
  bool petLooks = false, naming = false; int namingPet = -1, namingKid = -1; std::string nameBuf;
  std::vector<int> nameQueue;  // babies of yours waiting to be named (twins and more: one after another)  // its looks page; typing a name (a pet's, or your baby's)
  // the village's view of the world, for errands and memories
  // The brew menu's list: the brews you know; a spirit's own once you've met it (???); the next
  // you'll work out as you brew (???). The charm menu's: the brews you know or have. 8 to a page.
  // The recipes the cook menu shows (8 to a page; 9 turns): the village's own, then those made with flour once
  // there's a mill (or flour in the bag); the dishes the meal at your table offers: the village's, and any you have
  auto cookList = [&]() {
    std::vector<int> l;
    for (int r = 0; r < kDishCount; ++r)
      if ((!recipeFlour(r) || village.millDone() || village.have(kItemFlour) > 0) && (!recipeMeat(r) || village.have(kItemMeat) > 0 || village.hunted > 0)) l.push_back(r);  // (meat: once you've hunted)
    return l;
  };
  auto mealList = [&]() {
    std::vector<int> l;
    for (int r = 0; r < kDishCount; ++r) if (r < kDishBase || village.have(dishItem(r)) > 0) l.push_back(r);
    if (l.size() > 9) l.resize(9);
    return l;
  };
  auto brewList = [&]() {
    std::vector<int> v; int next = -1;
    for (int r = 0; r < kPotionCount; ++r) {
      if (village.brewKnown(r)) v.push_back(r);
      else if (kBrewTeacher[r] >= 0) { if (village.spiritTrust[kBrewTeacher[r]] >= 1) v.push_back(r); }
      else if (next < 0 || kBrewAfter[r] < kBrewAfter[next]) next = r;
    }
    if (next >= 0) v.push_back(next);
    return v;
  };
  auto enchOwns = [&](int k) {  // do you own one of what enchantment k binds into?
    switch (k) {
      case kEnchLamp: return village.yardPlaced(kPieceLamp) > 0;
      case kEnchMusic: return village.pieceCount(kPieceMusicBox) > 0;
      case kEnchScope: return village.pieceCount(kPieceTelescope) > 0;
      case kEnchPick: return village.pick;
      case kEnchAxe: return village.axe;
      case kEnchRod: return village.rod;
      case kEnchPlanter: return village.yardPlaced(kPiecePlanter) > 0;
      case kEnchGarden: case kEnchBed: case kEnchStove: return village.homeOwned();
      default: return false;
    }
  };
  auto charmList = [&]() { std::vector<int> v; for (int k = 0; k < kPotionCount; ++k) if (village.brewKnown(k) || village.have(potionItem(k)) > 0) v.push_back(k); return v; };
  bool ctxByFire = false, ctxByGarden = false;  // you're by a fire or your stove; by your garden (set each frame)
  auto villageCtx = [&]() {
    VillageCtx c;
    c.byFire = ctxByFire; c.byGarden = ctxByGarden;
    if (crowd) for (int i = 0; i < crowd->count(); ++i) { c.names.push_back(crowd->name(i)); c.ages.push_back(crowd->age(i)); }
    for (auto &p : pois) c.pois.push_back(titleCase(p.name));
    if (crowd) {  // the villages: who lives in which, their names, and which your house is in
      for (int i = 0; i < crowd->count(); ++i) c.group.push_back(crowd->groupOf(i));
      for (int g = 0; g < crowd->groups(); ++g) c.villages.push_back(titleCase(crowd->group(g).name));
      if (homeIdx >= 0) {
        const V3 d = world.houses[size_t(homeIdx)].door; float bd = 1e30f;
        for (int g = 0; g < crowd->groups(); ++g) {
          const float dd = std::hypot(d.x - crowd->group(g).home.x, d.z - crowd->group(g).home.z);
          if (dd < bd) { bd = dd; c.homeGroup = g; }
        }
      }
    }
    c.swapped = swapNpc; c.youWoman = charParams.sex > 0.5f;
    c.kidGame = kidGame.kind; c.kidGameKids = kidGame.kids;
    c.youCarry = carryUse(charParams); c.youCarryName = carryWord(charParams); c.youWet = wetT > 0.f;
    c.youOdd = (charParams.wear[kWHorns] ? 1 : 0) | (charParams.wear[kWWings] ? 2 : 0) | (charParams.wear[kWTail] ? 4 : 0) | (charParams.wear[kWMask] ? 8 : 0);
    c.discovered = discovered; c.alive = gameHost->alive; c.collected = gameHost->collected;
    c.orbsLeft = village.noOrbs ? 0 : kOrbs - gameHost->collected; c.orbsOff = village.noOrbs; c.seed = terrainEntry ? terrainEntry->seed : 1u;  // (no orb hunt: no orb errands)
    c.px = gameHost->pos.x; c.pz = gameHost->pos.z; c.day = day; c.forage = !forage.spots.empty();
    if (crowd) for (int i = 0; i < crowd->count(); ++i) c.atWork.push_back(crowd->atWork(i) ? 1 : 0);
    if (crowd) for (int i = 0; i < crowd->count(); ++i) c.atHome.push_back(char(crowd->atHome(i, hour)));
    c.cooking = fireOn; c.fireX = fireP.x; c.fireZ = fireP.z;
    c.hour = hour; c.rain = rain > 0.f; c.market = isMarketDay(day) && hour < kMarketTo;
    if (crowd) for (int i = 0; i < crowd->count(); ++i) c.traits.push_back(crowd->traitKind(i));
    if (crowd) for (int i = 0; i < crowd->count(); ++i) c.women.push_back(crowd->look(i).sex > 0.5f ? 1 : 0);
    if (crowd) {  // the spirits: who they are, their natures
      c.spirits.assign(size_t(crowd->count()), -1);
      for (int k = 0; k < kSpirits; ++k)
        if (const int i = village.spiritNpc[k]; i >= 0 && i < crowd->count()) { c.spirits[size_t(i)] = (signed char)k; c.traits[size_t(i)] = kSpiritTrait[k]; }
    }
    c.midwinter = !fireOn ? 0 : getenv("PVC_MIDWINTER") && atoi(getenv("PVC_MIDWINTER")) ? (hour >= kMidwinterFrom && hour < kMidwinterTo ? 3 : hour < kMidwinterFrom ? 2 : 0) : midwinterPhase(day, hour);
    c.feast = !fireOn ? 0 : getenv("PVC_FEAST") && atoi(getenv("PVC_FEAST")) ? (hour >= kFeastFrom && hour < kFeastTo ? 3 : hour < kFeastFrom ? 2 : 0) : feastPhase(day, hour);
    c.festival = fireOn ? (getenv("PVC_FESTIVAL") && atoi(getenv("PVC_FESTIVAL")) ? (hour >= kFestivalFrom && hour < kFestivalTo ? 3 : hour < kFestivalFrom ? 2 : 0)
                                                                                  : festivalPhase(day, hour)) : 0;
    c.bridge = bridge.on;
    c.mill = mill.on; c.shop = shop.on; c.pathLamps = pathLight0 >= 0; c.forge = shop.on && shop.forgeOk; c.pump = pump.on;
    if (crowd) c.fam = &families;
    if (petsOn) {  // your pets: the one with you, the strays still about, what the Animal friend goal counts
      float bd = 6.f;
      for (int k = 0; k < kPets; ++k) {
        const Pet &p = pets.pets[k];
        if (!p.yours()) { c.strays |= 1 << k; continue; }
        ++c.petsYours; c.petFedDays += p.fedDays; c.petPlays += p.plays; c.petJoy |= p.joy;
        const float d = std::hypot(p.x - gameHost->pos.x, p.z - gameHost->pos.z);
        if (d < bd) { bd = d; c.petNear = k; c.petName = titleCase(p.name); }
      }
    }
    if (homeIdx >= 0) { c.home = true; c.homeX = world.houses[size_t(homeIdx)].door.x; c.homeZ = world.houses[size_t(homeIdx)].door.z; }
    if (crowd) for (int i = 0; i < crowd->count(); ++i) { c.npcX.push_back(crowd->body(i).pos.x); c.npcZ.push_back(crowd->body(i).pos.z); }
    if (terrain) {  // fetch errands: items lie on open ground near the places
      for (auto &p : pois) { c.poiX.push_back(p.p.x); c.poiZ.push_back(p.p.z); }
      c.clearSpot = [&](float x, float z) {
        if (!terrain->clearSpot(x, z, 0.4f) || nearFireAt(x, z, 2.f)) return false;  // dry, flat, away from trees, rocks and the fire
        for (int i = 0; i < world.state.nProps; ++i) {     // and from props (fences, carts, houses...)
          const PropInstance &pr = world.state.props[i];
          float dx = x - pr.pos.x, dz = z - pr.pos.z, r = pr.radius + 0.8f;
          if (dx * dx + dz * dz < r * r) return false;
        }
        for (const HousePlaced &h : world.houses) {
          float dx = x - h.center.x, dz = z - h.center.z, r = std::hypot(h.info.w, h.info.d) * 0.5f + 1.5f;
          if (dx * dx + dz * dz < r * r) return false;
        }
        return true;
      };
    }
    for (int i : village.passings)  // (passed on: no village, no age; left out of needs, errands and courting like the young)
      if (size_t(i) < c.ages.size()) { c.ages[size_t(i)] = -1.f; if (size_t(i) < c.group.size()) c.group[size_t(i)] = -1; }
    if (crowd) {  // group moments: the villagers you know within 15 m (nearest first), who of them could join you, and a gathering on
      std::vector<std::pair<float, int>> nb;
      for (int i = 0; i < crowd->count(); ++i) {
        if (size_t(i) >= village.mem.size() || !village.mem[size_t(i)].talks || village.passed(i) || c.spiritOf(i) >= 0 || crowd->atHome(i, hour)) continue;
        const float d = std::hypot(crowd->body(i).pos.x - c.px, crowd->body(i).pos.z - c.pz);
        if (d < 15.f) nb.push_back({d, i});
      }
      std::sort(nb.begin(), nb.end());
      for (auto &e : nb) { c.nearYou.push_back(e.second); c.nearFree.push_back(crowd->canCome(e.second) ? 1 : 0); }
      c.gathering = c.festival >= 3 || c.feast >= 3 || c.midwinter >= 3 || (partyNow && std::hypot(c.px - partyAt.x, c.pz - partyAt.z) < 15.f) ||
                    village.weddingPhase(c) >= 3 || (getenv("PVC_GATHER") && atoi(getenv("PVC_GATHER")));
    }
    return c;
  };
  // The book's rows: your errands (kind 0; idx 0 the one you're on, k + 1 waiting one k), then the villagers
  // you've met, friendliest first (kind 1; idx the villager).
  struct BookRow { int kind, idx; };
  auto bookRows = [&]() {
    std::vector<BookRow> r;
    if (village.errand.kind != kErrNone) r.push_back({0, 0});
    for (size_t k = 0; k < village.queued.size(); ++k) r.push_back({0, int(k) + 1});
    std::vector<int> met;
    for (int i = 0; crowd && i < crowd->count(); ++i) if (size_t(i) < village.mem.size() && village.mem[size_t(i)].talks > 0) met.push_back(i);
    auto needy = [&](int i) {  // upset with you, wanting a hand, then the rest
      return village.upset(i) ? 2 : size_t(i) < village.needs.size() && village.needs[size_t(i)].kind != kNeedNone && !village.givesErrand(i) ? 1 : 0;
    };
    std::stable_sort(met.begin(), met.end(), [&](int a, int b) {
      const NpcMemory &ma = village.mem[size_t(a)], &mb = village.mem[size_t(b)];
      if (village.passed(a) != village.passed(b)) return village.passed(b);  // (those passed on last)
      switch (bookSort & 3) {
        case 1: if (needy(a) != needy(b)) return needy(a) > needy(b); break;
        case 2: if (ma.lastTalkDay != mb.lastTalkDay) return ma.lastTalkDay < mb.lastTalkDay; break;
        case 3: return strcmp(crowd->name(a), crowd->name(b)) < 0;
      }
      return ma.friendship > mb.friendship;
    });
    for (int i : met) r.push_back({1, i});
    return r;
  };
  // Names that keep their capitals when a line in capitals is put in sentence case (uiSentence):
  // villagers, families, villages, places (lower case, longest first; rebuilt when the crowd changes)
  auto properNames = [&]() -> const std::vector<std::string> & {
    static std::vector<std::string> proper;
    static int n = -2;
    const int now = crowd ? crowd->count() : -1;
    if (n == now) return proper;
    n = now; proper.clear();
    auto add = [&](std::string t) { for (char &ch : t) ch = char(std::tolower((unsigned char)ch)); if (t.size() > 1) proper.push_back(t); };
    if (crowd) {
      const VillageCtx vc = villageCtx();
      for (int i = 0; i < crowd->count(); ++i) { add(crowd->name(i)); add(families.surnameOf(i)); }
      for (const std::string &v : vc.villages) add(v);
      for (const std::string &q : vc.pois) add(q);
    }
    for (const Poi &q : pois) add(q.name);
    std::sort(proper.begin(), proper.end(), [](const std::string &a, const std::string &b) { return a.size() > b.size(); });
    proper.erase(std::unique(proper.begin(), proper.end()), proper.end());
    return proper;
  };
  auto sent = [&](const std::string &t) { return uiSentence(t, properNames()); };
  // small things on the ground, drawn by their own ray passes (scene.hpp ItemsState): the
  // errand item and the plants nearest the player. Uploaded when the list changes.
  ItemsState itemsUp{}; itemsUp.n = -1;
  int itemSpot[kMaxItems];  // which forage spot each drawn item is (-1: the errand item)
  // view: only those the camera can see (a cone a little wider than the widest view; their
  // shadows reach little past them), so the item ray passes skip frames with nothing in view.
  // Your yard's pieces as the world sees them, whenever the placed ones change: solid boxes for the player and the
  // villagers (scene.hpp Solids: fences, gate posts, lamp posts, the arbor's sides), the villagers' walk grid
  // blocked round them (WalkGrid::yard), and a light in each lamp post (lights[yardLight0...], lit at night).
  auto applyYard = [&]() {
    static std::vector<float> last{-1.f};
    std::vector<float> now;
    for (const HomePiece &pc : village.pieces)
      if (pc.placed && pieceYard(pc.kind)) now.insert(now.end(), {float(pc.kind), pc.x, pc.z, pc.yaw});
    const size_t nPieces = now.size() / 4;
    now.push_back(village.isEnchanted(kEnchLamp) ? 1.f : 0.f);  // (enchanted lamps: lit again, their way)
    now.push_back(mill.on ? float(std::min(village.millStage, kMillStages)) : -1.f);  // (and the mill, as far as it stands: solid too)
    now.push_back(shop.on && village.shopOpen() ? float(shop.house) : -1.f);           // (and the tinker's workshop)
    now.push_back(shop.on && shop.forgeOk && village.forgeUp() ? 1.f : 0.f);          // (and its forge)
    now.push_back(pump.on && village.pumpUp() ? 1.f : 0.f);                           // (and the village pump)
    if (now == last || !terrain) return false;
    last = now;
    Solids ss{}; std::vector<WalkGrid::Block> blocks; int lamps = 0;
    PointLight lt[kYardLamps];
    for (PointLight &L : lt) { L = PointLight{}; L.orb = -1; L.radius = 0.03f; L.pos = {0.f, -1000.f, 0.f}; L.postY = L.pos.y; }
    for (const HomePiece &pc : village.pieces) {
      if (!pc.placed || !pieceYard(pc.kind) || homeIdx < 0) continue;  // (no house: no yard; the mill below even so)
      const V3 w = homeC + homeSide * pc.x + homeOut * pc.z;
      const float gy = terrain->heightAt(w.x, w.z), Y = homeYaw + pc.yaw;
      const V3 ux{std::cos(Y), 0.f, -std::sin(Y)}, uz{std::sin(Y), 0.f, std::cos(Y)};
      auto box = [&](V3 c, V3 ax, float hx, float hy, float hz, float r) {  // (and the cells round it, r out from its middle line)
        if (ss.n < kMaxSolids) ss.s[ss.n++] = Solid{c, ax.x, ax.z, hx, hy, hz};
        blocks.push_back({c - ax * hx, c + ax * hx, r});
      };
      if (pc.kind == kPieceFence) box(w + V3{0.f, gy - w.y + 0.55f, 0.f}, ux, 1.f, 0.6f, 0.05f, 0.36f);
      else if (pc.kind == kPieceGate)
        for (float sg : {-1.f, 1.f}) box(w + ux * (0.65f * sg) + V3{0.f, gy - w.y + 0.6f, 0.f}, ux, 0.06f, 0.65f, 0.06f, 0.2f);
      else if (pc.kind == kPieceLamp) {
        box(w + V3{0.f, gy - w.y + 1.1f, 0.f}, ux, 0.06f, 1.15f, 0.06f, 0.25f);
        if (lamps < kYardLamps && yardLight0 >= 0) {
          PointLight &L = lt[lamps++];
          L.pos = V3{w.x, gy + 2.27f, w.z}; L.radius = 0.06f; L.emit = V3{1.f, 0.64f, 0.3f} * (60.f * 0.8f); L.postY = L.pos.y;
          if (village.isEnchanted(kEnchLamp)) { L.orb = -5; L.emit = V3{0.62f, 0.26f, 1.f} * 52.f; }  // enchanted: lit day and night (orb -5: always, its bulb showing its colour), violet
        }
      } else if (pc.kind == kPieceArbor)
        for (float sg : {-1.f, 1.f}) box(w + ux * (0.7f * sg) + V3{0.f, gy - w.y + 1.f, 0.f}, uz, 0.35f, 1.05f, 0.05f, 0.3f);
      else if (pc.kind == kPieceVane) box(w + V3{0.f, gy - w.y + 1.2f, 0.f}, ux, 0.07f, 1.2f, 0.07f, 0.25f);
      else if (pc.kind == kPieceCart) box(w + uz * -0.15f + V3{0.f, gy - w.y + 0.45f, 0.f}, uz, 0.65f, 0.45f, 0.6f, 0.65f);  // (the bed and wheels; the handles stick out in front)
    }
    if (shop.on && village.shopOpen()) {  // the tinker's workshop: its back and side walls and the bench (scene.hpp shape 66's measures); open in front
      auto box = [&](V3 c, V3 ax, float hx, float hy, float hz, float r) {
        if (ss.n < kMaxSolids) ss.s[ss.n++] = Solid{c, ax.x, ax.z, hx, hy, hz};
        blocks.push_back({c - ax * hx, c + ax * hx, r});
      };
      const V3 up{0.f, 1.2f, 0.f};
      box(shop.c + shop.az * -1.3f + up, shop.ax, 1.85f, 1.2f, 0.08f, 0.2f);
      for (float sg : {-1.f, 1.f}) box(shop.c + shop.ax * (1.8f * sg) + shop.az * -0.1f + up, shop.az, 1.2f, 1.2f, 0.08f, 0.2f);
      box(shop.c + shop.az * -0.98f + V3{0.f, 0.45f, 0.f}, shop.ax, 1.3f, 0.45f, 0.3f, 0.3f);
      box(shop.c + shop.ax * 1.15f + shop.az * 0.35f + V3{0.f, 0.4f, 0.f}, shop.ax, 0.25f, 0.4f, 0.25f, 0.3f);  // (the anvil on its stump)
      if (shop.forgeOk && village.forgeUp())  // the forge, its bellows and its tub (scene.hpp shape 67)
        box(shop.forge + V3{0.f, 0.45f, 0.f}, shop.ax, 1.1f, 0.45f, 0.45f, 0.3f);
    }
    if (lab.on) {  // the lab: its walls either side of the doorway, the tanks, the console (scene.hpp shape 71's measures)
      auto box = [&](V3 c, V3 ax, float hx, float hy, float hz, float r) {
        if (ss.n < kMaxSolids) ss.s[ss.n++] = Solid{c, ax.x, ax.z, hx, hy, hz};
        blocks.push_back({c - ax * hx, c + ax * hx, r});
      };
      const V3 up{0.f, 1.6f, 0.f};
      box(lab.c + lab.az * -2.5f + up, lab.ax, 3.55f, 1.6f, 0.12f, 0.2f);  // the back wall
      for (float sg : {-1.f, 1.f}) {
        box(lab.c + lab.ax * (3.5f * sg) + up, lab.az, 2.55f, 1.6f, 0.12f, 0.2f);  // a side wall
        box(lab.c + lab.ax * (2.25f * sg) + lab.az * 2.5f + up, lab.ax, 1.3f, 1.6f, 0.12f, 0.2f);  // the front, beside the doorway
        box(lab.c + lab.ax * (1.75f * sg) + lab.az * -1.75f + V3{0.f, 1.3f, 0.f}, lab.ax, 0.5f, 1.3f, 0.5f, 0.3f);  // a tank
      }
      box(lab.c + lab.az * -1.75f + V3{0.f, 1.3f, 0.f}, lab.ax, 0.5f, 1.3f, 0.5f, 0.3f);  // the middle tank
      box(lab.c + lab.ax * 2.8f + lab.az * 0.6f + V3{0.f, 0.5f, 0.f}, lab.az, 0.8f, 0.5f, 0.38f, 0.3f);  // the console
    }
    if (pump.on && village.pumpUp()) {  // the village pump and its trough (scene.hpp shape 68's measures)
      const V3 side{pump.fwd.z, 0.f, -pump.fwd.x};
      const V3 c = pump.p + pump.fwd * 0.15f + V3{0.f, 0.4f, 0.f};
      if (ss.n < kMaxSolids) ss.s[ss.n++] = Solid{c, side.x, side.z, 0.62f, 0.4f, 0.55f};
      blocks.push_back({c - side * 0.62f, c + side * 0.62f, 0.55f});
    }
    if (mill.on && village.millStage >= 1) {  // the mill: its footings (later its walls), the wheel and its pier (scene.hpp shape 62's measures)
      const int st = std::min(village.millStage, kMillStages);
      auto box = [&](V3 c, V3 ax, float hx, float hy, float hz, float r) {
        if (ss.n < kMaxSolids) ss.s[ss.n++] = Solid{c, ax.x, ax.z, hx, hy, hz};
        blocks.push_back({c - ax * hx, c + ax * hx, r});
      };
      box(mill.o + mill.n * -0.1f + V3{0.f, st >= 3 ? 1.4f : 0.2f, 0.f}, mill.n, 1.85f, st >= 3 ? 1.4f : 0.2f, 1.75f, 1.9f);
      box(mill.o + mill.side * 3.05f + mill.n * 0.9f + V3{0.f, 0.4f, 0.f}, mill.n, 0.3f, 0.4f, 0.2f, 0.4f);
      if (st >= 2) box(mill.o + mill.side * 2.45f + mill.n * 0.9f + V3{0.f, 0.8f, 0.f}, mill.n, 1.35f, 1.35f, 0.3f, 0.5f);
    }
    world.state.solids = ss;
    q.memcpy(gWorld, stage(&world.state.solids, sizeof ss), sizeof ss, offsetof(WorldState, solids));
    if (crowd) crowd->setYard(blocks);
    if (yardLight0 >= 0) {
      std::memcpy(&world.state.lights[yardLight0], lt, sizeof lt);
      q.memcpy(gWorld, stage(&world.state.lights[yardLight0], sizeof lt), sizeof lt, offsetof(WorldState, lights) + sizeof(PointLight) * size_t(yardLight0));
      yardLit = lamps > 0;
      setLamp0();
    }
    if (getenv("PVC_LIST_OBJ") || getenv("PVC_TALKLOG")) printf("yard: %zu pieces, %d solids, %d lamps\n", nPieces, ss.n, lamps);
    return true;
  };
  // ---- your home, rebuilt from a design (the home designer) ----
  // The traced mesh again from world.tracedTris: our BVH and the hardware-RT scene (a few tens of ms, so only when
  // a design is built or previewed), then everything laid out from the walls, the lights by them, the villagers'
  // door and the walk grids round it. Pieces of yours that no longer fit go back to you.
  bool homeRebuilt = false;  // (this frame: the picture's history starts over)
  // the home designer (the workbench, H): your home's shape and colors, shown as you change them (a moment
  // after the last change), built with ENTER (homeBuildCost), put back with ESC
  bool designOpen = false; int designSel = 0, designWait = -1; float designOrbit = 0.f;
  bool designPlot = false;  // (designing the plot's new house, not your home: a cottage's rows only, nothing paid yet)
  HouseDesign designEdit{}, designOrig{};
  const HouseDesign homeDesign0 = world.homeDesign;  // as the island built it
  std::string homeDesignShown;  // the save's design that's standing now (village.homeDesign)
  auto rebuildMesh = [&]() {
    q.wait(); copyQ.wait();
    meshHost = MeshHost{}; meshHost.tris = world.tracedTris;
    buildBVH(meshHost);
    if (devNodes) { free(devNodes, q); free(devTris, q); free(devPos, q); }
    devNodes = malloc_device<BVHNode>(meshHost.nodes.size(), q);
    devTris = malloc_device<Tri>(meshHost.tris.size(), q);
    std::vector<TriPos> triPos = makeTriPos(meshHost.tris, materials.mats);
    devPos = malloc_device<TriPos>(triPos.size(), q);
    q.memcpy(devPos, triPos.data(), sizeof(TriPos) * triPos.size());
    q.memcpy(devNodes, meshHost.nodes.data(), sizeof(BVHNode) * meshHost.nodes.size());
    q.memcpy(devTris, meshHost.tris.data(), sizeof(Tri) * meshHost.tris.size());
    q.wait();
    meshView = {devNodes, devPos, devTris, 1, world.matView};
#ifdef PVC_HAVE_EMBREE
    if (embree) {
      embree.reset();
      embree = std::make_unique<EmbreeScene>(q, world.tracedTris, meshView.mats, materials.mats);
      wf->setEmbree(embree->view());
      if (studio) studio->tracer().setEmbree(embree->view());
    }
#endif
  };
  auto applyHomeDesign = [&](const HouseDesign &g0) -> bool {
    if (homeIdx < 0 || world.homeHouse != homeIdx) return false;
    const HouseDesign g = houseDesignClamp(g0);
    q.wait(); copyQ.wait();
    const auto t0 = std::chrono::steady_clock::now();
    const V3 door0 = world.houses[size_t(homeIdx)].door;
    const float porch0 = world.houses[size_t(homeIdx)].info.porch ? world.houses[size_t(homeIdx)].info.porchD : 0.f;
    if (!world.rebuildHome(g)) return false;
    WorldState &ws = world.state;
    if (const int bs = world.homeBakeSlot(); bs >= 0)
      q.memcpy(gWorld, stage(&ws.bakes[bs], sizeof ws.bakes[bs]), sizeof ws.bakes[bs], offsetof(WorldState, bakes) + sizeof(BakedSDFView) * size_t(bs));
    if (world.homeProp >= 0)
      q.memcpy(gWorld, stage(&ws.props[world.homeProp], sizeof(PropInstance)), sizeof(PropInstance), offsetof(WorldState, props) + sizeof(PropInstance) * size_t(world.homeProp));
    rebuildMesh();
    layoutHome();
    const HousePlaced &hp = world.houses[size_t(homeIdx)];
    auto putLight = [&](int k) { if (k >= 0 && k < ws.nLights) q.memcpy(gWorld, stage(&ws.lights[k], sizeof(PointLight)), sizeof(PointLight), offsetof(WorldState, lights) + sizeof(PointLight) * size_t(k)); };
    if (doorLantern0 >= 0 && doorLantern0 + homeIdx < ws.nLights) {  // the lantern beside the door
      const V3 side{hp.out.z, 0.f, -hp.out.x}, lp = houseLantern(hp.info);
      PointLight &L = ws.lights[doorLantern0 + homeIdx];
      L.pos = hp.door + side * (lp.x - hp.info.doorX) + hp.out * (lp.z - hp.info.d * 0.5f) + V3{0.f, lp.y, 0.f}; L.postY = L.pos.y;
      putLight(doorLantern0 + homeIdx);
    }
    for (int k : {homeLight, houseLight0 >= 0 ? houseLight0 + homeIdx : -1})  // the lanterns hanging inside (in the middle room)
      if (k >= 0 && k < ws.nLights) { ws.lights[k].pos = hp.center + V3{hp.out.z, 0.f, -hp.out.x} * (0.5f * (hp.info.midX0 + hp.info.midX1)) + V3{0.f, hp.info.h1 - 0.55f, 0.f}; ws.lights[k].postY = ws.lights[k].pos.y; putLight(k); }
    if (homeLightUp >= 0) {  // upstairs: its own lantern, over the room
      const HouseInfo &hi = hp.info;                                                         // clear of the stairs (off without one)
      PointLight &L = ws.lights[homeLightUp];
      L.pos = hp.center + V3{hp.out.z, 0.f, -hp.out.x} * (0.5f * (hi.stairX1 + hi.w * 0.5f - kHouseWall)) + V3{0.f, hi.upY + 2.05f, 0.f};
      L.postY = L.pos.y;
      const bool lit = hi.upper && village.homeOwned();
      L.radius = lit ? ws.lights[homeLight].radius : 0.f; L.emit = lit ? ws.lights[homeLight].emit : V3{0, 0, 0};
      putLight(homeLightUp);
    }
    ws.homeUpY = hp.info.upper && homeLightUp >= 0 ? hp.info.upY : 0.f;
    ws.rampOn = 0;
    if (hp.info.upper) {  // the stairs' slope: over the steps' front edges, from the floor before the lowest to the top's back edge
      const HouseInfo &hi = hp.info;
      const V3 side{hp.out.z, 0.f, -hp.out.x};
      const float xm = 0.5f * (hi.stairX0 + hi.stairX1);
      ws.rampA = hp.center + side * xm + hp.out * hi.stairRampZ + V3{0.f, hi.stairY0, 0.f};
      ws.rampB = hp.center + side * xm + hp.out * hi.stairEdgeZ + V3{0.f, hi.upY, 0.f};
      ws.rampHW = 0.5f * (hi.stairX1 - hi.stairX0); ws.rampOn = 1;
    }
    ws.homeHW = hp.info.w * 0.5f - 0.08f; ws.homeHD = hp.info.d * 0.5f - 0.08f; ws.homeH = hp.info.h + g.rise + 0.7f;
    ws.homeWX = ws.homeWZ = ws.homeWHW = ws.homeWHD = 0.f;
    if (homeWingRoom >= 0) {  // the wing's inside (to its walls' outer faces, less a little, like the house's)
      const HomeRoom &R = homeRooms[size_t(homeWingRoom)];
      ws.homeWX = R.x; ws.homeWZ = R.z; ws.homeWHW = R.hw + kHouseWall - 0.08f; ws.homeWHD = R.hd + kHouseWall - 0.08f;
    }
    ws.homePX = ws.homePZ = ws.homePHW = ws.homePHD = 0.f;
    if (hp.info.porch) {
      ws.homePX = 0.5f * (hp.info.porchX0 + hp.info.porchX1); ws.homePHW = 0.5f * (hp.info.porchX1 - hp.info.porchX0);
      ws.homePZ = hp.info.d * 0.5f + 0.5f * hp.info.porchD; ws.homePHD = 0.5f * hp.info.porchD;
    }
    q.memcpy(gWorld, stage(&ws.homeC, offsetof(WorldState, _p4) + sizeof(float) - offsetof(WorldState, homeC)),
             offsetof(WorldState, _p4) + sizeof(float) - offsetof(WorldState, homeC), offsetof(WorldState, homeC));
    q.wait();
    // pieces of yours that are now in a wall, outside, or under the house: back to you
    for (HomePiece &pc : village.pieces) {
      if (!pc.placed) continue;
      const bool yard = pieceYard(pc.kind);
      const bool inside = roomAt(pc.x, pc.z, -0.2f) >= 0;
      const bool under = houseCovers(hp.info, pc.x, pc.z, 0.5f);
      if (yard ? under : !inside) pc.placed = false;
    }
    if (crowd) crowd->setHomeDoor(homeIdx, hp.door, hp.out, std::hypot(kHomeReachX, kHomeReachZ) + 3.f);
    petBeds();
    const float porch1 = hp.info.porch ? hp.info.porchD : 0.f;
    for (StoryThing &b : gardenBeds) {  // the garden keeps its place either side of the door (and before the porch)
      b.p = b.p + (hp.door - door0) + hp.out * (porch1 - porch0);
      if (terrain) b.p.y = terrain->heightAt(b.p.x, b.p.z) - 0.02f;
    }
    homeRebuilt = true;
    if (getenv("PVC_LIST_OBJ") || getenv("PVC_TALKLOG"))
      printf("home rebuilt: %.2f x %.2f, %zu traced triangles, in %.0f ms\n", g.w, g.d, world.tracedTris.size(),
             std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count());
    return true;
  };
  // ---- the plot's new house (the "plot" line), built as far as its stage: stakes, footings, walls, the whole house ----
  const int plotIdx = world.plotHouse;
  const HouseDesign plotDesign0 = plotDesignClamp(world.plotDesign);  // (before a design is chosen: the stakes show this)
  int plotShownStage = -2; std::string plotShownDesign;              // what's standing now
  V3 plotBoard{0.f, -1e9f, 0.f}; float plotBoardYaw = 0.f;           // its notice board: before it, off to the side of the door
  if (plotIdx >= 0 && terrain) {
    const HousePlaced &hp = world.houses[size_t(plotIdx)];
    const V3 side{hp.out.z, 0.f, -hp.out.x};
    plotBoard = hp.center + hp.out * (kHomeMaxD * 0.5f + 1.4f) + side * (kHomeMaxW * 0.5f - 0.6f);
    plotBoard.y = terrain->heightAt(plotBoard.x, plotBoard.z);
    plotBoardYaw = std::atan2(hp.out.x, hp.out.z);
  }
  bool nearPlot = false;  // by its board: E designs it (once your home is yours), then brings it what it wants
  auto applyPlot = [&](const HouseDesign &g0, int stage0) -> bool {
    if (plotIdx < 0 || !terrain) return false;
    const HouseDesign g = plotDesignClamp(g0);
    q.wait(); copyQ.wait();
    if (!world.rebuildPlot(g, stage0)) return false;
    WorldState &ws = world.state;
    if (const int bs = world.plotBakeSlot(); bs >= 0)
      q.memcpy(gWorld, stage(&ws.bakes[bs], sizeof ws.bakes[bs]), sizeof ws.bakes[bs], offsetof(WorldState, bakes) + sizeof(BakedSDFView) * size_t(bs));
    if (world.plotProp >= 0)
      q.memcpy(gWorld, stage(&ws.props[world.plotProp], sizeof(PropInstance)), sizeof(PropInstance), offsetof(WorldState, props) + sizeof(PropInstance) * size_t(world.plotProp));
    rebuildMesh();
    const HousePlaced &hp = world.houses[size_t(plotIdx)];
    const bool built = stage0 >= kHouseBuilt;
    auto putLight = [&](int k) { if (k >= 0 && k < ws.nLights) q.memcpy(gWorld, stage(&ws.lights[k], sizeof(PointLight)), sizeof(PointLight), offsetof(WorldState, lights) + sizeof(PointLight) * size_t(k)); };
    if (doorLantern0 >= 0 && doorLantern0 + plotIdx < ws.nLights) {  // the lantern beside the door: once there's a wall for it
      const V3 side{hp.out.z, 0.f, -hp.out.x}, lp = houseLantern(hp.info);
      PointLight &L = ws.lights[doorLantern0 + plotIdx];
      L.pos = hp.door + side * (lp.x - hp.info.doorX) + hp.out * (lp.z - hp.info.d * 0.5f) + V3{0.f, lp.y, 0.f}; L.postY = L.pos.y;
      L.radius = built ? 0.09f : 0.f; L.emit = built ? V3{1.f, 0.62f, 0.3f} * (60.f * 0.35f) : V3{0, 0, 0};
      putLight(doorLantern0 + plotIdx);
    }
    if (houseLight0 >= 0) {  // the lantern hanging inside (lit by the newcomers, like any villager's)
      PointLight &L = ws.lights[houseLight0 + plotIdx];
      L.pos = hp.center + V3{hp.out.z, 0.f, -hp.out.x} * (0.5f * (hp.info.midX0 + hp.info.midX1)) + V3{0.f, hp.info.h1 - 0.55f, 0.f}; L.postY = L.pos.y;
      putLight(houseLight0 + plotIdx);
    }
    q.wait();
    houseFurn.erase(std::remove_if(houseFurn.begin(), houseFurn.end(), [&](const HouseFurn &f) { return f.h == plotIdx; }), houseFurn.end());
    if (built) {
      houseFurn.push_back(furnishHouse(hp));
      if (crowd) crowd->setHomeSeats(plotIdx, {houseFurn.back().seat[0], houseFurn.back().seat[1]});
    }
    if (crowd) crowd->setHomeDoor(plotIdx, hp.door, hp.out, std::hypot(kHomeMaxW, kHomeMaxD) * 0.5f + 3.f);
    homeRebuilt = true;
    if (getenv("PVC_LIST_OBJ") || getenv("PVC_TALKLOG"))
      printf("plot rebuilt: stage %d, %.2f x %.2f, %zu traced triangles\n", stage0, g.w, g.d, world.tracedTris.size());
    return true;
  };
  // the stage the save says (village.plotStage: -1 none yet, 0..2 building the footings, walls, roof; 3 built) as a mesh stage
  auto plotMeshStage = [&]() { return village.plotStage < 0 ? kSiteStakes : village.plotStage >= kPlotStages ? kHouseBuilt : village.plotStage; };
  auto syncPlot = [&]() {  // the save's plot, standing (when it changed: a new day, a design chosen, a save loaded)
    if (plotIdx < 0) return;
    const int st = plotMeshStage();
    const std::string d = village.plotStage < 0 ? std::string() : village.plotDesign;
    if (st == plotShownStage && d == plotShownDesign) return;
    HouseDesign g = plotDesign0;
    if (!d.empty()) parseHouseDesign(d.c_str(), g);
    if (applyPlot(g, st)) { plotShownStage = st; plotShownDesign = d; }
  };
  // the home designer: open (from the workbench), build (pay, keep, step outside to see it), close (put it back)
  auto designOpenNow = [&](bool plot = false) {
    designOpen = true; craftOpen = false; designSel = 0; designWait = -1; designOrbit = 0.f; designPlot = plot;
    designOrig = designEdit = plot ? world.plotDesign : world.homeDesign;
    if (plot) designWait = 0;  // (the plot: the whole house shown, not its stakes)
  };
  auto designRowOk = [&](int r) { return !designPlot || r < 10 || r > 18; };  // (the plot's: no rooms, upper floor, wing or porch)
  auto designShown = [&]() { return designPlot ? world.plotDesign : world.homeDesign; };
  auto designClamp = [&](const HouseDesign &g) { return designPlot ? plotDesignClamp(g) : houseDesignClamp(g); };
  auto designPreview = [&](const HouseDesign &g) { if (designPlot) applyPlot(g, kHouseBuilt); else applyHomeDesign(g); };
  auto plotTotal = [&](float area, int item) {  // the new house's stone or firewood, all its stages
    int n = 0;
    for (int st = 0; st < kPlotStages; ++st) for (int k = 0; k < 2; ++k) if (plotItem(st, k) == item) n += plotNeed(st, k, area);
    return n;
  };
  auto designCost = [&](const HouseDesign &a, const HouseDesign &b) {
    auto area = [](const HouseDesign &g) { return g.w * g.d * (g.upper ? 2.f : 1.f) + (g.wing ? g.wingW * g.wingD : 0.f); };  // (both storeys)
    return homeBuildCost(area(a), area(b), !a.sameShape(b), a.chimney == 0 && b.chimney > 0, a.floor, b.floor, a.porch == 0 && b.porch > 0,
                         __builtin_popcount(unsigned(b.inner & ~a.inner)));
  };
  auto designClose = [&](bool keep) {
    designOpen = false; designWait = -1;
    if (designPlot) { designPlot = false; plotShownStage = -2; syncPlot(); return; }  // (the plot as the save has it again)
    if (!keep && world.homeDesign != designOrig) applyHomeDesign(designOrig);
  };
  auto designBuild = [&]() {
    if (designPlot) {  // the new house: staked out to this design; it goes up as you bring its stone and firewood
      const HouseDesign g = plotDesignClamp(designEdit);
      village.plotDesign = houseDesignText(g); village.plotArea = g.w * g.d;
      village.plotStage = 0; village.plotGot[0] = village.plotGot[1] = 0; village.plotReadyDay = -1;
      say("THE NEW HOUSE IS STAKED OUT - BRING " + village.plotWants() + " FOR ITS FOOTINGS", 5.f);
      designClose(true);
      return;
    }
    if (designEdit == designOrig) { designClose(false); return; }
    const Recipe c = designCost(designOrig, designEdit);
    if (!village.canMake(c)) { say("YOU NEED " + std::to_string(c.n[0]) + " FIREWOOD AND " + std::to_string(c.n[1]) + " STONE TO BUILD THAT", 3.f); return; }
    village.use(c);
    if (world.homeDesign != houseDesignClamp(designEdit)) applyHomeDesign(designEdit);
    const bool reshaped = !designOrig.sameShape(designEdit);
    village.homeDesign = houseDesignText(world.homeDesign); homeDesignShown = village.homeDesign;
    if (reshaped) {  // out of the door, to see it from the path
      village.homeBuiltDay = day;
      warp = true; warpTo = homeDoor + homeOut * 4.5f; warpTo.y = terrain ? terrain->heightAt(warpTo.x, warpTo.z) + 0.05f : homeDoor.y;
    }
    say(reshaped ? "YOUR HOME IS REBUILT - STEP BACK AND LOOK AT IT" : "YOUR HOME IS FRESHLY PAINTED", 4.f);
    designClose(true);
  };
  V3 wedAt{0.f, -1e9f, 0.f}; float wedYaw = 0.f;  // the wedding's arbor on the green (y -1e9: none today)
  std::array<int, 4> petLookNow{2, 1, 5, 3};  // your pets' coats for the items (pet.hpp: the dog's color and markings, the cat's)
  auto uploadItems = [&](V3 at, const Camera *view) {
    ItemsState is{};
    for (int k = 0; k < 4; ++k) is.petLook[k] = petLookNow[size_t(k)];
    V3 vf{0, 0, 1};
    if (view) { const float cp = std::cos(view->pitch); vf = {std::sin(view->yaw) * cp, std::sin(view->pitch), std::cos(view->yaw) * cp}; }
    // spot: a forage spot (>= 0), -1 the errand item, -2 the fire, -3 furniture, -4 the work to see, -5 your fishing float, -6 an animal
    auto scaleOf = [](int spot) { return spot == -7 ? kFurnScale * kWolfScale : spot >= 0 ? kPlantScale : spot == -2 ? kFireScale : spot == -5 ? kItemScale : spot <= -3 ? kFurnScale : kItemScale; };
    auto push = [&](float x, float y, float z, float yaw, int shape, int spot, float amt = 0.f) {
      if (is.n >= kMaxItems) return;
      if (view) {
        const float sc = scaleOf(spot), R = itemBound(shape, sc) * (spot == -7 ? kWolfScale : 1.f) + kItemCenterU * sc + 0.3f;
        const V3 d = V3{x, y + kItemCenterU * sc, z} - view->pos;
        const float l = len(d);
        if (l > R && dot(d, vf) < l * std::cos(std::min(1.5707f, 1.16f + std::asin(std::min(1.f, R / l))))) return;  // (1.16 rad: 66 degrees)
      }
      ItemState &it = is.it[is.n];
      it.pos = {x, y, z}; it.cosY = std::cos(yaw); it.sinY = std::sin(yaw); it.kind = shape;
      it.scale = scaleOf(spot); it.amt = amt; it.bound = itemBound(shape, it.scale) * (spot == -7 ? kWolfScale : 1.f);
      itemSpot[is.n++] = spot;
    };
    float x, z; int kind;
    for (int k = 0; k < kErrandMax; ++k)  // the errands' things to fetch (waiting ones' too)
      if (terrain && village.itemInWorld(x, z, kind, k)) {
        float a = 6.2832f * float(uint32_t(x * 131.f) * 2654435761u ^ uint32_t(z * 71.f)) / 4294967296.f;
        push(x, terrain->heightAt(x, z) - 0.01f, z, a, kind, -1);
      }
    for (const V3 &f : fires) if (std::hypot(at.x - f.x, at.z - f.z) < 90.f) push(f.x, f.y - 0.02f, f.z, 0.4f, 13, -2);  // the cooking fires
    if (wedAt.y > -1e8f) push(wedAt.x, wedAt.y, wedAt.z, wedYaw, kPieceShape[kPieceArbor], -4);  // a wedding today: the arbor on the green
    if (together.act == kSocCatch) push(ballP.x, ballP.y - 0.055f * kItemScale, ballP.z, 0.f, 46, -5);  // the ball in play
    if ((together.act == kSocPicnic || together.act == kSocGame) && together.spirit < 0) push(together.rug.x, together.rug.y + 0.005f, together.rug.z, together.rugYaw, 32, -3);  // the picnic blanket
    if (homeIdx >= 0 && village.homeOwned() && std::hypot(at.x - furn[0].p.x, at.z - furn[0].p.z) < 60.f) {
      int bits = 0;  // what's on the shelf (scene.hpp shape 21)
      for (int k = 1; k < kCraftCount; ++k) bits |= village.onShow[k] ? 1 << k : 0;
      for (const Furniture &f : furn) push(f.p.x, f.p.y, f.p.z, f.yaw, f.shape, -3, f.shape == 21 ? float(bits) : 0.f);  // the furniture at home
      if (village.onShow[0]) push(wreathP.x, wreathP.y, wreathP.z, wreathYaw, 22, -3);                                // the wreath over the door
      for (size_t k = 0; k < village.pieces.size(); ++k) {  // the furniture you made (the one carried: red where it can't go)
        const HomePiece &pc = village.pieces[k];
        const V3 w = homeC + homeSide * pc.x + homeOut * pc.z;
        if (pieceYard(pc.kind)) {  // out in the yard: on the ground (a gate swung as far open as it is)
          const float y = pc.placed && terrain ? terrain->heightAt(w.x, w.z) : carryY;
          push(w.x, y, w.z, homeYaw + pc.yaw, kPieceShape[pc.kind], -4, (k < gateSwing.size() ? gateSwing[k] : 0.f) + (pc.placed || carryOk ? 0.f : 2.f));
        } else
          push(w.x, pc.placed ? homeC.y : carryY, w.z, homeYaw + pc.yaw, kPieceShape[pc.kind], -3,
               pc.kind == kPieceClock ? std::floor(hour * 60.f) / 60.f + (pc.placed || carryOk ? 0.f : 100.f) : pc.placed || carryOk ? 0.f : 1.f);  // (the clock: its hands at the hour)
      }
      if (mealDish >= 0 && mealTable < int(village.pieces.size()) && village.pieces[size_t(mealTable)].placed) {
        // the meal (scene.hpp shape 34): the dish in the middle, a plate at the edge in front of each of you
        const HomePiece &t = village.pieces[size_t(mealTable)];
        const V3 tc = homeC + homeSide * t.x + homeOut * t.z;
        const float ty = homeYaw + t.yaw, top = homeC.y + 0.763f, e = std::min(mealEaten, 0.99f);
        const V3 ax{std::cos(ty), 0.f, -std::sin(ty)}, az{std::sin(ty), 0.f, std::cos(ty)};
        float plx[2], plz[2]; int np = 0;
        for (int c : {guestChair, mealChair}) {
          if (c < 0 || c >= int(village.pieces.size())) continue;
          const HomePiece &ch = village.pieces[size_t(c)];
          const V3 d = homeC + homeSide * ch.x + homeOut * ch.z - tc;
          float lx = dot(d, ax), lz = dot(d, az);
          if (std::fabs(lz) / 0.35f > std::fabs(lx) / 0.55f) { lz = std::copysign(0.23f, lz); lx = std::clamp(lx, -0.4f, 0.4f); }
          else { lx = std::copysign(0.42f, lx); lz = std::clamp(lz, -0.2f, 0.2f); }
          const V3 pp = tc + ax * lx + az * lz;
          push(pp.x, top, pp.z, ty, 34, -3, 20.f + float(mealDish) + e);  // (+20: a plate; scene.hpp shape 34)
          plx[np] = lx; plz[np++] = lz;
        }
        const float cand[3][2] = {{-0.25f, 0.f}, {0.33f, 0.06f}, {-0.02f, 0.05f}};  // the dish: where it's clearest of the plates (the jar's at 0.12 -0.05)
        int bc = 0; float bd = -1.f;
        for (int c = 0; c < 3; ++c) {
          float dm = 1e9f;
          for (int k = 0; k < np; ++k) dm = std::min(dm, std::hypot(cand[c][0] - plx[k], cand[c][1] - plz[k]));
          if (dm > bd + 0.03f) { bd = dm; bc = c; }
        }
        const V3 mid = tc + ax * cand[bc][0] + az * cand[bc][1];
        push(mid.x, top, mid.z, ty + 0.5f, 34, -3, float(mealDish) + e);
      }
    }
    for (const WorkThing &w : workThings)  // the crops, the woodpile, the fish rack
      if (std::hypot(at.x - w.p.x, at.z - w.p.z) < 90.f)
        push(w.p.x, w.p.y, w.p.z, w.yaw, w.shape, -4, w.shape == 17 ? (seasonOf(day) == kWinter ? 0.f : std::clamp((float(day) + hour / 24.f - w.sown) / kGrowDays, 0.f, 1.f)) : w.amt);
    if (seasonOf(day) >= kAutumn)  // the keepers' heaps: leaves, or snow
      for (const WorkThing &p : piles)
        if (p.amt > 0.01f && std::hypot(at.x - p.p.x, at.z - p.p.z) < 90.f) push(p.p.x, p.p.y, p.p.z, p.yaw, 33, -4, p.amt + (seasonOf(day) == kWinter ? 10.f : 0.f));
    if (crowd && terrain)  // the fishers' floats, out where their lines go (through the ice in winter)
      for (int i = 0; i < crowd->count(); ++i) {
        if (crowd->workPose(i) != kWorkFish) continue;
        const NpcBrain &b = crowd->brain(i);
        const V3 s0 = b.workSpot[b.workK], f0 = b.workFace[b.workK];
        const float fl = std::max(std::hypot(f0.x - s0.x, f0.z - s0.z), 0.1f), ux = (f0.x - s0.x) / fl, uz = (f0.z - s0.z) / fl;
        const float water = terrain->waterLevel();
        float t = 2.5f;  // out where it's a little deep, then a meter more (under the rod's tip)
        while (t < 6.f && water - terrain->heightAt(s0.x + ux * t, s0.z + uz * t) < 0.35f) t += 0.25f;
        const float fx = s0.x + ux * (t + 1.f), fz = s0.z + uz * (t + 1.f), depth = water - terrain->heightAt(fx, fz);
        if (t >= 6.f || depth < 0.35f || std::hypot(at.x - fx, at.z - fz) > 90.f) continue;
        const bool ice = snowCover > 0.45f && depth < 2.5f * snowCover - 0.6f;
        push(fx, water, fz, 0.f, 29, -5, ice ? 10.f : 0.006f * std::sin(hour * 63.f + float(i)));  // (the clock: about 2 rad/s)
      }
    static const int storyAll = getenv("PVC_STORYALL") ? atoi(getenv("PVC_STORYALL")) : 0;  // test aid: every story done (2: the second stories too)
    if (village.homeOwned())  // your garden: amt = crop (1 carrots, 2 tomatoes, 3 pumpkin) * 4 + 2 if watered today + growth
      for (size_t b = 0; b < gardenBeds.size() && b < village.garden.size(); ++b) {
        StoryThing &t = gardenBeds[b]; const GardenBed &g = village.garden[b];
        if (std::hypot(at.x - t.p.x, at.z - t.p.z) > 90.f) continue;
        if (!t.avoided && crowd) crowd->setAvoid(t.p, t.keepOut);  // (walked round once it's there)
        t.avoided = true;
        const float amt = g.crop < 0 ? 0.f : 4.f * float(g.crop - kItemCarrots + 1) + (g.watered == day ? 2.f : 0.f) + std::max(village.gardenGrowth(int(b), day), 0.01f);
        push(t.p.x, t.p.y, t.p.z, t.yaw, 28, -4, amt);
      }
    if (fishState != kFishOff && (fishState != kFishCast || fishT > 0.45f * kCastTime)) {  // the float (scene.hpp shape 29), bobbing; a bite pulls it under
      const float bob = fishState == kFishBite ? -0.045f * std::fabs(std::sin(fishT * 13.f)) - 0.02f
                      : fishIce ? 0.f : 0.006f * std::sin(fishT * 2.1f);
      push(fishAt.x, fishAt.y, fishAt.z, 0.f, 29, -5, (fishIce ? 10.f : 0.f) + (fishState == kFishBite ? 20.f : 0.f) + bob);
    }
    static const bool feastAll = getenv("PVC_FEAST") && atoi(getenv("PVC_FEAST"));  // test aid: every day
    if (feastAll || (isFeastDay(day) && hour >= 9.f && hour < 20.f))  // the feast tables: set out in the morning, cleared in the evening
      for (StoryThing &t : feastThings)
        if (std::hypot(at.x - t.p.x, at.z - t.p.z) < 90.f) push(t.p.x, t.p.y, t.p.z, t.yaw, t.shape, -4);
    for (size_t g = 0; g < stallThings.size(); ++g)  // market day: the stalls set out, the goods on them while there's some left
      for (size_t k = 0; k < stallThings[g].size(); ++k) {
        const StoryThing &t = stallThings[g][k];
        if (t.who < 0 || hour < kStallFrom - 0.5f || hour >= kMarketTo + 1.f || std::hypot(at.x - t.p.x, at.z - t.p.z) > 90.f) continue;
        const bool there = crowd && std::hypot(crowd->body(t.who).pos.x - t.p.x, crowd->body(t.who).pos.z - t.p.z) < 3.f;
        const bool goods = hour < kMarketTo && (there || hour >= kMarketFrom + 0.5f) &&
                           (village.stallLeft(day, t.who, 0) > 0 || (stallGood(village.job(t.who), seasonOf(day), 1) >= 0 && village.stallLeft(day, t.who, 1) > 0));
        push(t.p.x, t.p.y, t.p.z, t.yaw, 45, -4, (goods ? t.amt : 0.f) + 8.f * float(k % 4));
      }
    if (bridge.on) {  // the village project: the bridge as far as it's built, the site while it's going on
      const int built = std::min(village.projStage, kProjStages);
      if (built < 2 && bridge.decked) {  // a new game: the deck gone again (the jetties' kept)
        bridge.decked = false;
        decksUp.n = 0;
        if (crowd) crowd->clearDecks();
        for (const StoryThing &o : storyThings)
          if (o.decked) { decksUp.d[decksUp.n++] = jettyDeck(o.p, o.yaw); if (crowd) crowd->addDeck(decksUp.d[decksUp.n - 1]); }
        q.memcpy(gWorld, stage(&decksUp, sizeof decksUp), sizeof decksUp, offsetof(WorldState, decks));
      }
      if (built < kProjStages && bridge.roaded && crowd) {  // and the way round the lake again
        bridge.roaded = false;
        std::vector<std::vector<V3>> paths;
        for (auto &e : entries) if (e.path) paths.push_back(e.points);
        crowd->setRoads(paths);
      }
      if (built >= 2 && !bridge.decked && decksUp.n < kMaxDecks) {  // the deck laid: walked on
        bridge.decked = true;
        decksUp.d[decksUp.n++] = bridgeDeck();
        q.memcpy(gWorld, stage(&decksUp, sizeof decksUp), sizeof decksUp, offsetof(WorldState, decks));
        if (crowd) crowd->addDeck(decksUp.d[decksUp.n - 1]);
        if (getenv("PVC_LIST_OBJ") || getenv("PVC_NPCLOG")) printf("bridge deck laid\n");
      }
      if (built >= kProjStages && !bridge.roaded && crowd && terrain) {  // finished: the way to the next village goes over it
        bridge.roaded = true;
        std::vector<std::vector<V3>> paths;
        for (auto &e : entries) if (e.path) paths.push_back(e.points);
        std::vector<V3> from = bridge.from, to = bridge.to;  // (the ways the line gives, else straight to the nearest path point)
        V3 na = bridge.a, nb = bridge.b; float bf = 1e9f, bt = 1e9f;
        for (const auto &pl : paths)
          for (const V3 &pp : pl) {
            const float da = std::hypot(pp.x - bridge.a.x, pp.z - bridge.a.z), db = std::hypot(pp.x - bridge.b.x, pp.z - bridge.b.z);
            if (da < bf) { bf = da; na = pp; }
            if (db < bt) { bt = db; nb = pp; }
          }
        if (from.empty()) from = {na};
        if (to.empty()) to = {nb};
        std::vector<V3> way(from.rbegin(), from.rend());
        for (const V3 &p : {bridge.a - bridge.u * 1.f, bridge.a + bridge.u * 1.f, bridge.b - bridge.u * 1.f, bridge.b + bridge.u * 1.f}) way.push_back(p);
        way.insert(way.end(), to.begin(), to.end());
        paths.push_back(way);
        crowd->setRoads(paths);
      }
      if (std::hypot(at.x - bridge.mid.x, at.z - bridge.mid.z) < 150.f) {
        for (int k = 0; k < bridge.n && built >= 1; ++k) {
          const V3 c = bridge.a + bridge.u * (4.f + 8.f * float(k));
          push(c.x, bridge.y, c.z, bridge.yaw, 48, -4, float(built) + (k == bridge.n - 1 ? 4.f : 0.f));
        }
        if (village.projBuilding()) {
          float want = 0.f, got = 0.f;
          for (int k = 0; k < 2; ++k) if (kProj[village.projStage].item[k] >= 0) { want += float(kProj[village.projStage].n[k]); got += float(village.projGot[k]); }
          push(bridge.site.x, bridge.site.y, bridge.site.z, bridge.siteYaw, 49, -4, want > 0.f ? got / want : 0.f);
        }
      }
    }
    if (shop.on && village.shopOpen() && std::hypot(at.x - shop.c.x, at.z - shop.c.z) < 160.f) push(shop.c.x, shop.c.y, shop.c.z, shop.yaw, 66, -4);  // the tinker's workshop
    if (pump.on && village.pumpUp() && std::hypot(at.x - pump.p.x, at.z - pump.p.z) < 160.f) push(pump.p.x, pump.p.y, pump.p.z, pump.yaw, 68, -4);  // the village pump
    if (lab.on && std::hypot(at.x - lab.c.x, at.z - lab.c.z) < 180.f) push(lab.c.x, lab.c.y, lab.c.z, lab.yaw, 71, -4, village.cloneTank(day, hour));  // the lab (amt: a clone growing in it)
    if (shop.on && shop.forgeOk && village.forgeUp() && std::hypot(at.x - shop.forge.x, at.z - shop.forge.z) < 160.f)  // its forge: roaring while
      push(shop.forge.x, shop.forge.y, shop.forge.z, shop.yaw, 67, -4, hour > 9.5f && hour < 16.f ? 1.f : 0.f);          // the tinker works, banked after
    if (mill.on && village.millStage >= 0 && std::hypot(at.x - mill.o.x, at.z - mill.o.z) < 160.f) {  // the tinker's mill, as far as it stands
      const int built = std::min(village.millStage, kMillStages);
      if (built >= 1) push(mill.o.x, mill.o.y, mill.o.z, mill.yaw, 62, -4, float(built));
      if (village.millBuilding()) {
        float want = 0.f, got = 0.f;
        for (int k = 0; k < 2; ++k) if (kMill[village.millStage].item[k] >= 0) { want += float(kMill[village.millStage].n[k]); got += float(village.millGot[k]); }
        push(mill.site.x, mill.site.y, mill.site.z, mill.siteYaw, 49, -4, want > 0.f ? got / want : 0.f);
      }
    }
    if (plotIdx >= 0 && village.homeOwned() && !village.plotDone() && std::hypot(at.x - plotBoard.x, at.z - plotBoard.z) < 160.f) {  // the plot's board
      float want = 0.f, got = 0.f;
      for (int k = 0; k < 2 && village.plotBuilding(); ++k)
        if (plotItem(village.plotStage, k) >= 0) { want += float(plotNeed(village.plotStage, k, village.plotArea)); got += float(village.plotGot[k]); }
      push(plotBoard.x, plotBoard.y, plotBoard.z, plotBoardYaw, 49, -4, want > 0.f ? got / want : 0.f);
    }
    for (StoryThing &t : storyThings) {  // the boat, scarecrow, bench, flowers...: once their story is done
      const bool built = storyAll > int(t.second) || (t.second ? village.storyDone2(t.who) : village.storyDone(t.who));
      if (built && t.shape == 36 && !t.decked && decksUp.n < kMaxDecks) {  // a jetty: its deck is walked on, and the fisher works at its end
        t.decked = true;
        Deck &e = decksUp.d[decksUp.n++];
        e = jettyDeck(t.p, t.yaw);
        q.memcpy(gWorld, stage(&decksUp, sizeof decksUp), sizeof decksUp, offsetof(WorldState, decks));
        if (crowd) { crowd->addDeck(e); jettyWork(t); }
        if (getenv("PVC_LIST_OBJ") || getenv("PVC_NPCLOG")) printf("jetty deck at %.1f %.2f %.1f (along %.2f %.2f)\n", e.c.x, e.c.y, e.c.z, e.ux, e.uz);
      } else if (!built && t.decked) {  // gone again (a new game): the decks left, and the fisher's spot there
        t.decked = false;
        decksUp.n = 0; bridge.decked = false;  // (the bridge's, if laid, goes back next time)
        if (crowd) { crowd->clearDecks(); crowd->removeWorkSpot(t.who, jettyEnd(t)); }
        for (const StoryThing &o : storyThings)
          if (o.decked) { decksUp.d[decksUp.n++] = jettyDeck(o.p, o.yaw); if (crowd) crowd->addDeck(decksUp.d[decksUp.n - 1]); }
        q.memcpy(gWorld, stage(&decksUp, sizeof decksUp), sizeof decksUp, offsetof(WorldState, decks));
      }
      V3 tp = t.p; float tyaw = t.yaw, tamt = t.amt;
      if (t.shape == 23 && crowd) {  // the boat: the fisher told it's there; out on the lake, where it is now (rowing: oars out)
        if (built != t.boatSet && t.boardOk) { crowd->setBoat(t.who, built, t.p, t.yaw, t.board); t.boatSet = built; }
        bool rowing = false;
        if (crowd->boatOut(t.who, tp, tyaw, rowing)) tamt = rowing ? 1.f : 0.f;
      }
      if (built && std::hypot(at.x - tp.x, at.z - tp.z) < 90.f) {
        if (!t.avoided && t.keepOut > 0.f && crowd) crowd->setAvoid(t.p, t.keepOut);  // (from then on, walked round)
        t.avoided = true;
        push(tp.x, tp.y, tp.z, tyaw, t.shape, -4, tamt);
      }
    }
    {  // the villagers' furniture: the nearest 3 houses within 45 m (4 items each; the view cone culls the rest)
      static std::vector<std::pair<float, int>> near;
      near.clear();
      for (int h = 0; h < int(houseFurn.size()); ++h) {
        const float d = std::hypot(at.x - houseFurn[size_t(h)].c.x, at.z - houseFurn[size_t(h)].c.z);
        if (d < 45.f) near.push_back({d, h});
      }
      std::sort(near.begin(), near.end());
      for (size_t k = 0; k < near.size() && k < 3; ++k)
        for (const Furniture &f : houseFurn[size_t(near[k].second)].f) push(f.p.x, f.p.y, f.p.z, f.yaw, f.shape, -3);
    }
    static const char *test = getenv("PVC_ITEM");  // test aid: kind,x,z[,yaw degrees[,amt]], more after ';' (any mode; kind: an itemShape)
    for (const char *tp = test; tp && terrain; tp = strchr(tp, ';') ? strchr(tp, ';') + 1 : nullptr) {
      float ty = 0.f, ta = 0.f;
      const int got = sscanf(tp, "%d,%f,%f,%f,%f", &kind, &x, &z, &ty, &ta);
      const bool animal = (kind >= kCreatureShape0 && kind <= kCreatureShape0 + 2) || (kind >= 55 && kind <= 57);
      if (got >= 3) push(x, terrain->heightAt(x, z) - (animal ? 0.02f : 0.01f), z, ty * 0.0174533f, kind, animal ? -6 : -1, ta);
    }
    if (crowd && terrain) {  // remembrance stones, a row per village, facing its green (growing old: those who've passed on)
      std::vector<int> row(memSite.size(), 0);
      for (int i : village.passings) {
        const int g = crowd->groupOf(i);
        if (size_t(g) >= memSite.size() || memSite[size_t(g)].y < -1e8f) continue;
        const V3 d = memDir[size_t(g)], hm = crowd->group(g).home, out{d.z, 0.f, -d.x};  // (out: away from the green)
        const int k = row[size_t(g)]++ % 10;
        const V3 s = memSite[size_t(g)] + d * (1.2f * float(k % 5)) + out * (1.4f * float(k / 5));
        if (std::hypot(s.x - at.x, s.z - at.z) > 90.f) continue;
        push(s.x, terrain->heightAt(s.x, s.z) - 0.02f, s.z, std::atan2(hm.x - s.x, hm.z - s.z), 58, -3, float(i));  // (-3: at kFurnScale)
      }
    }
    if (petsOn && game) {  // your pets (and the strays), the stick in the air or on the ground
      for (const Pet &p : pets.pets)
        if (std::hypot(p.x - at.x, p.z - at.z) < 120.f) push(p.x, p.y + p.hop - 0.01f, p.z, p.yaw, 55 + p.kind, -6, p.pose());
      if (pets.stickOut) push(pets.stickX, pets.stickY, pets.stickZ, pets.stickYaw + 1.5708f, 57, -6);
    }
    if (!creatures.all.empty()) {  // the animals near you (before the plants: these come and go)
      static std::vector<int> nearC;
      creatures.nearest(at.x, at.z, 120.f, 16, nearC);
      for (int k : nearC) {
        const Creature &c = creatures.all[size_t(k)];
        push(c.x, c.y - 0.02f, c.z, c.yaw, creatureShapeOf(c.kind), c.kind == kWolf ? -7 : -6, c.pose());  // (-7: a wolf, the fox's shape bigger)
      }
    }
    if (game && !forage.spots.empty()) {
      static std::vector<int> near;
      forage.nearest(at.x, at.z, 40.f, day, view ? 4 * kMaxItems : kMaxItems - is.n, near);  // (the nearest in view, after culling)
      for (int k : near) {
        const ForageSpot &f = forage.spots[size_t(k)];
        if (isMined(f.kind)) push(f.x, f.y, f.z, f.yaw, 61, k, f.kind == kItemOre ? 1.f : 0.f);  // an outcrop (scene.hpp shape 61; amt 1: rust-streaked ore)
        else push(f.x, f.y, f.z, f.yaw, f.kind == kItemHerbs ? 12 : f.kind == kItemFirewood ? 41 : f.kind, k);  // herbs grow upright (shape 12); deadwood: shape 41
      }
    }
    if (is.n > 0) {  // a sphere around them all, and the grass trampled around each (a mask near the player)
      V3 lo = is.it[0].pos, hi = lo; float big = 0.f, rb = 0.f;
      for (int k = 0; k < is.n; ++k) {
        const V3 p = is.it[k].pos;
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)}; hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        big = std::max(big, is.it[k].scale); rb = std::max(rb, is.it[k].bound);
      }
      is.c = (lo + hi) * 0.5f + V3{0.f, kItemCenterU * big, 0.f};
      is.r = len(hi - lo) * 0.5f + rb + kItemCenterU * big + 0.05f;
      const float half = 0.5f * kTrampleN * kTrampleTexel;
      is.trampleX0 = std::floor((at.x - half) / 2.f) * 2.f; is.trampleZ0 = std::floor((at.z - half) / 2.f) * 2.f;
      for (int k = 0; k < is.n; ++k) {
        const V3 p = is.it[k].pos;
        if (itemSpot[k] == -3) continue;  // (indoors: no grass)
        const float rt = is.it[k].kind == 71 ? 4.3f : is.it[k].kind == 66 ? 2.3f : is.it[k].kind == 67 ? 1.3f : is.it[k].kind == 65 ? 1.25f : itemSpot[k] == -2 ? 1.1f : itemSpot[k] == -4 ? 1.f : itemSpot[k] < 0 ? 0.9f : 0.8f;  // (the workshop, the cart: their footprints)
        const int i0 = int(std::floor((p.x - rt - is.trampleX0) / kTrampleTexel)), i1 = int(std::floor((p.x + rt - is.trampleX0) / kTrampleTexel));
        const int j0 = int(std::floor((p.z - rt - is.trampleZ0) / kTrampleTexel)), j1 = int(std::floor((p.z + rt - is.trampleZ0) / kTrampleTexel));
        for (int jj = std::max(j0, 0); jj <= std::min(j1, kTrampleN - 1); ++jj)
          for (int ii = std::max(i0, 0); ii <= std::min(i1, kTrampleN - 1); ++ii) {
            const float cx = is.trampleX0 + (ii + 0.5f) * kTrampleTexel - p.x, cz = is.trampleZ0 + (jj + 0.5f) * kTrampleTexel - p.z;
            if (cx * cx + cz * cz < rt * rt) is.trample[(jj * kTrampleN + ii) >> 5] |= 1u << (ii & 31);
          }
      }
    }
    if (std::memcmp(&is, &itemsUp, sizeof is) == 0) return;
    itemsUp = is;
    q.memcpy(gWorld, stage(&itemsUp, sizeof itemsUp), sizeof itemsUp, offsetof(WorldState, items));
  };
  if (getenv("PVC_ITEM") || fireOn || homeIdx >= 0) uploadItems(cam.pos, getenv("PVC_ITEM") ? nullptr : &cam);  // (the game uploads them every frame)
  if (getenv("PVC_ITEM")) printf("Item: ground at %.2f\n", itemsUp.n > 0 ? itemsUp.it[0].pos.y : 0.f);
  if (getenv("PVC_LIST_OBJ") && crowd && terrain) {  // test aid: where fetch errands would put their items
    VillageCtx vc = villageCtx();
    for (int i = 0; i < crowd->count(); ++i)
      for (uint32_t h = 0; h < 3; ++h) {
        Errand e;
        bool ok = Village::placeItem(vc, i, talkHash(h * 7919u + uint32_t(i)), e);
        if (ok) printf("fetch %s: %s at %.1f %.1f (%.1f m from %s), ground %.2f\n", crowd->name(i), kErrandItems[e.item][0], e.ix, e.iz,
                       std::hypot(e.ix - vc.poiX[size_t(e.poi)], e.iz - vc.poiZ[size_t(e.poi)]), vc.pois[size_t(e.poi)].c_str(), terrain->heightAt(e.ix, e.iz));
        else printf("fetch %s: no clear spot\n", crowd->name(i));
      }
  }
  if (getenv("PVC_PATHCHECK") && terrain)  // test aid: each footpath's lowest point above the water and steepest slope, leg by leg
    for (auto &e : entries) {
      if (!e.path) continue;
      for (size_t k = 0; k + 1 < e.points.size(); ++k) {
        const V3 a = e.points[k], b = e.points[k + 1];
        const float L = std::max(std::hypot(b.x - a.x, b.z - a.z), 0.1f);
        float lo = 1e30f, steep = 0.f, prev = terrain->heightAt(a.x, a.z);
        for (float t = 2.f; t <= L; t += 2.f) {
          const float h = terrain->heightAt(a.x + (b.x - a.x) * t / L, a.z + (b.z - a.z) * t / L);
          lo = std::min(lo, h - terrain->waterLevel()); steep = std::max(steep, std::fabs(h - prev) / 2.f); prev = h;
        }
        printf("path leg %.0f,%.0f -> %.0f,%.0f: %.0f m, lowest %.2f m above the water, steepest %.2f%s\n", a.x, a.z, b.x, b.z, L, lo, steep,
               lo < 0.2f ? "  WET" : steep > 0.45f ? "  STEEP" : "");
      }
    }
  if (crowd) village.resize(crowd->count());
  if (crowd) for (const V3 &f : fires) crowd->setAvoid(f, 1.6f);
  std::vector<V3> groupFire;  // each village's fire (y -1e9: none), where it gathers
  if (crowd)
    for (int g = 0; g < crowd->groups(); ++g) {
      V3 f{0.f, -1e9f, 0.f};
      nearestFire(crowd->group(g).home.x, crowd->group(g).home.z, 60.f, f);
      groupFire.push_back(f);
    }
  // villagers at work (errand.hpp jobs, npc.hpp routine): where each works, found once from the terrain
  if (crowd && terrain && crowd->count() > 0) {
    auto tj = std::chrono::steady_clock::now();
    village.jobs.assign(size_t(crowd->count()), kJobNone);
    for (int g = 0; g < crowd->groups(); ++g) {  // each village shares out its own jobs
      std::vector<float> ages; std::vector<int> who;
      for (int i = 0; i < crowd->count(); ++i) if (crowd->groupOf(i) == g) { ages.push_back(crowd->age(i)); who.push_back(i); }
      const std::vector<int> j = assignJobs(ages, (terrainEntry ? terrainEntry->seed : 1u) + 977u * uint32_t(g));
      for (size_t k = 0; k < who.size(); ++k) village.jobs[size_t(who[k])] = j[k];
    }
    auto H = [&](float x, float z) { return terrain->heightAt(x, z); };
    const float water = terrain->waterLevel();
    auto clearOf = [&](float x, float z, float r) {  // away from props, houses and the fire
      if (nearFireAt(x, z, r + 1.f)) return false;
      for (int k = 0; k < world.state.nProps; ++k) {
        const PropInstance &pr = world.state.props[k];
        float dx = x - pr.pos.x, dz = z - pr.pos.z, rr = pr.radius + r;
        if (dx * dx + dz * dz < rr * rr) return false;
      }
      for (const HousePlaced &h : world.houses) {
        float dx = x - h.center.x, dz = z - h.center.z, rr = std::hypot(h.info.w, h.info.d) * 0.5f + r + 0.5f;
        if (dx * dx + dz * dz < rr * rr) return false;
      }
      return true;
    };
    // can be walked to from the green (the walk grid, npc.hpp; within it: 128 m)
    auto pathOk = [&](V3 from, float x, float z) {  // (on the walk grid of the village at `from`)
      const WalkGrid *g = crowd->gridAt(from.x, from.z);
      return g && g->inside(x, z) && g->reachable(from, V3{x, 0.f, z});
    };
    auto offPath = [&](float x, float z, float m) {  // farther than m from every footpath
      for (auto &e : entries) {
        if (!e.path) continue;
        for (size_t k = 0; k + 1 < e.points.size(); ++k) {
          const V3 a = e.points[k], b = e.points[k + 1];
          const float ux = b.x - a.x, uz = b.z - a.z, l2 = std::max(ux * ux + uz * uz, 1e-6f);
          const float t = std::clamp(((x - a.x) * ux + (z - a.z) * uz) / l2, 0.f, 1.f);
          if (std::hypot(x - a.x - ux * t, z - a.z - uz * t) < m) return false;
        }
      }
      return true;
    };
    std::vector<V3> taken;  // spots already given to someone
    auto apart = [&](float x, float z, float d) {
      for (V3 t : taken) if (std::hypot(t.x - x, t.z - z) < d) return false;
      return true;
    };
    // the spots for job jb of villager i (up to 4, and the points they face); 0: nowhere fits
    auto place = [&](int i, int jb, V3 *sp, V3 *fc) {
      const NpcBrain &b = crowd->brain(i);
      const V3 c = b.home;  // the middle of the green
      int n = 0;
      if (jb == kJobFisher) {  // the nearest lake shore (dry ground, water a few meters out), up to 3 spots along it
        for (float r = 8.f; r < 300.f && n < 3; r += 2.f)
          for (int a = 0; a < 96 && n < 3; ++a) {
            const float an = 6.2831853f * a / 96.f, x = c.x + r * std::cos(an), z = c.z + r * std::sin(an), h = H(x, z);
            if (h < water + 0.5f || h > water + 1.8f || !terrain->clearSpot(x, z, 0.3f, 0.9f) || !clearOf(x, z, 0.8f) || !apart(x, z, 8.f)) continue;
            bool near = n == 0;  // more spots: along the same shore, apart
            for (int k = 0; k < n; ++k) near = near || std::hypot(x - sp[k].x, z - sp[k].z) < 20.f;
            for (int k = 0; k < n; ++k) near = near && std::hypot(x - sp[k].x, z - sp[k].z) > 4.f;
            if (!near) continue;
            float lo = 1e30f, la = 0.f;
            for (int k = 0; k < 16; ++k) {
              const float ka = 6.2831853f * k / 16.f, hw = H(x + 2.4f * std::cos(ka), z + 2.4f * std::sin(ka));
              if (hw < lo) { lo = hw; la = ka; }
            }
            if (lo > water - 0.2f) continue;
            // a lake, not a puddle in a pit: water at least 6 m out, and steep banks on one side at most
            if (H(x + 6.f * std::cos(la), z + 6.f * std::sin(la)) > water - 0.05f) continue;
            int bank = 0;
            for (int k = 0; k < 8; ++k) bank += H(x + 3.f * std::cos(0.785f * k), z + 3.f * std::sin(0.785f * k)) >= h + 1.2f;
            if (bank > 1) continue;
            if (!pathOk(c, x, z)) continue;  // walkable from the green
            sp[n] = {x, h, z}; fc[n] = {x + 8.f * std::cos(la), h, z + 8.f * std::sin(la)}; ++n;
          }
      } else if (jb == kJobFarmer) {  // a flat open strip: a furrow of 4 spots, 1.3 m apart
        for (int t = 0; t < 400 && !n; ++t) {
          const uint32_t h = talkHash(uint32_t(i) * 7717u + uint32_t(t) * 31u);
          const float an = 6.2831853f * (h & 1023u) / 1024.f, r = 15.f + 30.f * ((h >> 10) & 1023u) / 1024.f;
          const float ra = 6.2831853f * ((h >> 20) & 1023u) / 1024.f, dx = std::cos(ra), dz = std::sin(ra);
          bool ok = true;
          for (int k = 0; k < 4 && ok; ++k) {
            const float x = c.x + r * std::cos(an) + dx * 1.3f * k, z = c.z + r * std::sin(an) + dz * 1.3f * k;
            ok = terrain->clearSpot(x, z, 1.2f, 0.3f) && clearOf(x, z, 1.5f) && apart(x, z, 6.f) && offPath(x, z, 3.f) && (k > 0 || pathOk(c, x, z));
            if (ok) { sp[k] = {x, H(x, z), z}; fc[k] = {x + dx * 6.f, sp[k].y, z + dz * 6.f}; }
          }
          if (ok) n = 4;
        }
      } else if (jb == kJobWoodcutter) {  // the nearest oak (else any tree) a little way out: stand at its trunk, facing it
        float best = 1e30f;
        for (int pass = 0; pass < 2 && !n; ++pass)
          for (const TerrainCell &tc : terrain->hostCells) {
            if (pass == 0 ? tc.type != kObjOak : !(tc.type == kObjPine || tc.type == kObjBirch)) continue;
            const float d = std::hypot(tc.x - c.x, tc.z - c.z);
            if (d < 12.f || d > 120.f || d >= best) continue;
            const float ux = (c.x - tc.x) / d, uz = (c.z - tc.z) / d, st = 0.25f * tc.size + 0.72f;
            const float x = tc.x + ux * st, z = tc.z + uz * st, h = H(x, z);
            if (h < water + 0.4f || std::fabs(h - H(tc.x, tc.z)) > 0.6f || !clearOf(x, z, 0.8f) || !apart(x, z, 5.f) || !pathOk(c, x, z)) continue;
            best = d; sp[0] = {x, h, z}; fc[0] = {tc.x, h, tc.z}; n = 1;
          }
      } else if (jb == kJobKeeper) {  // round the green
        for (int t = 0; t < 16 && n < 4; ++t) {
          const float an = 6.2831853f * (t * 0.25f + 0.13f * (t / 4)), r = b.radius * 0.45f;
          const float x = c.x + r * std::cos(an), z = c.z + r * std::sin(an);
          if (!clearOf(x, z, 0.8f) || !apart(x, z, 2.f)) continue;
          sp[n] = {x, H(x, z), z}; fc[n] = {x - 4.f * std::sin(an), sp[n].y, z + 4.f * std::cos(an)}; ++n;
        }
      }
      return n;
    };
    for (int i = 0; i < crowd->count(); ++i) {
      if (village.job(i) == kJobNone) continue;
      V3 sp[4], fc[4]; int n = 0, jb = kJobNone;
      for (int t = 0; t < kJobKinds - 1 && !n; ++t) {  // no room for that job here: the next one
        jb = 1 + (village.job(i) - 1 + t) % (kJobKinds - 1);
        n = place(i, jb, sp, fc);
      }
      if (!n) jb = kJobNone;
      village.jobs[size_t(i)] = jb;
      for (int k = 0; k < n; ++k) taken.push_back(sp[k]);
      crowd->setJob(i, jobPose(jb, seasonOf(day)), kJobHours[jb][0], kJobHours[jb][1], sp, fc, n);
      crowd->setLoads(i, n ? jobLoad(jb, seasonOf(day), false) : 0, n ? jobLoad(jb, seasonOf(day), true) : 0);
      if (getenv("PVC_CARRY")) crowd->carryHome(i, std::max(atoi(getenv("PVC_CARRY")) - 10, 0));  // (test aid: every worker at work, their load in their arms; 1x: load x)
      jobPlace.resize(size_t(crowd->count()));
      for (int k = 0; k < n; ++k) { jobPlace[size_t(i)].sp[k] = sp[k]; jobPlace[size_t(i)].fc[k] = fc[k]; }
      jobPlace[size_t(i)].n = n;
      if (getenv("PVC_LIST_OBJ") || getenv("PVC_NPCLOG")) {
        const V3 c = crowd->brain(i).home;
        printf("job %s: %s, %d spots, first at %.1f %.1f %.1f facing %.1f %.1f (%.0f m from the green)\n", crowd->name(i), n ? kJobName[jb] : "none", n,
               sp[0].x, sp[0].y, sp[0].z, fc[0].x, fc[0].z, n ? std::hypot(sp[0].x - c.x, sp[0].z - c.z) : 0.f);
      }
    }
    // the remembrance stones (growing old, settleAge): a quiet spot just off each green, a row along its edge
    memSite.assign(size_t(crowd->groups()), V3{0.f, -1e9f, 0.f}); memDir.assign(size_t(crowd->groups()), V3{1.f, 0.f, 0.f});
    for (int g = 0; g < crowd->groups(); ++g) {
      const V3 c = crowd->group(g).home; bool found = false;
      for (float r = crowd->group(g).radius * 0.8f + 3.f; r < crowd->group(g).radius + 30.f && !found; r += 1.5f)
        for (int a = 0; a < 48 && !found; ++a) {
          const float an = 6.2831853f * (float(a) + 0.5f * float(g)) / 48.f, x = c.x + r * std::cos(an), z = c.z + r * std::sin(an);
          const V3 tg{-std::sin(an), 0.f, std::cos(an)};
          bool ok = true;  // room for two rows of 5 stones along the edge (the second behind, away from the green)
          for (int k = 0; k < 10 && ok; ++k) {
            const float sx = x + tg.x * 1.2f * float(k % 5) + std::cos(an) * 1.4f * float(k / 5), sz = z + tg.z * 1.2f * float(k % 5) + std::sin(an) * 1.4f * float(k / 5);
            ok = terrain->clearSpot(sx, sz, 0.8f, 0.35f) && H(sx, sz) > water + 0.6f && clearOf(sx, sz, 1.2f) && apart(sx, sz, 3.f) && offPath(sx, sz, 2.f);
          }
          if (!ok || !pathOk(c, x, z)) continue;
          memSite[size_t(g)] = V3{x, H(x, z), z}; memDir[size_t(g)] = tg; found = true;
          for (int k = 0; k < 10; ++k) taken.push_back(V3{x + tg.x * 1.2f * float(k % 5) + std::cos(an) * 1.4f * float(k / 5), 0.f, z + tg.z * 1.2f * float(k % 5) + std::sin(an) * 1.4f * float(k / 5)});
        }
      if (getenv("PVC_LIST_OBJ")) printf("memorial %d: %.1f %.1f %.1f\n", g, memSite[size_t(g)].x, memSite[size_t(g)].y, memSite[size_t(g)].z);
    }
    // the work to see (WorkThing): beside each farmer's furrow, by the fire, behind each fisher
    const float now = float(day) + hour / 24.f;
    auto addThing = [&](V3 p, float yaw, int shape, float amt, int who, float sown, float keepOut) {
      p.y = H(p.x, p.z) - 0.02f;
      if (getenv("PVC_WORKFULL")) amt = shape == 18 ? kPileMax : shape == 19 ? kRackMax : amt;  // test aid: a full woodpile and rack
      workThings.push_back({p, yaw, shape, amt, who, sown});
      taken.push_back(p);
      crowd->setAvoid(p, keepOut);  // (no wandering into it, and the walk grid goes round)
      if (getenv("PVC_LIST_OBJ") || getenv("PVC_NPCLOG")) printf("work thing %d for %s at %.1f %.1f\n", shape, crowd->name(who), p.x, p.z);
    };
    for (int i = 0; i < crowd->count(); ++i) {
      const NpcBrain &b = crowd->brain(i);
      V3 ownFire{}; const bool ownFireOn = nearestFire(b.home.x, b.home.z, 60.f, ownFire);  // their village's fire
      const int jb = village.job(i);
      if (jb == kJobFarmer && b.nWork == 4) {  // four beds along the furrow, on whichever side is clear
        const float ax = b.workSpot[3].x - b.workSpot[0].x, az = b.workSpot[3].z - b.workSpot[0].z, al = std::max(std::hypot(ax, az), 0.1f);
        const float ux = ax / al, uz = az / al;
        for (int side = 1; side >= -1; side -= 2) {
          V3 c[4]; bool ok = true;
          for (int k = 0; k < 4 && ok; ++k) {
            c[k] = b.workSpot[k] + V3{-uz * 1.15f * side, 0.f, ux * 1.15f * side};
            ok = terrain->clearSpot(c[k].x, c[k].z, 0.7f, 0.3f) && clearOf(c[k].x, c[k].z, 0.7f) && offPath(c[k].x, c[k].z, 1.5f);
          }
          if (!ok) continue;
          for (int k = 0; k < 4; ++k) addThing(c[k], -std::atan2(uz, ux), 17, 0.f, i, now - kGrowDays * (0.25f + 0.3f * k), 0.75f);  // (one ripe)
          break;
        }
      } else if (jb == kJobFisher && b.nWork > 0) {  // a few meters up the bank, facing the water
        const V3 s0 = b.workSpot[0], f0 = b.workFace[0];
        const float fl = std::max(std::hypot(f0.x - s0.x, f0.z - s0.z), 0.1f), ux = (f0.x - s0.x) / fl, uz = (f0.z - s0.z) / fl;
        bool done = false;
        for (float back = 2.f; back < 5.f && !done; back += 0.5f)
          for (int side = 0; side < 3 && !done; ++side) {
            const float sd = side == 0 ? 0.f : side == 1 ? 1.2f : -1.2f, x = s0.x - ux * back - uz * sd, z = s0.z - uz * back + ux * sd;
            if (H(x, z) < water + 0.4f || !terrain->clearSpot(x, z, 0.8f, 0.4f) || !clearOf(x, z, 0.9f) || !apart(x, z, 1.5f)) continue;
            addThing({x, 0.f, z}, std::atan2(ux, uz), 19, 0.f, i, 0.f, 0.9f); done = true;
          }
      } else if (jb == kJobWoodcutter && ownFireOn && std::hypot(ownFire.x - fireP.x, ownFire.z - fireP.z) < 1.f && std::none_of(workThings.begin(), workThings.end(), [](const WorkThing &w) { return w.shape == 18; })) {
        bool done = false;  // by the fire, its logs' cut ends towards it
        for (float r = 3.4f; r < 5.5f && !done; r += 0.8f)
          for (int a = 0; a < 16 && !done; ++a) {
            const float an = 6.2831853f * (a + 0.5f) / 16.f, x = ownFire.x + r * std::cos(an), z = ownFire.z + r * std::sin(an);
            if (!terrain->clearSpot(x, z, 0.9f, 0.35f) || !clearOf(x, z, 1.f) || !apart(x, z, 1.8f) || !offPath(x, z, 1.2f)) continue;
            addThing({x, 0.f, z}, std::atan2(ownFire.x - x, ownFire.z - z), 18, 9.f, i, 0.f, 1.1f); done = true;
          }
      }
    }
    for (int i = 0; i < crowd->count() && i < int(jobPlace.size()); ++i) {  // the keepers' heaps: 1.1 m ahead of each spot
      if (village.job(i) != kJobKeeper) continue;
      const JobPlace &jp = jobPlace[size_t(i)];
      for (int k = 0; k < jp.n; ++k) {
        const float fx = jp.fc[k].x - jp.sp[k].x, fz = jp.fc[k].z - jp.sp[k].z, fl = std::max(std::hypot(fx, fz), 0.1f);
        const float x = jp.sp[k].x + fx / fl * 1.1f, z = jp.sp[k].z + fz / fl * 1.1f;
        if (!terrain->clearSpot(x, z, 0.5f, 0.4f) || nearFireAt(x, z, 2.f)) continue;
        piles.push_back({V3{x, H(x, z) - 0.03f, z}, 6.2831853f * float(talkHash(uint32_t(i) * 31u + uint32_t(k)) & 1023u) / 1024.f, 33, 0.f, i, 0.f});
      }
    }
    // the story things (StoryThing): a spot for each, kept for when it's done
    auto propsClear = [&](float x, float z, float r, const HousePlaced *own = nullptr) {  // own: that house's prop doesn't count
      for (int k = 0; k < world.state.nProps; ++k) {
        const PropInstance &pr = world.state.props[k];
        if (own && std::hypot(pr.pos.x - own->center.x, pr.pos.z - own->center.z) < 0.5f) continue;
        if (std::hypot(x - pr.pos.x, z - pr.pos.z) < pr.radius + r) return false;
      }
      return true;
    };
    auto addStory = [&](V3 p, float yaw, int shape, int who, float keepOut) {
      storyThings.push_back({p, yaw, shape, who, keepOut, false});
      taken.push_back(p);
      if (getenv("PVC_LIST_OBJ") || getenv("PVC_NPCLOG")) printf("story thing %d for %s (%d) at %.1f %.1f (ground %.2f)\n", shape, crowd->name(who), who, p.x, p.z, p.y);
    };
    {
      const VillageCtx vc = villageCtx();
      for (int i = 0; i < crowd->count(); ++i) {
        const NpcBrain &b = crowd->brain(i);
        V3 ownFire{}; const bool ownFireOn = nearestFire(b.home.x, b.home.z, 60.f, ownFire);  // their village's fire
        const int st = village.storyKind(vc, i);
        bool done = false;
        if (st == kStoryBoat && b.nWork > 0) {  // moored off the fisher's spot, along the shore, in water deep enough all along it
          const V3 s0 = b.workSpot[0], f0 = b.workFace[0];
          const float fl = std::max(std::hypot(f0.x - s0.x, f0.z - s0.z), 0.1f), fx = (f0.x - s0.x) / fl, fz = (f0.z - s0.z) / fl;
          // first out the way they face; then (if that water's a pool, with no open water joined to it) round them
          // to 60 m, wherever there's water joined to the open lake (rowed out across later, lake.hpp), a few
          // meters off a bank (the lakes shelve: they wade out to it)
          WaterNav nav; nav.build(H, water, s0.x, s0.z, 130.f);
          std::vector<std::vector<V3>> routes;
          for (int pass = 0; pass < 2 && !done; ++pass) {
            struct Try { float x, z, ux, uz; };
            std::vector<Try> tries;
            if (pass == 0)
              for (float out = 3.5f; out < 9.f; out += 0.5f)
                for (float sd : {0.f, 1.5f, -1.5f}) tries.push_back({s0.x + fx * out - fz * sd, s0.z + fz * out + fx * sd, fx, fz});
            else
              for (float r = 3.f; r <= 60.f; r += 1.f)
                for (int a = 0; a < 32; ++a) {
                  const float an = 6.2831853f * (a + 0.5f * (int(r) & 1)) / 32.f;
                  tries.push_back({s0.x + r * std::cos(an), s0.z + r * std::sin(an), std::cos(an), std::sin(an)});
                }
            for (const Try &tr : tries) {
              const float x = tr.x, z = tr.z, ux = tr.ux, uz = tr.uz;
              bool ok = true;
              for (int k = -2; k <= 2 && ok; ++k)
                for (int w = -1; w <= 1 && ok; ++w)
                  ok = H(x - uz * 0.6f * k + ux * 0.5f * w, z + ux * 0.6f * k + uz * 0.5f * w) < water - (pass ? 0.3f : 0.35f);
              if (!ok) continue;
              bool shore = pass == 0;  // (round them: close to a bank, where it's got into)
              for (int k = 0; k < 16 && !shore; ++k) shore = H(x + 5.f * std::cos(0.3927f * k), z + 5.f * std::sin(0.3927f * k)) > water + 0.05f;
              if (!shore) continue;
              if (!nav.search(x, z)) continue;
              routes = nav.spots(8, 15.f, 40.f, water - 0.12f);
              if (routes.empty() && pass == 1) continue;  // (out the way they face: there even if it's a pool, as before)
              // where the fisher gets in: the nearest dry spot ashore they can walk to (walkgrid.hpp npcFree: 0.15 m up), beside the boat
              V3 board{}; float best = 1e30f;
              for (float r = 1.f; r <= 6.f; r += 0.25f)
                for (int a = 0; a < 32; ++a) {
                  const float an = 6.2831853f * a / 32.f, bx = x + r * std::cos(an), bz = z + r * std::sin(an), hb = H(bx, bz);
                  if (hb < water + 0.25f || hb > water + 0.8f || r >= best || !crowd->reachable(s0, V3{bx, hb, bz})) continue;
                  board = {bx, hb, bz}; best = r;
                }
              if (best > 1e29f && pass == 1) continue;
              addStory({x, water - 0.12f, z}, -std::atan2(ux, -uz), 23, i, 0.f); done = true;
              StoryThing &bt = storyThings.back();
              bt.routes = routes; bt.board = board; bt.boardOk = best < 1e29f;
              if (!bt.boardOk) bt.routes.clear();  // (no getting in: it stays moored)
              if (getenv("PVC_LIST_OBJ") || getenv("PVC_NPCLOG"))
                printf("boat: got into from %.1f %.1f (%s, %.1f m); %zu ways out to open water\n", bt.board.x, bt.board.z, bt.boardOk ? "ok" : "none", best, bt.routes.size());
              break;
            }
            if (pass == 0 && done && storyThings.back().routes.empty()) {  // a pool: try for joined water round them instead
              storyThings.pop_back(); taken.pop_back(); done = false;
            }
          }
          if (!done) {  // nowhere joined to open water: moored out the way they face, as before (no trips out)
            for (float out = 3.5f; out < 9.f && !done; out += 0.5f)
              for (int side = 0; side < 3 && !done; ++side) {
                const float sd = side == 0 ? 0.f : side == 1 ? 1.5f : -1.5f, x = s0.x + fx * out - fz * sd, z = s0.z + fz * out + fx * sd;
                bool ok = true;
                for (int k = -2; k <= 2 && ok; ++k)
                  for (int w = -1; w <= 1 && ok; ++w)
                    ok = H(x - fz * 0.6f * k + fx * 0.5f * w, z + fx * 0.6f * k + fz * 0.5f * w) < water - 0.35f;
                if (ok) { addStory({x, water - 0.12f, z}, -std::atan2(fx, -fz), 23, i, 0.f); done = true; }
              }
          }
        } else if (st == kStoryScarecrow) {  // a little past either end of the crop beds, facing the green
          std::vector<V3> beds;
          for (const WorkThing &w : workThings) if (w.shape == 17 && w.who == i) beds.push_back(w.p);
          if (beds.size() >= 2) {
            const V3 a = beds.front(), e = beds.back();
            const float al = std::max(std::hypot(e.x - a.x, e.z - a.z), 0.1f), ux = (e.x - a.x) / al, uz = (e.z - a.z) / al;
            for (float far = 1.5f; far < 4.f && !done; far += 0.5f)
              for (int end = 0; end < 2 && !done; ++end) {
                const V3 o = end ? a : e; const float sg = end ? -1.f : 1.f, x = o.x + ux * far * sg, z = o.z + uz * far * sg;
                if (!terrain->clearSpot(x, z, 0.6f, 0.4f) || !clearOf(x, z, 0.6f) || !apart(x, z, 1.2f) || !offPath(x, z, 1.2f)) continue;
                addStory({x, H(x, z) - 0.02f, z}, std::atan2(b.home.x - x, b.home.z - z), 24, i, 0.5f); done = true;
              }
          }
        } else if (st == kStoryBench && ownFireOn) {  // by the fire, facing it, inside the ring where everyone stands on lantern night
          for (float r = 2.6f; r < 3.3f && !done; r += 0.3f)
            for (int a = 0; a < 16 && !done; ++a) {
              const float an = 6.2831853f * (a + 0.25f) / 16.f, x = ownFire.x + r * std::cos(an), z = ownFire.z + r * std::sin(an);
              if (!terrain->clearSpot(x, z, 0.9f, 0.3f) || !propsClear(x, z, 1.f) || !apart(x, z, 2.f) || !offPath(x, z, 1.f)) continue;
              addStory({x, H(x, z) - 0.02f, z}, std::atan2(ownFire.x - x, ownFire.z - z), 25, i, 0.9f); done = true;
            }
        } else if (st == kStoryFriends) {  // beside the door of the house they live in, along its wall
          const HousePlaced *hp = nullptr; float best = 4.f;
          for (const HousePlaced &h : world.houses)
            if (!h.home && std::hypot(h.door.x - b.door.x, h.door.z - b.door.z) < best) { best = std::hypot(h.door.x - b.door.x, h.door.z - b.door.z); hp = &h; }
          if (hp) {
            const V3 out = hp->out, sdv{out.z, 0.f, -out.x};
            for (int k = 0; k < 4 && !done; ++k) {
              const float sg = k & 1 ? -1.f : 1.f, along = 1.5f + 0.4f * (k >> 1);
              const float x = hp->door.x + out.x * 0.75f + sdv.x * along * sg, z = hp->door.z + out.z * 0.75f + sdv.z * along * sg;
              if (!terrain->clearSpot(x, z, 0.5f, 0.3f) || !propsClear(x, z, 0.6f, hp) || nearFireAt(x, z, 3.f)) continue;
              addStory({x, H(x, z) - 0.02f, z}, -std::atan2(sdv.z, sdv.x), 26, i, 0.6f); done = true;
            }
          }
        }
        else if (st == kStorySignpost && ownFireOn) {  // beside a footpath near the green, facing the fire; its arms point to three places
          for (int pass = 0; pass < 2 && !done; ++pass)  // (beside a path if there's room; else anywhere off the paths)
            for (float r = 7.f; r < 16.f && !done; r += 1.f)
              for (int a = 0; a < 24 && !done; ++a) {
                const float an = 6.2831853f * (a + 0.5f) / 24.f, x = ownFire.x + r * std::cos(an), z = ownFire.z + r * std::sin(an);
                if (!terrain->clearSpot(x, z, 0.5f, 0.3f) || !clearOf(x, z, 0.9f) || !apart(x, z, 2.f) || !offPath(x, z, 0.9f) || (pass == 0 && offPath(x, z, 2.2f))) continue;
                const float yaw = std::atan2(ownFire.x - x, ownFire.z - z);
                std::vector<std::pair<float, float>> by;  // the places, nearest first (20 m or more away): their bearings
                for (const Poi &pp : pois) { const float dd = std::hypot(pp.p.x - x, pp.p.z - z); if (dd > 20.f) by.push_back({dd, std::atan2(pp.p.x - x, pp.p.z - z)}); }
                std::sort(by.begin(), by.end());
                std::vector<float> arms;
                for (auto &[dd, b] : by) {  // three, at least 40 degrees apart
                  bool ok = true;
                  for (float o : arms) ok = ok && std::fabs(std::remainder(b - o, 6.2831853f)) > 0.7f;
                  if (ok && arms.size() < 3) arms.push_back(b);
                }
                while (arms.size() < 3) arms.push_back(yaw + 3.1415927f + 1.2f * float(arms.size()));  // (too few places: along the path)
                int bits = 0;
                for (int k = 0; k < 3; ++k) bits |= (int(std::round(std::remainder(arms[size_t(k)] - yaw, 6.2831853f) / 6.2831853f * 32.f)) & 31) << (5 * k);
                addStory({x, H(x, z) - 0.02f, z}, yaw, 35, i, 0.5f); storyThings.back().amt = float(bits); done = true;
              }
        }
        if (st >= 0 && !done && (getenv("PVC_LIST_OBJ") || getenv("PVC_NPCLOG"))) printf("story thing for %s: no room\n", crowd->name(i));
        // their second story's (scene.hpp shapes 36-40)
        bool done2 = false;
        auto addStory2 = [&](V3 p, float yaw, int shape, float keepOut) {
          addStory(p, yaw, shape, i, keepOut); storyThings.back().second = true; done2 = true;
        };
        if (st == kStoryBoat && b.nWork > 0) {  // a jetty from the shore beside the fisher's spot (or their boat's, on the open lake), out past the boat
          const StoryThing *boat = nullptr;
          for (const StoryThing &t : storyThings) if (t.who == i && t.shape == 23) boat = &t;
          for (int near = boat && boat->boardOk && !boat->routes.empty() ? 1 : 0; near >= 0 && !done2; --near) {  // (a flat shore by the boat: by their spot)
          const bool byBoat = near == 1;
          const V3 s0 = byBoat ? boat->board : b.workSpot[0], f0 = byBoat ? boat->p : b.workFace[0];
          const float fl = std::max(std::hypot(f0.x - s0.x, f0.z - s0.z), 0.1f), ux = (f0.x - s0.x) / fl, uz = (f0.z - s0.z) / fl;
          // where to try: beside the fisher's spot, out the way they face; then round the lake within 12 m of it, out
          // the way the bank goes down (first a spot the fisher can walk onto it from, then any)
          struct Try { float ox, oz, ux, uz; };
          std::vector<Try> tries;
          for (float sd : {1.8f, -1.8f, 2.6f, -2.6f, 3.4f, -3.4f, 4.2f, -4.2f}) tries.push_back({s0.x - uz * sd, s0.z + ux * sd, ux, uz});
          for (float r = 3.f; r <= 12.f; r += 1.5f)
            for (int a = 0; a < 32; ++a) {
              const float an = 6.2831853f * (a + 0.5f * (int(r) & 1)) / 32.f, x = s0.x + r * std::cos(an), z = s0.z + r * std::sin(an);
              if (H(x, z) < water + 0.3f || H(x, z) > water + 1.2f) continue;  // (on the bank, a little above the water)
              float lo = 1e30f, la = 0.f;
              for (int k = 0; k < 16; ++k) {
                const float ka = 6.2831853f * k / 16.f, hw = H(x + 2.f * std::cos(ka), z + 2.f * std::sin(ka));
                if (hw < lo) { lo = hw; la = ka; }
              }
              if (lo < water - 0.05f) tries.push_back({x, z, std::cos(la), std::sin(la)});
            }
          for (int pass = 0; pass < 2 && !done2; ++pass)
          for (const Try &tr : tries) {
            const float ox = tr.ox, oz = tr.oz, ux = tr.ux, uz = tr.uz;
            float t0 = -9.f;  // the land end: where the bank comes down to the deck's height
            const float tFrom = byBoat ? -4.f : -1.f;  // (by the boat: from low on the bank, so from further back)
            for (float t = tFrom; t < 6.f && t0 < -5.f; t += 0.1f) if (H(ox + ux * t, oz + uz * t) < water + 0.3f) t0 = t;
            if (t0 < tFrom + 0.1f) continue;
            const float x0 = ox + ux * t0, z0 = oz + uz * t0;
            bool ok = clearOf(x0, z0, 0.6f) && apart(x0, z0, 1.f);  // room at the land end; over water from a meter out, deep enough at the end
            for (float t = byBoat ? 3.2f : 1.2f; t <= 4.4f; t += 0.4f) ok = ok && H(x0 + ux * t, z0 + uz * t) < water - 0.05f;  // (by the boat: out over a flat beach to it)
            ok = ok && H(x0 + ux * 4.2f, z0 + uz * 4.2f) < water - (byBoat ? 0.15f : 0.3f);  // (out to the boat: where the lake shelves)
            if (boat) {  // clear of the boat
              const float bx = boat->p.x - x0, bz = boat->p.z - z0, along = std::clamp(bx * ux + bz * uz, 0.f, 4.4f);
              ok = ok && std::hypot(bx - ux * along, bz - uz * along) > 1.15f;  // (moored alongside is fine)
            }
            const V3 at{x0 + ux * 2.2f, water, z0 + uz * 2.2f};
            const float yaw = std::atan2(-uz, ux);  // (its local +x out along u)
            if (!ok || (pass == 0 && crowd && !crowd->deckJoins(jettyDeck(at, yaw), s0))) continue;
            addStory2(at, yaw, 36, 0.f);
            break;
          }
          }
        } else if (st == kStoryScarecrow) {  // a beehive on its stand beside the crop beds, its door to them
          std::vector<V3> beds;
          for (const WorkThing &w : workThings) if (w.shape == 17 && w.who == i) beds.push_back(w.p);
          if (beds.size() >= 2) {
            const V3 a = beds.front(), e = beds.back(), mid = (a + e) * 0.5f;
            const float al = std::max(std::hypot(e.x - a.x, e.z - a.z), 0.1f), ux = (e.x - a.x) / al, uz = (e.z - a.z) / al;
            for (float off = 2.2f; off < 4.5f && !done2; off += 0.5f)
              for (float along : {0.f, 1.2f, -1.2f, 2.4f, -2.4f})
                for (int sg = -1; sg <= 1 && !done2; sg += 2) {
                  const float x = mid.x + ux * along - uz * off * sg, z = mid.z + uz * along + ux * off * sg;
                  if (!terrain->clearSpot(x, z, 0.5f, 0.3f) || !clearOf(x, z, 0.5f) || !apart(x, z, 1.4f) || !offPath(x, z, 1.f)) continue;
                  addStory2({x, H(x, z) - 0.02f, z}, std::atan2(mid.x + ux * along - x, mid.z + uz * along - z), 37, 0.5f);
                }
          }
        } else if (st == kStoryBench && ownFireOn) {  // a well on the green, outside the ring that gathers round the fire
          for (float r = 8.f; r < 13.f && !done2; r += 1.f)
            for (int a = 0; a < 24 && !done2; ++a) {
              const float an = 6.2831853f * (a + 0.25f) / 24.f, x = ownFire.x + r * std::cos(an), z = ownFire.z + r * std::sin(an);
              if (!terrain->clearSpot(x, z, 1.f, 0.3f) || !propsClear(x, z, 1.1f) || !clearOf(x, z, 1.f) || !apart(x, z, 2.5f) || !offPath(x, z, 1.4f)) continue;
              if (std::any_of(storyThings.begin(), storyThings.end(), [&](const StoryThing &t) { return t.shape == 38 && std::hypot(t.p.x - x, t.p.z - z) < 12.f; })) continue;  // (two keepers: wells well apart)
              addStory2({x, H(x, z) - 0.02f, z}, std::atan2(ownFire.x - x, ownFire.z - z), 38, 1.f);
            }
        } else if (st == kStoryFriends) {  // a bird table by the door, the other side from the flowers
          const HousePlaced *hp = nullptr; float best = 4.f;
          for (const HousePlaced &h : world.houses)
            if (!h.home && std::hypot(h.door.x - b.door.x, h.door.z - b.door.z) < best) { best = std::hypot(h.door.x - b.door.x, h.door.z - b.door.z); hp = &h; }
          if (hp) {
            const V3 out = hp->out, sdv{out.z, 0.f, -out.x};
            for (int k = 0; k < 8 && !done2; ++k) {
              const float sg = k & 1 ? -1.f : 1.f, along = 1.4f + 0.4f * (k >> 1);
              const float x = hp->door.x + out.x * 1.3f + sdv.x * along * sg, z = hp->door.z + out.z * 1.3f + sdv.z * along * sg;
              if (!terrain->clearSpot(x, z, 0.4f, 0.3f) || !propsClear(x, z, 0.5f, hp) || nearFireAt(x, z, 3.f) || !apart(x, z, 1.1f)) continue;
              addStory2({x, H(x, z) - 0.02f, z}, std::atan2(out.x, out.z), 39, 0.4f);
            }
          }
        } else if (st == kStorySignpost) {  // a carved bear sitting by the woodpile (else near the fire), facing the green
          const WorkThing *pile = nullptr;
          for (const WorkThing &w : workThings) if (w.shape == 18 && ownFireOn && std::hypot(w.p.x - ownFire.x, w.p.z - ownFire.z) < 30.f) pile = &w;  // (their village's)
          const V3 c = pile ? pile->p : ownFire;
          if (pile || ownFireOn)
            for (float r = pile ? 1.8f : 4.5f; r < (pile ? 4.f : 8.f) && !done2; r += 0.4f)
              for (int a = 0; a < 16 && !done2; ++a) {
                const float an = 6.2831853f * (a + 0.5f) / 16.f, x = c.x + r * std::cos(an), z = c.z + r * std::sin(an);
                if (!terrain->clearSpot(x, z, 0.5f, 0.3f) || !clearOf(x, z, 0.6f) || !apart(x, z, 1.3f) || !offPath(x, z, 0.9f)) continue;
                const V3 to = ownFireOn ? ownFire : c;
                addStory2({x, H(x, z) - 0.02f, z}, std::atan2(to.x - x, to.z - z), 40, 0.6f);
              }
        }
        if (st >= 0 && !done2 && (getenv("PVC_LIST_OBJ") || getenv("PVC_NPCLOG"))) printf("second story thing for %s: no room\n", crowd->name(i));
      }
    }
    if (fireOn) {  // the harvest feast's two tables: outside the ring that gathers round the fire, long side to it
      for (float r = 5.f; r < 7.6f && feastThings.size() < 2; r += 0.5f)
        for (int a = 0; a < 24 && feastThings.size() < 2; ++a) {
          const float an = 6.2831853f * (a + 0.5f) / 24.f, x = fireP.x + r * std::cos(an), z = fireP.z + r * std::sin(an);
          if (!terrain->clearSpot(x, z, 1.2f, 0.25f) || !propsClear(x, z, 1.3f) || !apart(x, z, 2.2f) || !offPath(x, z, 1.4f)) continue;
          if (!feastThings.empty() && std::hypot(x - feastThings[0].p.x, z - feastThings[0].p.z) < 1.4f * r) continue;  // (well round the ring from the first)
          feastThings.push_back({{x, H(x, z) - 0.02f, z}, std::atan2(fireP.x - x, fireP.z - z), 27, -1, 1.2f, false});
          taken.push_back(feastThings.back().p);
          if (crowd) crowd->setAvoid(feastThings.back().p, 1.2f);
        }
      if (getenv("PVC_LIST_OBJ")) for (const StoryThing &t : feastThings) printf("feast table at %.1f %.1f\n", t.p.x, t.p.z);
    }
    if (homeIdx >= 0) {  // your garden: beds in a row in front of the house, either side of the door, long side to it
      const HousePlaced &hp = world.houses[size_t(homeIdx)];
      const V3 side{hp.out.z, 0.f, -hp.out.x};
      for (float out = 2.4f; out < 5.f && int(gardenBeds.size()) < kGardenBeds; out += 1.3f)
        for (float along : {1.9f, -1.9f, 3.3f, -3.3f, 4.7f, -4.7f}) {
          if (int(gardenBeds.size()) >= kGardenBeds) break;
          const V3 c = hp.door + side * along + hp.out * out;
          if (!terrain->clearSpot(c.x, c.z, 0.8f, 0.3f) || !propsClear(c.x, c.z, 0.8f, &hp) || !apart(c.x, c.z, 1.3f) || !offPath(c.x, c.z, 0.9f) || nearFireAt(c.x, c.z, 3.f)) continue;
          gardenBeds.push_back({{c.x, H(c.x, c.z) - 0.02f, c.z}, hp.yaw, 28, -1, 0.8f, false});
          taken.push_back(gardenBeds.back().p);
        }
      if (getenv("PVC_LIST_OBJ")) for (const StoryThing &t : gardenBeds) printf("garden bed at %.2f %.2f\n", t.p.x, t.p.z);
    }
    // market stalls (errand.hpp isMarketDay): a ring 7-12 m round each green, clear of the fire, the paths and
    // the rest, fronts to the middle; the seller's spot behind and the shoppers' in front walkable
    stallThings.assign(size_t(crowd->groups()), {});
    for (int g = 0; g < crowd->groups(); ++g) {
      const V3 c = crowd->group(g).home;
      std::vector<StoryThing> &v = stallThings[size_t(g)];
      for (float r = 7.f; r < 12.5f && v.size() < 8; r += 1.f)
        for (int a = 0; a < 20 && v.size() < 8; ++a) {
          const float an = 6.2831853f * (float(a) + 0.5f * (r - 7.f)) / 20.f, x = c.x + r * std::cos(an), z = c.z + r * std::sin(an);
          if (!terrain->clearSpot(x, z, 1.3f, 0.2f) || !propsClear(x, z, 1.5f) || !clearOf(x, z, 1.2f) || !apart(x, z, 2.8f) || !offPath(x, z, 1.5f) ||
              nearFireAt(x, z, 4.5f) || !pathOk(c, x, z))
            continue;
          const float yaw = std::atan2(c.x - x, c.z - z), fx = std::sin(yaw), fz = std::cos(yaw);
          if (!pathOk(c, x - 1.f * fx, z - 1.f * fz) || !pathOk(c, x + 1.25f * fx, z + 1.25f * fz)) continue;
          v.push_back({{x, H(x, z) - 0.02f, z}, yaw, 45, -1, 0.85f, false});
          taken.push_back(v.back().p);
          crowd->setAvoid(v.back().p, 0.85f);
        }
      if (getenv("PVC_LIST_OBJ") || getenv("PVC_NPCLOG")) {
        printf("market stalls in village %d: %zu", g, v.size());
        for (const StoryThing &t : v) printf("  (%.1f %.1f yaw %.0f)", t.p.x, t.p.z, t.yaw * 57.2958f);
        printf("\n");
      }
    }
    workDay = day;
    if (!workThings.empty()) uploadItems(cam.pos, &cam);  // (the game uploads them every frame; without it, now)
    printf("Jobs: placed in %.0f ms\n", std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - tj).count());
  }
  // things growing wild to pick (forage.hpp): placed once, the same on every run
  if (terrain && game && !(getenv("PVC_FORAGE") && !atoi(getenv("PVC_FORAGE")))) {  // PVC_FORAGE=0: none (for timing)
    auto tf = std::chrono::steady_clock::now();
    ForageWorld fw;
    for (const TerrainCell &c : terrain->hostCells)
      if (c.type != kObjNone && c.type != kObjRock) fw.objs.push_back({c.x, c.z, c.size, c.type});
    fw.x0 = terrain->originX(); fw.z0 = terrain->originZ(); fw.size = terrain->extent(); fw.water = terrain->waterLevel();
    fw.height = [&](float x, float z) { return terrain->heightAt(x, z); };
    fw.clear = [&](float x, float z) {
      if (!terrain->clearSpot(x, z, 0.3f, 100.f) || nearFireAt(x, z, 2.f)) return false;  // away from trees, rocks and the fire, any slope
      for (int i = 0; i < world.state.nProps; ++i) {
        const PropInstance &pr = world.state.props[i];
        float dx = x - pr.pos.x, dz = z - pr.pos.z, r = pr.radius + 0.6f;
        if (dx * dx + dz * dz < r * r) return false;
      }
      for (const HousePlaced &h : world.houses) {
        float dx = x - h.center.x, dz = z - h.center.z, r = std::hypot(h.info.w, h.info.d) * 0.5f + 1.f;
        if (dx * dx + dz * dz < r * r) return false;
      }
      return true;
    };
    forage.build(terrainEntry ? terrainEntry->seed : 1u, fw);
    printf("Forage: %zu spots (herbs %d, mushrooms %d, flowers %d, berries %d, deadwood %d, stone %d, ore %d) in %.0f ms\n", forage.spots.size(), forage.count(kItemHerbs),
           forage.count(kItemMushrooms), forage.count(kItemFlowers), forage.count(kItemBerries), forage.count(kItemFirewood),
           forage.count(kItemStone), forage.count(kItemOre),
           std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - tf).count());
  }
  if (crowd && terrain && crowd->groups() > 0) {  // the lake spirit's water: a little way off a gentle shore (land within 3 m), 40-220 m from the first village, the nearest such
    const V3 hm = crowd->group(0).home;
    const float water = terrain->waterLevel();
    float best = 1e9f; V3 at{};
    for (float z = hm.z - 220.f; z <= hm.z + 220.f; z += 2.f)
      for (float x = hm.x - 220.f; x <= hm.x + 220.f; x += 2.f) {
        const float d = std::hypot(x - hm.x, z - hm.z);
        if (d < 40.f || d > 220.f || d >= best || terrain->heightAt(x, z) > water - 0.6f) continue;
        bool shore = false;
        for (int a = 0; a < 8 && !shore; ++a) {
          const float sx = x + 3.f * std::cos(a * 0.785398f), sz = z + 3.f * std::sin(a * 0.785398f), h = terrain->heightAt(sx, sz);
          shore = h > water + 0.1f && h < water + 1.5f;
        }
        if (shore) { best = d; at = V3{x, water, z}; }
      }
    if (best < 1e8f) {
      spiritHome[kSpiritLake] = at; spiritOk[kSpiritLake] = true;
      village.lakeWhere = std::string(compassWord(at.x - hm.x, at.z - hm.z)) + " of the village";
      printf("Lake spirit: water at %.0f %.0f, %.0f m from the green, %s\n", at.x, at.z, best, village.lakeWhere.c_str());
    }
  }
  if (crowd && terrain && crowd->groups() > 0 && openWorld) {  // the tinker's mill: a gentle shore 25-160 m from the first village, the nearest
    const V3 hm = crowd->group(0).home;
    const float water = terrain->waterLevel();
    auto H = [&](float x, float z) { return terrain->heightAt(x, z); };
    std::vector<std::vector<V3>> paths;
    for (const SceneEntry &e : entries) if (e.path) paths.push_back(e.points);
    auto offPaths = [&](V3 p, float r) {  // (no path through it: the villagers walk them)
      for (const auto &pl : paths)
        for (size_t k = 0; k + 1 < pl.size(); ++k) {
          const V3 a = pl[k], b = pl[k + 1];
          const float bx = b.x - a.x, bz = b.z - a.z, l2 = std::max(bx * bx + bz * bz, 1e-4f);
          const float t = std::clamp(((p.x - a.x) * bx + (p.z - a.z) * bz) / l2, 0.f, 1.f);
          if (std::hypot(p.x - a.x - bx * t, p.z - a.z - bz * t) < r) return false;
        }
      return true;
    };
    auto clearOfAll = [&](V3 p, float r) {
      if (nearFireAt(p.x, p.z, r + 2.f)) return false;
      for (int k = 0; k < world.state.nProps; ++k) {
        const PropInstance &pr = world.state.props[k];
        if (std::hypot(p.x - pr.pos.x, p.z - pr.pos.z) < pr.radius + r) return false;
      }
      for (const HousePlaced &h : world.houses)
        if (std::hypot(p.x - h.center.x, p.z - h.center.z) < std::hypot(h.info.w, h.info.d) * 0.5f + r + 1.f) return false;
      for (const StoryThing &t : storyThings) if (std::hypot(p.x - t.p.x, p.z - t.p.z) < r + 4.f) return false;
      if (bridge.on && std::hypot(p.x - bridge.mid.x, p.z - bridge.mid.z) < bridge.half + r + 6.f) return false;
      if (spiritOk[kSpiritLake] && std::hypot(p.x - spiritHome[kSpiritLake].x, p.z - spiritHome[kSpiritLake].z) < r + 15.f) return false;
      return true;
    };
    float best = 1e9f;
    for (float z = hm.z - 160.f; z <= hm.z + 160.f; z += 1.f)
      for (float x = hm.x - 160.f; x <= hm.x + 160.f; x += 1.f) {
        const float d = std::hypot(x - hm.x, z - hm.z), h0 = H(x, z);
        if (d < 25.f || d > 160.f || d >= best || std::fabs(h0 - water) > 0.12f) continue;  // (on the shore line)
        const float gx = H(x + 2.f, z) - H(x - 2.f, z), gz = H(x, z + 2.f) - H(x, z - 2.f), gl = std::hypot(gx, gz);
        if (gl < 0.05f) continue;
        const V3 n{-gx / gl, 0.f, -gz / gl}, sd{n.z, 0.f, -n.x}, o{x, water, z};  // (n: downhill, out over the water)
        auto at = [&](float s, float f) { return o + sd * s + n * f; };
        auto h = [&](V3 p) { return H(p.x, p.z) - water; };
        bool ok = h(at(0.f, -2.f)) > 0.1f && h(at(0.f, -2.f)) < 0.6f && h(at(0.f, -3.6f)) < 1.f;  // the land end: low, so its door meets the ground
        ok = ok && h(at(-1.6f, -1.9f)) > 0.05f && h(at(1.6f, -1.9f)) > 0.05f && h(at(-1.6f, -1.9f)) < 0.8f && h(at(1.6f, -1.9f)) < 0.8f;
        ok = ok && h(at(0.f, 1.6f)) < -0.12f && h(at(2.45f, 0.9f)) < -0.08f && h(at(2.45f, 1.8f)) < -0.15f && h(at(2.45f, 0.f)) < 0.1f;  // the wheel in water (the lakes shelve: shallow)
        if (!ok) continue;
        const V3 mid = at(0.6f, -0.5f);
        if (!clearOfAll(mid, 3.6f) || !terrain->trunkClear(mid.x, mid.z, 3.6f) || !offPaths(mid, 4.f)) continue;
        V3 site{}; bool siteOk = false;
        for (float s : {2.6f, -2.6f, 3.6f, -3.6f}) {
          const V3 c = at(s, -5.2f);
          if (terrain->clearSpot(c.x, c.z, 1.f, 0.6f) && offPaths(c, 1.5f) && clearOfAll(c, 1.f)) { site = c; siteOk = true; break; }
        }
        if (!siteOk) continue;
        best = d;
        mill.on = true; mill.o = o; mill.n = n; mill.side = sd; mill.yaw = std::atan2(n.x, n.z);
        mill.site = site; mill.site.y = H(site.x, site.z); mill.siteYaw = std::atan2(-n.x, -n.z);  // (the board faces the land: local +z = -n)
      }
    if (mill.on) {  // where the miller works: beside the door, sweeping, facing along the mill's front
      const V3 door = mill.o - mill.n * 2.3f;
      for (float s : {1.5f, -1.5f, 2.2f, -2.2f}) {
        const V3 p = door - mill.n * 0.9f + mill.side * s;
        if (!terrain->clearSpot(p.x, p.z, 0.4f, 0.5f) || H(p.x, p.z) < water + 0.1f) continue;
        mill.work = {p.x, H(p.x, p.z), p.z}; mill.face = mill.work - mill.side * (s > 0.f ? 1.f : -1.f); mill.face.y = mill.work.y; mill.workOk = true; break;
      }
    }
    if (mill.on) printf("Mill: on the shore at %.1f %.1f (out %.2f %.2f), %.0f m from the green, site %.1f %.1f\n", mill.o.x, mill.o.z, mill.n.x, mill.n.z, best, mill.site.x, mill.site.z);
    else printf("Mill: no shore for it near the first village\n");
  }
  if (crowd && terrain && !forage.spots.empty() && crowd->groups() > 0) {  // the forest spirit's glade: open, gentle ground (flowers or herbs) 70-170 m from the first village, ringed by trees (5-20 m off, none closer)
    const V3 hm = crowd->group(0).home;
    std::vector<V3> trees;  // (the trees round about: pines, oaks, birches)
    for (const TerrainCell &c : terrain->hostCells)
      if ((c.type == kObjPine || c.type == kObjOak || c.type == kObjBirch) && std::hypot(c.x - hm.x, c.z - hm.z) < 200.f) trees.push_back(V3{c.x, 0.f, c.z});
    int best = -1, bestN = 0;
    for (size_t a = 0; a < forage.spots.size(); ++a) {
      const ForageSpot &sa = forage.spots[a];
      if (sa.kind != kItemFlowers && sa.kind != kItemHerbs) continue;
      const float d = std::hypot(sa.x - hm.x, sa.z - hm.z);
      if (d < 70.f || d > 170.f) continue;
      const float sl = std::fabs(terrain->heightAt(sa.x + 2.f, sa.z) - terrain->heightAt(sa.x - 2.f, sa.z)) + std::fabs(terrain->heightAt(sa.x, sa.z + 2.f) - terrain->heightAt(sa.x, sa.z - 2.f));
      if (sl > 1.2f) continue;
      int n = 0, close = 0;
      for (const V3 &tr : trees) {
        const float e = std::hypot(tr.x - sa.x, tr.z - sa.z);
        n += e >= 5.f && e < 20.f; close += e < 5.f;
      }
      if (!close && n > bestN) { bestN = n; best = int(a); }
    }
    if (best >= 0) {
      const ForageSpot &sp = forage.spots[size_t(best)];
      spiritHome[kSpiritForest] = V3{sp.x, terrain->heightAt(sp.x, sp.z), sp.z}; spiritOk[kSpiritForest] = true;
      village.spiritWhere = std::string("in the woods ") + compassWord(sp.x - hm.x, sp.z - hm.z) + " of the village";
      printf("Forest spirit: glade at %.0f %.0f (%d trees round it, %.0f m from the green), %s\n", sp.x, sp.z, bestN,
             std::hypot(sp.x - hm.x, sp.z - hm.z), village.spiritWhere.c_str());
    }
  }
  if (crowd && terrain && crowd->groups() > 0) {  // the mountain and wind spirits: the top of Grey Crags and of Sunrise Hill (the highest standable ground within 70 m of each)
    const V3 hm = crowd->group(0).home;
    const char *kPoi[2] = {"grey crags", "sunrise hill"};
    for (int j = 0; j < 2; ++j) {
      const int sk = kSpiritMountain + j;
      for (const Poi &po : pois) {
        if (strcasecmp(po.name.c_str(), kPoi[j]) != 0) continue;
        float bh = -1e9f; V3 at{};
        for (float z = po.p.z - 70.f; z <= po.p.z + 70.f; z += 2.f)
          for (float x = po.p.x - 70.f; x <= po.p.x + 70.f; x += 2.f) {
            if (std::hypot(x - po.p.x, z - po.p.z) > 70.f) continue;
            const float h = terrain->heightAt(x, z);
            float sl = 0.f;  // (ground you can stand on: no steeper than 1 in 2 over 3 m each way)
            for (int q = 0; q < 4; ++q) sl = std::max(sl, std::fabs(terrain->heightAt(x + (q == 0 ? 3.f : q == 1 ? -3.f : 0.f), z + (q == 2 ? 3.f : q == 3 ? -3.f : 0.f)) - h) / 3.f);
            if (sl <= 0.5f && h > bh) { bh = h; at = V3{x, h, z}; }
          }
        if (bh > -1e8f) {
          spiritHome[sk] = at; spiritOk[sk] = true;
          village.farWhere[j] = "on the top of " + titleCase(po.name);
          printf("%s spirit: %s, top at %.0f %.0f (%.0f m up), %.0f m from the green\n", j == 0 ? "Mountain" : "Wind", po.name.c_str(), at.x, at.z, at.y, std::hypot(at.x - hm.x, at.z - hm.z));
        }
      }
    }
  }
  if (crowd && terrain && !forage.spots.empty() && crowd->groups() > 0) {  // the moon spirit's meadow: open, flat flowers 90-260 m from the first village, as far from any tree as can be (12 m at least), dry
    const V3 hm = crowd->group(0).home;
    std::vector<V3> trees;
    for (const TerrainCell &c : terrain->hostCells)
      if ((c.type == kObjPine || c.type == kObjOak || c.type == kObjBirch) && std::hypot(c.x - hm.x, c.z - hm.z) < 300.f) trees.push_back(V3{c.x, 0.f, c.z});
    int best = -1; float bestT = 12.f;
    for (size_t a = 0; a < forage.spots.size(); ++a) {
      const ForageSpot &sa = forage.spots[a];
      if (sa.kind != kItemFlowers) continue;
      const float d = std::hypot(sa.x - hm.x, sa.z - hm.z);
      if (d < 90.f || d > 320.f || terrain->heightAt(sa.x, sa.z) < terrain->waterLevel() + 2.f) continue;  // (up off the shore)
      if (spiritOk[kSpiritForest] && std::hypot(sa.x - spiritHome[kSpiritForest].x, sa.z - spiritHome[kSpiritForest].z) < 60.f) continue;
      const float sl = std::fabs(terrain->heightAt(sa.x + 3.f, sa.z) - terrain->heightAt(sa.x - 3.f, sa.z)) + std::fabs(terrain->heightAt(sa.x, sa.z + 3.f) - terrain->heightAt(sa.x, sa.z - 3.f));
      if (sl > 0.8f) continue;
      float nt = 1e9f;
      for (const V3 &tr : trees) nt = std::min(nt, std::hypot(tr.x - sa.x, tr.z - sa.z));
      bool clear = true;
      for (const HousePlaced &h : world.houses) clear = clear && std::hypot(sa.x - h.center.x, sa.z - h.center.z) > 30.f;
      if (clear && nt > bestT) { bestT = nt; best = int(a); }
    }
    if (best >= 0) {
      const ForageSpot &sp = forage.spots[size_t(best)];
      spiritHome[kSpiritMoon] = V3{sp.x, terrain->heightAt(sp.x, sp.z), sp.z}; spiritOk[kSpiritMoon] = true;
      village.farWhere[2] = std::string("in the open meadow ") + compassWord(sp.x - hm.x, sp.z - hm.z) + " of the village";
      printf("Moon spirit: meadow at %.0f %.0f (nearest tree %.0f m, %.0f m from the green), %s\n", sp.x, sp.z, bestT, std::hypot(sp.x - hm.x, sp.z - hm.z), village.farWhere[2].c_str());
    }
  }
  // the animals (creatures.hpp): homes from the land, the same on every run
  if (terrain && !(getenv("PVC_CREATURES") && !atoi(getenv("PVC_CREATURES")))) {  // PVC_CREATURES=0: none
    auto tc = std::chrono::steady_clock::now();
    CreatureWorld &cw = creatureWorld;
    cw.x0 = terrain->originX(); cw.z0 = terrain->originZ(); cw.size = terrain->extent(); cw.water = terrain->waterLevel();
    cw.height = [&](float x, float z) { return terrain->heightAt(x, z); };
    cw.trees = [&](float x, float z, float r) { return terrain->treesNear(x, z, r); };
    cw.houseDist = [&](float x, float z) {
      float d = 1e9f;
      for (const HousePlaced &h : world.houses) d = std::min(d, std::hypot(x - h.center.x, z - h.center.z));
      return d;
    };
    cw.walkable = [&](float x, float z, float r) {
      if (terrain->heightAt(x, z) < terrain->waterLevel() + 0.15f || !terrain->trunkClear(x, z, r) || nearFireAt(x, z, 3.f)) return false;
      for (const HousePlaced &h : world.houses) {
        const float dx = x - h.center.x, dz = z - h.center.z, e = std::hypot(h.info.w, h.info.d) * 0.5f + 0.8f + r;
        if (dx * dx + dz * dz < e * e) return false;
      }
      for (int i = 0; i < world.state.nProps; ++i) {
        const PropInstance &pr = world.state.props[i];
        const float dx = x - pr.pos.x, dz = z - pr.pos.z, e = pr.radius + r + 0.3f;
        if (dx * dx + dz * dz < e * e) return false;
      }
      return true;
    };
    creatures.build(terrainEntry ? terrainEntry->seed : 1u, cw);
    printf("Animals: %d deer, %d foxes, %d rabbits, %d wolves in %.0f ms\n", creatures.count(kDeer), creatures.count(kFox), creatures.count(kRabbit), creatures.count(kWolf),
           std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - tc).count());
    if (getenv("PVC_LIST_OBJ"))
      for (const Creature &c : creatures.all)
        printf("animal %s at %.1f %.1f %.1f (%.0f m)\n", c.kind == kDeer ? "deer" : c.kind == kFox ? "fox" : c.kind == kWolf ? "wolf" : "rabbit", c.x, c.y, c.z, std::hypot(c.x, c.z));
  }
  // your pets (pet.hpp): what they know of the island; the stray dog's haunt near the green, the cat's by a house
  if (terrain && openWorld && fireOn && !(getenv("PVC_PETS") && !atoi(getenv("PVC_PETS")))) {  // PVC_PETS=0: none
    PetWorld &pw = petWorld;
    auto onDeck = [&](float x, float z) {
      for (int k = 0; k < decksUp.n; ++k) {
        const Deck &e = decksUp.d[k]; const float dx = x - e.c.x, dz = z - e.c.z;
        if (std::fabs(dx * e.ux + dz * e.uz) < e.hl + 0.1f && std::fabs(dz * e.ux - dx * e.uz) < e.hw + 0.1f) return true;
      }
      return false;
    };
    pw.ground = [&](float x, float z) { return terrain->heightAt(x, z); };
    pw.wet = [&, onDeck](float x, float z) { return terrain->heightAt(x, z) < terrain->waterLevel() - 0.05f && !onDeck(x, z); };
    pw.clear = [&](float x, float z, float r) {
      if (terrain->heightAt(x, z) < terrain->waterLevel() + 0.05f || !terrain->trunkClear(x, z, r) || nearFireAt(x, z, 1.5f)) return false;
      for (const HousePlaced &h : world.houses) {  // (outside the walls: the house's box and a little)
        const float lx = std::fabs(dot(V3{x, 0.f, z} - h.center, V3{h.out.z, 0.f, -h.out.x})), lz = std::fabs(dot(V3{x, 0.f, z} - h.center, h.out));
        if (lx < h.info.w * 0.5f + 0.3f + r && lz < h.info.d * 0.5f + 0.3f + r) return false;
      }
      for (int i = 0; i < world.state.nProps; ++i) {
        const PropInstance &pr = world.state.props[i];
        const float dx = x - pr.pos.x, dz = z - pr.pos.z, e = pr.radius + r;
        if (dx * dx + dz * dz < e * e) return false;
      }
      const Solids &ss = world.state.solids;  // (your yard's fences and posts)
      for (int k = 0; k < ss.n; ++k) {
        const Solid &b = ss.s[k]; const float dx = x - b.c.x, dz = z - b.c.z;
        if (std::fabs(dx * b.ux + dz * b.uz) < b.hx + r && std::fabs(dz * b.ux - dx * b.uz) < b.hz + r) return false;
      }
      return true;
    };
    pw.inHouse = [&](float x, float z) {
      if (homeIdx < 0) return false;
      const V3 d{x - homeC.x, 0.f, z - homeC.z};
      return roomAt(dot(d, homeSide), dot(d, homeOut)) >= 0;
    };
    pw.seen = [&](float x, float y, float z) {
      const V3 d = V3{x, y + 0.3f, z} - cam.pos; const float l = len(d);
      if (l > 90.f) return false;
      if (l < 1.f) return true;
      const float cp = std::cos(cam.pitch);
      return dot(d, V3{std::sin(cam.yaw) * cp, std::sin(cam.pitch), std::cos(cam.yaw) * cp}) > 0.5f * l;
    };
    petBeds();
    // the dog: on open ground 9-15 m from the fire, the side away from the houses' middle if it can
    bool got = false;
    for (int ring = 0; ring < 4 && !got; ++ring)
      for (int a = 0; a < 16 && !got; ++a) {
        const float r = 9.f + 2.f * ring, an = 0.4f + 6.2831853f * a / 16.f;
        const float x = fireP.x + r * std::sin(an), z = fireP.z + r * std::cos(an);
        if (!pw.clear(x, z, 0.8f) || !terrain->clearSpot(x, z, 0.6f, 0.3f)) continue;
        petStrayAt[0] = x; petStrayAt[1] = terrain->heightAt(x, z); petStrayAt[2] = z; got = true;
      }
    // the cat: beside the front door of the villagers' house nearest the fire
    const HousePlaced *ch = nullptr; float hd = 1e9f;
    for (const HousePlaced &h : world.houses)
      if (!h.home && std::hypot(h.door.x - fireP.x, h.door.z - fireP.z) < hd) { hd = std::hypot(h.door.x - fireP.x, h.door.z - fireP.z); ch = &h; }
    bool gotCat = false;
    if (ch) {
      const V3 side{ch->out.z, 0.f, -ch->out.x};
      for (float sd : {1.3f, -1.3f, 2.f, -2.f})
        for (float o : {1.f, 1.6f})
          if (!gotCat) {
            const V3 c = ch->door + ch->out * o + side * sd;
            if (!terrain->clearSpot(c.x, c.z, 0.3f, 0.3f)) continue;
            petStrayAt[3] = c.x; petStrayAt[4] = terrain->heightAt(c.x, c.z); petStrayAt[5] = c.z; gotCat = true;
          }
    }
    petsOn = got && gotCat;
    if (petsOn) pets.strays(petStrayAt[0], petStrayAt[1], petStrayAt[2], petStrayAt[3], petStrayAt[4], petStrayAt[5]);
    if (getenv("PVC_LIST_OBJ"))
      printf("pets: %s; the stray dog at %.1f %.1f %.1f, the cat at %.1f %.1f %.1f\n", petsOn ? "on" : "off", petStrayAt[0], petStrayAt[1], petStrayAt[2],
             petStrayAt[3], petStrayAt[4], petStrayAt[5]);
  }
  if (getenv("PVC_LIST_OBJ") && !forage.spots.empty()) {  // test aid: the plants nearest the start
    std::vector<int> near;
    forage.nearest(0.f, 0.f, 120.f, 0, 20, near);
    for (int k : near) {
      const ForageSpot &f = forage.spots[size_t(k)];
      printf("forage %d %s at %.1f %.1f %.1f (%.0f m)\n", k, kErrandItems[f.kind][1], f.x, f.y, f.z, std::hypot(f.x, f.z));
    }
  }
  auto saveGame = [&]() {
    if (savePath.empty()) return false;  // (the game menu: no game chosen yet)
    if (crowd) village.base = crowd->baseCount();
    SaveData d;
    d.player = playerName;
    if (inSlot) saveCharacter(charParams, charPath);  // (a save of the menu's keeps your look with it)
    d.g = *gameHost; d.hour = hour; d.weather = weather; d.fly = fly; d.thirdPerson = thirdPerson;
    d.yaw = cam.yaw; d.pitch = cam.pitch; d.discovered = discovered; d.village = village; d.day = day;
    for (size_t k = 0; k < forage.picked.size(); ++k)
      if (forage.picked[k] >= 0 && day - forage.picked[k] < regrowDays(forage.spots[k].kind)) d.picked.push_back({int(k), forage.picked[k]});
    for (const WorkThing &w : workThings) d.work.push_back({w.amt, w.sown});
    for (const WorkThing &w : piles) d.piles.push_back(w.amt);
    if (petsOn) { for (int k = 0; k < kPets; ++k) d.pets[k] = pets.pets[k]; d.petsSaved = true; }
    bool ok = writeSave(d, savePath);
    if (ok && studio) studio->save(savePath + ".portraits");  // (the villagers' portraits, beside it)
    say(ok ? "GAME SAVED" : "COULD NOT SAVE!");
    return ok;
  };
  // The season's work (errand.hpp jobPose): each worker's pose, hours and spots for season sn;
  // turned: it has just changed (the heaps are cleared away).
  auto applySeason = [&](int sn, bool turned) {
    workSeason = sn;
    if (!crowd) return;
    const WorkThing *pile = nullptr;
    for (const WorkThing &w : workThings) if (w.shape == 18) pile = &w;
    int farmers = 0;
    for (int i = 0; i < crowd->count() && i < int(jobPlace.size()); ++i) {
      const int jb = village.job(i); const JobPlace &jp = jobPlace[size_t(i)];
      if (jb == kJobNone || jp.n == 0) continue;
      if (jb == kJobFarmer && sn == kWinter) {  // nothing to do in the field: splitting logs beside the woodpile's stump, facing it
        V3 sp{}, fc{}; int n = 0;
        const V3 hm = crowd->brain(i).home;  // (their own village's woodpile: another village's farmers have a quiet winter)
        if (pile && terrain && std::hypot(pile->p.x - hm.x, pile->p.z - hm.z) < 100.f) {
          const float c = std::cos(pile->yaw), sn2 = std::sin(pile->yaw);
          auto at = [&](float lx, float lz) { return V3{pile->p.x + c * lx + sn2 * lz, 0.f, pile->p.z - sn2 * lx + c * lz}; };  // (the item's local frame)
          const V3 stump = at(0.85f, 0.2f);
          const float cand[3][2] = {{0.85f, 0.95f}, {1.6f, 0.2f}, {0.85f, -0.55f}};
          for (int k = 0; k < 3 && !n; ++k) {
            const int kk = (k + farmers) % 3;
            V3 p = at(cand[kk][0], cand[kk][1]);
            if (!terrain->clearSpot(p.x, p.z, 0.4f, 0.4f)) continue;
            p.y = terrain->heightAt(p.x, p.z); sp = p; fc = {stump.x, p.y, stump.z}; n = 1;
          }
          ++farmers;
        }
        crowd->setJob(i, jobPose(jb, sn), kFarmerWinterHours[0], kFarmerWinterHours[1], &sp, &fc, n);
      } else {
        crowd->setJob(i, jobPose(jb, sn), kJobHours[jb][0], kJobHours[jb][1], jp.sp, jp.fc, jp.n);
        for (const StoryThing &t : storyThings) if (t.decked && t.who == i) jettyWork(t);  // (and their jetty's end)
      }
    }
    if (turned) for (WorkThing &p : piles) p.amt = 0.f;
    bridgeCrew[0] = bridgeCrew[1] = -1;
    if (bridge.on && village.projReady()) {  // the village project under way: the woodcutter nearest it, and someone
      for (int k = 0; k < 2; ++k) {          // with a job from the other village, work at the bridge by day instead
        float bd = 1e9f;
        for (int i = 0; i < crowd->count(); ++i) {
          const int jb = village.job(i);
          if (jb == kJobNone || i == bridgeCrew[0] || (k == 0 && jb != kJobWoodcutter)) continue;
          if (k == 1 && bridgeCrew[0] >= 0 && crowd->groupOf(i) == crowd->groupOf(bridgeCrew[0])) continue;
          const float d = std::hypot(crowd->brain(i).home.x - bridge.site.x, crowd->brain(i).home.z - bridge.site.z);
          if (d < bd) { bd = d; bridgeCrew[k] = i; }
        }
        if (bridgeCrew[k] < 0) continue;
        crowd->setJob(bridgeCrew[k], kWorkChop, 7.f, 18.f, &bridge.work[k], &bridge.face[k], 1);
        if (getenv("PVC_NPCLOG")) printf("bridge: %s works there, at %.1f %.1f\n", crowd->name(bridgeCrew[k]), bridge.work[k].x, bridge.work[k].z);
      }
    }
    bridgeReady = bridge.on && village.projReady();
    for (int k = 0; k < kLabStaff && lab.on; ++k)  // the lab's staff at the console and the tanks by day (settleAge clears everyone's work first)
      if (const int li = village.labNpc[k]; li >= 0 && li < crowd->count() && crowd->workKind(li) != kWorkTend) crowd->setJob(li, kWorkTend, 9.f, 17.f, &lab.work[k], &lab.face[k], 1);
    if (shop.on && village.shopOpen() && shop.who >= 0 && shop.who < crowd->count() && village.job(shop.who) == kJobNone && !village.passed(shop.who)) {
      crowd->setJob(shop.who, kWorkHammer, 9.5f, 16.f, &shop.work, &shop.face, 1);  // the tinker at their workshop's bench by day
      if (getenv("PVC_NPCLOG")) printf("workshop: %s works there, at %.1f %.1f\n", crowd->name(shop.who), shop.work.x, shop.work.z);
    }
    if (mill.on && mill.workOk && village.millDone() && village.miller >= 0 && village.miller < crowd->count() && village.job(village.miller) == kJobNone && !village.passed(village.miller)) {
      crowd->setJob(village.miller, kWorkSweep, 8.f, 17.f, &mill.work, &mill.face, 1);  // the miller sweeping at the mill's door by day
      if (getenv("PVC_NPCLOG")) printf("miller: %s works at the mill, at %.1f %.1f\n", crowd->name(village.miller), mill.work.x, mill.work.z);
    }
  };
  // your clothes (errand.hpp Village::clothes, worn): the first time, what you have on is what you own;
  // after that what you wear is the wardrobe's (applied to the character every frame)
  auto seedWardrobe = [&]() {
    if (!village.clothes.empty()) return;
    auto rgb = [&](int part) { static float f[3]; f[0] = charParams.colors[part].x; f[1] = charParams.colors[part].y; f[2] = charParams.colors[part].z; return f; };
    village.worn[kWearTop] = village.addGarment(kWearTop, charParams.top, rgb(kPartShirt), -1);
    village.worn[kWearBottom] = village.addGarment(kWearBottom, charParams.bottom, rgb(charParams.bottom == kBottomDress ? kPartShirt : kPartPants), -1);
    if (charParams.shoes < kWearStyles[kWearShoes]) village.worn[kWearShoes] = village.addGarment(kWearShoes, charParams.shoes, rgb(kPartShoes), -1);
    if (charParams.hat != kHatNone) {  // (its color as it looks: the accent, a straw hat straw)
      V3 pc[kNumParts]; partColors(charParams, pc);
      const float hc[3] = {pc[kPartHat].x, pc[kPartHat].y, pc[kPartHat].z};
      village.worn[kWearHat] = village.addGarment(kWearHat, charParams.hat, hc, -1);
    }
  };
  auto applyWorn = [&](CharacterParams &c) {
    auto col = [&](int sl) { const Garment &g = village.clothes[size_t(village.worn[sl])]; return V3{g.rgb[0], g.rgb[1], g.rgb[2]}; };
    auto on = [&](int sl) { return village.worn[sl] >= 0 && size_t(village.worn[sl]) < village.clothes.size(); };
    auto style = [&](int sl) { return village.clothes[size_t(village.worn[sl])].style; };
    if (on(kWearTop)) { c.top = style(kWearTop); c.colors[kPartShirt] = col(kWearTop); }
    if (on(kWearBottom)) {
      c.bottom = style(kWearBottom); c.colors[kPartPants] = col(kWearBottom);
      if (c.bottom == kBottomDress) c.colors[kPartShirt] = col(kWearBottom);  // (one garment, the dress's color)
    }
    if (on(kWearShoes)) { c.shoes = style(kWearShoes); c.colors[kPartShoes] = col(kWearShoes); } else c.shoes = kShoeBare;
    if (on(kWearHat)) { c.hat = style(kWearHat); c.hatColor = col(kWearHat); c.ownHat = true; } else { c.hat = kHatNone; c.ownHat = false; }
  };
  // Children into the crowd (rebuild: start again from the island's own people, as after a load or
  // a new game). Each walks from the age of one, in the order they first did (by that day): the
  // villager indices then match a save's. The grown look of each (childLook) is kept in kidGrown.
  std::vector<CharacterParams> kidGrown;
  auto kidParentLook = [&](int p) { return p == kYou ? charParams : crowd && p >= 0 && p < crowd->count() ? crowd->look(p) : randomCharacter(uint32_t(p + 7) * 2654435761u); };
  auto kidLookOf = [&](const Child &c) {  // a child's grown look: from their parents (adopted: from parents of their own, over the water)
    if (c.firsts & kFirstAdopted) return childLook(randomCharacter(c.seed * 3u + 1u), randomCharacter(c.seed * 5u + 2u), c.seed, c.woman);
    if (c.firsts & kFirstClone) {  // a clone: the original's own grown look (their face, hair, skin, build), not a mix
      const int ck = village.cloneOf(c.seed);
      if (ck >= 0) { CharacterParams p = kidParentLook(village.clones[size_t(ck)].of); p.age = 25.f; return p; }
    }
    const CharacterParams pa = c.firsts & kFirstLab ? kidParentLook(kYou) : kidParentLook(c.pa);  // (yours alone: you and a donor)
    const CharacterParams pb = c.firsts & kFirstLab ? randomCharacter(c.seed * 7u + 3u) : kidParentLook(c.pb);
    const CharacterParams &you = c.pa == kYou ? pa : pb, &other = c.pa == kYou ? pb : pa;  // (shaped at the lab: whose look they take)
    CharacterParams g = c.after == 1 ? childLook(you, you, c.seed, c.woman) : c.after == 2 ? childLook(other, other, c.seed, c.woman) : childLook(pa, pb, c.seed, c.woman);
    if (c.eyes >= 0 && c.eyes < kShapeEyeN) g.colors[kPartEyes] = V3{kShapeEye[c.eyes][0], kShapeEye[c.eyes][1], kShapeEye[c.eyes][2]};
    if (c.hair >= 0 && c.hair < kShapeHairN) g.colors[kPartHair] = V3{kShapeHair[c.hair][0], kShapeHair[c.hair][1], kShapeHair[c.hair][2]};
    return g;
  };
  auto kidDay = [](float age, float &wake, float &bed, float &speed) {
    if (age < 4.f) { wake = 7.5f; bed = 19.f; speed = 0.7f; } else if (age < 10.f) { wake = 7.f; bed = 20.f; speed = 1.05f; }
    else if (age < 14.f) { wake = 7.f; bed = 21.f; speed = 1.15f; } else { wake = 6.5f; bed = 22.f; speed = 1.2f; }
  };
  auto newcomerLook = [&](const Newcomer &nc, float age) {  // (a grown clone: the original's look, at their own age)
    const int ck = village.cloneOf(nc.seed);
    const int of = ck >= 0 ? village.clones[size_t(ck)].of : -1;
    CharacterParams p = crowd && of >= 0 && of < crowd->count() ? crowd->look(of) : randomCharacter(nc.seed);
    p.age = std::fmin(age, 99.f);
    return p;
  };
  // The lab's staff (errand.hpp kLabStaff): grown in a lab themselves, and it shows: late twenties forever, tall, even
  // features, clear skin, bright eyes and hair; in the lab's white (MakeHuman suits, tinted). Each its own coloring.
  auto labLook = [](int k) {
    CharacterParams p = randomCharacter(0x1AB5u + uint32_t(k) * 104729u);
    const Wardrobe &wr = wardrobe();
    auto wear = [&](int slot, const char *name) { p.wear[slot] = wr.find(slot, name); };
    for (int &w : p.wear) w = 0;
    for (int &sh : p.shape) sh = 0;
    const bool woman = kLabWoman[k] != 0;
    p.sex = woman ? 1.f : 0.f; p.age = 28.f; p.asMade = 0;
    p.height = woman ? 1.74f : 1.88f; p.build = 1.f; p.weight = 0.f; p.belly = 0.f; p.muscle = woman ? 0.35f : 0.62f;
    p.shoulders = woman ? 0.98f : 1.08f; p.hips = woman ? 1.04f : 0.97f; p.headSize = 1.f; p.armLength = 1.01f; p.legLength = 1.05f;
    p.eyeSize = 1.08f; p.eyeSpacing = 1.f; p.brows = woman ? 0.8f : 1.05f; p.noseSize = woman ? 0.86f : 0.97f; p.earSize = 0.95f;
    p.mouthWidth = 1.02f; p.smile = 0.4f; p.jaw = woman ? 0.95f : 1.1f; p.chin = woman ? 0.95f : 1.08f;
    p.facialHair = kFaceNone; p.hat = kHatNone; p.glasses = kGlassesNone; p.scarf = false; p.shoes = kShoeBare;
    static const V3 kSkin[kLabStaff] = {{0.9f, 0.72f, 0.6f}, {0.62f, 0.43f, 0.3f}, {0.4f, 0.26f, 0.18f}};
    static const V3 kHair[kLabStaff] = {{0.88f, 0.8f, 0.62f}, {0.03f, 0.025f, 0.02f}, {0.85f, 0.85f, 0.88f}};  // platinum, black, silver
    static const V3 kEyes[kLabStaff] = {{0.25f, 0.45f, 0.7f}, {0.55f, 0.35f, 0.08f}, {0.45f, 0.3f, 0.6f}};    // ice blue, amber, violet
    static const char *kHairStyle[kLabStaff] = {"punkduck_alpha7_long", "short02", "long01"};
    p.colors[kPartSkin] = kSkin[k]; p.colors[kPartHair] = kHair[k]; p.colors[kPartEyes] = kEyes[k];
    p.colors[kPartShirt] = V3{0.9f, 0.91f, 0.92f}; p.colors[kPartPants] = V3{0.86f, 0.87f, 0.89f}; p.colors[kPartShoes] = V3{0.85f, 0.85f, 0.86f};
    p.colors[kPartAccent] = V3{0.3f, 0.75f, 0.72f};
    p.hairStyle = woman ? kHairLong : kHairShort; p.top = 0; p.bottom = 0;
    wear(kWHair, kHairStyle[k]);
    static const char *kSkinTex[kLabStaff] = {"young_caucasian_female", "young_caucasian_male2", "young_african_female"};
    wear(kWSkin, kSkinTex[k]);
    wear(kWOutfit, woman ? "toigo_female_suit_2" : "toigo_male_suit_tie_and_jacket");
    return p;
  };
  // The spirits' shapes (errand.hpp kSpiritPerson): MakeHuman pieces by name (none of them without the assets: then
  // just tall, tinted people). The forest's antlered, moth-winged, in a long green dress; the lake's pale blue, in a
  // robe; the hearth's a short, ember-skinned woman with faun horns.
  auto spiritLook = [](int k) {
    CharacterParams p = randomCharacter(0x5917u + uint32_t(k) * 7919u);
    const Wardrobe &wr = wardrobe();
    auto wear = [&](int slot, const char *name) { p.wear[slot] = wr.find(slot, name); };
    auto ears = [&](const char *name, float amt) { if (const int v = wr.find(kNumWear + 1, name)) { p.shape[1] = v; p.shapeAmt[1] = amt; } };
    for (int &w : p.wear) w = 0;
    for (int &sh : p.shape) sh = 0;
    p.facialHair = kFaceNone; p.hat = kHatNone; p.glasses = kGlassesNone; p.shoes = kShoeBare; p.scarf = false; p.age = 30.f; p.weight = 0.f; p.asMade = 0;
    static const float kGlow[kSpirits] = {0.3f, 0.2f, 0.25f, 0.22f, 0.25f, 0.35f};  // (their skin and hair give a little light: wavefront.hpp squares the albedo for it)
    p.glow = getenv("PVC_SPIRITGLOW") ? float(atof(getenv("PVC_SPIRITGLOW"))) : kGlow[k];
    if (k == kSpiritForest) {
      p.sex = 1.f; p.height = 1.86f; p.build = 0.8f; p.muscle = 0.3f;
      p.colors[kPartSkin] = V3{0.62f, 0.74f, 0.52f}; p.colors[kPartHair] = V3{0.25f, 0.42f, 0.16f}; p.colors[kPartEyes] = V3{0.75f, 0.6f, 0.15f};
      p.colors[kPartShirt] = V3{0.2f, 0.42f, 0.22f}; p.bottom = kBottomDress; p.colors[kPartPants] = p.colors[kPartShirt];
      p.hairStyle = kHairLong; wear(kWHair, "cortu_shaggy_green_hair"); wear(kWOutfit, "elvs_goddess_dress1"); wear(kWHat, "elvs_deer_antlers_1");
      wear(kWWings, "elvs_static_wings5_fairy_moth1"); ears("elvs_flap_ears_2", 0.8f);
      if (p.wear[kWHat]) p.hat = kHatBeanie;  // (a hat slot item shows only with a hat on: the antlers)
    } else if (k == kSpiritLake) {
      p.sex = 0.f; p.height = 1.88f; p.build = 0.85f; p.muscle = 0.4f;
      p.colors[kPartSkin] = V3{0.62f, 0.74f, 0.86f}; p.colors[kPartHair] = V3{0.78f, 0.84f, 0.9f}; p.colors[kPartEyes] = V3{0.2f, 0.45f, 0.75f};
      p.colors[kPartShirt] = V3{0.16f, 0.26f, 0.45f}; p.colors[kPartPants] = p.colors[kPartShirt];
      p.hairStyle = kHairLong; wear(kWHair, "long01"); wear(kWOutfit, "donitz_monk_robe"); ears("elvs_flap_ears_1", 0.5f);
    } else if (k == kSpiritHearth) {
      p.sex = 1.f; p.height = 0.85f; p.build = 0.95f; p.muscle = 0.3f; p.weight = 0.25f;  // (a grown woman, a short one: no taller than the stove)
      p.colors[kPartSkin] = V3{0.86f, 0.46f, 0.24f}; p.colors[kPartHair] = V3{0.95f, 0.55f, 0.12f}; p.colors[kPartEyes] = V3{1.f, 0.75f, 0.2f};
      p.colors[kPartShirt] = V3{0.3f, 0.24f, 0.22f}; p.colors[kPartPants] = p.colors[kPartShirt];
      p.hairStyle = kHairShort; wear(kWHair, "cortu_strawberry_cloud_hair"); wear(kWOutfit, "wdg_mycenaean_tunic"); wear(kWHorns, "culturalibre_faun_horns");
      ears("elvs_flap_ears_3", 0.7f);
    }
    if (k == kSpiritMountain) {  // huge, grey as granite, bearded, in a Norse tunic and boots
      p.sex = 0.f; p.height = 2.f; p.build = 1.f; p.muscle = 0.85f; p.weight = 0.2f; p.age = 55.f;
      p.colors[kPartSkin] = V3{0.5f, 0.52f, 0.55f}; p.colors[kPartHair] = V3{0.6f, 0.6f, 0.62f}; p.colors[kPartEyes] = V3{0.85f, 0.6f, 0.25f};
      p.colors[kPartShirt] = V3{0.36f, 0.33f, 0.3f}; p.colors[kPartPants] = V3{0.27f, 0.25f, 0.23f}; p.colors[kPartShoes] = V3{0.24f, 0.19f, 0.15f};
      p.hairStyle = kHairShort; p.shoes = kShoeBoot; p.facialHair = kFaceBeard;  // (the basic full beard, in his hair's grey)
      wear(kWTop, "rehmanpolanski_viking_tunic"); wear(kWBottom, "rehmanpolanski_viking_pants"); wear(kWShoes, "rehmanpolanski_viking_boots");
    } else if (k == kSpiritWind) {  // slight, pale as the sky, white-haired, with dragonfly wings
      p.sex = 1.f; p.height = 1.72f; p.build = 0.7f; p.muscle = 0.3f;
      p.colors[kPartSkin] = V3{0.8f, 0.88f, 0.95f}; p.colors[kPartHair] = V3{0.95f, 0.97f, 1.f}; p.colors[kPartEyes] = V3{0.55f, 0.8f, 0.95f};
      p.colors[kPartShirt] = V3{0.72f, 0.84f, 0.95f}; p.bottom = kBottomDress; p.colors[kPartPants] = p.colors[kPartShirt];
      p.hairStyle = kHairLong; wear(kWHair, "punkduck_alpha7_long"); wear(kWOutfit, "elvs_goddess_dress3"); wear(kWWings, "elvs_static_wings1_dragonfly");
      ears("elvs_flap_ears_1", 0.6f);
    } else if (k == kSpiritMoon) {  // silver-skinned, night-haired, in a dark kimono
      p.sex = 0.f; p.height = 1.83f; p.build = 0.75f; p.muscle = 0.35f;
      p.colors[kPartSkin] = V3{0.84f, 0.85f, 0.92f}; p.colors[kPartHair] = V3{0.08f, 0.08f, 0.15f}; p.colors[kPartEyes] = V3{0.75f, 0.78f, 0.95f};
      p.colors[kPartShirt] = V3{0.12f, 0.14f, 0.3f}; p.colors[kPartPants] = p.colors[kPartShirt];
      p.hairStyle = kHairLong; wear(kWHair, "long01"); wear(kWOutfit, "mindfront_kimono"); ears("elvs_flap_ears_2", 0.5f);
    }
    return p;
  };
  auto syncKids = [&](bool rebuild) {
    if (!crowd) return;
    if (rebuild) {
      const int base = crowd->baseCount();
      crowd->truncate(base); families.truncate(base); npcHouse0.resize(size_t(base));
      std::vector<Child> all = islandKids;
      for (const Child &k : village.children) if (!k.island) all.push_back(k);
      for (Child &k : all) k.npc = -1;
      for (Newcomer &nc : village.newcomers) nc.npc = -1;
      for (int &sn : village.spiritNpc) sn = -1;
      for (int &ln : village.labNpc) ln = -1;
      village.newcomers.erase(std::remove_if(village.newcomers.begin(), village.newcomers.end(), [&](const Newcomer &nc) {
        return nc.house < 0 || nc.house >= int(world.houses.size()) || nc.group < 0 || nc.group >= crowd->groups() || nc.name.empty(); }), village.newcomers.end());
      for (Newcomer &nc : village.newcomers) if (nc.partner >= int(village.newcomers.size())) nc.partner = -1;
      auto parentOk = [&](int p, bool you) { return (p >= 0 && p < kMaxVillagers) || (you && p == kYou); };  // (a newcomer's: checked as they join)
      all.erase(std::remove_if(all.begin(), all.end(), [&](const Child &k) { return !k.island && (!parentOk(k.pa, (k.firsts & (kFirstClone | kFirstLab)) != 0) || !parentOk(k.pb, true) || k.name.empty()); }), all.end());
      village.expecting.erase(std::remove_if(village.expecting.begin(), village.expecting.end(), [&](const Expecting &e) { return !parentOk(e.a, e.cloneOf >= 0 || e.b == kYou) || !parentOk(e.b, true) || (e.cloneOf >= 0 && !parentOk(e.cloneOf, false)); }), village.expecting.end());
      for (Expecting &e : village.expecting) if (e.bearer != -3 && e.bearer != -1 && !parentOk(e.bearer, true)) e.bearer = -1;  // (a carrier who's not here: the lab's tank)
      village.children = all;
    }
    kidGrown.resize(village.children.size());
    for (size_t k = 0; k < village.children.size(); ++k) {
      const Child &c = village.children[k];
      kidGrown[k] = kidLookOf(c);
    }
    // who joins now, in the order they did (children from the day they walk, newcomers from the day they came;
    // on the same day the children first): the villager indices then match a save's
    std::vector<std::pair<int, int>> order;  // (k: a child's index; -1 - k: a newcomer's)
    for (size_t k = 0; k < village.children.size(); ++k) if (village.children[k].npc < 0 && childWalkDay(village.children[k]) <= day) order.push_back({childWalkDay(village.children[k]), int(k)});
    for (size_t k = 0; k < village.newcomers.size(); ++k) if (village.newcomers[k].npc < 0 && village.newcomers[k].day <= day) order.push_back({village.newcomers[k].day, -1 - int(k)});
    for (int k = 0; k < kSpirits; ++k) {  // the spirits, the day your magic woke (the later three: the day they came): after the others that day
      const int jd = k < kSpiritsOld ? village.spiritJoin : village.spiritJoin2;
      if (jd >= 0 && jd <= day && village.spiritNpc[k] < 0) order.push_back({jd, -100000 - k});
    }
    for (int k = 0; k < kLabStaff; ++k)  // the lab's staff, the day it was first seen: after the others that day
      if (lab.on && village.labJoin >= 0 && village.labJoin <= day && village.labNpc[k] < 0) order.push_back({village.labJoin, -200000 - k});
    std::stable_sort(order.begin(), order.end(), [](const std::pair<int, int> &a, const std::pair<int, int> &b) { return a.first < b.first || (a.first == b.first && a.second >= 0 && b.second < 0); });
    for (const auto &[jd, k] : order) {
      if (k <= -200000) {  // one of the lab's staff: no house (they sleep at the lab: the edge of the green), a family of their own
        const int lk = -200000 - k;
        const int i = crowd->addNpc(labLook(lk), kLabFirst[lk], 0, -1, lab.door + lab.ax * (1.2f * float(lk - 1)), 6.5f, 22.5f, 1.15f);
        if (i < 0) break;
        village.labNpc[lk] = i;
        if (getenv("PVC_TALKLOG") || getenv("PVC_NPCLOG")) printf("lab: %s %s joins as villager %d (day %d)\n", kLabFirst[lk], kLabSurname[lk], i, village.labJoin);
        crowd->setJob(i, kWorkTend, 9.f, 17.f, &lab.work[lk], &lab.face[lk], 1);
        families.addNewcomer(i, kLabSurname[lk], -1);
        npcHouse0.push_back(-1);
        village.resize(std::max(crowd->count(), int(village.mem.size())));
        continue;
      }
      if (k <= -100000) {  // a spirit: no house, no family, no day of its own (shown at night, at its place)
        const int sk = -100000 - k;
        const int i = crowd->addNpc(spiritLook(sk), kSpiritPerson[sk], 0, -1, spiritOk[sk] ? spiritHome[sk] : crowd->group(0).home, 0.f, 24.f, 1.f);
        if (i < 0) break;
        village.spiritNpc[sk] = i;
        crowd->setSpirit(i, false, spiritHome[sk]);
        families.addNewcomer(i, "", -1);
        npcHouse0.push_back(-1);
        village.resize(std::max(crowd->count(), int(village.mem.size())));  // (only ever grows here: a save's memories of those yet to rejoin are kept)
        continue;
      }
      if (k < 0) {  // a newcomer: at their door, with a family of their own (or their partner's)
        Newcomer &nc = village.newcomers[size_t(-1 - k)];
        const HousePlaced &hp = world.houses[size_t(nc.house)];
        const int pn = nc.partner >= 0 ? village.newcomers[size_t(nc.partner)].npc : -1;
        const float age = nc.age + float((day - nc.day) / kSeasonDays);
        float wake = 6.f + float(nc.seed % 5u) * 0.4f, bed = 21.f + float((nc.seed >> 4) % 4u) * 0.5f, speed = 1.15f;
        const int ck = village.cloneOf(nc.seed);  // (a grown clone: out of the lab's door, the first time; a nature like the original's)
        const V3 at = ck >= 0 && lab.on && day == nc.day ? lab.door + lab.az * 1.2f : hp.door + hp.out * (1.6f + 0.8f * float(-1 - k & 1));
        const int i = crowd->addNpc(newcomerLook(nc, age), nc.name, nc.group, nc.house, at, wake, bed, speed);
        if (i < 0) break;
        nc.npc = i;
        if (ck >= 0 && village.clones[size_t(ck)].of < crowd->count()) crowd->setTrait(i, crowd->traitKind(village.clones[size_t(ck)].of));
        families.addNewcomer(i, nc.surname, pn);
        npcHouse0.push_back(nc.house);
        village.resize(std::max(crowd->count(), int(village.mem.size())));  // (only ever grows here: a save's memories of those yet to rejoin are kept)
        continue;
      }
      Child &c = village.children[size_t(k)];
      if ((c.pa >= crowd->count() && c.pa != kYou) || c.pb >= crowd->count()) continue;  // (a newcomer's, not here yet)
      if (c.house < 0) c.house = c.pb == kYou ? homeIdx : c.pa >= 0 && c.pa < crowd->count() ? npcHouse0[size_t(std::min(c.pa, int(npcHouse0.size()) - 1))] : -1;
      const float age = childAgeAt(c, day, hour);
      float wake, bed, speed; kidDay(age, wake, bed, speed);
      const float ang = 1.3f * float(k);  // (beside a parent, each child a different way)
      V3 at = (c.pa >= 0 && c.pa < crowd->count() ? crowd->body(c.pa).pos : crowd->group(c.group).home) + V3{std::cos(ang), 0.f, std::sin(ang)} * 1.1f;
      const int i = crowd->addNpc(childAt(kidGrown[size_t(k)], age), c.name, c.group, c.house, at, wake, bed, speed);
      if (i < 0) break;
      c.npc = i;
      if (c.firsts & kFirstAdopted) crowd->setTrait(i, int(talkHash(c.seed * 0x2C1B3C6Du + 77u) >> 8) % 10);  // (adopted: a nature all their own)
      else if (!c.island) crowd->setTrait(i, childNature(c, c.pa >= 0 && c.pa < crowd->count() ? crowd->traitKind(c.pa) : -1, c.pb >= 0 && c.pb < crowd->count() ? crowd->traitKind(c.pb) : -1));
      families.addChild(i, c.pa, c.pb);
      npcHouse0.push_back(c.house);
      village.resize(std::max(crowd->count(), int(village.mem.size())));
      if (village.yours(c) && size_t(i) < village.mem.size()) {  // yours: they know you from the cradle, and you know all about them
        NpcMemory &mm = village.mem[size_t(i)];
        if (mm.talks == 0) { mm.talks = 1; mm.friendship = std::min(90, 55 + 2 * c.care); }
        mm.likeKnown = 1; mm.tasteKnown |= 1 | 2 | 8 | 16 | 32;
      }
    }
  };
  auto kidsGrow = [&]() {  // their looks and days, as they grow (each game hour)
    if (!crowd) return;
    for (size_t k = 0; k < village.children.size() && k < kidGrown.size(); ++k) {
      const Child &c = village.children[k];
      if (c.npc < 0 || c.npc >= crowd->count()) continue;
      const float age = childAgeAt(c, day, hour);
      CharacterParams look = childAt(kidGrown[k], age);
      look.age = std::fmax(look.age, std::fmin(age, 99.f));  // (grown: older still, a year a season)
      crowd->setLook(c.npc, look);
      float wake, bed, speed; kidDay(age, wake, bed, speed); crowd->setDay(c.npc, wake, bed, speed);
    }
  };
  // Growing old (errand.hpp): everyone ages a year a season. Looks, days and work follow it: a worker of
  // kRetireAge hands their work to a grown child (else kin, else anyone free) or it lapses, and (if
  // village.passingOn) the very old pass on at their span. All of it worked out again from day 0's villagers
  // on a load or a new game, so nothing but the passings needs saving. live: in play (a passing is news).
  std::vector<CharacterParams> look0; std::vector<float> age0, walk0, bed0, wake0;  // the grown villagers on day 0
  std::vector<int> jobs0; std::vector<JobPlace> jobPlace0;
  int agedSeason = -1;
  std::vector<int> passedNow;  // (live: who has just passed on, for the word on screen)
  auto ageAtDay = [&](int i, int d) -> float {
    if (i < int(age0.size())) return age0[size_t(i)] + float(d / kSeasonDays);
    if (const int nk = village.newcomerOf(i); nk >= 0) { const Newcomer &nc = village.newcomers[size_t(nk)]; return nc.age + float((d - nc.day) / kSeasonDays); }
    const int k = village.childOf(i);
    return k >= 0 ? childAgeAt(village.children[size_t(k)], d, 0.f) : 30.f;
  };
  auto settleAge = [&](bool live) {
    if (!crowd || age0.empty()) return;
    kidsGrow();
    const int n = crowd->count(), base = std::min(int(age0.size()), n);
    village.growOld(n);
    agedSeason = day / kSeasonDays;
    const uint32_t seed = terrainEntry ? terrainEntry->seed : 1u;
    for (int i = 0; i < base && village.passingOn; ++i) {  // passings due: on the first day of the season they reach their span
      if (village.passed(i)) continue;
      const int span = Village::lifeSpan(seed, i), s = int(std::ceil(float(span) - age0[size_t(i)]));
      int dp = s * kSeasonDays;
      if (s < 1 || dp > day) continue;
      if (live) dp = std::max(dp, day - day % kSeasonDays);  // (the option was off till now: this season, not back then)
      VillageCtx c = villageCtx(); c.day = dp; c.hour = 6.f;
      village.passOn(c, i, span);
      if (live) passedNow.push_back(i);
    }
    families.forgetPassings();
    for (int i : village.passings) if (i < n) { crowd->setGone(i, true); families.passOn(i, crowd->name(i), village.passedDay[size_t(i)]); }
    if (village.passed(trackNpc)) trackNpc = -1;  // (the compass: nobody to find)
    for (int i = 0; i < n; ++i) if (!village.passed(i) && crowd->gone(i)) crowd->setGone(i, false);  // (a load from before it)
    for (int i = 0; i < base; ++i) {  // looks and days: grey and slower, to bed earlier
      if (village.passed(i)) continue;
      const float a0 = age0[size_t(i)], a = std::fmin(ageAtDay(i, day), 99.f);
      CharacterParams look = look0[size_t(i)]; look.age = a;
      crowd->setLook(i, look);
      const float slow = (std::fmax(a - 55.f, 0.f) - std::fmax(a0 - 55.f, 0.f)) / 25.f, early = (std::fmax(a - 50.f, 0.f) - std::fmax(a0 - 50.f, 0.f)) / 35.f;
      crowd->setDay(i, wake0[size_t(i)], bed0[size_t(i)] - early, std::fmax(walk0[size_t(i)] - 0.25f * slow, 0.55f));
    }
    for (const Newcomer &nc : village.newcomers)  // newcomers: a year a season from the age they came
      if (nc.npc >= 0 && nc.npc < n && !village.passed(nc.npc)) crowd->setLook(nc.npc, newcomerLook(nc, ageAtDay(nc.npc, day)));
    if (village.youGrow) charParams.age = std::clamp(village.youAge0 + float((day - village.youFrom) / kSeasonDays), 18.f, 90.f);
    // the work: replayed season by season from day 0's jobs
    std::vector<int> jb(size_t(n), kJobNone), from(size_t(n), -1);
    for (int i = 0; i < base && i < int(jobs0.size()); ++i) { jb[size_t(i)] = jobs0[size_t(i)]; from[size_t(i)] = i; }
    std::fill(village.retiredJob.begin(), village.retiredJob.end(), int(kJobNone));
    std::fill(village.heirOf.begin(), village.heirOf.end(), -1);
    std::fill(village.tookFrom.begin(), village.tookFrom.end(), -1);
    auto here = [&](int j, int d) {  // on the island and not passed on, that day
      const int k = village.childOf(j), nk = village.newcomerOf(j);
      return !(village.passed(j) && village.passedDay[size_t(j)] <= d) && (k < 0 || village.children[size_t(k)].born <= d) && (nk < 0 || village.newcomers[size_t(nk)].day <= d);
    };
    struct Open { int job, from, was; };  // work nobody was there to take on: the next to grow up takes it
    std::vector<Open> open;
    for (int s = 1; s <= day / kSeasonDays; ++s) {
      const int d = s * kSeasonDays;
      for (size_t o = 0; o < open.size();) {  // grown up since: the first free (kin of the one who left it first)
        const Open &w = open[o]; int who = -1, best = 1 << 30;
        for (int j = 0; j < n; ++j) {
          if (jb[size_t(j)] != kJobNone || crowd->groupOf(j) != crowd->groupOf(w.was) || !here(j, d) || crowd->spirit(j)) continue;
          const float a = ageAtDay(j, d);
          if (a < 18.f || a >= kRetireAge) continue;
          const int score = (village.taughtFor(j, w.job) ? 0 : families.kin(w.was, j) != kKinNone ? 1 : 2) * 1000 + j;
          if (score < best) { best = score; who = j; }
        }
        if (who < 0) { ++o; continue; }
        jb[size_t(who)] = w.job; from[size_t(who)] = w.from; village.tookFrom[size_t(who)] = w.was;
        if (village.retiredJob[size_t(w.was)] != kJobNone) village.heirOf[size_t(w.was)] = who;
        open.erase(open.begin() + long(o));
      }
      for (int i = 0; i < n; ++i) {
        if (jb[size_t(i)] == kJobNone) continue;
        const bool gone = !here(i, d);
        if (!gone && ageAtDay(i, d) < kRetireAge) continue;
        int heir = -1, best = 1 << 30;
        for (int j = 0; j < n; ++j) {
          if (j == i || jb[size_t(j)] != kJobNone || crowd->groupOf(j) != crowd->groupOf(i) || !here(j, d) || crowd->spirit(j)) continue;
          const float a = ageAtDay(j, d);
          if (a < 18.f || a >= kRetireAge) continue;
          const int kin = families.kin(i, j), score = (village.taughtFor(j, jb[size_t(i)]) ? 0 : kin == kKinChild ? 1 : kin != kKinNone ? 2 : 3) * 1000 + j;  // (first: a child you taught the trade)
          if (score < best) { best = score; heir = j; }
        }
        if (!gone) { village.retiredJob[size_t(i)] = jb[size_t(i)]; village.heirOf[size_t(i)] = heir; }
        if (heir >= 0) { jb[size_t(heir)] = jb[size_t(i)]; from[size_t(heir)] = from[size_t(i)]; village.tookFrom[size_t(heir)] = i; }
        else open.push_back({jb[size_t(i)], from[size_t(i)], i});
        jb[size_t(i)] = kJobNone; from[size_t(i)] = -1;
      }
    }
    village.jobs.assign(size_t(n), kJobNone); jobPlace.assign(size_t(n), JobPlace{});
    for (int i = 0; i < n; ++i) {
      if (from[size_t(i)] >= 0 && size_t(from[size_t(i)]) < jobPlace0.size()) jobPlace[size_t(i)] = jobPlace0[size_t(from[size_t(i)])];
      village.jobs[size_t(i)] = jobPlace[size_t(i)].n ? jb[size_t(i)] : int(kJobNone);
      const int w = village.jobs[size_t(i)];
      if (crowd->spirit(i)) village.jobs[size_t(i)] = kJobNone;  // (a spirit: no work)
      if (village.jobs[size_t(i)] == kJobNone) { crowd->setJob(i, kWorkNone, 0.f, 0.f, nullptr, nullptr, 0); crowd->setLoads(i, 0, 0); }
      else crowd->setLoads(i, jobLoad(w, seasonOf(day), false), jobLoad(w, seasonOf(day), true));
    }
    applySeason(seasonOf(day), false);
  };
  // Homes (errand.hpp Newcomer, HomeMove). At the turn of a season: in each village, half the time, the oldest grown
  // child (20-39, single) still living with a parent moves into an empty house there; and, half the time, newcomers
  // come over the water to a house that has stood empty two seasons or more (one household a season on the island).
  // Saved (moves, newcomers), not worked out again. live: in play (word on screen).
  std::vector<std::string> homeSaid;
  auto caps = [](std::string m) { for (char &ch : m) ch = char(std::toupper((unsigned char)ch)); return m; };
  const bool homeLog = getenv("PVC_HOMELOG") != nullptr;
  auto applyMoves = [&]() {
    if (!crowd) return;
    for (const HomeMove &m : village.moves)
      if (m.i >= 0 && m.i < crowd->count() && m.house >= 0 && m.house < int(world.houses.size())) {
        crowd->setHouse(m.i, m.house);
        if (size_t(m.i) < npcHouse0.size()) npcHouse0[size_t(m.i)] = m.house;
      }
  };
  auto houseGroup = [&](int h) {  // the village a house belongs to: the nearest green
    int g = -1; float best = 1e9f;
    for (int k = 0; k < crowd->groups(); ++k) {
      const V3 d = world.houses[size_t(h)].door - crowd->group(k).home;
      const float r = std::hypot(d.x, d.z);
      if (r < best) { best = r; g = k; }
    }
    return g;
  };
  auto bringNewcomers = [&](int h, uint32_t hn, bool live) {  // a household into house h
    const int g = houseGroup(h);
    if (g < 0) return false;
    const bool two = (hn >> 4) % 5u < 3u;
    std::vector<std::string> usedSur(families.surname);
    for (const Newcomer &o : village.newcomers) usedSur.push_back(o.surname);
    std::string sur;
    for (uint32_t k = 0; k < 12u && sur.empty(); ++k) {
      const std::string t = kNewSurnames[((hn >> 8) + k) % 12u];
      if (std::find(usedSur.begin(), usedSur.end(), t) == usedSur.end()) sur = t;
    }
    if (sur.empty()) sur = kNewSurnames[(hn >> 8) % 12u];
    auto nameFree = [&](const std::string &nm) {
      for (int i = 0; i < crowd->count(); ++i) if (nm == crowd->name(i)) return false;
      for (const Newcomer &o : village.newcomers) if (o.name == nm) return false;
      return true;
    };
    const int k0 = int(village.newcomers.size());
    float age0 = 22.f + float((hn >> 12) % 22u);
    int firstWoman = -1;
    for (int p = 0; p < (two ? 2 : 1); ++p) {
      Newcomer nc; nc.surname = sur; nc.group = g; nc.house = h; nc.day = day;
      for (uint32_t t = 0; t < 16u; ++t) {  // (a couple: mostly a man and a woman)
        nc.seed = talkHash(hn * 0x2C1B3C6Du + uint32_t(p) * 7919u + t * 104729u) | 1u;
        nc.woman = randomCharacter(nc.seed).sex > 0.5f;
        if (p == 0 || nc.woman != firstWoman || (hn >> 20) % 7u == 0u) break;
      }
      if (p == 0) firstWoman = nc.woman;
      nc.age = p == 0 ? age0 : std::clamp(age0 + float(int((hn >> 24) % 13u) - 6), 21.f, 60.f);
      for (uint32_t t = 0; t < 12u && nc.name.empty(); ++t) {
        const std::string nm = kNewNames[nc.woman][((hn >> (2 + p * 5)) + t) % 12u];
        if (nameFree(nm)) nc.name = nm;
      }
      if (nc.name.empty()) return false;
      nc.partner = two ? k0 + 1 - p : -1;
      village.newcomers.push_back(nc);
    }
    syncKids(false);
    if (village.newcomers[size_t(k0)].npc < 0) { village.newcomers.resize(size_t(k0)); return false; }
    const int nb = village.welcomeFrom(villageCtx(), k0);
    const std::string vn = crowd->group(g).name;
    if (live) homeSaid.push_back(caps("NEWCOMERS IN " + vn + " - " + village.newcomerNames(k0) + (two ? " HAVE" : " HAS") + " COME OVER THE WATER"));
    if (homeLog) {
      const V3 p = crowd->body(village.newcomers[size_t(k0)].npc).pos;
      printf("newcomers: %s to house %d in %s, day %d (welcome from %s), npc %d at %.1f %.1f %.1f\n", village.newcomerNames(k0).c_str(), h, vn.c_str(), day,
             nb >= 0 ? crowd->name(nb) : "nobody", village.newcomers[size_t(k0)].npc, p.x, p.y, p.z);
    }
    return true;
  };
  auto settleHomes = [&](bool live) {
    if (!crowd || !openWorld) return;
    const int n = crowd->count(), nh = int(world.houses.size()), season = day / kSeasonDays;
    const uint32_t seed = terrainEntry ? terrainEntry->seed : 1u;
    const VillageCtx vc = villageCtx();
    std::vector<int> living(size_t(nh), 0), lastGone(size_t(nh), 0);
    for (int i = 0; i < n; ++i) {
      const int h = crowd->house(i);
      if (h < 0 || h >= nh) continue;
      if (village.passed(i)) lastGone[size_t(h)] = std::max(lastGone[size_t(h)], village.passedDay[size_t(i)]);
      else ++living[size_t(h)];
    }
    auto empty = [&](int h) {  // (the plot's new house: only for the newcomers it was built for, until they've lived there)
      return h != homeIdx && !world.houses[size_t(h)].home && living[size_t(h)] == 0 && (h != plotIdx || village.plotFor >= 0);
    };
    for (int g = 0; g < crowd->groups(); ++g) {  // a grown child moves out
      if (talkHash(seed * 0x68E31DA4u + uint32_t(season) * 7919u + uint32_t(g) * 31u) & 1u) continue;
      int who = -1; float oldest = 0.f;
      for (int i = 0; i < n; ++i) {
        if (village.passed(i) || crowd->groupOf(i) != g || i == village.sweet || village.partnerOf(vc, i) >= 0 || village.newcomerOf(i) >= 0) continue;
        const float a = ageAtDay(i, day);
        const int hs = crowd->house(i);
        if (a < 20.f || a >= 40.f || hs < 0 || hs == homeIdx) continue;
        bool withParent = false, withChild = false;  // (living with a parent; not with a child of their own)
        for (int j = 0; j < n; ++j) {
          if (j == i || village.passed(j) || crowd->house(j) != hs) continue;
          const int kn = families.kin(i, j);
          withParent = withParent || kn == kKinParent; withChild = withChild || kn == kKinChild;
        }
        if (withParent && !withChild && a > oldest) { oldest = a; who = i; }
      }
      if (who < 0) continue;
      int to = -1; float best = 1e9f;
      for (int h = 0; h < nh; ++h) {
        if (!empty(h) || houseGroup(h) != g) continue;
        const V3 d = world.houses[size_t(h)].door - crowd->group(g).home;
        if (std::hypot(d.x, d.z) < best) { best = std::hypot(d.x, d.z); to = h; }
      }
      if (to < 0) continue;
      --living[size_t(crowd->house(who))]; ++living[size_t(to)];
      village.moves.push_back({who, to, day});
      crowd->setHouse(who, to);
      if (size_t(who) < npcHouse0.size()) npcHouse0[size_t(who)] = to;
      if (live) homeSaid.push_back(caps(std::string(crowd->name(who)) + " HAS MOVED INTO A HOUSE OF THEIR OWN IN " + crowd->group(g).name));
      if (homeLog) printf("moved: %s (%.0f) to house %d, day %d\n", crowd->name(who), double(oldest), to, day);
    }
    const uint32_t hn = talkHash(seed * 0x1B873593u + uint32_t(season) * 104729u);
    const bool room = n + 2 + village.babiesOut() + int(village.expecting.size()) <= kMaxVillagers;
    if (season >= 2 && !(hn & 1u) && room && !village.noGrowth) {  // newcomers, to a house long empty (not when the village isn't to grow: the option)
      std::vector<int> can;
      for (int h = 0; h < nh; ++h) if (empty(h) && day - lastGone[size_t(h)] >= 2 * kSeasonDays && houseGroup(h) >= 0) can.push_back(h);
      if (!can.empty()) bringNewcomers(can[size_t((hn >> 3) % uint32_t(can.size()))], hn, live);
    }
  };
  // the acts on a page of the social menu (some only with some people: your sweetheart, your partner; not asking a child out)
  auto shownActs = [&](int w, int page) {
    std::vector<int> v;
    for (int k = page * kSocPage; k < std::min(int(kSocKinds), (page + 1) * kSocPage); ++k) {
      if (k == kSocPart && village.sweet != w) continue;
      if (k == kSocFamily && (village.sweet != w || village.sweetStage != kMarried)) continue;
      if (k == kSocRomance && crowd && w >= 0 && w < crowd->count() && crowd->age(w) < 16.f) continue;
      if ((k == kSocRomance || k == kSocFlirt || k == kSocDate) && village.romanceOpt != 0 && village.sweet != w) continue;  // (romance off for you: the option)
      if ((socIntimate(k) || socLove(k)) && village.sweet != w) continue;  // (romance: your sweetheart's)
      if (k == kSocVows && village.sweetStage != kMarried) continue;  // (vows: once wed)
      if ((k == kSocHands || k == kSocNight) && crowd && crowd->spirit(w)) continue;  // (a spirit stays where it is)
      if (k >= kSocGame && crowd && crowd->spirit(w)) continue;  // (a spirit has its own things to do)
      if (socParent(k) && k != kSocHold && k != kSocJoinGame && k != kSocFamMeal && k != kSocAdopt && village.yourChildK(w) < 0) continue;  // (parenting: your own child)
      if (k == kSocFamMeal && !village.familyFolk(w)) continue;  // (your partner or child)
      if (k == kSocAdopt && (village.sweet != w || village.sweetStage != kMarried)) continue;  // (your partner)
      if (k == kSocSpill && village.spillPick(w) < 0) continue;     // (a secret you know that isn't theirs)
      if (socSample(k) && village.sampleCan(villageCtx(), w) != 0) continue;  // (a hair for the lab: once there is one, not a child's, a spirit's or the staff's, not twice)
      if (socClone(k) && village.labAt(w) < 0) continue;  // (a clone: the lab's staff grow it)
      if (k == kSocLabCare && village.labCareCan(villageCtx(), w)) continue;  // (the lab's baby care: the staff, with a baby of yours on the way)
      if (socCarry(k) && (village.carryCan(villageCtx(), w, k) == 60 || village.carryCan(villageCtx(), w, k) == 62)) continue;  // (with child: rest; a check-up, yours)
      if (k == kSocCallFavour && village.owed(w) <= 0) continue;    // (they owe you)
      if (k == kSocReminisce && !village.reminisceCan(villageCtx(), w)) continue;  // (your partner, or a close friend with memories)
      if (k == kSocTend && !(w == village.sweet && village.ailDay >= 0)) continue;  // (your partner, poorly)
      if (k == kSocJoinGame && (kidGame.kind == kKidGameNone || std::find(kidGame.kids.begin(), kidGame.kids.end(), w) == kidGame.kids.end())) continue;  // (only while they're playing)
      if (k == kSocHold && !(village.holdKid >= 0 ? village.parentCan(villageCtx(), w, kSocHold) == 0 : village.yourBabyWith(villageCtx(), w) >= 0)) continue;  // (your baby, in your partner's arms)
      if (socDrama(k) && (village.noDrama || (crowd && (crowd->spirit(w) || crowd->age(w) < 16.f)))) continue;  // (drama: not when it's off, not with spirits or children)
      v.push_back(k);
    }
    return v;
  };
  auto socLast = [&](int w) { int p = kSocPages - 1; while (p > 0 && shownActs(w, p).empty()) --p; return p; };  // (the last page with something on it)
  auto loadGame = [&](bool quiet) {
    SaveData d;
    if (!readSave(d, savePath)) { if (!quiet) say("NO SAVED GAME"); return false; }
    d.g.alive &= (1u << kOrbs) - 1; d.g.camPos = d.g.pos;
    dropTick();
    gameQ.memcpy(gameDev, &d.g, sizeof(GameState)).wait();
    gameQ.memcpy(gWorld, &d.g.alive, sizeof(uint32_t), offsetof(WorldState, orbAlive)).wait();
    *gameHost = d.g;
    hour = d.hour; weather = d.weather; cover = kWeather[weather]; fly = d.fly; thirdPerson = d.thirdPerson; playerName = d.player;
    cam.yaw = std::remainder(d.yaw, 6.2831853f); cam.pitch = d.pitch; discovered = d.discovered; day = d.day; workDay = day; weatherDay = day; autoSaveDay = day;
    std::fill(forage.picked.begin(), forage.picked.end(), -1);
    for (auto &[k, pd] : d.picked) if (k >= 0 && size_t(k) < forage.picked.size()) forage.picked[size_t(k)] = pd;
    if (d.work.size() == workThings.size())  // (placed the same way every run; a different count: a different island, start fresh)
      for (size_t k = 0; k < workThings.size(); ++k) { workThings[k].amt = d.work[k].first; workThings[k].sown = d.work[k].second; }
    for (size_t k = 0; k < piles.size(); ++k) piles[k].amt = k < d.piles.size() ? d.piles[k] : 0.f;
    { std::vector<int> jobs = village.jobs; village = d.village; village.jobs = jobs; }  // (jobs aren't saved)
    if (crowd && village.base > 0 && village.base < crowd->baseCount()) village.shiftFrom(village.base, crowd->baseCount() - village.base);  // (villages added since)
    if (crowd) village.base = crowd->baseCount();
    syncKids(true);  // (the children of this save, walking in the order they did)
    if (lab.on && village.labJoin < 0) { village.labJoin = day; syncKids(false); }  // (an older save: the lab's staff join today)
    if (getenv("PVC_TALKLOG")) printf("load: %zu triangles, %d villagers (base %d), spirits joined day %d as %d %d %d, day %d\n", village.triangles.size(), crowd ? crowd->count() : 0, crowd ? crowd->baseCount() : 0, village.spiritJoin, village.spiritNpc[0], village.spiritNpc[1], village.spiritNpc[2], day);
    village.validate(crowd ? crowd->count() : 0, int(pois.size()));
    settleAge(false);  // (their ages, work and passings as of this save's day)
    applyMoves();      // (grown children in houses of their own)
    if (openWorld && crowd) { village.tinker = village.tinkerOf(villageCtx()); village.miller = village.millerOf(villageCtx()); }
    seedWardrobe();
    if (petsOn) {  // your pets as they were (an older save: the strays where they always are)
      if (d.petsSaved) for (int k = 0; k < kPets; ++k) pets.pets[k] = d.pets[k];
      else pets.strays(petStrayAt[0], petStrayAt[1], petStrayAt[2], petStrayAt[3], petStrayAt[4], petStrayAt[5]);
      pets.trail.clear(); pets.stickOut = false; petOpen = -1; naming = false;
    }
    if (openWorld) village.goalUpdate(villageCtx(), true);
    if (studio) studio->load(savePath + ".portraits");  // (the villagers' portraits as of this save; none: retaken as you talk)
    say("GAME LOADED");
    return true;
  };
  std::vector<std::vector<V3>> shopPaths;
  for (const SceneEntry &e : entries) if (e.path) shopPaths.push_back(e.points);
  // The lab: 26-50 m from the first green's middle, 4.5 m clear all round of the houses, the paths, the props, the lamps,
  // the fires, the trees, the mill and the bridge (before the workshop and pump, which keep clear of it; before a save
  // loads: its staff are villagers), on ground level within 0.6 m; its doorway toward the green.
  if (openWorld && crowd && terrain) {
    V3 green{}; bool haveGreen = false;
    for (const SceneEntry &e : entries) if (e.npc && !haveGreen) { green = e.pos; haveGreen = true; }
    if (const char *lp = getenv("PVC_LABAT")) {  // test aid: the lab here (x,z)
      float x = 0.f, z = 0.f;
      if (sscanf(lp, "%f,%f", &x, &z) == 2) { lab.on = true; lab.c = {x, terrain->heightAt(x, z), z}; }
    }
    for (float r = 26.f; r <= 50.f && haveGreen && !lab.on; r += 3.f)
      for (int a = 0; a < 32 && !lab.on; ++a) {
        const float an = 6.2831853f * (float(a) + 0.5f) / 32.f, x = green.x + r * std::cos(an), z = green.z + r * std::sin(an);
        if (!terrain->clearSpot(x, z, 4.2f, 0.6f) || terrain->heightAt(x, z) < terrain->waterLevel() + 0.6f || nearFireAt(x, z, 9.f)) continue;
        bool ok = true;
        for (int j = -2; j <= 2 && ok; ++j)
          for (int i = -2; i <= 2 && ok; ++i) ok = terrain->trunkClear(x + 2.f * float(i), z + 2.f * float(j), 1.6f);
        for (const auto &pl : shopPaths)
          for (size_t k = 0; ok && k + 1 < pl.size(); ++k) {
            const V3 a0 = pl[k], b0 = pl[k + 1];
            const float bx = b0.x - a0.x, bz = b0.z - a0.z, l2 = std::max(bx * bx + bz * bz, 1e-4f);
            const float t = std::clamp(((x - a0.x) * bx + (z - a0.z) * bz) / l2, 0.f, 1.f);
            if (std::hypot(x - a0.x - bx * t, z - a0.z - bz * t) < 6.f) ok = false;
          }
        for (const HousePlaced &o : world.houses) if (std::hypot(x - o.center.x, z - o.center.z) < std::hypot(o.info.w, o.info.d) * 0.5f + 10.f) ok = false;  // (room for the tinker's workshop beside a house)
        for (int k = 0; k < world.state.nProps; ++k) { const PropInstance &pr = world.state.props[k]; if (std::hypot(x - pr.pos.x, z - pr.pos.z) < pr.radius + 5.f) ok = false; }
        for (const StoryThing &t : storyThings) if (std::hypot(x - t.p.x, z - t.p.z) < 7.f) ok = false;
        for (const WorkThing &t : workThings) if (std::hypot(x - t.p.x, z - t.p.z) < 6.f) ok = false;
        for (const SceneEntry &e : entries) if (e.lamp && std::hypot(x - e.pos.x, z - e.pos.z) < 5.5f) ok = false;
        for (const V3 &q : pathLampAt) if (std::hypot(x - q.x, z - q.z) < 5.5f) ok = false;
        for (int k = 0; k < crowd->groups(); ++k) { const NpcGroup &g = crowd->group(k); if (std::hypot(x - g.home.x, z - g.home.z) < g.radius + 8.f) ok = false; }
        if (mill.on && std::hypot(x - mill.o.x, z - mill.o.z) < 14.f) ok = false;
        if (bridge.on && std::hypot(x - bridge.mid.x, z - bridge.mid.z) < bridge.half + 10.f) ok = false;
        if (!ok) continue;
        lab.on = true; lab.c = {x, terrain->heightAt(x, z), z};
      }
    if (lab.on) {
      lab.az = norm(V3{green.x - lab.c.x, 0.f, green.z - lab.c.z}); lab.yaw = std::atan2(lab.az.x, lab.az.z);
      lab.ax = V3{std::cos(lab.yaw), 0.f, -std::sin(lab.yaw)};
      lab.door = lab.c + lab.az * 3.6f; lab.door.y = terrain->heightAt(lab.door.x, lab.door.z);
      auto at = [&](float lx, float lz) { V3 w = lab.c + lab.ax * lx + lab.az * lz; w.y = lab.c.y + 0.1f; return w; };
      lab.work[0] = at(1.95f, 0.6f); lab.face[0] = at(2.8f, 0.6f);     // the director at the console
      lab.work[1] = at(-1.75f, -0.95f); lab.face[1] = at(-1.75f, -1.75f);  // the geneticist at the left tank
      lab.work[2] = at(1.75f, -0.95f); lab.face[2] = at(1.75f, -1.75f);    // the biomancer at the right tank
      printf("Lab: at %.1f %.1f (ground %.2f), facing %.2f %.2f\n", lab.c.x, lab.c.z, lab.c.y, lab.az.x, lab.az.z);
    } else printf("Lab: no room near the first village\n");
  }
  if (crowd)  // day 0's grown villagers and their work, for growing old (settleAge)
    for (int i = 0; i < crowd->baseCount(); ++i) {
      look0.push_back(crowd->look(i)); age0.push_back(crowd->age(i));
      walk0.push_back(crowd->brain(i).walkSpeed); bed0.push_back(crowd->brain(i).bed); wake0.push_back(crowd->brain(i).wake);
    }
  jobs0 = village.jobs; jobPlace0 = jobPlace;
  if (lab.on) village.labJoin = day;  // (a new game: the lab's staff are there from the first day)
  syncKids(true);
  if (saveOn && !getenv("PVC_NEWGAME") && !savePath.empty() && loadGame(true)) printf("Game: loaded %s\n", savePath.c_str());
  else settleAge(false);
  if (menusOn) {  // the game menu: the save from before it becomes the first in the list; the title screen
    if (!getenv("PVC_SAVES") && adoptOldSave(slotRoot, saveGamePath(), "saves/character.txt")) printf("Game: your save is now %s/first-1\n", slotRoot.c_str());
    slots = listSlots(slotRoot);
    const std::string mt = menuTest ? menuTest : "title";
    menuRename = mt == "rename";
    if (getenv("PVC_SETROW")) menuSel = atoi(getenv("PVC_SETROW"));  // (test: the settings screen's row)
    if (getenv("PVC_SETTAB")) setTab = std::clamp(atoi(getenv("PVC_SETTAB")), 0, kSetTabs - 1);  // (... and page)
    menu = mt == "load" ? kMenuLoad : mt == "name" || mt == "rename" ? kMenuName : mt == "pause" ? kMenuPause : mt == "controls" ? kMenuControls : mt == "settings" ? kMenuSettings : kMenuTitle;
    menuScenic = savePath.empty() || (menuTest && mt != "pause" && mt != "rename" && !getenv("PVC_INGAME"));  // (test views: the title's, over its view; PVC_INGAME: from a game)
    menuBack = menuScenic ? kMenuTitle : kMenuPause;
    if (menu == kMenuName) menuName = "Mara";
  }
  if (openWorld && crowd) {  // the village's tinker (errand.hpp tinkerOf): who teaches the inventions
    village.tinker = village.tinkerOf(villageCtx());
    if (village.tinker >= 0) printf("tinker: %s (villager %d)\n", crowd->name(village.tinker), village.tinker);
    village.miller = village.millerOf(villageCtx());
    if (village.miller >= 0) printf("miller: %s (villager %d)\n", crowd->name(village.miller), village.miller);
  }
  // The tinker's workshop: beside their house, its front the way the door faces, on clear level ground off the
  // paths, clear of the other houses, props and story things (and the mill and the bridge). Placed again if the
  // tinker changes (or moves house).
  auto placeShop = [&]() {
    const int who = village.tinker, h = crowd && who >= 0 ? crowd->house(who) : -1;
    if (who == shop.who && h == shop.house) return;
    shop = Shop{}; shop.who = who; shop.house = h;
    if (!terrain || h < 0 || h >= int(world.houses.size())) return;
    const HousePlaced &hp = world.houses[size_t(h)];
    const V3 out{std::sin(hp.yaw), 0.f, std::cos(hp.yaw)}, sd{out.z, 0.f, -out.x};
    auto ok = [&](V3 c) {
      if (!terrain->clearSpot(c.x, c.z, 2.3f, 0.5f) || !terrain->trunkClear(c.x, c.z, 2.6f) || c.y < terrain->waterLevel() + 0.3f) return false;
      for (const auto &pl : shopPaths)
        for (size_t k = 0; k + 1 < pl.size(); ++k) {
          const V3 a = pl[k], b = pl[k + 1];
          const float bx = b.x - a.x, bz = b.z - a.z, l2 = std::max(bx * bx + bz * bz, 1e-4f);
          const float t = std::clamp(((c.x - a.x) * bx + (c.z - a.z) * bz) / l2, 0.f, 1.f);
          if (std::hypot(c.x - a.x - bx * t, c.z - a.z - bz * t) < 3.f) return false;
        }
      for (const HousePlaced &o : world.houses)
        if (std::hypot(c.x - o.center.x, c.z - o.center.z) < std::hypot(o.info.w, o.info.d) * 0.5f + 2.6f) return false;
      for (int k = 0; k < world.state.nProps; ++k) {
        const PropInstance &pr = world.state.props[k];
        if (std::hypot(c.x - pr.pos.x, c.z - pr.pos.z) < pr.radius + 2.4f) return false;
      }
      for (const StoryThing &t : storyThings) if (std::hypot(c.x - t.p.x, c.z - t.p.z) < 4.f) return false;
      for (const WorkThing &t : workThings) if (std::hypot(c.x - t.p.x, c.z - t.p.z) < 3.f) return false;
      if (nearFireAt(c.x, c.z, 5.f)) return false;
      if (mill.on && std::hypot(c.x - mill.o.x, c.z - mill.o.z) < 9.f) return false;
      if (bridge.on && std::hypot(c.x - bridge.mid.x, c.z - bridge.mid.z) < bridge.half + 6.f) return false;
      if (lab.on && std::hypot(c.x - lab.c.x, c.z - lab.c.z) < 8.5f) return false;  // (the forge beside it too)
      return true;
    };
    const float hw = 0.5f * hp.info.w + 2.4f;  // (beside it: the house's side, then a little forward or back; then further out)
    const float cand[][2] = {{hw, 0.f}, {-hw, 0.f}, {hw, -1.5f}, {-hw, -1.5f}, {hw, 1.5f}, {-hw, 1.5f}, {hw + 1.5f, 0.f}, {-hw - 1.5f, 0.f},
                             {0.f, -(0.5f * hp.info.d + 3.f)}, {hw + 1.5f, -2.f}, {-hw - 1.5f, -2.f}, {hw + 3.f, 0.f}, {-hw - 3.f, 0.f}};
    for (const auto &cd : cand) {
      V3 c = hp.center + sd * cd[0] + out * cd[1];
      c.y = terrain->heightAt(c.x, c.z);
      if (!ok(c)) continue;
      shop.on = true; shop.c = c; shop.yaw = hp.yaw; shop.ax = V3{std::cos(hp.yaw), 0.f, -std::sin(hp.yaw)}; shop.az = out;
      shop.work = c + shop.az * -0.15f + shop.ax * -0.3f; shop.work.y = terrain->heightAt(shop.work.x, shop.work.z);
      shop.face = c + shop.az * -1.f + shop.ax * -0.3f; shop.face.y = shop.work.y;
      // the forge: outside a side wall, the side away from the house first (its stone hearth, a hood and chimney, bellows)
      const float away = cd[0] < 0.f ? -1.f : 1.f;
      for (float s : {away, -away}) {
        V3 f = c + shop.ax * (3.25f * s) + shop.az * -0.25f;  // (its tub or bellows a hand's width from the wall)
        f.y = terrain->heightAt(f.x, f.z);
        bool fo = terrain->clearSpot(f.x, f.z, 0.9f, 0.5f) && terrain->trunkClear(f.x, f.z, 1.3f) && f.y > terrain->waterLevel() + 0.3f && std::fabs(f.y - c.y) < 0.5f;
        for (const auto &pl : shopPaths)
          for (size_t k = 0; fo && k + 1 < pl.size(); ++k) {
            const V3 a = pl[k], b = pl[k + 1];
            const float bx = b.x - a.x, bz = b.z - a.z, l2 = std::max(bx * bx + bz * bz, 1e-4f);
            const float t = std::clamp(((f.x - a.x) * bx + (f.z - a.z) * bz) / l2, 0.f, 1.f);
            if (std::hypot(f.x - a.x - bx * t, f.z - a.z - bz * t) < 1.8f) fo = false;
          }
        for (const HousePlaced &o : world.houses)
          if (std::hypot(f.x - o.center.x, f.z - o.center.z) < std::hypot(o.info.w, o.info.d) * 0.5f + 1.f) fo = false;
        for (int k = 0; k < world.state.nProps; ++k) {
          const PropInstance &pr = world.state.props[k];
          if (std::hypot(f.x - pr.pos.x, f.z - pr.pos.z) < pr.radius + 1.f) fo = false;
        }
        for (const StoryThing &t : storyThings) if (std::hypot(f.x - t.p.x, f.z - t.p.z) < 2.5f) fo = false;
        for (const WorkThing &t : workThings) if (std::hypot(f.x - t.p.x, f.z - t.p.z) < 2.f) fo = false;
        if (nearFireAt(f.x, f.z, 3.f)) fo = false;
        if (lab.on && std::hypot(f.x - lab.c.x, f.z - lab.c.z) < 6.f) fo = false;
        if (fo) { shop.forgeOk = true; shop.forge = f; break; }
      }
      break;
    }
    if (shop.on) printf("Workshop: %s's, at %.1f %.1f (ground %.2f), facing %.2f %.2f (yaw %.3f); forge %s %.1f %.1f\n", crowd->name(who), shop.c.x, shop.c.z, shop.c.y, shop.az.x, shop.az.z, shop.yaw,
                        shop.forgeOk ? "at" : "no room,", shop.forge.x, shop.forge.z);
    else printf("Workshop: no room beside the tinker's house\n");
  };
  if (openWorld && crowd) placeShop();  // (its tinker set to work below: applySeason)
  // The village pump: on the first green, 5-10 m from its middle, clear of the fire, the paths, the houses, the lamps, the
  // props and the story and work things, its trough toward the middle.
  if (openWorld && crowd && terrain) {
    V3 green{}; bool haveGreen = false;
    for (const SceneEntry &e : entries) if (e.npc && !haveGreen) { green = e.pos; haveGreen = true; }
    for (float r = 5.f; r <= 10.f && haveGreen && !pump.on; r += 1.f)
      for (int a = 0; a < 24 && !pump.on; ++a) {
        const float an = 6.2831853f * (float(a) + 0.5f) / 24.f, x = green.x + r * std::cos(an), z = green.z + r * std::sin(an);
        if (!terrain->clearSpot(x, z, 1.f, 0.3f) || !terrain->trunkClear(x, z, 1.3f) || nearFireAt(x, z, 4.f) || terrain->heightAt(x, z) < terrain->waterLevel() + 0.3f) continue;
        bool ok = true;
        for (const auto &pl : shopPaths)
          for (size_t k = 0; ok && k + 1 < pl.size(); ++k) {
            const V3 a0 = pl[k], b0 = pl[k + 1];
            const float bx = b0.x - a0.x, bz = b0.z - a0.z, l2 = std::max(bx * bx + bz * bz, 1e-4f);
            const float t = std::clamp(((x - a0.x) * bx + (z - a0.z) * bz) / l2, 0.f, 1.f);
            if (std::hypot(x - a0.x - bx * t, z - a0.z - bz * t) < 1.8f) ok = false;
          }
        for (const HousePlaced &o : world.houses) if (std::hypot(x - o.center.x, z - o.center.z) < std::hypot(o.info.w, o.info.d) * 0.5f + 2.f) ok = false;
        for (int k = 0; k < world.state.nProps; ++k) { const PropInstance &pr = world.state.props[k]; if (std::hypot(x - pr.pos.x, z - pr.pos.z) < pr.radius + 1.2f) ok = false; }
        for (const StoryThing &t : storyThings) if (std::hypot(x - t.p.x, z - t.p.z) < 3.f) ok = false;
        for (const WorkThing &t : workThings) if (std::hypot(x - t.p.x, z - t.p.z) < 2.5f) ok = false;
        for (const SceneEntry &e : entries) if (e.lamp && std::hypot(x - e.pos.x, z - e.pos.z) < 2.f) ok = false;
        for (const V3 &q : pathLampAt) if (std::hypot(x - q.x, z - q.z) < 2.f) ok = false;
        if (shop.on && std::hypot(x - shop.c.x, z - shop.c.z) < 5.f) ok = false;
        if (!ok) continue;
        pump.on = true; pump.p = {x, terrain->heightAt(x, z), z};
        pump.fwd = norm(V3{green.x - x, 0.f, green.z - z}); pump.yaw = std::atan2(pump.fwd.x, pump.fwd.z);
      }
    if (pump.on) printf("Pump: on the green at %.1f %.1f (ground %.2f), facing %.2f %.2f\n", pump.p.x, pump.p.z, pump.p.y, pump.fwd.x, pump.fwd.z);
    else printf("Pump: no room on the green\n");
  }

  if (getenv("PVC_PICK")) { village.pick = true; village.tinkerTold |= atoi(getenv("PVC_PICK")) & 31; }  // test aid: the pick (and what's taught: 1, 3; 4 the clock, 8 the weathervane, 16 the cart)
  if (getenv("PVC_SHOP") && shop.on && !village.shopOpen()) village.shopDay = day;  // test aid: the tinker's workshop up already
  if (crowd && openWorld && getenv("PVC_NEWCOMERS")) {  // test aid: newcomers today, to the first empty house of village n (1, 2...)
    const int g = atoi(getenv("PVC_NEWCOMERS")) - 1;
    for (int h = 0; h < int(world.houses.size()); ++h) {
      bool lived = h == homeIdx || world.houses[size_t(h)].home || h == plotIdx;
      for (int i = 0; i < crowd->count() && !lived; ++i) lived = crowd->house(i) == h && !village.passed(i);
      if (!lived && houseGroup(h) == g) { bringNewcomers(h, talkHash(uint32_t(day) * 977u + uint32_t(g) + 5u), false); break; }
    }
  }
  if (crowd && getenv("PVC_LIST_KIDS"))  // test aid: the children
    for (const Child &k : village.children)
      printf("child: %-6s %s born %d age %.1f parents %s %s house %d npc %d at %.1f %.1f hair %.2f %.2f %.2f eyes %.2f %.2f %.2f\n", k.name.c_str(), k.woman ? "F" : "M", k.born, childAgeAt(k, day, hour),
             k.pa >= 0 ? crowd->name(k.pa) : "-", k.pb >= 0 ? crowd->name(k.pb) : k.pb == kYou ? "you" : "-", k.house, k.npc,
             k.npc >= 0 ? crowd->body(k.npc).pos.x : 0.f, k.npc >= 0 ? crowd->body(k.npc).pos.z : 0.f,
             kidGrown.size() > size_t(&k - village.children.data()) ? kidGrown[size_t(&k - village.children.data())].colors[kPartHair].x : 0.f, kidGrown.size() > size_t(&k - village.children.data()) ? kidGrown[size_t(&k - village.children.data())].colors[kPartHair].y : 0.f, kidGrown.size() > size_t(&k - village.children.data()) ? kidGrown[size_t(&k - village.children.data())].colors[kPartHair].z : 0.f,
             kidGrown.size() > size_t(&k - village.children.data()) ? kidGrown[size_t(&k - village.children.data())].colors[kPartEyes].x : 0.f, kidGrown.size() > size_t(&k - village.children.data()) ? kidGrown[size_t(&k - village.children.data())].colors[kPartEyes].y : 0.f, kidGrown.size() > size_t(&k - village.children.data()) ? kidGrown[size_t(&k - village.children.data())].colors[kPartEyes].z : 0.f);
  if (openWorld) seedWardrobe();
  if (crowd && (getenv("PVC_WEDDING") || getenv("PVC_DATE") || getenv("PVC_SWEET"))) {  // test aids: a wedding today (PVC_WEDDING=1, or =a,b); a date tonight (PVC_DATE=a,b)
    const VillageCtx vc = villageCtx();
    village.romanceBegun = true;
    int a = -1, b = -1;
    if (getenv("PVC_WEDDING") && sscanf(getenv("PVC_WEDDING"), "%d,%d", &a, &b) != 2) {
      int br = -1000;
      for (int i = 0; i < crowd->count(); ++i)
        for (int j = i + 1; j < crowd->count(); ++j)
          if (crowd->groupOf(i) == 0 && village.canCourt(vc, i, j) && village.rel(vc, i, j) > br) { br = village.rel(vc, i, j); a = i; b = j; }
    }
    if (getenv("PVC_WEDDING") && a >= 0 && b >= 0) {
      village.couples.push_back(Village::Couple{std::min(a, b), std::max(a, b), kEngaged, day - 3, day});
      printf("wedding today: %s and %s\n", crowd->name(a), crowd->name(b));
    }
    if (getenv("PVC_SWEET") && sscanf(getenv("PVC_SWEET"), "%d,%d", &a, &b) >= 1 && a >= 0 && a < crowd->count()) {  // your sweetheart (b: 1 engaged, the wedding today; 2 married)
      village.sweet = a; village.sweetStage = std::clamp(b, 0, 2); village.sweetDay = day - 5; village.sweetWed = b == 1 ? day : -1;
      if (size_t(a) < village.mem.size()) village.mem[size_t(a)].friendship = std::max(village.mem[size_t(a)].friendship, 92);  // (close, or they'd leave)
      printf("your sweetheart: %s\n", crowd->name(a));
    }
    if (getenv("PVC_SWEET") && b == 2) village.sweetDay = day - 9;  // (married a while)
    if (getenv("PVC_DATE") && sscanf(getenv("PVC_DATE"), "%d,%d", &a, &b) == 2 && a != b && a >= 0 && b >= 0 && a < crowd->count() && b < crowd->count()) {
      village.match = Village::Match{a, b, 4, day - 1, day, -1};
      printf("date tonight: %s and %s%s\n", crowd->name(a), crowd->name(b), village.canCourt(villageCtx(), a, b) ? "" : " (they can't court: it will be a no)");
    }
  }
  if (crowd && getenv("PVC_LIST_HEARTS")) {  // test aid: how each villager's heart goes (errand.hpp heartOf)
    const VillageCtx hc = villageCtx();
    for (int i = 0; i < crowd->count(); ++i)
      printf("heart %d %s (trait %d, %.0f, village %d): %s, %s\n", i, crowd->name(i), hc.traitOf(i) % 10, double(crowd->age(i)), crowd->groupOf(i), kHeartName[Village::heartOf(hc, i)],
             kCompanyName[Village::companyOf(hc, i)]);
  }
  if (float lx, lz, ly; crowd && getenv("PVC_LINEUP") && sscanf(getenv("PVC_LINEUP"), "%f,%f,%f", &lx, &lz, &ly) == 3) {
    // test views: one child at 1, 3, 6, 9, 12, 15 and 18, side by side at x, z, facing yaw (degrees)
    const float yaw = ly * 0.0174533f;
    const V3 right{std::cos(yaw), 0.f, -std::sin(yaw)};
    const CharacterParams grown = childLook(randomCharacter(11u * 2654435761u), randomCharacter(12u * 2654435761u), 77u, getenv("PVC_LINEUPSEX") ? atoi(getenv("PVC_LINEUPSEX")) : 1);
    const bool old = getenv("PVC_LINEUPOLD") != nullptr;  // (growing old: the same grown one at 20 to 92)
    const float ages[7] = {1.f, 3.f, 6.f, 9.f, 12.f, 15.f, 18.f}, olds[7] = {20.f, 32.f, 44.f, 56.f, 68.f, 80.f, 92.f};
    for (int k = 0; k < 7; ++k) {
      CharacterParams look = childAt(grown, old ? 18.f : ages[k]);
      if (old) look.age = olds[k];
      crowd->addNpc(look, "", 0, -1, V3{lx, 0.f, lz} - right * ((old ? 0.9f : 0.75f) * float(k - 3)), 7.f, 23.5f, 0.f, yaw);
    }
    village.resize(crowd->count());
  }
  if (getenv("PVC_CRUSH")) village.forceCrush = atoi(getenv("PVC_CRUSH"));
  if (getenv("PVC_SCRAPE")) village.forceScrape = atoi(getenv("PVC_SCRAPE"));
  village.noIntro = getenv("PVC_NOINTRO") != nullptr;
  if (getenv("PVC_REP")) village.forceRep = std::clamp(atoi(getenv("PVC_REP")), 0, kRepKinds - 1);
  if (getenv("PVC_POORLY")) village.forcePoorly = day + atoi(getenv("PVC_POORLY"));  // test aid: your partner falls poorly on that morning (0: the next one)
  if (getenv("PVC_CHEM")) village.forceChem = std::clamp(atoi(getenv("PVC_CHEM")), -2, 2);
  if (crowd && (getenv("PVC_EXPECT") || getenv("PVC_BABY"))) {  // test aids: a baby on the way to a and b (-2: you) in d days (0: tomorrow
    // morning's newDay; -1: at once); a child of a and b already d days old (PVC_BABY=a,b,d: 7 a day a year)
    int a = -1, b = -1, d = 0, ago = 0;  // (PVC_EXPECT=a,b,d,ago: told ago days back, to see a carried baby part way along)
    if (getenv("PVC_EXPECT") && sscanf(getenv("PVC_EXPECT"), "%d,%d,%d,%d", &a, &b, &d, &ago) >= 2 && a >= 0 && a < crowd->count()) {
      village.expecting.push_back({a, b, day - std::max(ago, 0), day + std::max(d, 0)});
      village.kidsBegun = 1;
      if (d < 0) village.needDay = -1;  // (born when the day's first done: now)
    }
    if (getenv("PVC_BABY") && sscanf(getenv("PVC_BABY"), "%d,%d,%d", &a, &b, &d) >= 2 && a >= 0 && a < crowd->count()) {
      Child k; k.pa = a; k.pb = b; k.born = day - d; k.seed = uint32_t(a * 977 + b * 31 + d) * 2654435761u + 5u; k.woman = (a + d) & 1;
      k.group = crowd->groupOf(a); k.name = village.babyName(villageCtx(), k.seed, k.woman);
      village.children.push_back(k);
      village.kidsBegun = 1;
      syncKids(false);
      if (getenv("PVC_BABYNEAR") && village.children.back().npc >= 0) {  // test: the child stands before you, facing you
        const V3 f{std::sin(cam.yaw), 0.f, std::cos(cam.yaw)};
        crowd->placeAt(village.children.back().npc, gameHost->pos + f * 1.6f);
      }
    }
  }
  if (petsOn && getenv("PVC_PET")) {  // test aid: dog, cat or both yours at the start, following you (PVC_PETMODE=2 staying, 3 at home)
    const std::string w = getenv("PVC_PET");
    const int mode = getenv("PVC_PETMODE") ? std::clamp(atoi(getenv("PVC_PETMODE")), 1, 3) : kPetFollow;
    for (int k = 0; k < kPets; ++k) {
      if (w != "both" && w != kPetKindName[k] && w != (k ? "cat" : "dog")) continue;
      Pet &p = pets.pets[k];
      p.mode = mode; p.name = k ? "MILO" : "REX"; p.happy = 70.f; p.moodDay = day; p.trust = kPetTrust;
      const V3 me = gameHost->pos;
      static const bool front = getenv("PVC_PETFRONT") != nullptr;  // test: in front of you, facing you
      const float a = cam.yaw + (front ? (w == "both" && k ? -0.45f : 0.45f) : k ? 2.6f : 3.6f), r = front ? 1.7f : 1.8f;  // (behind you)
      p.x = me.x + r * std::sin(a); p.z = me.z + r * std::cos(a); p.y = terrain->heightAt(p.x, p.z);
      if (petWorld.inHouse(me.x, me.z)) p.y = me.y;
      p.yaw = front ? cam.yaw + 3.14159f : cam.yaw; p.spotX = p.x; p.spotY = p.y; p.spotZ = p.z; p.cur = -1.0; p.free = true;
    }
  }
  auto nameKid = [&](int k) {  // your baby k: type their name (another being named: after that one)
    if (naming && namingKid >= 0) { nameQueue.push_back(k); return; }
    naming = true; namingPet = -1; namingKid = k; nameBuf.clear();
    for (char ch : village.children[size_t(k)].name) nameBuf += char(std::toupper((unsigned char)ch));
  };
  auto finishName = [&]() {  // the name typed (none: it keeps the one it had, or its kind's)
    naming = false;
    if (namingKid >= 0 && size_t(namingKid) < village.children.size()) {  // your baby's
      Child &c = village.children[size_t(namingKid)];
      if (!petName(nameBuf).empty()) c.name = titleCase(petName(nameBuf));
      say("YOUR BABY IS CALLED " + petName(c.name), 3.5f);
      namingKid = -1;
      while (!nameQueue.empty()) {  // (twins and more: the next)
        const int k = nameQueue.front();
        nameQueue.erase(nameQueue.begin());
        if (size_t(k) < village.children.size()) { nameKid(k); break; }
      }
      return;
    }
    namingKid = -1;
    if (namingPet < 0 || namingPet >= kPets) return;
    Pet &p = pets.pets[namingPet];
    if (!petName(nameBuf).empty()) p.name = petName(nameBuf);
    if (p.name.empty()) p.name = namingPet == kPetDog ? "SCOUT" : "MISTY";
    say("YOUR " + std::string(p.word()) + " IS CALLED " + p.name, 3.f);
  };
  if (petsOn && getenv("PVC_PETLOOK")) {  // test aid: dogCoat,dogMarks,dogEars,catCoat,catMarks
    int v[5] = {pets.pets[0].coat, pets.pets[0].marks, pets.pets[0].ears, pets.pets[1].coat, pets.pets[1].marks};
    sscanf(getenv("PVC_PETLOOK"), "%d,%d,%d,%d,%d", &v[0], &v[1], &v[2], &v[3], &v[4]);
    pets.pets[0].coat = std::clamp(v[0], 0, kPetCoats - 1); pets.pets[0].marks = std::clamp(v[1], 0, kPetMarks - 1); pets.pets[0].ears = v[2] ? 1 : 0;
    pets.pets[1].coat = std::clamp(v[3], 0, kPetCoats - 1); pets.pets[1].marks = std::clamp(v[4], 0, kPetMarks - 1);
  }
  if (openWorld && game) village.goalUpdate(villageCtx(), true);  // (milestones already reached: marked, not announced)
  if (const char *pj = getenv("PVC_PROJECT")) {  // test aid: the bridge at stage n (-1..3), "n.f" with its materials in and f of the work done
    village.projStage = std::min(std::max(atoi(pj), -1), kProjStages);
    if (strchr(pj, '.') && village.projBuilding()) {
      for (int k = 0; k < 2; ++k) village.projGot[k] = kProj[village.projStage].item[k] >= 0 ? kProj[village.projStage].n[k] : 0;
      village.projWork = std::min(0.999f, float(atof(strchr(pj, '.')) ));
    }
  }
  if (const char *ml = getenv("PVC_MILL")) {  // test aid: the mill at stage n (-1..3), "n." with its materials in (it stands the next morning)
    village.millStage = std::min(std::max(atoi(ml), -1), kMillStages); village.millTold = std::max(0, std::min(village.millStage, kMillStages));
    village.millGot[0] = village.millGot[1] = 0; village.millReadyDay = -1;
    if (strchr(ml, '.') && village.millBuilding()) {
      for (int k = 0; k < 2; ++k) village.millGot[k] = kMill[village.millStage].item[k] >= 0 ? kMill[village.millStage].n[k] : 0;
      village.millReadyDay = day;
    }
    if (village.millDone() && village.millDay < 0) village.millDay = day;
  }
  if (const char *gl = getenv("PVC_GOAL")) village.lifeGoal = std::min(std::max(atoi(gl), -1), kGoalKinds - 1);  // test aid: pursue goal n
  if (!getenv("PVC_GOALSEL")) goalSel = std::max(village.lifeGoal, 0);
  if (getenv("PVC_DAY")) { day = std::max(0, atoi(getenv("PVC_DAY"))); workDay = day; weatherDay = day; syncKids(false); settleAge(false); }  // test aid: start on this day (the season, the feast)
  if (terrain && getenv("PVC_HGRID")) {  // test aid: x0,z0,x1,z1,step: the ground's height above the water on a grid (rows: z; "~" wet, "^" steep, "t" trees near)
    float v[5] = {0, 0, 0, 0, 8}; sscanf(getenv("PVC_HGRID"), "%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4]);
    const float st = std::max(v[4], 1.f), w = terrain->view.water;
    for (float z = v[1]; z <= v[3]; z += st) {
      printf("z %6.0f:", z);
      for (float x = v[0]; x <= v[2]; x += st) {
        const float h = terrain->heightAt(x, z) - w, sl = std::fabs(terrain->heightAt(x + 2.f, z) - terrain->heightAt(x - 2.f, z)) + std::fabs(terrain->heightAt(x, z + 2.f) - terrain->heightAt(x, z - 2.f));
        bool tree = false;  // ("t": a tree or rock within 11 m: a house here would clear it, renumbering the forage)
        for (const TerrainCell &tc : terrain->hostCells) if (tc.type != kObjNone && std::hypot(tc.x - x, tc.z - z) < 11.f) { tree = true; break; }
        printf(h < 0.3f ? "    ~" : sl > 1.2f ? "  %2.0f^" : tree ? "  %2.0ft" : "  %3.0f", h);
      }
      printf("\n");
    }
  }
  if (terrain && getenv("PVC_ROUTE")) {  // test aid: x0,z0,x1,z1[,...]: the ground along a footpath's points, every 10 m (where it's wet or steep)
    std::vector<float> pt; for (const char *s = getenv("PVC_ROUTE"); s && *s;) { pt.push_back(float(atof(s))); s = strchr(s, ','); if (s) ++s; }
    const float water = terrain->waterLevel();
    for (size_t k = 0; k + 3 < pt.size(); k += 2) {
      const float x0 = pt[k], z0 = pt[k + 1], x1 = pt[k + 2], z1 = pt[k + 3], L = std::hypot(x1 - x0, z1 - z0);
      float lo = 1e9f, steep = 0.f, prev = terrain->heightAt(x0, z0), atLo = 0.f;
      for (float s = 10.f; s <= L; s += 10.f) {
        const float h = terrain->heightAt(x0 + (x1 - x0) * s / L, z0 + (z1 - z0) * s / L);
        if (h < lo) { lo = h; atLo = s; }
        steep = std::max(steep, std::fabs(h - prev) / 10.f); prev = h;
      }
      printf("route %.0f %.0f -> %.0f %.0f: %.0f m, lowest %.1f (water %.1f) at %.0f m, steepest %.2f%s\n", x0, z0, x1, z1, L, lo, water, atLo, steep,
             lo < water + 0.3f ? "  WET" : steep > 0.45f ? "  STEEP" : "");
    }
  }
  if (terrain && getenv("PVC_ROUTEFIND")) {  // test aid: x0,z0,x1,z1: the gentlest dry way between, as a path line (10 m grid, Dijkstra)
    float x0, z0, x1, z1;
    if (sscanf(getenv("PVC_ROUTEFIND"), "%f,%f,%f,%f", &x0, &z0, &x1, &z1) == 4) {
      const float cs = 10.f, m = 250.f, water = terrain->waterLevel();
      const float ax = std::min(x0, x1) - m, az = std::min(z0, z1) - m;
      const int nx = int((std::max(x0, x1) + m - ax) / cs) + 1, nz = int((std::max(z0, z1) + m - az) / cs) + 1;
      std::vector<float> h(size_t(nx * nz)), dist(size_t(nx * nz), 1e30f); std::vector<int> from(size_t(nx * nz), -1);
      for (int j = 0; j < nz; ++j) for (int i = 0; i < nx; ++i) h[size_t(j * nx + i)] = terrain->heightAt(ax + cs * i, az + cs * j);
      auto id = [&](float x, float z) { return std::clamp(int(std::lround((z - az) / cs)), 0, nz - 1) * nx + std::clamp(int(std::lround((x - ax) / cs)), 0, nx - 1); };
      const int s = id(x0, z0), e = id(x1, z1);
      std::priority_queue<std::pair<float, int>, std::vector<std::pair<float, int>>, std::greater<>> pq;
      dist[size_t(s)] = 0.f; pq.push({0.f, s});
      while (!pq.empty()) {
        auto [d, u] = pq.top(); pq.pop();
        if (d > dist[size_t(u)] || u == e) { if (u == e) break; continue; }
        const int ui = u % nx, uj = u / nx;
        for (int dj = -1; dj <= 1; ++dj) for (int di = -1; di <= 1; ++di) {
          const int vi = ui + di, vj = uj + dj;
          if ((!di && !dj) || vi < 0 || vj < 0 || vi >= nx || vj >= nz) continue;
          const int v = vj * nx + vi; const float l = cs * std::hypot(float(di), float(dj)), sl = std::fabs(h[size_t(v)] - h[size_t(u)]) / l;
          if (h[size_t(v)] < water + 0.5f || sl > 0.5f) continue;
          const float c = d + l * (1.f + 30.f * sl * sl);
          if (c < dist[size_t(v)]) { dist[size_t(v)] = c; from[size_t(v)] = u; pq.push({c, v}); }
        }
      }
      if (from[size_t(e)] < 0) printf("routefind: no way\n");
      else {
        std::vector<int> way; for (int u = e; u >= 0; u = from[size_t(u)]) way.push_back(u);
        std::reverse(way.begin(), way.end());
        std::string line = "path"; float L = 0.f, last = -1e9f;
        for (size_t k = 0; k < way.size(); ++k) {
          if (k) L += cs * std::hypot(float(way[k] % nx - way[k - 1] % nx), float(way[k] / nx - way[k - 1] / nx));
          if (k == 0 || k + 1 == way.size() || L - last >= 30.f) { char b[32]; snprintf(b, sizeof b, "   %.0f %.0f", ax + cs * (way[k] % nx), az + cs * (way[k] / nx)); line += b; last = L; }
        }
        printf("routefind: %.0f m\n%s\n", L, line.c_str());
      }
    }
  }
  if (terrain && getenv("PVC_SITES")) {  // test aid: flat, dry, open ground for a village green (40 m across), away from the villages there are
    struct Site { float x, z, h, rough; int clear; };
    std::vector<Site> v;
    const float water = terrain->waterLevel();
    for (float x = -900.f; x <= 900.f; x += 20.f)
      for (float z = -900.f; z <= 900.f; z += 20.f) {
        bool far = true;
        if (crowd) for (int g = 0; g < crowd->groups(); ++g) far = far && std::hypot(x - crowd->group(g).home.x, z - crowd->group(g).home.z) > 220.f;
        if (!far) continue;
        const float h0 = terrain->heightAt(x, z);
        if (h0 < water + 1.5f || h0 > water + 90.f) continue;
        float lo = 1e9f, hi = -1e9f; int clear = 0;
        for (int a = 0; a < 16; ++a)
          for (float r : {8.f, 16.f, 24.f, 32.f}) {
            const float px = x + r * std::cos(0.3927f * a), pz = z + r * std::sin(0.3927f * a), h = terrain->heightAt(px, pz);
            lo = std::min(lo, h); hi = std::max(hi, h); clear += terrain->clearSpot(px, pz, 2.f, 0.5f);
          }
        static int nDry = 0, nFlat = 0, nClear = 0;
        if (lo >= water + 0.8f) ++nDry;
        if (lo >= water + 0.8f && hi - lo <= 4.f) ++nFlat;
        if (lo >= water + 0.8f && hi - lo <= 4.f && clear >= 52) ++nClear;
        if (x == 900.f && z == 900.f) printf("sites: dry %d, flat %d, clear %d\n", nDry, nFlat, nClear);
        float inLo = 1e9f;  // (the middle dry; water at the edge is fine: a shore village)
        for (int a = 0; a < 16; ++a) for (float r : {8.f, 16.f}) inLo = std::min(inLo, terrain->heightAt(x + r * std::cos(0.3927f * a), z + r * std::sin(0.3927f * a)));
        if (inLo < water + 0.6f || lo < water - 1.5f || hi - lo > 6.f || clear < 40) continue;
        v.push_back({x, z, h0, hi - lo, clear});
      }
    for (auto [x, z] : {std::pair{-18.f, 24.f}, std::pair{262.f, 246.f}}) {  // (the villages there are, for comparison)
      float lo = 1e9f, hi = -1e9f; int clear = 0;
      for (int a = 0; a < 16; ++a)
        for (float r : {8.f, 16.f, 24.f, 32.f}) {
          const float px = x + r * std::cos(0.3927f * a), pz = z + r * std::sin(0.3927f * a), h = terrain->heightAt(px, pz);
          lo = std::min(lo, h); hi = std::max(hi, h); clear += terrain->clearSpot(px, pz, 2.f, 0.5f);
        }
      printf("site (village) %.0f %.0f low %.1f rise %.1f clear %d/64\n", x, z, lo, hi - lo, clear);
    }
    std::sort(v.begin(), v.end(), [](const Site &a, const Site &b) { return a.rough - a.clear * 0.05f < b.rough - b.clear * 0.05f; });
    for (size_t k = 0; k < v.size() && k < 60; ++k) printf("site %.0f %.0f height %.1f (water %.1f) rise %.1f clear %d/64\n", v[k].x, v[k].z, v[k].h, water, v[k].rough, v[k].clear);
  }
  if (crowd && getenv("PVC_LIST_AGES"))  // test aid: everyone's age, work, and who has passed on (growing old)
    for (int i = 0; i < crowd->count(); ++i)
      printf("age: %-7s %5.1f %-12s%s%s\n", crowd->name(i), double(village.passed(i) ? float(village.passedAge[size_t(i)]) : crowd->age(i)),
             village.job(i) ? kJobName[village.job(i)] : "-", village.passed(i) ? (" passed on day " + std::to_string(village.passedDay[size_t(i)])).c_str() : "",
             size_t(i) < village.retiredJob.size() && village.retiredJob[size_t(i)] ? (std::string(" retired from ") + kJobName[village.retiredJob[size_t(i)]] + (village.heirOf[size_t(i)] >= 0 ? std::string(", to ") + crowd->name(village.heirOf[size_t(i)]) : std::string(", nobody to take it"))).c_str() : "");
  if (crowd && getenv("PVC_LIST_HOUSES"))  // test aid: who lives in each house
    for (int h = 0; h < int(world.houses.size()); ++h) {
      std::string who;
      for (int i = 0; i < crowd->count(); ++i) if (crowd->house(i) == h && !village.passed(i)) who += std::string(" ") + crowd->name(i) + "(" + std::to_string(int(crowd->age(i))) + ")";
      printf("house %2d at %6.0f %6.0f%s:%s\n", h, world.houses[size_t(h)].door.x, world.houses[size_t(h)].door.z, h == homeIdx ? " (yours)" : "", who.c_str());
    }
  applySeason(seasonOf(day), false);
  if (getenv("PVC_WORKFULL")) for (WorkThing &p : piles) p.amt = 1.f;  // test aid: the keepers' heaps full
  if (getenv("PVC_ROD")) village.rod = true;  // test aid: the fisher's rod already yours
  if (getenv("PVC_AXE")) village.axe = true;  // test aid: the woodcutter's axe already yours
  bool keys[256] = {};
  bool dragging = false; int lastX = 0, lastY = 0;
  auto t0 = std::chrono::steady_clock::now(), tPrev = t0, tFps = t0;
  float tAnim = 0.f;
  float lampsNow = 0.f;  // the lamps' brightness (0 day .. 1 night), last frame's: the carried lantern comes out after dark
  double hostWaitGame = 0.0, hostWaitNpc = 0.0;  // PVC_PROFILE: host time in the game step's readback and the NPC tick
  int frames = 0;
  uint32_t frameCounter = 0, accumFrames = 0;
  event done[2], renderPrev[2], renderStart[2];
  int hostOf[2] = {-1, -1};  // which host buffer each in-flight slot copies into
  long lastShown = 0;
  int cur = 0;
  bool running = true, first = true;

  // ---- the game menu (menu.hpp): what its keys and buttons do ----
  enum { kItContinue, kItNew, kItLoad, kItControls, kItQuit, kItResume, kItSave, kItMain, kItName, kItSettings };
  auto menuItems = [&]() {
    std::vector<int> v;
    if (menu == kMenuTitle) { if (!slots.empty()) v.push_back(kItContinue); v.push_back(kItNew); if (!slots.empty()) v.push_back(kItLoad); v.push_back(kItSettings); v.push_back(kItControls); v.push_back(kItQuit); }
    else if (menu == kMenuPause) v = {kItResume, kItSave, kItName, kItLoad, kItSettings, kItControls, kItMain, kItQuit};
    return v;
  };
  auto openMenu = [&](int m) {
    if (m == kMenuLoad || m == kMenuTitle) slots = listSlots(slotRoot);
    if (m == kMenuLoad && menu != kMenuDelete) menuBack = menu;
    if (m == kMenuControls || m == kMenuSettings) menuBack = menu;
    menu = m; menuSel = 0;
    std::fill(keys, keys + 256, false);
    typing = naming = false; bookOpen = craftOpen = charmOpen = spellOpen = emoteMode = false;
  };
  auto endMagicNow = [&]() {  // (a load or new game: a body swap and a come hither end at once)
    if (swapNpc >= 0 && crowd) crowd->setLook(swapNpc, swapTheirs);
    if (callWho >= 0 && crowd) crowd->setApproach(callWho, false);
    swapNpc = callWho = -1; lightT = sparkT = floatT = 0.f; talkNpc = -1;
  };
  auto useSlot = [&](const std::string &dir) { savePath = dir + "/game.txt"; charPath = dir + "/character.txt"; inSlot = true; };
  auto upperName = [](std::string n) { for (char &c : n) c = char(toupper((unsigned char)c)); return n; };
  auto loadSlot = [&](const SaveSlot &sl) {
    endMagicNow();
    useSlot(sl.dir);
    loadCharacter(charParams, charPath);
    if (!loadGame(false)) return false;
    menu = kMenuNone; menuScenic = false; menuReset = true;
    say(playerName.empty() ? std::string("WELCOME BACK") : "WELCOME BACK, " + upperName(playerName), 3.f);
    if (playerName.empty()) { menu = kMenuName; menuRename = true; menuName.clear(); }  // (a save from before names: yours, please)
    return true;
  };
  auto startNew = [&](const std::string &name) {
    endMagicNow();
    const std::string dir = newSlotDir(slotRoot, name);
    if (!makeDirs(dir)) { say("COULD NOT MAKE " + upperName(dir)); return; }
    useSlot(dir); playerName = name;
    restart = true; hour = 8.f; weather = 0; cover = kWeather[0]; autoSaveDay = 0;
    charParams = randomCharacter(++charSeed * 2654435761u);
    customizing = newGameChar = true; wardrobeOpen = false; custCamYaw = cam.yaw; previewSpin = 0.f;
    custStatus = "MAKE YOUR CHARACTER - TAB WHEN YOU'RE DONE";
    menu = kMenuNone; menuScenic = false; menuReset = true;
  };
  auto menuDo = [&](int item) {
    switch (item) {
      case kItContinue: if (!slots.empty()) loadSlot(slots[0]); break;
      case kItNew: menu = kMenuName; menuName.clear(); menuRename = false; break;
      case kItName: menu = kMenuName; menuName = playerName; menuRename = true; break;
      case kItLoad: openMenu(kMenuLoad); break;
      case kItControls: openMenu(kMenuControls); break;
      case kItSettings: openMenu(kMenuSettings); break;
      case kItQuit: running = false; break;
      case kItResume: menu = kMenuNone; break;
      case kItSave: if (saveGame()) menu = kMenuNone; break;
      case kItMain: saveGame(); endMagicNow(); savePath.clear(); menuScenic = true; menuReset = true; openMenu(kMenuTitle); break;
    }
  };
  // ---- settings: the render resolution (applied at the top of the next frame, saved to settingsPath) ----
  static const float kScaleChoice[4] = {0.5f, 0.67f, 0.8f, 1.f};
  int pendingScale = -1;
  float playMs = 0.f;  // wall ms a frame in play (no menu open), smoothed: the settings screen shows it
  auto scaleIndex = [&]() {
    if (!upscaleOn) return 3;
    int best = 1;
    for (int k = 0; k < 3; ++k) if (std::fabs(kScaleChoice[k] - renderScaleSetting) < std::fabs(kScaleChoice[best] - renderScaleSetting)) best = k;
    return best;
  };
  auto setScale = [&](int d) { pendingScale = (scaleIndex() + d + 4) % 4; };
  // the game's resolution (applies at the next start: the frame buffers, the display path and every screen
  // are sized by it) and windowed or fullscreen (at once: the picture scales to fit the window)
  struct ResChoice { int w, h; };
  static const ResChoice kRes[5] = {{1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}, {-1, -1}};  // (-1: the screen's own)
  auto resIndex = [&]() {
    const int sw = settings.resW != 0 ? settings.resW : W, sh = settings.resW != 0 ? settings.resH : H;
    if (sw < 0) return 4;
    for (int k = 0; k < 4; ++k) if (kRes[k].w == sw && kRes[k].h == sh) return k;
    return sw == screenW && sh == screenH ? 4 : -1;  // (-1: a size from the command line)
  };
  auto setFullscreen = [&](bool on) {
    fullscreen = on;
    XEvent xe{}; xe.type = ClientMessage; xe.xclient.window = win; xe.xclient.message_type = netState; xe.xclient.format = 32;
    xe.xclient.data.l[0] = on ? 1 : 0; xe.xclient.data.l[1] = long(netFull); xe.xclient.data.l[3] = 1;
    XSendEvent(dpy, RootWindow(dpy, scr), False, SubstructureRedirectMask | SubstructureNotifyMask, &xe);
    XFlush(dpy);
  };
  // This game's options, a page at a time: each row its name, what it's about, its choices with the good side and the cost of
  // each, which is chosen now, and how to set it (saved with the game at once)
  struct SetOpt { const char *name, *what; int cur, n; const char *const *vals, *const *pro, *const *con; std::function<void(int)> set; std::string val = {}; };  // (val: shown instead of vals[cur])
  auto setOpts = [&](int tab) {
    std::vector<SetOpt> o;
    Village &v = village;
    if (tab == kSetControls) {  // for every game (settings.txt): mouse, field of view, the keys
      static const char *sp[7] = {"Small turns for big mouse moves: precise.", "Slower turning than usual.", "A touch slower than usual.", "The usual turning speed.",
                                  "A touch faster than usual.", "Quick turns.", "The quickest turns for the least mouse movement."};
      static const char *sc[7] = {"You'll drag a long way to turn round.", "More dragging to turn round.", "A little more dragging.", "Try the others if it feels off.",
                                  "A little less precise.", "Harder to aim small.", "Hard to aim small: the view jumps."};
      o.push_back({"Mouse sensitivity", "How far the view turns as you drag the mouse.", settings.sens, 7, kSensName, sp, sc, [&](int k) { settings.sens = k; }});
      static const char *iv[2] = {"Off", "On"};
      static const char *ip[2] = {"Drag up to look up.", "Drag up to look down, like a flight stick."};
      static const char *ic[2] = {"(The usual way.)", "The other way round from most games."};
      o.push_back({"Invert Y", "Which way dragging up and down tilts the view.", int(settings.invertY), 2, iv, ip, ic, [&](int k) { settings.invertY = k != 0; }});
      static const char *fv[6] = {"55 degrees", "60 degrees", "67 degrees", "75 degrees", "85 degrees", "95 degrees"};
      static const char *fp[6] = {"Close and cinematic: things look bigger.", "A little closer than usual.", "The usual view.", "A little wider: more at the edges.",
                                  "Wide: more of the world around you.", "Very wide: the most around you."};
      static const char *fc[6] = {"You see less around you.", "A little less around you.", "(Measured top to bottom.)", "Things look a little smaller.",
                                  "The edges stretch.", "The edges stretch a lot; things look far."};
      o.push_back({"Field of view", "How much the camera takes in, top to bottom.", settings.fov, 6, fv, fp, fc, [&](int k) { settings.fov = k; }});
      static const char *kp[1] = {"Enter, then the key you want (Esc: keep it; Backspace: the usual one)."};
      static const char *kc[1] = {"A key used by another action swaps with it; fixed shortcuts can't be used."};
      static const char *kv[1] = {""};
      for (int a = 0; a < kActions; ++a) {
        SetOpt k{kActName[a], "", 0, 1, kv, kp, kc, [&, a](int) { bindWait = a; bindMsg.clear(); }};
        k.val = bindWait == a ? std::string("press a key...") : keyName(settings.keys.bind[a]) + (settings.keys.bind[a] == kActDefault[a] ? "" : "  (usually " + keyName(kActDefault[a]) + ")");
        o.push_back(k);
      }
      static const char *rp[1] = {"Every key back to how the game came."};
      static const char *rc[1] = {"Your own keys are forgotten."};
      SetOpt r{"Reset all keys", "", 0, 1, kv, rp, rc, [&](int) { settings.keys.resetAll(); bindMsg = "All keys are back to the usual ones."; }};
      r.val = settings.keys.isDefault() ? std::string("(all usual)") : std::string("press Enter");
      o.push_back(r);
    } else if (tab == kSetInterface) {  // for every game (settings.txt): text, messages, hints, the model, saving
      static const char *tv[4] = {"Small", "Normal", "Large", "Larger"};
      static const char *tp[4] = {"More of the picture free; panels take less room.", "Sized for your window.", "Easier to read from the sofa.", "The easiest to read."};
      static const char *tc[4] = {"Harder to read, on a small window most of all.", "(Changes with the game's resolution.)", "Panels cover more of the view.", "Panels cover a lot of the view; long lines may not fit a small window."};
      o.push_back({"Text size", "How big the words, keys and panels are.", settings.textSize, 4, tv, tp, tc, [&](int k) { settings.textSize = k; }});
      static const char *mv[4] = {"Short", "Normal", "Long", "Very long"};
      static const char *mp[4] = {"Messages get out of the way quickly.", "The usual time.", "More time to read each one.", "The most time to read."};
      static const char *mc[4] = {"A long one may go before you've read it.", "(A few seconds each.)", "The next one waits less often.", "Messages sit over the view longer."};
      o.push_back({"Message time", "How long messages stay under the compass.", settings.msgTime, 4, mv, mp, mc, [&](int k) { settings.msgTime = k; }});
      static const char *ov[2] = {"Off", "On"};
      static const char *hp[2] = {"A clearer view: the keys aren't listed at the bottom.", "The main keys listed at the bottom left."};
      static const char *hc[2] = {"Remember them yourself (Esc, Controls lists them).", "They cover a corner of the view."};
      o.push_back({"Key hints", "The keys along the bottom of the screen.", int(settings.hints), 2, ov, hp, hc, [&](int k) { settings.hints = k != 0; }});
      static const char *np[2] = {"The goal, clock, compass and bag on screen.", "Just the picture (talking, menus and messages still show): for screenshots."};
      static const char *nc[2] = {"They cover some of the view.", "No compass, clock or markers to find your way."};
      o.push_back({"Minimal HUD", "Hide everything you don't need this moment.", int(settings.minimalHud), 2, ov, np, nc, [&](int k) { settings.minimalHud = k != 0; }});
      static const char *lp[2] = {"Villagers say their written lines, at once.", "Villagers word their lines with a small language model, and you can type to them."};
      static const char *lc[2] = {"The same lines more often; no typing to them.", "A reply takes 2 seconds or so, and uses the CPU while it thinks."};
      static const char *lv[2] = {"Off", "On"};
      SetOpt lm{"Talking villagers", llmFound ? "Villagers' words from a language model on the CPU." : "Needs the language model (docs/GUIDE.md: talking villagers); not found.",
                int(settings.talkModel), 2, lv, lp, lc, [&](int k) { settings.talkModel = k != 0; if (!llmEnvSet) startLlm(settings.talkModel); }};
      if (llmEnvSet) lm.what = "Set by PVC_LLM for this run (the setting applies next time).";
      o.push_back(lm);
      static const char *av[5] = {"Off", "Each morning", "Every 5 minutes", "Every 10 minutes", "Every 20 minutes"};
      static const char *ap[5] = {"Only when you save (F5, or the menu).", "Saved each game morning.", "Saved every 5 minutes of play.", "Saved every 10 minutes of play.", "Saved every 20 minutes of play."};
      static const char *ac[5] = {"Lose whatever happened since you last saved.", "A day's play can be lost.", "A \"Saved\" message every few minutes.", "Up to 10 minutes can be lost.", "Up to 20 minutes can be lost."};
      o.push_back({"Autosave", "How often your game saves itself.", settings.autosave, 5, av, ap, ac, [&](int k) { settings.autosave = k; }});
      {  // your body: MakeHuman (the character screen's) or a rigged glTF model (assets/characters, characters/)
        static std::vector<std::string> files, vals, pros; static std::vector<const char *> vp, pp, cp; static double scanned = -1e9;
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        std::vector<std::string> nf = files;
        if (now - scanned > 2.0 || vals.empty()) { scanned = now; nf = characterFiles(); }  // (a file dropped in while playing: seen in a moment)
        if (vals.empty() || nf != files) {  // (rebuilt only when the list changes: earlier copies of these rows this frame point into it)
          files = nf;
          vals = {"Your own (MakeHuman)"}; pros = {"The look you make on the character screen: every slider, the clothes, the face."};
          for (const std::string &f : files) { vals.push_back(characterName(f)); pros.push_back("A rigged model (" + f + "): its own look and moves."); }
          vp.clear(); pp.clear(); cp.clear();
          for (size_t i = 0; i < vals.size(); ++i) {
            vp.push_back(vals[i].c_str()); pp.push_back(pros[i].c_str());
            cp.push_back(i ? "The character screen's sliders and clothes don't change it." : "(Any .glb in the characters folder can be your body instead.)");
          }
        }
        int cur = 0;
        for (size_t i = 0; i < files.size(); ++i) if (files[i] == settings.character) cur = int(i) + 1;
        SetOpt co{"Your body", "Who you are in the world: drop a rigged .glb in the characters folder to add one.", cur, int(vals.size()), vp.data(), pp.data(), cp.data(),
                  [&](int k) { settings.character = k > 0 && size_t(k) <= files.size() ? files[size_t(k - 1)] : std::string(); }};
        if (getenv("PVC_CHAR")) co.what = "Set by PVC_CHAR for this run (the setting applies next time).";
        else if (cur > 0) {  // the one chosen, once loaded: what it does with which clip
          static std::string found;
          auto it = hsys.models.find(files[size_t(cur - 1)]);
          if (it != hsys.models.end()) {
            const std::string now = it->second->error.empty() ? it->second->summary() + "." : "Won't load: " + it->second->error + ".";
            if (now != found) found = now;  // (only when it changes: an earlier copy of these rows this frame still points at it)
            co.what = found.c_str();
          }
        }
        o.push_back(co);
      }
      {
        static const char *vv[4] = {"None", "A few", "Half", "All"};
        static const char *vp[4] = {"Everyone in their own MakeHuman look, as the village made them.", "One in four villagers is one of the folder's characters.",
                                    "Half the villagers are the folder's characters.", "Every villager is one of the folder's characters."};
        static const char *vc[4] = {"(Characters in the folder are only for you.)", "Their looks don't follow their family (a knight's child may be a robot).",
                                    "Their looks don't follow their family; the faces you know go.", "No one has their own face; the character screen's looks are only yours."};
        SetOpt vo{"Villagers' bodies", "Villagers drawn as the characters in the characters folders (assets/characters, characters/).", settings.villagerChars, 4, vv, vp, vc,
                  [&](int k) { settings.villagerChars = k; }};
        if (getenv("PVC_NPC_CHARS")) vo.what = "Set by PVC_NPC_CHARS for this run (the setting applies next time).";
        o.push_back(vo);
      }
    } else if (tab == kSetPace) {
      static const char *dv[4] = {"10 minutes", "20 minutes", "40 minutes", "An hour"};
      static const char *dp[4] = {"Days fly by: seasons, birthdays and growing up come round quickly.", "The usual pace: a day in twenty minutes of play.",
                                  "Unhurried days: more time for talks, errands and work each day.", "Long, full days: time for everything you mean to do."};
      static const char *dc[4] = {"Little time each day for errands, talks and work.", "Busy days can feel short.",
                                  "Seasons, birthdays and growing up take twice as long.", "A season takes about seven hours of play."};
      static const int dm[4] = {10, 20, 40, 60};
      int dk = 1; for (int k = 0; k < 4; ++k) if (dm[k] == v.dayMinutes) dk = k;
      o.push_back({"Day length", "How long a day lasts, in real minutes.", dk, 4, dv, dp, dc, [&v](int k) { static const int m[4] = {10, 20, 40, 60}; v.dayMinutes = m[k]; }});
      static const char *fv[3] = {"Slow", "Normal", "Fast"};
      static const char *fp[3] = {"Every friendship is earned: closeness means something.", "The usual pace.", "Friends quickly: more of the island's stories open up sooner."};
      static const char *fc[3] = {"It takes many talks and gifts to become close friends.", "Becoming close friends takes a while.", "Less to work for: friendships come easily."};
      o.push_back({"Friendship pace", "How quickly villagers warm to you.", v.friendPace, 3, fv, fp, fc, [&v](int k) { v.friendPace = k; }});
      static const char *rv[3] = {"Rarely", "Normal", "Often"};
      static const char *rp[3] = {"A quieter island: time for your own plans.", "The usual: villagers need things now and then.", "A busy island: always someone to help, more to do together."};
      static const char *rc[3] = {"Fewer errands, favours and visits, so friendships grow slower.", "Some days you'll be asked a lot.", "Hard to get on with your own plans."};
      o.push_back({"Villagers' requests", "How often villagers need things or come to you.", v.askPace, 3, rv, rp, rc, [&v](int k) { v.askPace = k; }});
    } else if (tab == kSetLife) {
      static const char *mv[3] = {"On", "Not for me", "Off"};
      static const char *mp[3] = {"Court, marry, and see the village fall in love.", "Villagers still court and marry each other; nobody courts you.", "No new couples at all: friendships only."};
      static const char *mc[3] = {"Hearts can be broken, yours too.", "No sweetheart of your own (one you have now stays).", "No weddings or babies from new couples."};
      o.push_back({"Romance", "Whether you, and the villagers, court and marry.", v.romanceOpt, 3, mv, mp, mc, [&v](int k) { v.romanceOpt = k; }});
      static const char *on2[2] = {"On", "Off"};
      static const char *gp[2] = {"The village grows: babies born, newcomers from over the water.", "The village stays as it is: the same faces."};
      static const char *gc[2] = {"The village keeps changing: more names and families to keep up with.", "No babies in the village (your own family still can) and no newcomers."};
      o.push_back({"Babies and newcomers", "Whether the village grows.", int(v.noGrowth), 2, on2, gp, gc, [&v](int k) { v.noGrowth = k != 0; }});
      static const char *ip[2] = {"Villagers fall ill now and then (your partner too, when old): you can look after them.", "Nobody falls ill."};
      static const char *ic[2] = {"Someone poorly needs herbs or your care.", "Fewer errands, and no nursing your partner through a bad spell."};
      o.push_back({"Illness", "Whether villagers, and your partner, fall ill.", int(v.noIllness), 2, on2, ip, ic, [&v](int k) { v.noIllness = k != 0; }});
      static const char *ev[2] = {"Live on", "Pass on"};
      static const char *ep[2] = {"Nobody you love is lost to old age.", "Lives come full circle: the old pass on, and are remembered."};
      static const char *ec[2] = {"The very old stay, however old.", "You'll lose friends, and maybe your partner, in time."};
      o.push_back({"Elders", "Whether the very old (84 to 95) pass on.", int(v.passingOn), 2, ev, ep, ec, [&v](int k) {
        v.passingOn = k != 0; }});
      static const char *yv[2] = {"No", "Yes"};
      static const char *yp[2] = {"You stay the age you are.", "You grow older a year a season, from the age you set (to 90)."};
      static const char *yc[2] = {"The years pass by you.", "Grey hair and a slower step in time (you don't pass on)."};
      o.push_back({"You age", "Whether you grow older too.", int(v.youGrow), 2, yv, yp, yc, [&](int k) {
        const bool on = k != 0;
        if (on != village.youGrow) { village.youGrow = on; village.youAge0 = charParams.age; village.youFrom = day; } }});
    } else if (tab == kSetPlay) {
      static const char *wv[2] = {"On", "Off"};
      static const char *wp[2] = {"Wolves come for you in the wilds at night: a little danger.", "Nights are calm: the wolves keep to the woods."};
      static const char *wc[2] = {"They snatch food from your bag; carry a blade, or keep to the village.", "No danger out at night (and nothing to drive off)."};
      o.push_back({"Wolf attacks", "Wolf packs at night, out in the wilds.", int(v.noWolves), 2, wv, wp, wc, [&](int k) {
        village.noWolves = k != 0;
        if (village.noWolves) creatures.scare(gameHost ? gameHost->pos.x : 0.f, gameHost ? gameHost->pos.z : 0.f, 1e9f, 1.f); }});  // (any about you now: off)
      static const char *gv[2] = {"Daily power", "Unlimited"};
      static const char *gp[2] = {"Spells and enchanting take power, which comes back each day.", "Cast and enchant as much as you like: no power needed."};
      static const char *gc[2] = {"A day's power runs out: choose your spells.", "Less to plan: the power and the charms for it stop mattering."};
      o.push_back({"Magic", "How much magic you can use in a day.", int(v.freeMagic), 2, gv, gp, gc, [&v](int k) { v.freeMagic = k != 0; }});
      static const char *dp[2] = {"Rivals, rows and rivals in love: the village has its ups and downs.", "A gentler village: nobody picks a fight or steals your sweetheart."};
      static const char *dc[2] = {"A neglected sweetheart can leave you for another; an unhappy partner can leave.", "Less at stake: no arguing, shoving or rivals (falling out with you still can)."};
      o.push_back({"Drama", "Rivals, rows and heartbreak with the villagers.", int(v.noDrama), 2, wv, dp, dc, [&v](int k) { v.noDrama = k != 0; }});
      static const char *cv[2] = {"Off", "On"};
      static const char *cp[2] = {"Gather, save up and trade for what you build and make.", "Build, craft, sew and dye for nothing; every recipe known; a bottomless bag."};
      static const char *cc[2] = {"It takes a while to have what you want.", "Nothing to work for: foraging, mining and trading matter less."};
      o.push_back({"Creative mode", "Making things for nothing, for decorating and stories.", int(v.creative), 2, cv, cp, cc, [&v](int k) { v.creative = k != 0; }});
      static const char *sv[2] = {"Gathered", "Unlimited"};
      static const char *sp[2] = {"What's in your bag is what you've gathered, grown, cooked and been given.", "Every kind of thing in your bag, 20 of each, topped up as you use it (0 pages the bag)."};
      static const char *sc[2] = {"Running out is part of the game.", "Nothing to gather: give, cook, brew, build and plant as much as you like."};
      o.push_back({"Supplies", "Everything in your bag, without end.", int(v.allSupplies), 2, sv, sp, sc, [&v](int k) { v.allSupplies = k != 0; v.stockUp(); }});
      static const char *lv[2] = {"As you go", "All known"};
      static const char *lp[2] = {"Spells, brews, enchanting and inventions come as you brew, cast and make friends.", "Every spell, brew, enchantment and invention known now, and your magic awake."};
      static const char *lc[2] = {"Something new to learn as you play.", "Nothing to unlock (the spirits and the tinker still have their stories)."};
      o.push_back({"Learning", "Knowing every spell and recipe from the start.", int(v.allKnown), 2, lv, lp, lc, [&v](int k) { v.allKnown = k != 0; }});
      static const char *op[2] = {"Glowing orbs to find all over the island, and a count of them.", "The orbs still glow at night, but no count, no orb errands."};
      static const char *oc[2] = {"The count on screen, and villagers send you looking.", "No orb hunt to finish (the ones you find still count)."};
      o.push_back({"Orb hunt", "The glowing orbs as a goal.", int(v.noOrbs), 2, wv, op, oc, [&v](int k) { v.noOrbs = k != 0; }});
    } else if (tab == kSetChallenge) {
      static const char *cv[2] = {"Off", "On"};
      static const char *tp[2] = {"Tools and gear last for ever.", "A week of carrying wears a tool out; inventions wear out with use."};
      static const char *tc[2] = {"Nothing to look after.", "Mend them (2 firewood each): tools at your workbench, inventions with E."};
      o.push_back({"Things wear out", "Tools, gear and inventions need mending.", int(v.wearOut), 2, cv, tp, tc, [&v](int k) { v.wearOut = k != 0; }});
      static const char *fp[2] = {"Food keeps for ever, in the bag or the chest.", "Food goes off: fish and meat in 2 days, dishes in 3 (the chest, twice as long)."};
      static const char *fc[2] = {"Stock up once, eat whenever.", "Gather and cook as you need it; half a stale stack is lost."};
      o.push_back({"Food spoils", "Fresh food doesn't keep.", int(v.spoilFood), 2, cv, fp, fc, [&v](int k) { v.spoilFood = k != 0; }});
      static const char *dp[2] = {"Friends you stay away from drift slowly.", "Friends miss you a day sooner, and drift twice as fast."};
      static const char *dc[2] = {"Room to wander off for a while.", "Keep up with people, or lose them (best friends and housemates stay)."};
      o.push_back({"Friends drift", "How fast neglected friendships fade.", int(v.fadeFast), 2, cv, dp, dc, [&v](int k) { v.fadeFast = k != 0; }});
      static const char *bp[2] = {"Wolves are the same all year.", "In winter, wolves come out from dusk, nearer the village, and from further."};
      static const char *bc[2] = {"Winter nights are like any other.", "Winter evenings out are a risk (Wolf attacks on: the Play style page)."};
      o.push_back({"Winter wolves", "Bolder wolves when it snows.", int(v.boldWolves), 2, cv, bp, bc, [&v](int k) { v.boldWolves = k != 0; }});
    }
    return o;
  };
  auto setRows = [&]() { return setTab == kSetDisplay ? 3 : int(setOpts(setTab).size()); };
  auto settingChange = [&](int rowI, int d) {
    if (setTab == kSetControls || setTab == kSetInterface) {  // for every game: settings.txt
      std::vector<SetOpt> o = setOpts(setTab);
      if (rowI < 0 || size_t(rowI) >= o.size()) return;
      o[size_t(rowI)].set((o[size_t(rowI)].cur + d + o[size_t(rowI)].n) % o[size_t(rowI)].n);
      saveSettings(settingsPath, settings);
    }
    else if (setTab != kSetDisplay) {  // this save's options: kept with the game (saved now)
      if (menuScenic) { say("START OR LOAD A GAME TO CHANGE ITS OWN OPTIONS", 2.5f); return; }
      std::vector<SetOpt> o = setOpts(setTab);
      if (rowI < 0 || size_t(rowI) >= o.size()) return;
      o[size_t(rowI)].set((o[size_t(rowI)].cur + d + o[size_t(rowI)].n) % o[size_t(rowI)].n);
      saveGame();
    }
    else if (rowI == 0) setScale(d);
    else if (rowI == 1) {
      int k = resIndex(); k = k < 0 ? (d > 0 ? 0 : 4) : (k + d + 5) % 5;
      settings.resW = kRes[k].w; settings.resH = kRes[k].h;
      saveSettings(settingsPath, settings);
    } else if (rowI == 2) {
      setFullscreen(!fullscreen);
      settings.fullscreen = fullscreen; saveSettings(settingsPath, settings);
    }
  };
  auto menuKey = [&](KeySym ks, char ch) {  // a key while a menu is open
    const bool up = ks == XK_w || ks == XK_Up, dn = ks == XK_s || ks == XK_Down;
    const bool ok = ks == XK_Return || ks == XK_KP_Enter || ks == XK_space || ks == XK_e;
    if (menu == kMenuName) {
      if (ks == XK_Escape) menu = menuRename ? (playerName.empty() ? kMenuNone : kMenuPause) : menuScenic ? kMenuTitle : kMenuPause;
      else if (ks == XK_Return || ks == XK_KP_Enter) {
        std::string n = menuName; while (!n.empty() && n.back() == ' ') n.pop_back();
        if (n.empty()) return;
        if (!menuRename) { startNew(n); return; }
        playerName = n; menu = kMenuNone; menuRename = false;  // (the villagers who know you use it from your next hello)
        if (saveGame()) say("VILLAGERS WILL CALL YOU " + upperName(n), 3.5f);
      }
      else if (ks == XK_BackSpace) { if (!menuName.empty()) menuName.pop_back(); }
      else if (menuName.size() < 20 && (isalpha((unsigned char)ch) || (!menuName.empty() && (ch == ' ' || ch == '-' || ch == '\'')))) menuName += menuName.empty() ? char(toupper((unsigned char)ch)) : ch;
      return;
    }
    if (menu == kMenuDelete) {
      if (ks == XK_y && size_t(menuSel) < slots.size()) { deleteSlot(slots[size_t(menuSel)]); slots = listSlots(slotRoot); menuSel = std::min(menuSel, std::max(0, int(slots.size()) - 1)); }
      if (ks == XK_y || ks == XK_n || ks == XK_Escape) menu = slots.empty() ? menuBack : kMenuLoad;
      return;
    }
    if (menu == kMenuControls) { if (ks == XK_Escape || ok) menu = menuBack; return; }
    if (menu == kMenuSettings && bindWait >= 0) {  // the Controls page: the next key is the action's new one
      const int a = bindWait; bindWait = -1;
      if (ks == XK_Escape) { bindMsg = "Kept " + keyName(settings.keys.bind[a]) + " for " + kActName[a] + "."; return; }
      if (ks == XK_BackSpace) { settings.keys.reset(a); bindMsg = std::string(kActName[a]) + " is back on " + keyName(kActDefault[a]) + "."; saveSettings(settingsPath, settings); return; }
      KeyCode32 k = KeyCode32(ks);
      if (k == XK_ISO_Left_Tab) k = XK_Tab;
      if (k >= 'A' && k <= 'Z') k = k - 'A' + 'a';
      if (const char *why = reservedKey(k)) { bindMsg = keyName(k) + " is for " + why + ": try another key."; bindWait = a; return; }
      int other = -1;
      const int res = settings.keys.set(a, k, &other);
      bindMsg = std::string(kActName[a]) + " is now " + keyName(k) + (res == 2 && other >= 0 ? std::string("; ") + kActName[other] + " moves to " + keyName(settings.keys.bind[other]) : std::string()) + ".";
      saveSettings(settingsPath, settings);
      return;
    }
    if (menu == kMenuSettings) {
      const bool lf = ks == XK_a || ks == XK_Left, rt = ks == XK_d || ks == XK_Right;
      const int nr = setRows();
      if (ks == XK_Escape) menu = menuBack;
      else if (ks == XK_Tab || ks == XK_ISO_Left_Tab || ks == XK_q || ks == XK_r) { setTab = (setTab + (ks == XK_ISO_Left_Tab || ks == XK_q ? kSetTabs - 1 : 1)) % kSetTabs; menuSel = 0; bindMsg.clear(); }  // (the next page)
      else if (up) menuSel = (menuSel + nr - 1) % nr;
      else if (dn) menuSel = (menuSel + 1) % nr;
      else if (lf || rt || ok) settingChange(menuSel, lf ? -1 : 1);
      return;
    }
    if (menu == kMenuLoad) {
      const int n = int(slots.size());
      if (ks == XK_Escape) menu = menuBack;
      else if (n == 0) return;
      else if (up) menuSel = (menuSel + n - 1) % n;
      else if (dn) menuSel = (menuSel + 1) % n;
      else if (ok) loadSlot(slots[size_t(menuSel)]);
      else if (ks == XK_Delete || ks == XK_x) menu = kMenuDelete;
      return;
    }
    const std::vector<int> it = menuItems();
    const int n = int(it.size());
    if (ks == XK_Escape) { if (menu == kMenuPause) menu = kMenuNone; return; }
    if (up) menuSel = (menuSel + n - 1) % n;
    else if (dn) menuSel = (menuSel + 1) % n;
    else if (ok) menuDo(it[size_t(menuSel)]);
  };
  int menuClick = -1;  // a menu row clicked (drawn after the frame's input: done at the next)
  auto drawMenu = [&](UiList &L, UiBuilder &ui) {
    const int u = uiUnit;
    // one row: highlighted when chosen (the mouse over it chooses it), clicked: done next frame
    auto row = [&](int i, int x, int y, int w, int h, const char *label, const char *sub, const char *right = nullptr) {
      if (ui.hover(x, y, w, h)) { menuSel = i; if (mouse.pressed) menuClick = i; }
      const bool sel = i == menuSel;
      if (sel) { L.round(x, y, w, h, 2 * u, 0x34567a, 0x24405e, 235, std::max(1, u / 2), 0x7aa8d8, 200); L.rect(x + 2 * u, y + 3 * u, std::max(2, u), h - 6 * u, uicol::kGold); }
      const int ty = sub ? y + (h - 17 * u) / 2 : y + (h - 7 * u) / 2;
      L.bold(x + 6 * u, ty, u, label, sel ? 0xffffff : uicol::kText);
      if (sub) L.text(x + 6 * u, ty + 10 * u, u, sub, sel ? 0xc8d4e4 : uicol::kMuted);
      if (right) L.text(x + w - 5 * u - UiList::textWidth(right, u), ty, u, right, uicol::kMuted);
    };
    auto footer = [&](int x, int y, std::initializer_list<std::pair<const char *, const char *>> hs, bool backed = true) {
      int w = 0; for (auto &h : hs) w += UiList::hintWidth(u, h.first, h.second) + 6 * u;
      if (backed) L.panel(x, y - 3 * u, w + 2 * u, 14 * u, 200);  // (over a bright view: readable)
      x += 4 * u;
      for (auto &h : hs) x += L.hint(x, y, h.first, h.second, 0xc8d0dc) + 6 * u;
    };
    auto slotName = [](const SaveSlot &sl) { return sl.player.empty() ? std::string("Your first game") : sl.player; };
    auto slotSub = [](const SaveSlot &sl) {
      char t[16]; snprintf(t, sizeof t, "  %02d:%02d", int(sl.hour), int(std::fmod(sl.hour, 1.f) * 60.f));
      return slotWhen(sl.day, kSeasonDays) + t;
    };
    const std::string village0 = crowd && crowd->groups() > 0 && !crowd->group(0).name.empty() ? crowd->group(0).name : std::string("The Village");
    if (!menuScenic || menu == kMenuPause) L.rect(0, 0, W, H, 0x05070c, 120);  // (the game behind: dimmed)
    if (menu == kMenuTitle) {
      const int pw = 150 * u, x = std::max(12, W / 14), ts = std::min(2 * u, UiFont::kScales);
      L.shadow(0, 0, x + pw, H, 0, 24 * u, 90);
      L.round(0, 0, x + pw, H, 0, 0x101622, 0x0a0e16, 185);
      int y = std::min(H / 5, H - 200 * u);  // (a small window: higher up, room for the rows)
      y = std::max(y, 12 * u);
      L.bold(x + 6 * u, y, ts, village0.c_str(), 0xffffff);
      y += 7 * ts + 5 * u;
      L.text(x + 6 * u, y, u, "A village life", uicol::kGold);
      y += 14 * u; L.rule(x + 6 * u, y, pw - 16 * u); y += 8 * u;
      const std::vector<int> it = menuItems();
      for (size_t k = 0; k < it.size(); ++k) {
        static const char *kLabel[] = {"Continue", "New game", "Load game", "Controls", "Quit", "", "", "", "", "Settings"};
        std::string sub;
        if (it[k] == kItContinue && !slots.empty()) sub = slotName(slots[0]) + "  -  " + slotWhen(slots[0].day, kSeasonDays);
        const int h = sub.empty() ? 16 * u : 24 * u;
        row(int(k), x, y, pw - 10 * u, h, kLabel[it[k]], sub.empty() ? nullptr : sub.c_str());
        y += h + 3 * u;
      }
      footer(x + 2 * u, std::max(H - 22 * u, y + 8 * u), {{"W S", "Choose"}, {"ENTER", "Select"}}, false);
    } else if (menu == kMenuPause) {
      const int pw = 130 * u, ph = 30 * u + 8 * 19 * u, x = (W - pw) / 2, y0 = (H - ph) / 2;
      L.shadow(x, y0 + 2 * u, pw, ph, 4 * u, 10 * u, 140);
      L.panel(x, y0, pw, ph, 235);
      L.bold(x + 8 * u, y0 + 7 * u, u, "Paused", uicol::kGold);
      if (!playerName.empty()) L.text(x + pw - 8 * u - UiList::textWidth(playerName.c_str(), u), y0 + 7 * u, u, playerName.c_str(), uicol::kMuted);
      int y = y0 + 22 * u;
      static const char *kLabel[] = {"", "", "Load game", "Controls", "Quit", "Resume", "Save", "Main menu", "Your name", "Settings"};
      const std::vector<int> it = menuItems();
      for (size_t k = 0; k < it.size(); ++k) { row(int(k), x + 4 * u, y, pw - 8 * u, 16 * u, kLabel[it[k]], nullptr); y += 19 * u; }
      if (y0 + ph + 20 * u < H) footer(x, y0 + ph + 8 * u, {{"ESC", "Resume"}});  // (a small window: no room)
    } else if (menu == kMenuLoad || menu == kMenuDelete) {
      const int pw = 240 * u, rows = std::min<int>(7, std::max<int>(1, int(slots.size()))), rh = 24 * u;
      const int ph = 32 * u + rows * (rh + 3 * u), x = (W - pw) / 2, y0 = (H - ph) / 2;
      L.shadow(x, y0 + 2 * u, pw, ph, 4 * u, 10 * u, 140);
      L.panel(x, y0, pw, ph, 235);
      L.bold(x + 8 * u, y0 + 7 * u, u, "Load game", uicol::kGold);
      char cnt[32]; snprintf(cnt, sizeof cnt, slots.size() == 1 ? "%zu save" : "%zu saves", slots.size());
      L.text(x + pw - 8 * u - UiList::textWidth(cnt, u), y0 + 7 * u, u, cnt, uicol::kMuted);
      int y = y0 + 22 * u;
      if (slots.empty()) L.text(x + 8 * u, y + 8 * u, u, "No saved games yet.", uicol::kMuted);
      const int first = std::clamp(menuSel - rows + 1, 0, std::max(0, int(slots.size()) - rows));
      for (int k = first; k < std::min<int>(int(slots.size()), first + rows); ++k) {
        const SaveSlot &sl = slots[size_t(k)];
        const std::string nm = slotName(sl), sb = slotSub(sl), pl = slotPlayed(sl.played);
        if (menu == kMenuDelete && k != menuSel) { y += rh + 3 * u; continue; }
        row(k, x + 4 * u, y, pw - 8 * u, rh, nm.c_str(), sb.c_str(), pl.c_str());
        y += rh + 3 * u;
      }
      if (int(slots.size()) > rows) {  // (more above or below: a thin bar at the right)
        const int bh = std::max(6 * u, (ph - 30 * u) * rows / int(slots.size())), by = y0 + 22 * u + (ph - 30 * u - bh) * first / std::max(1, int(slots.size()) - rows);
        L.round(x + pw - 3 * u, by, u, bh, u / 2 + 1, uicol::kPanelEdge, uicol::kPanelEdge, 220);
      }
      if (menu == kMenuDelete && size_t(menuSel) < slots.size()) {
        const std::string q = "Delete " + slotName(slots[size_t(menuSel)]) + "'s save for good?";
        const int qw = std::max(UiList::textWidth(q.c_str(), u, 1), UiList::hintWidth(u, "Y", "Delete") * 2 + 6 * u) + 16 * u, qh = 34 * u;
        const int qx = (W - qw) / 2, qy = y0 + ph / 2 - qh / 2;
        L.shadow(qx, qy + 2 * u, qw, qh, 4 * u, 10 * u, 160);
        L.panel(qx, qy, qw, qh, 245, 0x3a2230, 0x22141c);
        L.bold(qx + 8 * u, qy + 7 * u, u, q.c_str(), 0xffffff);
        footer(qx + 8 * u, qy + 20 * u, {{"Y", "Delete"}, {"N", "Keep it"}});
      } else footer(x, y0 + ph + 8 * u, {{"ENTER", "Load"}, {"DEL", "Delete"}, {"ESC", "Back"}});
    } else if (menu == kMenuName) {
      const char *ask = menuRename && playerName.empty() ? "This save has no name yet. What's your name?" : menuRename ? "What would you like to be called?" : "What's your name?";
      const int pw = std::max(180 * u, UiList::textWidth(ask, u) + 16 * u), ph = 62 * u, x = (W - pw) / 2, y0 = (H - ph) / 2;
      L.shadow(x, y0 + 2 * u, pw, ph, 4 * u, 10 * u, 140);
      L.panel(x, y0, pw, ph, 235);
      L.bold(x + 8 * u, y0 + 7 * u, u, menuRename ? "Your name" : "A new life", uicol::kGold);
      L.text(x + 8 * u, y0 + 20 * u, u, ask, uicol::kText);
      L.round(x + 8 * u, y0 + 32 * u, pw - 16 * u, 18 * u, 2 * u, 0x0c1018, 0x141a26, 240, std::max(1, u / 2), 0x7aa8d8, 200);
      const int nw = L.bold(x + 13 * u, y0 + 37 * u, u, menuName.empty() ? " " : menuName.c_str(), 0xffffff);
      if ((frames / 20) % 2 == 0) L.rect(x + 13 * u + (menuName.empty() ? 0 : nw) + u, y0 + 36 * u, std::max(1, u / 2) + 1, 9 * u, 0xffffff);
      if (menuRename) footer(x, y0 + ph + 8 * u, {{"ENTER", "Done"}, {"ESC", playerName.empty() ? "Not now" : "Back"}});
      else footer(x, y0 + ph + 8 * u, {{"ENTER", "Begin"}, {"ESC", "Back"}});
    } else if (menu == kMenuControls) {
      static const std::pair<const char *, const char *> kKeys[] = {
          {"WASD", "Move"}, {"MOUSE", "Look (drag)"}, {"SHIFT", "Run"}, {"SPACE", "Jump"}, {"F", "Fly"}, {"V", "First / third person"},
          {"E", "Talk, use, sit"}, {"Q", "Pick up, gather"}, {"1-9", "Choose (talking, menus)"}, {"J", "Your book"}, {"Z", "Emotes"}, {"TAB", "Your character"},
          {"C", "Charms"}, {"M", "Magic (once awake)"}, {"[ ]", "Time of day"}, {"G", "Weather"}, {"F5", "Save"}, {"F9", "Load last save"}, {"ESC", "Menu"}};
      const int n = int(sizeof kKeys / sizeof kKeys[0]), half = (n + 1) / 2, colW = 125 * u;
      const int pw = 2 * colW + 16 * u, ph = 26 * u + half * 13 * u, x = (W - pw) / 2, y0 = (H - ph) / 2;
      L.shadow(x, y0 + 2 * u, pw, ph, 4 * u, 10 * u, 140);
      L.panel(x, y0, pw, ph, 235);
      L.bold(x + 8 * u, y0 + 7 * u, u, "Controls", uicol::kGold);
      gUiInMenu = false;  // (this list: in your own keys)
      for (int k = 0; k < n; ++k) L.hint(x + 8 * u + (k / half) * colW, y0 + 22 * u + (k % half) * 13 * u, kKeys[k].first, kKeys[k].second, uicol::kText);
      gUiInMenu = true;
      if (mouse.pressed) menuClick = 0;
      footer(x, y0 + ph + 8 * u, {{"ESC", "Back"}});
    } else if (menu == kMenuSettings) {
      // each choice: what it is, its good side, its cost (measured at 1080p turning the camera: 12.0, 14.2, 18.2 ms at 67, 80, 100%)
      static const char *kName[4] = {"50%  +  upscaling", "67%  +  upscaling", "80%  +  upscaling", "100%  (no upscaling)"};
      static const char *kPro[4] = {"Fastest: about a third of the work of full resolution.",
                                    "Fast, and the default for large windows.",
                                    "Balanced: clearly sharper than 67%, still quick.",
                                    "Sharpest: every pixel traced, nothing smudged."};
      static const char *kCon[4] = {"Softest: fine detail smudges, and movers leave smears.",
                                    "Fine detail smudges while you move the camera.",
                                    "About a fifth slower than 67%.",
                                    "Slowest (about half again the work of 67%); a little grain while moving."};
      // the game's resolution: what each costs and gives (pixels traced a frame, against 1280x720's 0.92 M)
      static const char *kResPro[5] = {"Fastest: the fewest pixels to trace.",
                                       "A little sharper than 1280x720, still quick.",
                                       "Sharp on a 1080p screen.",
                                       "Very sharp on a large screen.",
                                       "Your screen's own size: no scaling blur at all."};
      static const char *kResCon[5] = {"Soft when scaled up to fill a big screen.",
                                       "About 1.6 times the work of 1280x720.",
                                       "2.25 times the work of 1280x720: try it with upscaling.",
                                       "4 times the work of 1280x720: use 50 or 67% upscaling.",
                                       "As slow as your screen is large."};
      static const char *kWinPro[2] = {"A window you can move and resize; the picture scales to fit it.",
                                       "The picture fills the screen, its shape kept (black bars if it differs)."};
      static const char *kWinCon[2] = {"The desktop's panels stay in view.", "Switch back here, or press Alt+Tab to reach other windows."};
      const int k = scaleIndex(), rk = resIndex();
      static int clickedTab = -1;  // a tab clicked last frame: changed here, before this frame's rows are made (not between making and drawing them)
      if (clickedTab >= 0) { setTab = clickedTab; menuSel = 0; clickedTab = -1; }
      if (const char *cy = getenv("PVC_SETCYCLE")) {  // test: the tabs in turn, a few frames each (as Tab does)
        static int f = 0; if (++f % std::max(1, atoi(cy)) == 0) { setTab = (setTab + 1) % kSetTabs; menuSel = 0; }
      }
      const std::vector<SetOpt> opts = setTab == kSetDisplay ? std::vector<SetOpt>{} : setOpts(setTab);
      const int nRows = setTab == kSetDisplay ? 3 : int(opts.size());
      menuSel = std::min(std::max(menuSel, 0), nRows - 1);
      int tw = 0;
      for (int i = 0; i < 4; ++i) tw = std::max({tw, UiList::textWidth(kPro[i], u), UiList::textWidth(kCon[i], u)});
      for (int i = 0; i < 5; ++i) tw = std::max({tw, UiList::textWidth(kResPro[i], u), UiList::textWidth(kResCon[i], u)});
      for (int i = 0; i < 2; ++i) tw = std::max({tw, UiList::textWidth(kWinPro[i], u), UiList::textWidth(kWinCon[i], u)});
      for (int t = 1; t < kSetTabs; ++t)
        for (const SetOpt &o : setOpts(t)) for (int i = 0; i < o.n; ++i) tw = std::max({tw, UiList::textWidth(o.pro[i], u), UiList::textWidth(o.con[i], u)});
      const int pw = std::min(W - 8 * u, std::max(260 * u, tw + 30 * u)), ph = 196 * u, x = (W - pw) / 2, y0 = (H - ph) / 2;
      L.shadow(x, y0 + 2 * u, pw, ph, 4 * u, 10 * u, 140);
      L.panel(x, y0, pw, ph, 235);
      L.bold(x + 8 * u, y0 + 7 * u, u, "Settings", uicol::kGold);
      {  // the pages: TAB (or Q, R) to the next
        int tx = x + 8 * u;
        const int ty = y0 + 21 * u;
        for (int t = 0; t < kSetTabs; ++t) {
          const int w = UiList::textWidth(kSetTabName[t], u) + 10 * u;
          if (ui.hover(tx, ty, w, 12 * u) && mouse.pressed) clickedTab = t;
          if (t == setTab) L.round(tx, ty, w, 12 * u, 6 * u, 0x3a6ea8, 0x2c5a8c, 240, std::max(1, u / 2), 0x8ab8e8, 220);
          L.bold(tx + 5 * u, ty + 3 * u, u, kSetTabName[t], t == setTab ? 0xffffff : uicol::kMuted);
          tx += w + 4 * u;
        }
        const bool every = setEvery(setTab);
        const char *scope = every ? "For every game" : "Kept with this save";
        if (tx + 4 * u + UiList::textWidth(scope, u) <= x + pw - 8 * u)  // (a narrow window: the pages come first)
          L.text(x + pw - 8 * u - UiList::textWidth(scope, u), ty + 3 * u, u, scope, uicol::kMuted);
      }
      const int ry = y0 + 38 * u;
      int y = ry + 5 * 18 * u + 6 * u;
      char res[160]; const char *pro = "", *con = "";
      if (setTab == kSetDisplay) {
        const std::string val = std::string("< ") + kName[k] + " >";
        char resv[64];
        const int cw = rk >= 0 && rk < 4 ? kRes[rk].w : rk == 4 ? screenW : (settings.resW > 0 ? settings.resW : W);
        const int chh = rk >= 0 && rk < 4 ? kRes[rk].h : rk == 4 ? screenH : (settings.resW > 0 ? settings.resH : H);
        if (rk == 4) snprintf(resv, sizeof resv, "< Fit the screen (%dx%d) >", cw, chh); else snprintf(resv, sizeof resv, "< %dx%d >", cw, chh);
        const std::string winv = fullscreen ? "< Fullscreen >" : "< Windowed >";
        row(0, x + 4 * u, ry, pw - 8 * u, 16 * u, "Render resolution", nullptr, val.c_str());
        row(1, x + 4 * u, ry + 18 * u, pw - 8 * u, 16 * u, "Game resolution", nullptr, resv);
        row(2, x + 4 * u, ry + 36 * u, pw - 8 * u, 16 * u, "Display", nullptr, winv.c_str());
        pro = kPro[k]; con = kCon[k];
        if (menuSel == 0) snprintf(res, sizeof res, "Traces %dx%d for your %dx%d game.", RW, RH, W, H);
        else if (menuSel == 1) {
          if (cw == W && chh == H) snprintf(res, sizeof res, "The game runs at %dx%d; the picture scales to fit the window.", W, H);
          else if (sizeGiven) snprintf(res, sizeof res, "Started at %dx%d by its command line: start without a size for %dx%d.", W, H, cw, chh);
          else snprintf(res, sizeof res, "Now %dx%d: %dx%d from the next time you start the game.", W, H, cw, chh);
          pro = kResPro[rk < 0 ? 0 : rk]; con = kResCon[rk < 0 ? 0 : rk];
        } else {
          snprintf(res, sizeof res, "The window is %dx%d; the game's %dx%d picture fits inside it.", winW, winH, W, H);
          pro = kWinPro[fullscreen]; con = kWinCon[fullscreen];
        }
      } else {
        const int first = std::clamp(menuSel - 2, 0, std::max(0, nRows - 5));  // (more than five rows: the five about the one chosen)
        for (int i = first; i < std::min(nRows, first + 5); ++i) {
          const SetOpt &o = opts[size_t(i)];
          const bool scenic = menuScenic && !setEvery(setTab);
          const std::string v = scenic ? std::string("-") : !o.val.empty() ? (o.n == 1 ? o.val : "< " + o.val + " >") : std::string("< ") + o.vals[o.cur] + " >";
          row(i, x + 4 * u, ry + (i - first) * 18 * u, pw - 8 * u, 16 * u, o.name, nullptr, v.c_str());
        }
        if (nRows > 5) {  // (where you are in a long page)
          char at[48]; snprintf(at, sizeof at, "%d-%d of %d", first + 1, std::min(nRows, first + 5), nRows);
          L.text(x + pw - 9 * u - UiList::textWidth(at, u), ry + 5 * 18 * u - u, u, at, uicol::kMuted);
        }
        const SetOpt &o = opts[size_t(menuSel)];
        snprintf(res, sizeof res, "%s", menuScenic && !setEvery(setTab) ? "Start or load a game to set its own options." : !bindMsg.empty() ? bindMsg.c_str() : o.what[0] ? o.what
                                        : setTab == kSetControls && menuSel >= 3 && menuSel < 3 + kActions ? (bindWait >= 0 ? "Press the key you want (Esc: never mind)." : "The key you press for this.") : "");
        pro = o.pro[o.cur]; con = o.con[o.cur];
      }
      L.text(x + 10 * u, y, u, res, uicol::kText); y += 13 * u;
      L.text(x + 10 * u, y, u, "+", 0x8fd18f); L.text(x + 18 * u, y, u, pro, uicol::kText); y += 11 * u;
      L.text(x + 10 * u, y, u, "-", 0xe0a070); L.text(x + 18 * u, y, u, con, uicol::kText); y += 15 * u;
      if (setTab == kSetDisplay) {
        char fps[96];
        if (playMs > 0.f) snprintf(fps, sizeof fps, "In play just now: %.1f ms a frame (%.0f fps)", playMs, 1000.f / playMs);
        else snprintf(fps, sizeof fps, "Play a moment, then look here for its frame rate.");
        L.text(x + 10 * u, y, u, fps, uicol::kMuted);
      }
      footer(x, y0 + ph + 8 * u, {{"W S", "Choose"}, {"A D", "Change"}, {"TAB", "Page"}, {"ESC", "Back"}});
    }
  };

  // the window's pixels to the frame's: the picture is scaled to fit the window (the Vulkan path; XPutImage draws 1:1)
  auto toFrame = [&](int ex, int ey, int &fx, int &fy) {
    if (!vk || (winW == W && winH == H)) { fx = ex; fy = ey; return; }
    const VkPresenter::Fit f = VkPresenter::fit(W, H, winW, winH);
    fx = int(std::floor((ex - f.x) * float(W) / float(f.w))); fy = int(std::floor((ey - f.y) * float(H) / float(f.h)));
  };
  syncPlot(); homeRebuilt = false;  // (the plot as the save has it, before the first frame: no restart of the picture then)
  while (running) {
    bool resetAccum = false, resetHistory = false;
    dayLength = 60.f * (envDayMinutes > 0.f ? envDayMinutes : float(village.dayMinutes)); NpcCrowd::secPerHour = dayLength / 24.f;  // (this game's Day length)
    village.paceTick();  // (this game's Friendship pace: what was gained since the last frame)
    gUiInMenu = menu != kMenuNone;  // (keycaps: the menu's own keys there, your keys in play)
    uiUnit = std::clamp(uiUnitBase + (settings.textSize == 0 ? -1 : settings.textSize - 1), 1, std::min(6, std::max(uiUnitBase, (H - 20) / 200)));  // (the Interface page's text size; no bigger than the settings panel fits)
    if (applyYard()) resetAccum = true;  // (your yard changed: its fences, posts and lamps)
    // test runs (PVC_DUMP) ignore keyboard and mouse, so images and timings are repeatable
    static const bool ignoreInput = getenv("PVC_DUMP") != nullptr && !getenv("PVC_DUMP_INPUT");  // (PVC_DUMP_INPUT=1: scripted input, tests/xinput)
    while (XPending(dpy)) {
      XEvent e; XNextEvent(dpy, &e);
      if (ignoreInput && e.type != ClientMessage) continue;
      if (e.type == KeyPress || e.type == KeyRelease) {
        KeySym ks = XLookupKeysym(&e.xkey, 0);
        bool down = e.type == KeyPress;
        if (menu != kMenuNone) {  // the game menu has the keys
          if (down) { char cb[8] = {}; const int n = XLookupString(&e.xkey, cb, sizeof cb - 1, nullptr, nullptr); menuKey(ks, n == 1 ? cb[0] : 0); }
          if (ks < 256) keys[ks] = false;
          if (const KeyCode32 g = settings.keys.pressed(ks); g < 256) keys[g] = false;  // (a rebound key held: let it go too)
          continue;
        }
        if (typing) {  // typing to a villager: printable keys, Backspace, Enter says it, Escape goes back
          if (!down) { if (ks < 256) keys[ks] = false; if (const KeyCode32 g = settings.keys.pressed(ks); g < 256) keys[g] = false; continue; }
          char cb[8] = {};
          const int n = XLookupString(&e.xkey, cb, sizeof cb - 1, nullptr, nullptr);
          if (ks == XK_Return || ks == XK_KP_Enter) { if (!chatSaid(typeBuf).empty()) chatSend = true; typing = false; }
          else if (ks == XK_Escape) typing = false;
          else if (ks == XK_BackSpace) { if (!typeBuf.empty()) typeBuf.pop_back(); }
          else if (n == 1 && cb[0] >= 32 && cb[0] < 127 && typeBuf.size() < 100) typeBuf += cb[0];
          continue;
        }
        if (naming && down) {  // naming a pet: letters, Backspace rubs one out, Enter (or Escape) is done
          if (ks >= XK_a && ks <= XK_z) nameBuf = petName(nameBuf + char('A' + (ks - XK_a)));
          else if (ks == XK_BackSpace && !nameBuf.empty()) nameBuf.pop_back();
          else if (ks == XK_Return || ks == XK_KP_Enter || ks == XK_Escape) finishName();
          continue;
        }
        ks = KeySym(settings.keys.pressed(ks));  // (your keys, settings Controls: from here on the game sees its usual ones)
        if (designOpen && down) {  // the home designer: W/S choose, A/D change, Q/E turn the view, Enter builds, Esc puts it back
          const bool lf = ks == XK_a || ks == XK_Left, rt = ks == XK_d || ks == XK_Right;
          if (ks == XK_w || ks == XK_Up) do designSel = (designSel + kDesignRows - 1) % kDesignRows; while (!designRowOk(designSel));
          else if (ks == XK_s || ks == XK_Down) do designSel = (designSel + 1) % kDesignRows; while (!designRowOk(designSel));
          else if (lf || rt) {
            const HouseDesign was = designEdit;
            houseDesignStep(designEdit, designSel, lf ? -1 : 1); designEdit = designClamp(designEdit);
            if (designEdit != was) designWait = 8;
          }
          else if (ks == XK_q) designOrbit -= 0.35f;
          else if (ks == XK_e) designOrbit += 0.35f;
          else if (ks == XK_Return || ks == XK_KP_Enter) designBuild();
          else if (ks == XK_Escape) designClose(false);
          continue;
        }
        if (ks == XK_Escape && down && menusOn) {  // Esc: closes what's open, else the pause menu
          if (customizing) { customizing = wardrobeOpen = false; resetAccum = true; }
          else if (bookOpen || craftOpen || charmOpen || spellOpen || emoteMode || cookOpen || chestOpen || shelfOpen) bookOpen = craftOpen = charmOpen = spellOpen = emoteMode = cookOpen = chestOpen = shelfOpen = false;
          else openMenu(kMenuPause);
          continue;
        }
        if (ks == XK_Escape && !menusOn) running = false;
        if (ks == XK_Shift_L || ks == XK_Shift_R) shiftDown = down;
        if (down && ks == XK_bracketleft) { hour -= 0.5f; resetAccum = true; }
        if (down && ks == XK_bracketright) { hour += 0.5f; resetAccum = true; }
        if (down && ks == XK_l) dayCycle = !dayCycle;
        if (down && ks == XK_g && openWorld) { weather = (weather + 1) % 4; resetAccum = true; }
        if (down && ks == XK_p) { pathTrace = !pathTrace; resetAccum = resetHistory = true; }
        if (down && ks == XK_o) { wavefront = !wavefront; resetAccum = resetHistory = true; }
#ifdef PVC_HAVE_EMBREE
        if (down && ks == XK_b && embree) { wf->useEmbree = !wf->useEmbree; resetAccum = true; }
#endif
        if (down && ks == XK_t) { animPaused = !animPaused; resetAccum = true; }
        if (down && ks == XK_n) { denoise = !denoise; resetAccum = resetHistory = true; }
        if (down && ks == XK_u) {
          upscaleOn = !upscaleOn;
          buildRenderTargets();
#ifdef PVC_HAVE_EMBREE
          if (embree) wf->setEmbree(embree->view());
#endif
          resetAccum = resetHistory = true; denoiseReset = true;
        }
        if (down && ks == XK_f) fly = !fly;
        if (down && ks == XK_x) { postOn = !postOn; if (post) post->resetExposure(); }
        if (down && ks == XK_v) thirdPerson = !thirdPerson;
        if (down && ks == XK_Tab && game) {
          customizing = !customizing; wardrobeOpen = false;
          if (customizing) { custCamYaw = cam.yaw; previewSpin = 0.f; custStatus = "DRAG THE CHARACTER TO TURN IT"; }
          resetAccum = true;
        }
        if (down && ks == XK_k) charParams = randomCharacter(++charSeed * 2654435761u);  // (in the open world: your clothes stay, applyWorn)
        if (down && ks == XK_r && !menusOn) restart = true;  // (with the game menu: New game there)
        if (down && ks == XK_F3) showGraph = !showGraph;
        if (down && ks == XK_F5 && saveOn) saveGame();
        if (down && ks == XK_F9 && saveOn) { loadGame(false); resetAccum = resetHistory = true; }
        if (down && ks == XK_space) jumpPressed = true;
        if (down && ks == XK_e) talkPressed = true;
        if (down && ks == XK_j && game && !customizing) { bookOpen = !bookOpen; goalSel = std::max(village.lifeGoal, 0); }
        if (down && ks == XK_z && game && !customizing) emoteMode = !emoteMode;
        if (down && bookOpen && (ks == XK_w || ks == XK_Up)) --bookMove;
        if (down && bookOpen && (ks == XK_s || ks == XK_Down)) ++bookMove;
        if (down && bookOpen && (ks == XK_a || ks == XK_Left)) --bookTurn;
        if (down && bookOpen && (ks == XK_d || ks == XK_Right)) ++bookTurn;
        if (down && ks == XK_q && bookOpen && bookPage == 0) {  // the book: the villagers' order (keeping the one chosen)
          const std::vector<BookRow> r0 = bookRows();
          const BookRow cur = size_t(bookSel) < r0.size() ? r0[size_t(bookSel)] : BookRow{-1, -1};
          bookSort = (bookSort + 1) & 3;
          const std::vector<BookRow> r1 = bookRows();
          for (size_t k = 0; k < r1.size(); ++k) if (r1[k].kind == cur.kind && r1[k].idx == cur.idx) bookSel = int(k);
        } else if (down && ks == XK_q) pickPressed = true;
        if (down && ks >= XK_1 && ks <= XK_9) giveKey = int(ks - XK_1);
        if (down && ks == XK_0 && craftOpen) {  // house -> yard -> inventions (once taught) -> house
          if (craftTinker) craftTinker = false;
          else if (craftYard) { craftYard = false; craftTinker = (village.tinkerTold & 1) != 0 || village.enchantKnown(); }  // (the enchanted pieces: once you can enchant)
          else craftYard = true;
        }
        if (down && ks == XK_0 && !craftOpen) zeroKey = true;
        if (down && ks == XK_h && craftOpen && homeIdx >= 0 && world.homeHouse == homeIdx) designOpenNow();
        if (down && ks == XK_c && openWorld && gameHost && !bookOpen && !typing && !(swimming && (village.gear & kGearDive))) { charmOpen = !charmOpen; charmPg = 0; spellOpen = false; }
        if (down && ks == XK_i && openWorld && gameHost && !bookOpen && !typing && !customizing) useKey = true;  // (use what's in your hands)
        if (down && ks == XK_m && craftOpen && village.wornMask() && !typing) mendKey = true;  // (at the workbench, with something worn out: mend)
        else if (down && ks == XK_m && openWorld && gameHost && !bookOpen && !typing && village.magicAwake()) {
          spellOpen = !spellOpen; spellPg = 0; charmOpen = false; spellAim = -1; spellOn = -1;
          if (spellOpen && talkNpc >= 0) { spellOn = talkNpc; talkNpc = -1; talkT = 0.f; socialMode = giftMode = askMode = proposing = false; }  // (talking: a spell on them)
        }  // (talking: 0 COME TO MY PARTY?)
        if (down && ks == XK_equal) { spp = spp < 64 ? spp * 2 : 64; resetAccum = true; }
        if (down && ks == XK_minus) { spp = spp > 1 ? spp / 2 : 1; resetAccum = true; }
        if (ks < 256) keys[ks] = down;
      } else if (e.type == ButtonPress && e.xbutton.button == Button1) {
        toFrame(e.xbutton.x, e.xbutton.y, mouse.x, mouse.y); mouse.down = mouse.pressed = true;
        bool overUi = customizing && mouse.x >= lastUi.x0 && mouse.x < lastUi.x1 && mouse.y >= lastUi.y0 && mouse.y < lastUi.y1;
        if (!overUi && menu == kMenuNone) { dragging = true; lastX = mouse.x; lastY = mouse.y; }
      } else if (e.type == ButtonRelease && e.xbutton.button == Button1) {
        dragging = false; mouse.down = false;
      } else if (e.type == MotionNotify) {
        toFrame(e.xmotion.x, e.xmotion.y, mouse.x, mouse.y);
        if (dragging) {
          if (customizing) previewSpin += (mouse.x - lastX) * 0.01f;  // turn the character
          else {
            const float sens = 0.005f * kSensChoice[settings.sens];  // (settings, Controls: sensitivity, invert Y)
            cam.yaw = std::remainder(cam.yaw + (mouse.x - lastX) * sens, 6.2831853f);  // kept in -pi..pi
            cam.pitch = std::fmax(-1.5f, std::fmin(1.5f, cam.pitch - (mouse.y - lastY) * sens * (settings.invertY ? -1.f : 1.f)));
          }
          lastX = mouse.x; lastY = mouse.y;
        }
      } else if (e.type == ConfigureNotify) {
        winW = e.xconfigure.width; winH = e.xconfigure.height;
      } else if (e.type == ClientMessage && (Atom)e.xclient.data.l[0] == wmDelete) running = false;
    }

    auto now = std::chrono::steady_clock::now();
    float dt = std::chrono::duration<float>(now - tPrev).count(); tPrev = now;
    frameMs[frameMsAt] = dt * 1000.f; frameMsAt = (frameMsAt + 1) % kGraphN;  // wall time, before any override
    if (menu == kMenuNone && dt > 0.f && dt < 0.5f) playMs = playMs <= 0.f ? dt * 1000.f : playMs * 0.97f + dt * 30.f;
    if (dumpFrames > 0) dt = 1.f / 30.f;  // repeatable: no wall-clock time in the simulation
    village.gearHeld = gearOf(charParams);  // (what you have on that helps: a bag, an apron, a hammer...)
    village.gear = village.gearHeld & ~village.wornMask();  // (... less what's worn out: the challenge option)
    { static const int autoScale = getenv("PVC_AUTOSCALE") ? atoi(getenv("PVC_AUTOSCALE")) : 0;  // test: the settings screen's next choice on this frame
      if (autoScale > 0 && frames == autoScale) setScale(1); }
    if (pendingScale >= 0) {  // a new render resolution from the settings screen
      const int k = pendingScale; pendingScale = -1;
      renderScaleSetting = kScaleChoice[k]; upscaleOn = k < 3; playMs = 0.f;
      buildRenderTargets();
#ifdef PVC_HAVE_EMBREE
      if (embree) wf->setEmbree(embree->view());
#endif
      resetAccum = resetHistory = true; denoiseReset = true;
      settings.renderScale = renderScaleSetting; saveSettings(settingsPath, settings);
    }
    if (menuClick >= 0) {  // a menu row clicked last frame
      const int c = menuClick; menuClick = -1;
      if (menu == kMenuLoad && size_t(c) < slots.size()) { menuSel = c; loadSlot(slots[size_t(c)]); }
      else if (menu == kMenuTitle || menu == kMenuPause) { const std::vector<int> it = menuItems(); if (size_t(c) < it.size()) menuDo(it[size_t(c)]); }
      else if (menu == kMenuControls) menu = menuBack;
      else if (menu == kMenuSettings) settingChange(c, 1);
    }
    if (newGameChar && !customizing) {  // a new game: your character made, the game saved
      newGameChar = false;
      if (saveGame()) say("WELCOME TO " + upperName(crowd && crowd->groups() > 0 ? crowd->group(0).name : std::string("THE VILLAGE")) + ", " + upperName(playerName), 4.f);
    }
    if (menu != kMenuNone && !menuScenic) dt = 0.f;  // (paused: the world waits)
    if (menuReset) { menuReset = false; resetAccum = resetHistory = true; }
    { static const char *hd = getenv("PVC_HOMEDESIGN");  // test: your home rebuilt from a design on frame 2
      static const bool dz = getenv("PVC_DESIGNER") != nullptr;  // test: the designer open (the design above in it, unbuilt; PVC_DESIGNER=n: row n chosen)
      // "w,d,h,rise,doorX,winFront,winBack,winSide,chimney,floor,wallCol,woodCol,roofCol"
      if (frames == 2 && dz && homeIdx >= 0) { designOpenNow(getenv("PVC_DESIGNPLOT") != nullptr && plotIdx >= 0); designSel = std::clamp(atoi(getenv("PVC_DESIGNER")), 0, kDesignRows - 1); }
      if (hd && frames == 2) {
        HouseDesign g = world.homeDesign;
        if (parseHouseDesign(hd, g)) { if (designOpen) { designEdit = houseDesignClamp(g); designWait = 0; } else applyHomeDesign(g); }
      } }
    if (frames >= 1 && !designOpen && village.homeDesign != homeDesignShown) {  // a save's home (loaded, or a new game's: as built)
      HouseDesign g = homeDesign0;
      if (!village.homeDesign.empty()) parseHouseDesign(village.homeDesign.c_str(), g);
      if (houseDesignClamp(g) != world.homeDesign) applyHomeDesign(g);
      homeDesignShown = village.homeDesign;
    }
    if (frames >= 1 && !(designOpen && designPlot)) syncPlot();  // the plot's house as the save has it
    if (designOpen && designWait >= 0 && designWait-- == 0 && (designClamp(designEdit) != designShown() || (designPlot && world.plotStage != kHouseBuilt))) designPreview(designEdit);
    { static const bool db = getenv("PVC_DESIGNBUILD") != nullptr;  // test: the designer's design built (ENTER) on frame 20, the game saved
      if (db && frames == 20 && designOpen) { designBuild(); saveGame(); } }
    if (homeRebuilt) { homeRebuilt = false; resetAccum = resetHistory = true; }
    if (!animPaused) tAnim += dt;
    if (openWorld && dayCycle && !animPaused && !customizing) {
      hour += dt * 24.f / dayLength;
      if (bridge.on && village.projReady() && hour >= 7.f && hour < 18.f) {  // the builders at work by day, once everything is there
        const int st = village.projStage;
        if (village.projWorkOn(dt * 24.f / dayLength, false, day)) {
          say(projDoneSaid(st), 4.f);
          if (getenv("PVC_TALKLOG")) printf("bridge: stage %d done by the builders, day %d\n", st, day);
        }
      }
    }
    if (hour >= 24.f) ++day;  // (also when [ ] skip past midnight)
    hour = std::fmod(hour + 24.f, 24.f);
    {  // autosave (the Interface page): each morning, or every so many minutes of play, or never
      static float playSince = 0.f;
      if (menu == kMenuNone) playSince += dt;
      static const float kEvery[5] = {0.f, 0.f, 300.f, 600.f, 1200.f};
      if (settings.autosave == 1 && menusOn && menu == kMenuNone && !newGameChar && day != autoSaveDay && hour >= 6.f && hour < 12.f && saveGame()) autoSaveDay = day;  // (each morning)
      else if (settings.autosave >= 2 && playSince >= kEvery[settings.autosave] && menusOn && menu == kMenuNone && !newGameChar) { if (saveGame()) say("SAVED", 1.5f); playSince = 0.f; }
    }
    // lantern night (errand.hpp): which part of it, and the lanterns: hung in a ring over the fire,
    // then let go one by one to rise and drift away, fading out high up
    static const bool festEveryDay = getenv("PVC_FESTIVAL") && atoi(getenv("PVC_FESTIVAL"));  // test aid: every day
    const int festPhase = !fireOn ? 0 : festEveryDay ? (hour >= kFestivalFrom && hour < kFestivalTo ? 3 : hour < kFestivalFrom ? 2 : 0)
                                                     : festivalPhase(day, hour);
    static const bool winterEveryDay = getenv("PVC_MIDWINTER") && atoi(getenv("PVC_MIDWINTER"));  // test aid: every day
    const int mwPhase = !fireOn ? 0 : winterEveryDay ? (hour >= kMidwinterFrom && hour < kMidwinterTo ? 3 : hour < kMidwinterFrom ? 2 : 0)
                                                     : midwinterPhase(day, hour);
    if (festLight0 >= 0) {
      static PointLight last[kFestLanterns] = {};
      PointLight now[kFestLanterns];
      static const V3 kPaper[] = {{1.f, 0.2f, 0.05f}, {1.f, 0.42f, 0.07f}, {1.f, 0.7f, 0.18f}, {1.f, 0.28f, 0.38f}};
      for (int k = 0; k < kFestLanterns; ++k) {
        PointLight L = world.state.lights[festLight0 + k];
        const float a = 6.2831853f * (k + 0.5f) / kFestLanterns, gy = terrain->heightAt(fireP.x, fireP.z);
        V3 p{fireP.x + 5.5f * std::cos(a), gy + 3.3f + 0.35f * float(k % 3) + 0.06f * std::sin(tAnim * 1.3f + k), fireP.z + 5.5f * std::sin(a)};
        float glow = 0.f;
        if (mwPhase == 3) glow = 1.f;  // midwinter: lit all evening, kept
        if (festPhase == 3) {
          glow = 1.f;
          const float h = hour - (kFestivalRelease + 0.035f * float((k * 5) % kFestLanterns));  // game hours since this one was let go
          if (h > 0.f) {  // rising: faster at first, drifting with the wind, swaying
            const float up = 14.f * h + 6.f * h * h;  // (a game hour is 30-50 s: slow enough to watch them go)
            p = p + V3{7.f * h + 0.4f * std::sin(tAnim * 0.7f + k), up, 3.f * h + 0.4f * std::cos(tAnim * 0.6f + 2.f * k)};
            glow = std::clamp(1.f - (up - 24.f) / 14.f, 0.f, 1.f);
          }
        }
        L.pos = p; L.postY = p.y + 1.f;
        L.radius = glow > 0.f ? 0.2f : 0.f;
        static const V3 kWinterPaper[] = {{1.f, 0.78f, 0.45f}, {1.f, 0.65f, 0.3f}, {1.f, 0.85f, 0.6f}, {0.9f, 0.3f, 0.2f}};  // midwinter: warm white and gold, a few red
        L.emit = (mwPhase == 3 ? kWinterPaper[k % 4] : kPaper[k % 4]) * (0.2f * glow * (0.92f + 0.08f * std::sin(tAnim * 9.f + 3.f * k)));
        now[k] = L;
      }
      if (std::memcmp(now, last, sizeof now) != 0) {
        std::memcpy(last, now, sizeof now);
        std::memcpy(&world.state.lights[festLight0], now, sizeof now);
        q.memcpy(gWorld, stage(&world.state.lights[festLight0], sizeof now), sizeof now, offsetof(WorldState, lights) + sizeof(PointLight) * size_t(festLight0));
        festLit = false;
        for (const PointLight &L : now) festLit = festLit || L.radius > 0.f;
        setLamp0();  // (all out: the kernels skip them)
      }
    }

    static const float autoTurn = getenv("PVC_AUTOTURN") ? float(atof(getenv("PVC_AUTOTURN"))) : 0.f;  // test: the camera turns at this many radians a second (noise in motion)
    if (autoTurn != 0.f) cam.yaw = std::remainder(cam.yaw + autoTurn * dt, 6.2831853f);
    V3 fwd{std::sin(cam.yaw), 0, std::cos(cam.yaw)}, right{std::cos(cam.yaw), 0, -std::sin(cam.yaw)};
    static const bool autoRun = getenv("PVC_AUTOWALK") && atoi(getenv("PVC_AUTOWALK")) == 2;  // test: hold Shift+W
    float moveSpeed = openWorld ? (shiftDown || autoRun ? (fly ? 40.f : 12.f) : 5.f) : 5.f;
    if (!fly && village.fleetDay == day) moveSpeed *= 1.4f;  // the fleetfoot tonic
    if (!fly && windT > 0.f) moveSpeed *= kTailwind;           // the tailwind spell
    if (!fly && village.windFriend()) moveSpeed *= 1.15f;      // the wind spirit's friend
    if (!fly && swimming) moveSpeed = std::fmin(moveSpeed, 2.6f);  // swimming: slower
    if (!fly && !youEased && youCarry > 0.55f) moveSpeed *= 1.f - 0.35f * (youCarry - 0.5f);  // with child, near the end: slower (not when the lab's eased it)
    float sp = moveSpeed * dt;
    // the game step: input -> player physics and camera on the GPU (game.hpp), read back into gameNext
    auto submitTick = [&](bool early) {
      const V3 fw{std::sin(cam.yaw), 0, std::cos(cam.yaw)}, rt{std::cos(cam.yaw), 0, -std::sin(cam.yaw)};
      V3 wish{0, 0, 0};
      static const bool autoWalkOn = getenv("PVC_AUTOWALK") != nullptr;  // test: hold W (PVC_AUTOWALK_FRAMES=n: for n frames)
      static const int autoWalkN = getenv("PVC_AUTOWALK_FRAMES") ? atoi(getenv("PVC_AUTOWALK_FRAMES")) : 1 << 30;
      static int autoWalkF = 0;
      const bool autoWalk = autoWalkOn && autoWalkF++ < autoWalkN;
      if (!customizing && sitPiece < 0 && !bookOpen && !designOpen) {  // (sitting: a move key stands you up first; the book: W/S choose)
        if (keys['w'] || autoWalk) wish = wish + fw;
        if (keys['s']) wish = wish - fw;
        if (keys['d']) wish = wish + rt;
        if (keys['a']) wish = wish - rt;
      }
      if (dot(wish, wish) > 0.f) wish = norm(wish);
      // the customizer freezes the game (dt 0: no movement, the timer stops). Queued early (tickEarly),
      // the step is the next frame's: this frame's dt stands in for its own, and the clock runs ahead by it
      const float tA = early && !animPaused ? tAnim + dt : tAnim;
      GameInput in{wish, customizing ? 0.f : dt, tA, (jumpPressed && !customizing && sitPiece < 0 && !bookOpen && !designOpen) ? 1 : 0, fly ? 1 : 0,
                   keys[' '] && !customizing ? 1 : 0, keys['c'] && !customizing ? 1 : 0, cam.yaw, cam.pitch, thirdPerson ? 3.2f : 0.f,
                   moveSpeed, spawn};
      if (terrain && openWorld) {  // deep water: everyone swims; goggles or a diving rig let you dive (out of breath: up you come)
        in.water = terrain->waterLevel();
        in.swim = (village.gear & kGearDive) && !outOfBreath ? 2 : 1;
        static const bool autoDown = getenv("PVC_AUTODIVE") != nullptr;  // (test: dive straight down)
        if (autoDown && swimming && !customizing) in.down = 1;
      }
      if (village.featherDay == day) { in.jumpV = 11.f; in.gravity = 9.f; }  // the featherleaf draught: high, and down like a leaf
      if (floatT > 0.f) { in.jumpV = 9.f; in.gravity = 2.2f; floatT = std::max(0.f, floatT - in.dt); }
      windT = std::max(0.f, windT - in.dt);  // the float spell: up, and down slow as thistledown
      jumpPressed = false;
      gameTick(gameQ, gameDev, in);
      tickEv = gameQ.memcpy(gameNext, gameDev, sizeof(GameState));
      tickPending = true;
    };
    if (game) {
      if (warp && gameHost) {  // homeward: move the player (the game state on the device, between steps)
        warp = false;
        dropTick();
        GameState g = *gameHost;
        g.pos = warpTo; g.vel = V3{0.f, 0.f, 0.f}; g.camPos = warpTo;
        gameQ.memcpy(gameDev, &g, sizeof(GameState)).wait();
        *gameHost = g;
        cam.yaw = std::atan2(homeOut.x, homeOut.z) + 3.14159265f;  // (the view from behind you, facing your door)
      }
      if (restart) {
        restart = false;
        dropTick();
        gameQ.memcpy(gameDev, &gameStart, sizeof(GameState));
        discovered = 0; day = 0;
        std::fill(forage.picked.begin(), forage.picked.end(), -1);
        village.reset(); if (lab.on) village.labJoin = day; syncKids(true); village.resize(crowd ? crowd->count() : 0); settleAge(false);
        village.chemSeed = talkHash(uint32_t(std::chrono::steady_clock::now().time_since_epoch().count()) * 2654435761u + 1u) | 1u;  // (a new game: new chemistry)
        if (petsOn) { pets.strays(petStrayAt[0], petStrayAt[1], petStrayAt[2], petStrayAt[3], petStrayAt[4], petStrayAt[5]); petOpen = -1; naming = false; }
        uint32_t all = (1u << kOrbs) - 1;
        gameQ.memcpy(gWorld, &all, sizeof(all), offsetof(WorldState, orbAlive));
      }
      if (!tickPending) submitTick(false);  // (the first frame, after a load or restart, or PVC_TICK_EARLY=0)
      { const auto w0 = std::chrono::steady_clock::now();
        tickEv.wait(); tickPending = false;
        *gameHost = *gameNext;
        hostWaitGame += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - w0).count(); }
      if (thirdPerson && !customizing) {  // the orbit for this frame's look (the step may have used the last one): same distance
        const V3 pivot = gameHost->pos + V3{0, 1.55f, 0};
        const float cp = std::cos(cam.pitch), dist = len(gameHost->camPos - pivot);
        gameHost->camPos = pivot - V3{std::sin(cam.yaw) * cp, std::sin(cam.pitch), std::cos(cam.yaw) * cp} * dist;
      }
      cam.pos = gameHost->camPos;
      if (charAnim.sitAmt > 0.f && !customizing) {  // sitting: the view follows you onto the seat, lower
        const float a = charAnim.sitAmt, st = a * a * (3.f - 2.f * a);
        cam.pos = cam.pos + (V3{sitAt.x, gameHost->pos.y, sitAt.z} - gameHost->pos) * std::fmin(a * 1.5f, 1.f) + V3{0.f, -0.42f * st, 0.f};
      }
      if (lendAmt > 0.f && !customizing) {  // lending a hand: the view follows you to the work
        const float a = lendAmt * lendAmt * (3.f - 2.f * lendAmt);
        cam.pos = cam.pos + (lendAt - gameHost->pos) * a;
      }
      if (designOpen && (designPlot ? plotIdx : homeIdx) >= 0) {  // the home designer: the view from the path, turned with Q/E
        const HousePlaced &hp = world.houses[size_t(designPlot ? plotIdx : homeIdx)];
        const float r = std::max(hp.info.w, hp.info.d) * 1.15f + 5.5f, a = std::atan2(hp.out.x, hp.out.z) + 0.45f + designOrbit;
        const V3 dir{std::sin(a), 0.f, std::cos(a)}, target = hp.center + V3{0.f, hp.info.h * 0.55f, 0.f};
        cam.pos = target + dir * r + V3{0.f, r * 0.32f, 0.f};
        cam.yaw = a + 3.14159265f - 0.3f; cam.pitch = -std::atan2(r * 0.32f, r);  // (looking a little aside: the house right of the panel)
        if (designSel >= 9 && designSel <= 13) {  // the floor and the rooms: from inside (the roof hides them), high by the front wall, looking in
          const V3 side{hp.out.z, 0.f, -hp.out.x};         // (the upper floor's row: upstairs, if there is one)
          const float D = hp.info.d * 0.5f - kHouseWall;
          const float y = designSel == 13 && hp.info.upper ? hp.info.h - 0.2f : hp.info.h1 - 0.2f;
          cam.pos = hp.center + side * 0.6f + hp.out * (D - 0.25f) + V3{0.f, y, 0.f};
          cam.yaw = std::atan2(-hp.out.x, -hp.out.z) - 0.25f + designOrbit; cam.pitch = -0.6f;
        }
      }
      if (scopeT > 0.f && !customizing) {  // through the telescope: up at the sky (a move key, or its time, ends it; your own view back)
        const bool moved = keys['w'] || keys['a'] || keys['s'] || keys['d'] || keys[' '];
        scopeT = moved ? 0.f : scopeT - dt;
        if (scopeT <= 0.f) { scopeT = 0.f; cam.yaw = scopeYaw0; cam.pitch = scopePitch0; }
        else {
          cam.pos = scopeAt; cam.yaw = scopeYaw + 0.12f * std::sin(scopeT * 0.25f); cam.pitch = 0.62f;
          const bool night = hour >= 20.5f || hour < 5.f;
          static const char *kNight[3] = {"THROUGH THE TELESCOPE: MORE STARS THAN YOU EVER SAW - THE HERON, THE SEVEN SISTERS",
                                          "A FAINT SMUDGE OF LIGHT - ANOTHER WORLD OF STARS, VERY FAR AWAY", "THE MOON'S FACE: MOUNTAINS, AND GREY SEAS OF DUST"};
          static const char *kDay[3] = {"THROUGH THE TELESCOPE: CLOUDS, CLOSE ENOUGH TO TOUCH", "A HAWK, CIRCLING HIGH OVER THE HILLS", "COME BACK AT NIGHT FOR THE STARS"};
          const int ln = std::min(2, int((kScopeTime - scopeT) / 4.5f));
          if (ln != scopeLine || scopeT > kScopeTime - 0.1f) {
            scopeLine = ln;
            std::string l = night ? kNight[ln] : kDay[ln];
            if (night && ln >= 1 && village.isEnchanted(kEnchScope) && village.magicAwake()) {  // enchanted: it swings round on its own to a spirit's light
              const int sk = ln == 1 ? kSpiritForest : kSpiritLake;
              if (spiritOk[sk]) {
                const V3 me = gameHost->pos, d = spiritHome[sk] - me;
                static const char *kSeen[kSpirits] = {"A GREEN-GOLD LIGHT AMONG THE TREES", "A MOON-BLUE SHIMMER ON THE WATER", "", "", "", ""};
                l = std::string("THE TELESCOPE TURNS ON ITS OWN - ") + kSeen[sk] + ", " + std::to_string(int(std::hypot(d.x, d.z) / 10.f + 0.5f) * 10) + " M " + compassWord(d.x, d.z);
                for (char &ch : l) ch = char(std::toupper((unsigned char)ch));
              }
            }
            say(l, 4.6f);
            if (getenv("PVC_TALKLOG")) printf("telescope: %s\n", l.c_str());
          }
        }
      }
      if (musicT > 0.f) musicT = std::max(0.f, musicT - dt);
      static const bool trace = getenv("PVC_TRACE") != nullptr;  // test aid: the player and camera, every frame
      if (trace) {
        static int tf = 0;
        printf("trace %d pos %.3f %.3f %.3f cam %.3f %.3f %.3f yaw %.4f pitch %.4f ground %d\n", tf++, gameHost->pos.x, gameHost->pos.y, gameHost->pos.z,
               cam.pos.x, cam.pos.y, cam.pos.z, cam.yaw, cam.pitch, gameHost->onGround);
      }
      // points of interest within 12 m are discovered
      for (size_t k = 0; k < pois.size(); ++k) {
        float dx = gameHost->pos.x - pois[k].p.x, dz = gameHost->pos.z - pois[k].p.z;
        if (!(discovered >> k & 1u) && dx * dx + dz * dz < 144.f) { discovered |= 1u << k; say("DISCOVERED: " + pois[k].name, 4.f); }
      }
      if (crowd) {  // errand steps: reaching the place, finding the orbs
        int near = -1;
        for (size_t k = 0; k < pois.size(); ++k) {
          float dx = gameHost->pos.x - pois[k].p.x, dz = gameHost->pos.z - pois[k].p.z;
          if (dx * dx + dz * dz < 144.f) near = int(k);
        }
        if (day != weatherDay) {  // a new day: its weather (a charm or a spell holds only for the day it's used)
          weatherDay = day;
          static const bool fixed = getenv("PVC_CLOUDS") || getenv("PVC_WEATHER_FIXED");
          if (!fixed) { weather = dayWeather(terrainEntry ? terrainEntry->seed : 1u, day, seasonOf(day)); resetAccum = true; }
          if (getenv("PVC_TALKLOG")) printf("weather: day %d %s\n", day, kWeatherName[weather]);
        }
        if (crowd && (village.tinker != shop.who || (shop.who >= 0 && crowd->house(shop.who) != shop.house))) { placeShop(); applySeason(seasonOf(day), false); }
        VillageCtx vc = villageCtx();
        village.hereG = village.hereGroup(vc);  // (the village you're about: where word of what you do starts)
        village.newDay(vc);  // needs fade and come up once a day
        if (crowd) {  // the miller (once the mill's done; someone else if they've taken up other work)
          const int mw = village.millerOf(vc);
          if (mw != village.miller) { village.miller = mw; applySeason(seasonOf(day), false); if (getenv("PVC_TALKLOG")) printf("miller: %s\n", mw >= 0 ? crowd->name(mw) : "none"); }
        }
        if (village.pumpMorning) {  // the pump went up overnight
          village.pumpMorning = false;
          say(village.tinker >= 0 ? upperS(crowd->name(village.tinker)) + " HAS PUT UP A PUMP ON THE GREEN" : std::string("A PUMP STANDS ON THE GREEN"), 4.5f);
          if (getenv("PVC_TALKLOG")) printf("pump: up day %d\n", day);
        }
        if (village.forgeMorning) {  // the forge was built overnight
          village.forgeMorning = false;
          say(village.tinker >= 0 ? upperS(crowd->name(village.tinker)) + "'S FORGE IS LIT BESIDE THE WORKSHOP" : std::string("THE FORGE IS LIT BESIDE THE WORKSHOP"), 4.5f);
          if (getenv("PVC_TALKLOG")) printf("forge: built day %d\n", day);
        }
        if (village.lampMorning) {  // the tinker's lamp posts went up overnight
          village.lampMorning = false;
          std::string m = village.tinker >= 0 ? upperS(crowd->name(village.tinker)) + " HAS PUT UP LAMP POSTS ALONG THE PATHS" : std::string("LAMP POSTS STAND ALONG THE PATHS");
          say(m, 4.5f);
          if (getenv("PVC_TALKLOG")) printf("lamps: up day %d\n", day);
        }
        if (village.shopMorning) {  // the tinker's workshop went up overnight
          village.shopMorning = false;
          applySeason(seasonOf(day), false);
          if (shop.who >= 0) {
            std::string m = std::string(crowd->name(shop.who)) + " HAS PUT UP A WORKSHOP BESIDE THEIR HOUSE";
            for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
            say(m, 4.5f);
          }
          if (getenv("PVC_TALKLOG")) printf("workshop: opened day %d\n", day);
        }
        if (village.millMorning) {  // the mill overnight: a stage stood, or the miller's loaf
          static const char *kStood[kMillStages] = {"THE MILL'S FOOTINGS ARE SET IN THE LAKE", "THE MILL'S WHEEL IS UP ON ITS AXLE",
                                                    "THE MILL IS FINISHED - ITS WHEEL TURNS, AND THE VILLAGE HAS FLOUR"};
          if (village.millMorning & 1) say(kStood[std::clamp(village.millStage - 1, 0, kMillStages - 1)], 4.5f);
          else if (village.millMorning & 2) say("THE MILLER LEFT A FRESH LOAF AT YOUR DOOR", 3.5f);
          if (getenv("PVC_TALKLOG")) printf("mill: morning %d, stage %d\n", village.millMorning, village.millStage);
          village.millMorning = 0;
        }
        if (village.plotMorning) {  // the new house overnight: a stage went up
          static const char *kUp[kPlotStages] = {"THE NEW HOUSE'S FOOTINGS ARE LAID", "THE NEW HOUSE'S WALLS ARE UP",
                                                 "THE NEW HOUSE HAS ITS ROOF - IT'S FINISHED"};
          say(kUp[std::clamp(village.plotStage - 1, 0, kPlotStages - 1)], 4.5f);
          if (getenv("PVC_TALKLOG")) printf("plot: morning, stage %d\n", village.plotStage);
          village.plotMorning = false;
        }
        if (crowd && plotIdx >= 0 && village.plotDone() && village.plotFor < 0 && day > village.plotDay &&
            crowd->count() + 2 + village.babiesOut() + int(village.expecting.size()) <= kMaxVillagers) {  // the morning after: newcomers move in
          const int k0 = int(village.newcomers.size());
          if (bringNewcomers(plotIdx, talkHash(uint32_t(day) * 0x9E3779B1u + uint32_t(plotIdx) * 31u + 17u), true)) village.plotFor = k0;
        }
        for (const int k : village.takeBirths()) {  // babies born overnight: a house, and word of it
          Child &c = village.children[size_t(k)];
          c.house = c.pb == kYou ? homeIdx : c.pa >= 0 && size_t(c.pa) < npcHouse0.size() ? npcHouse0[size_t(c.pa)] : -1;
          kidGrown.resize(village.children.size());
          kidGrown[size_t(k)] = kidLookOf(c);
          if (c.firsts & kFirstClone) {  // grown in the lab: yours to name
            const int ck = village.cloneOf(c.seed);
            say(caps(std::string("YOUR CLONE IS BORN - THE IMAGE OF ") + (ck >= 0 && village.clones[size_t(ck)].of < crowd->count() ? crowd->name(village.clones[size_t(ck)].of) : "THEM")), 5.f);
            nameKid(k);
          } else if (c.firsts & kFirstAdopted) {  // come over the water to you: already named, and walking
            say(caps(std::string(c.woman ? "MEET YOUR NEW DAUGHTER, " : "MEET YOUR NEW SON, ") + c.name + " - " + std::to_string(int(childAgeAt(c, day, hour) + 0.01f)) + " - HOME AT LAST"), 5.f);
            syncKids(false);
          } else if (c.pb == kYou) {  // yours: name them
            say("YOUR BABY IS HERE!", 4.f);
            nameKid(k);
          } else if (c.pa >= 0 && c.pb >= 0 && (village.mem[size_t(c.pa)].talks || village.mem[size_t(c.pb)].talks)) {
            std::string m = std::string(crowd->name(c.pa)) + " AND " + crowd->name(c.pb) + " HAVE A BABY: " + c.name;
            for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
            say(m, 4.f);
          }
          if (getenv("PVC_LOVELOG")) printf("born: %s to %s and %s\n", c.name.c_str(), c.pa >= 0 ? crowd->name(c.pa) : "-", c.pb >= 0 ? crowd->name(c.pb) : "you");
        }
        for (const CloneMade &cm : village.takeAdultClones()) {  // a grown clone wakes in the tank: a newcomer who lives with you
          if (!crowd || cm.of < 0 || cm.of >= crowd->count() || homeIdx < 0) continue;
          Newcomer nc; nc.seed = cm.seed; nc.woman = crowd->look(cm.of).sex > 0.5f; nc.day = day; nc.house = homeIdx;
          nc.group = std::max(0, houseGroup(homeIdx)); nc.age = std::clamp(ageAtDay(cm.of, day), 20.f, 60.f);
          nc.surname = size_t(cm.of) < families.family.size() && size_t(families.family[size_t(cm.of)]) < families.surname.size() ? families.surname[size_t(families.family[size_t(cm.of)])] : "Lumen";
          for (uint32_t t = 0; t < 24u && nc.name.empty(); ++t) {
            const std::string nm = t < 12u ? kNewNames[nc.woman][(cm.seed + t) % 12u] : kBabyNames[nc.woman][(cm.seed + t) % 10u];
            bool free = true;
            for (int i = 0; i < crowd->count(); ++i) if (nm == crowd->name(i)) free = false;
            for (const Newcomer &o : village.newcomers) if (o.name == nm) free = false;
            if (free) nc.name = nm;
          }
          if (nc.name.empty()) continue;
          village.newcomers.push_back(nc);
          syncKids(false);
          say(caps(std::string("YOUR CLONE OF ") + crowd->name(cm.of) + " HAS WOKEN IN THE LAB - MEET " + nc.name), 5.f);
          if (getenv("PVC_TALKLOG")) printf("clone: %s, a grown clone of %s, villager %d\n", nc.name.c_str(), crowd->name(cm.of), village.newcomers.back().npc);
        }
        for (const std::string &fn : village.famNews) { say(fn, 4.5f); if (getenv("PVC_TALKLOG")) printf("family: %s\n", fn.c_str()); }
        village.famNews.clear();
        if (getenv("PVC_TALKLOG") && village.scrapeDay == day && village.scrapeBy >= 0 && crowd && village.scrapeBy < crowd->count()) { static int told = -1; if (told != day) { told = day; printf("family: %s's window broken today (villager %d, %.0f m away)\n", crowd->name(village.scrapeBy), village.scrapeBy, len(crowd->body(village.scrapeBy).pos - gameHost->pos)); } }
        std::string m = village.update(vc, near);
        if (!m.empty()) say(m, 4.f);
        if (crowd && seasonOf(day) != workSeason) applySeason(seasonOf(day), true);  // the season turned: its work
        else if (crowd && bridge.on && village.projReady() != bridgeReady) applySeason(workSeason, false);  // the bridge's builders start or stop
        if (crowd) {  // the work to see: what the spells of work just finished change
          static std::vector<std::pair<int, V3>> done;
          crowd->takeWorkDone(done);
          const float now = float(day) + hour / 24.f;
          for (auto &[who, at] : done) {
            const WorkThing *bed = nullptr;  // a farmer's: the bed beside that spot (1.15 m; the next is 1.74 m)
            for (const WorkThing &w : workThings)
              if (w.shape == 17 && w.who == who && std::hypot(w.p.x - at.x, w.p.z - at.z) < 1.4f) bed = &w;
            for (WorkThing &w : workThings) {
              const char *what = nullptr;
              if (&w == bed && now - w.sown >= kGrowDays) {
                w.sown = now; what = "harvested and sowed a bed";  // ripe: in, and sown again
              } else if (w.shape == 18 && std::hypot(w.p.x - at.x, w.p.z - at.z) > 150.f) {  // (another village's woodpile)
              } else if (w.shape == 18 && village.job(who) == kJobWoodcutter) {  // (stocking up in autumn)
                w.amt = std::min(w.amt + (seasonOf(day) == kAutumn ? 4.f : 3.f), kPileMax); what = "stacked logs";
              } else if (w.shape == 18 && village.job(who) == kJobFarmer && seasonOf(day) == kWinter) {
                w.amt = std::min(w.amt + 2.f, kPileMax); what = "split logs for the pile";
              } else if (w.shape == 19 && w.who == who) {
                w.amt = std::min(w.amt + 1.f, kRackMax); what = "hung up a fish";
              }
              if (what && getenv("PVC_NPCLOG")) printf("work: %s %s (%.0f)\n", crowd->name(who), what, w.amt);
            }
            if (village.job(who) == kJobKeeper && seasonOf(day) >= kAutumn)  // a heap ahead of that spot grows
              for (WorkThing &p : piles)
                if (p.who == who && std::hypot(p.p.x - at.x, p.p.z - at.z) < 1.6f) {
                  p.amt = std::min(p.amt + 0.25f, 1.f);
                  if (getenv("PVC_NPCLOG")) printf("work: %s swept up a heap (%.2f)\n", crowd->name(who), p.amt);
                }
          }
          {  // the garden: each day that ends, watered beds grow (rain waters them); out of season, unripe ones wither
            static int gDay = day; static bool gRain = false;
            gRain = gRain || rain > 0.5f;
            int withered = 0;
            for (; gDay < day; ++gDay, gRain = false) withered += village.gardenDayEnd(gDay, gRain);
            if (withered && village.homeOwned()) say("THE SEASON HAS TURNED - YOUR GARDEN'S UNRIPE CROPS HAVE WITHERED", 4.f);
          }
          if (day != workDay) {  // a new day: the night's fire burned logs, yesterday's catch is gone
            for (WorkThing &w : workThings)
              if (w.shape == 18) w.amt = std::max(w.amt - (seasonOf(day) == kWinter ? 9.f : 6.f), 0.f);  // (cold nights: more)
              else if (w.shape == 19) w.amt = 0.f;
              else if (w.shape == 17 && seasonOf(day) == kWinter) w.sown = float(day);  // fallow: sown again as spring comes
            workDay = day;
            if (village.moonFriend() && crowd) {  // the moon spirit's friend: a dream of what someone you know would love (one you didn't know yet)
              const VillageCtx vc = villageCtx();
              std::vector<int> who;
              for (int i = 0; i < crowd->count() && size_t(i) < village.mem.size(); ++i)
                if (village.mem[size_t(i)].talks > 0 && !village.mem[size_t(i)].likeKnown && !village.passed(i) && village.spiritAt(i) < 0 && !village.young(vc, i)) who.push_back(i);
              if (!who.empty()) {
                const int i = who[pcg(uint32_t(day) * 2654435761u) % who.size()];
                village.mem[size_t(i)].likeKnown = 1;
                std::string m = std::string("YOU DREAMED OF ") + crowd->name(i) + ": THEY'D LOVE A " + kErrandItems[Village::likes(vc, i)][0];
                for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
                say(m, 5.f);
                if (getenv("PVC_TALKLOG")) printf("moon dream: %s\n", m.c_str());
              }
            }
          }
        }
        uploadItems(gameHost->pos, &cam);
        static std::vector<int> reach;
        forage.nearest(gameHost->pos.x, gameHost->pos.z, kPickReach, day, 4, reach);
        for (int sp : reach) {  // walk over a plant: picked (in view or not)
          const ForageSpot &f = forage.spots[size_t(sp)];
          if (f.kind == kItemFirewood || isMined(f.kind)) continue;  // (deadwood: split with the axe; outcrops: dug with the pick; E)
          const float dx = gameHost->pos.x - f.x, dz = gameHost->pos.z - f.z;
          if (dx * dx + dz * dz > kPickReach * kPickReach || std::fabs(gameHost->pos.y - f.y) > 2.f) continue;
          static int fullSpot = -1;
          std::string m;
          if (village.bag[size_t(f.kind)] >= village.bagMax()) {
            if (fullSpot != sp) m = std::string("NO ROOM FOR MORE ") + kErrandItems[f.kind][1];
            fullSpot = sp;
          } else {
            const bool two = (village.wildDay == day || ((village.gear & kGearGloves) && ++pickN % 3 == 0) || village.tradeBonus(kJobKeeper)) && village.bag[size_t(f.kind)] + 2 <= village.bagMax();  // (the wildwood draught; gloves: every third pick; a keeper's skill)
            forage.picked[size_t(sp)] = day; village.bag[size_t(f.kind)] += two ? 2 : 1; village.life.gathered |= 1 << f.kind;
            if (f.kind == kItemFlowers) village.doneInterest(kIntFlowers);
            m = std::string(two ? "PICKED TWO - " : "PICKED A ") + (two ? kErrandItems[f.kind][1] : kErrandItems[f.kind][0]);
          }
          for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
          if (!m.empty()) say(m, 2.5f);
        }
      }
      toastT -= dt;
      // animate + pose the character, upload in order with this frame's rendering
      const GameState &g = *gameHost;
      float hs = std::sqrt(g.vel.x * g.vel.x + g.vel.z * g.vel.z);
      charAnim.lantern = lampsNow > 0.35f && !customizing && fishState == kFishOff && fishStrike <= 0.f;  // (both hands on the rod)
      charAnim.work = (fishState != kFishOff || fishStrike > 0.f) && !customizing ? kWorkFish : kWorkNone;
      if (useT > 0.f && charAnim.work == kWorkNone && !customizing && hs < 0.3f) charAnim.work = kWorkHammer;  // (hammering away: I)
      useT = std::fmax(useT - dt, 0.f);
      charAnim.rodOwn = true;
      const bool atWork = (lendWho >= 0 || chopSpot >= 0) && !customizing;  // lending a hand, or splitting deadwood
      lendAmt = atWork ? std::fmin(lendAmt + dt * 2.f, 1.f) : std::fmax(lendAmt - dt * 2.f, 0.f);
      if (animPaused && atWork) lendAmt = 1.f;
      if (atWork) { charAnim.work = chopSpot == kSiteSpot ? kWorkChop : chopSpot >= 0 ? (isMined(forage.spots[size_t(chopSpot)].kind) ? kWorkPick : kWorkSplit) : lendPose; charAnim.rodOwn = false; charAnim.lantern = false; }
      charAnim.rod = fishState == kFishBite ? -std::fabs(std::sin(fishT * 13.f)) : fishState == kFishCast ? 1.f - 2.f * std::fmin(fishT / kCastTime, 1.f) : 1.5f * fishStrike;
      charAnim.sit = sitPiece >= 0 && !customizing; charAnim.seatH = 0.49f;
      if (together.act == kSocPicnic && !customizing && crowd) {  // a picnic: sitting on the blanket where you stand, facing them
        V3 d = together.spot - g.pos; d.y = 0.f;
        charAnim.sit = true; charAnim.seatH = 0.02f; sitAt = g.pos; sitYaw = std::atan2(d.x, d.z);
      }
      if (together.act == kSocGame && !customizing && crowd) {  // a board game: sitting across the rug from them
        V3 d = together.spot - g.pos; d.y = 0.f;
        charAnim.sit = true; charAnim.seatH = 0.02f; sitAt = g.pos; sitYaw = std::atan2(d.x, d.z);
      }
      if (together.act == kSocStories && !customizing && crowd) {  // stories: sitting side by side, facing the fire
        V3 d = together.face - g.pos; d.y = 0.f;
        charAnim.sit = true; charAnim.seatH = 0.02f; sitAt = g.pos; sitYaw = std::atan2(d.x, d.z);
      }
      if (together.act == kSocCuddle && !customizing && crowd) {  // a cuddle: sitting side by side, facing the same way
        V3 d = together.face - g.pos; d.y = 0.f;
        charAnim.sit = true; charAnim.seatH = 0.02f; sitAt = g.pos; sitYaw = std::atan2(d.x, d.z);
      }
      if (animPaused) charAnim.sitAmt = charAnim.sit ? 1.f : 0.f;  // (paused test views: seated at once)
      playerReactT = std::fmax(playerReactT - dt, 0.f);
      charAnim.expr = playerReactT > 0.f ? playerExpr : kExprNeutral;
      charAnim.gesture = playerReactT > 0.f && !customizing ? playerGest : kGestNone;
      if (exprTest[0] >= 0) { charAnim.expr = int(exprTest[0]); charAnim.gesture = int(exprTest[1]); }
      charAnim.look = customizing;  // (the character screen: you look out at yourself)
      if (customizing) {
        const float cy = std::cos(charAnim.yaw), sy = std::sin(charAnim.yaw);
        const V3 d = cam.pos - (g.pos + V3{0.f, 0.93f * charParams.height, 0.f});
        const float lx = cy * d.x - sy * d.z, lz = sy * d.x + cy * d.z;
        charAnim.lookX = std::atan2(lx, lz); charAnim.lookY = std::atan2(d.y, std::hypot(lx, lz));
        if (std::fabs(charAnim.lookX) > 1.f) charAnim.look = false;
      }
      charAnim.carry = village.holdKid >= 0 && !customizing ? kCarryBaby : kCarryNone;  // (your baby in your arms)
      if (animPaused) { charAnim.carryKind = charAnim.carry; charAnim.carryAmt = charAnim.carry ? 1.f : 0.f; }
      if (static const char *pc = getenv("PVC_PLAYERCARRY"); pc) { charAnim.carry = charAnim.carryKind = atoi(pc); charAnim.carryAmt = 1.f; }  // (test views: a load in your arms)
      charAnim.update(dt, customizing ? 0.f : hs, hs > 1e-3f ? V3{g.vel.x / hs, 0, g.vel.z / hs} : V3{0, 0, 1},
                     g.onGround || fly || customizing);  // frozen physics: show the standing pose
      if (animPaused) { charAnim.snap(); if (exprTest[0] >= 0) charAnim.gestT = exprTest[2]; }  // (paused test views: the face and gesture at once)
      if (together.act == kSocCatch) charAnim.gestT = together.ready ? together.t : 1.5f;  // (a game of catch: in step with them)
      if (fishState != kFishOff) charAnim.yaw = fishYaw;  // facing the float
      if (customizing) {
        // studio framing: the character faces the camera, standing to the right of the panel
        charAnim.yaw = custCamYaw + 3.14159265f + previewSpin;
        float want = !modelBody && (customizerFaceTab(custTab) || (custTab == kTabShape && !charParams.shape[kSBody] && !charParams.wear[kWWings] && !charParams.wear[kWTail])) ? 1.f : 0.f;
        custZoom += (want - custZoom) * std::fmin(1.f, dt * 5.f);
        if (std::fabs(want - custZoom) < 0.002f) custZoom = want;
        float z = custZoom * custZoom * (3.f - 2.f * custZoom);
        float dist = (0.8f + 1.05f * charParams.height) * (1.f - z) + (0.34f + 0.12f * charParams.headSize) * z, pitch = -0.06f;
        V3 target = g.pos + V3{0, charParams.height * (0.52f * (1.f - z) + 0.93f * z), 0};
        V3 f{std::sin(custCamYaw) * std::cos(pitch), std::sin(pitch), std::cos(custCamYaw) * std::cos(pitch)};
        V3 rgt{std::cos(custCamYaw), 0, -std::sin(custCamYaw)};
        float panelRight = float(12 + 200 * uiUnit), freeX = 0.5f * (panelRight + W);
        float side = (2.f * freeX - W) / H / camFocal(cam) * dist;  // screen offset -> lateral camera offset
        cam.pos = target - f * dist - rgt * side;
        cam.yaw = custCamYaw; cam.pitch = pitch;
      }
      if (menuScenic && menu != kMenuNone) cam = {{-3.f, 8.5f, 6.f}, -48.f * 0.0174533f, -11.f * 0.0174533f};  // the title's view: the village green
      uint32_t slot = poseSlot++ & 7;
      // your clothes: in winter (snow lying, last frame's season) wrapped up over them; the customizer
      // shows them as they are (and saves those)
      static CharacterParams wearing;
      if (openWorld && game) applyWorn(charParams);
      const CharacterParams &shownLook = swapNpc >= 0 && !customizing ? swapTheirs : charParams;  // (the body swap spell: theirs)
      wearing = snowCover > 0.3f && !customizing && openWorld ? winterClothes(shownLook, 0u, true) : shownLook;
      youWear = swapNpc < 0 ? wearing : snowCover > 0.3f && !customizing && openWorld ? winterClothes(charParams, 0u, true) : charParams;
      if (const char *ca = getenv("PVC_CHARANIM")) {  // test: a pose held (key:value pairs: stride, phase, sit, seat, gest, gestt, work, workt, time)
        char key[16]; float val; const char *c = ca; int used = 0;
        while (sscanf(c, "%15[^:]:%f%n", key, &val, &used) == 2) {
          const std::string k = key;
          if (k == "stride") charAnim.amount = val; else if (k == "phase") charAnim.phase = val; else if (k == "time") charAnim.time = val;
          else if (k == "sit") { charAnim.sitAmt = val; charAnim.sit = val > 0.f; } else if (k == "seat") charAnim.seatH = val;
          else if (k == "gest") { charAnim.gesture = charAnim.gestKind = int(val); charAnim.gestAmt = 1.f; } else if (k == "gestt") charAnim.gestT = val;
          else if (k == "work") { charAnim.workKind = int(val); charAnim.workAmt = 1.f; } else if (k == "workt") charAnim.workT = val;
          else if (k == "lantern") { charAnim.lantern = val > 0.f; charAnim.lanternAmt = val; }
          c += used; if (*c == ',') ++c; else break;
        }
      }
      buildCharacter(wearing, charAnim, poseRing[slot]);
      static bool humanDrawn = false;  // (the MakeHuman body, last frame: the figure keeps only what's in hand)
      // a rigged glTF model as your body (gltfchar.hpp; loaded below): this frame's bones, posed now so what's in
      // the figure's hands can be moved to the model's
      static GltfChar *gch = nullptr; static std::string gchPath; static float gchH = 0.f;
      static std::vector<HBoneM> gchM; bool gchMNow = false;
      if (gch) {
        static const char *hold = getenv("PVC_CHARCLIP");  // test: a clip held (name:seconds)
        if (hold) {
          const std::string h = hold; const size_t c = h.find(':');
          const int ci = gch->findClip(h.substr(0, c));
          GltfPlay p = gch->play; p.cur = ci >= 0 ? ci : gch->clipOf[kGIdle]; p.prev = -1; p.fade = 1.f;
          std::vector<GTrs> L = gch->restLocal(); gch->sample(p.cur, c == std::string::npos ? 0.f : float(atof(h.c_str() + c + 1)), L);
          gchM = gch->mats(L, p.scale, p.off);
        } else gchM = gch->animate(animPaused ? 0.f : dt, customizing ? GltfMove{} : gltfMoveOf(charAnim));
        gchMNow = true;
      }
      int humanProps = 0;
      if (humanDrawn) {
        CharPose &cp = poseRing[slot]; int k = 0;
        for (int i = 0; i < cp.count; ++i) { const int pt = cp.prims[i].part & 0xff; if (pt >= kPartWood && pt <= kPartLeaf && !(cp.prims[i].part >> 16)) cp.prims[k++] = cp.prims[i]; }
        cp.count = k; humanProps = k > 0;
        V3 hd[2];
        if (gchMNow && gch->hands(gchM, hd)) propsToHands(cp, hd);
      }
      V3 drawAt = g.pos; float drawYaw = charAnim.yaw;
      if (charAnim.sitAmt > 0.f && !customizing) {  // sitting: slid onto the seat and turned to face out of the chair
        const float a = std::fmin(charAnim.sitAmt * 1.5f, 1.f);
        drawAt = g.pos + (V3{sitAt.x, g.pos.y, sitAt.z} - g.pos) * a;
        drawYaw = charAnim.yaw + std::remainder(sitYaw - charAnim.yaw, 6.2831853f) * a;
      }
      if (lendAmt > 0.f && !customizing) {  // lending a hand: beside the worker, facing the work
        const float a = lendAmt * lendAmt * (3.f - 2.f * lendAmt);
        drawAt = g.pos + (lendAt - g.pos) * a;
        drawYaw = charAnim.yaw + std::remainder(lendYaw - charAnim.yaw, 6.2831853f) * a;
        if (lendWho >= 0 || chopSpot >= 0) charAnim.yaw = drawYaw;  // (stays facing the work when you walk off)
      }
      {  // doing something with a villager: facing them; a hug or a pat on the shoulder: a step in close
        const bool with = playerReactT > 0.f && socialWho >= 0 && crowd && socialWho < crowd->count() && !customizing && charAnim.sitAmt <= 0.f;
        const bool close = with && (playerGest == kGestHug || playerGest == kGestPat || playerGest == kGestHighFive || playerGest == kGestKiss || playerGest == kGestSlow || playerGest == kGestShove);
        socialClose = animPaused ? (close ? 1.f : 0.f) : socialClose + ((close ? 1.f : 0.f) - socialClose) * std::fmin(1.f, dt * 4.f);
        if (with || socialClose > 0.001f) {
          const V3 np = crowd->body(std::max(socialWho, 0)).pos;
          V3 d = drawAt - np; d.y = 0.f;
          if (len(d) > 1e-3f) {
            d = norm(d);
            const float want = playerGest == kGestHug ? 0.42f : playerGest == kGestKiss || playerGest == kGestSlow ? 0.4f : playerGest == kGestHighFive ? 0.78f : 0.6f, a = socialClose * socialClose * (3.f - 2.f * socialClose);
            const V3 to = np + d * want;
            drawAt = drawAt + (V3{to.x, drawAt.y, to.z} - drawAt) * a;
            if (with && (together.act == kSocSing || together.act == kSocCuddle || together.act == kSocStories || together.act == kSocCook)) { const V3 f = together.face - drawAt; drawYaw = std::atan2(f.x, f.z); charAnim.yaw = drawYaw; }  // (singing: side by side)
            else if (with) { drawYaw = std::atan2(-d.x, -d.z); charAnim.yaw = drawYaw; }
          }
        }
      }
      charRing[slot] = charBaker.bake(poseRing[slot], wearing, drawYaw, drawAt, thirdPerson || customizing);
      for (int k = 0; k < 2; ++k) {  // your palms in the world (a ball thrown to you)
        const V3 h = poseRing[slot].hand[k]; const CharacterSDF &ch = charRing[slot];
        handW[k] = ch.pos + V3{ch.cosY * h.x + ch.sinY * h.z, h.y, -ch.sinY * h.x + ch.cosY * h.z};
      }
      if (handLight >= 0) {  // the lantern's light: at its flame, in the world (character space turned by the facing)
        PointLight L = world.state.lights[handLight];
        const CharPose &cp = poseRing[slot]; const CharacterSDF &ch = charRing[slot];
        const V3 lq = cp.lantern;
        L.pos = ch.pos + V3{ch.cosY * lq.x + ch.sinY * lq.z, lq.y, -ch.sinY * lq.x + ch.cosY * lq.z};
        L.postY = L.pos.y;
        const float fl = 0.92f + 0.05f * std::sin(tAnim * 13.f) + 0.03f * std::sin(tAnim * 29.f + 1.f);  // a candle: a gentle flicker
        L.emit = cp.lanternLit ? V3{1.f, 0.66f, 0.3f} * (60.f * 1.25f * fl) : V3{0, 0, 0};
        if (std::memcmp(&L, &world.state.lights[handLight], sizeof L) != 0) {
          world.state.lights[handLight] = L;
          q.memcpy(gWorld, stage(&L, sizeof L), sizeof L, offsetof(WorldState, lights) + sizeof(PointLight) * size_t(handLight));
        }
      }
      {  // last frame's transform, for motion vectors (a jump of over 2 m is a teleport: no motion)
        static V3 lastPos = g.pos; static float lastCos = charRing[slot].cosY, lastSin = charRing[slot].sinY;
        CharacterSDF &c = charRing[slot];
        if (len(lastPos - c.pos) < 2.f) { c.prevPos = lastPos; c.prevCosY = lastCos; c.prevSinY = lastSin; }
        lastPos = c.pos; lastCos = c.cosY; lastSin = c.sinY;
      }
      q.memcpy(gWorld, stage(&charRing[slot], sizeof(CharacterSDF)), sizeof(CharacterSDF), offsetof(WorldState, character));
      {  // the wavefront path tracer draws the player in its character passes, not scene() (charMarch)
        static int pass = -1;
        int want = (pathTrace && wavefront && wf && !getenv("PVC_PLAYER_SCENE")) ? 1 : 0;
        if (want != pass) { pass = want; q.memcpy(gWorld, stage(&pass, sizeof pass), sizeof pass, offsetof(WorldState, playerPass)); }
        if (wf) wf->player = pass && charRing[slot].visible;
      }
      {  // the MakeHuman body (human.hpp): PVC_HUMAN=1 draws the player with it (and the nearest villagers: below, after their bake)
        static CharacterParams hLast; static bool hHave = false;
        hsys.init(q, wf != nullptr);
        const CharacterParams &hLook = swapNpc >= 0 && !customizing ? swapTheirs : charParams;  // (the body swap spell: theirs)
        // a rigged glTF model as your body (gltfchar.hpp): PVC_CHAR, else the setting; each loaded once (kept, its
        // materials in the shared set), sized to your height
        if (hsys.on() && frames % 60 == 0) {  // a model's file changed (saved again from Blender): loaded again
          for (const std::string &p : hsys.reloadChanged(q)) {
            if (p == gchPath) { gch = nullptr; gchPath.clear(); }
            say("Loaded " + characterName(p) + " again (its file changed).");
          }
        }
        if (!hsys.loadError.empty()) { say("Couldn't load " + hsys.loadError + "."); hsys.loadError.clear(); }
        {
          const std::string want = hsys.on() && !(swapNpc >= 0 && !customizing) ? (getenv("PVC_CHAR") ? getenv("PVC_CHAR") : settings.character) : std::string();
          static V3 gchTint[CharacterParams::kTints];
          const bool tintNew = memcmp(gchTint, charParams.modelTint, sizeof gchTint) != 0;
          if (gch && want == gchPath && tintNew && std::fabs(charParams.height - gchH) <= 1e-4f) {  // recoloured on the character screen
            memcpy(gchTint, charParams.modelTint, sizeof gchTint);
            hsys.finishJob(); q.wait();
            hsys.playerView = hsys.player->upload(gltfPainted(*gch, hsys.assets->mats.set, gchTint, CharacterParams::kTints), hsys.assets->mats.set, *hsys.shared);
            hsys.refreshMaterials();
          }
          if (want != gchPath || (gch && std::fabs(charParams.height - gchH) > 1e-4f)) {
            gchPath = want; gchH = charParams.height; gch = nullptr; hHave = false;  // (MakeHuman again: rebuilt)
            memcpy(gchTint, charParams.modelTint, sizeof gchTint);
            if (!want.empty()) {
              hsys.finishJob();  // (a villager's build shares the materials)
              const auto t0 = std::chrono::steady_clock::now();
              const bool had = hsys.models.count(want) > 0;
              GltfChar *gm = hsys.model(want, charParams.height);
              if (gm && had) gm->fit(charParams.height);  // (loaded before: sized to you again)
              if (gm) {
                gch = gm;
                q.wait();
                hsys.playerView = hsys.player->upload(gltfPainted(*gch, hsys.assets->mats.set, gchTint, CharacterParams::kTints), hsys.assets->mats.set, *hsys.shared);
                hsys.refreshMaterials();
                if (getenv("PVC_PROFILE")) printf("Character %s: your body, ready in %.0f ms\n", want.c_str(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
              }
            }
          }
        }
        modelBody = gch != nullptr;
        if (gch) {  // posed from its own clips by how you move (skinned on the GPU, the BVH refitted)
          humanDrawn = true;
          hsys.playerView.props = humanProps; hsys.playerView.who = 0;
          if (!gchMNow) gchM = gch->animate(0.f, GltfMove{});  // (just loaded: standing)
          hsys.player->keepPrev();
          hsys.player->pose(gchM, humanUnitWeights(poseRing[slot].rig));  // (its shape keys, if any, by the face's expression)
        } else if (hsys.on() && (!hHave || memcmp(&hLast, &hLook, sizeof hLook))) {
          memcpy(&hLast, &hLook, sizeof hLook); hHave = true;
          hsys.finishJob();  // (a villager's build shares the materials)
          const auto t0 = std::chrono::steady_clock::now();
          const HumanMesh hm = hsys.assets->build(humanLookOf(hLook), hsys.playerBody);
          if (const char *dp = getenv("PVC_HUMAN_DUMP")) {  // test aid: the triangles as text (x y z of 3 corners, u v of 3, material)
            if (FILE *f = fopen(dp, "w")) {
              for (const Tri &t : hm.tris) fprintf(f, "%g %g %g %g %g %g %g %g %g %g %g %g %g %g %g %d\n", t.v0.x, t.v0.y, t.v0.z, t.v1.x, t.v1.y, t.v1.z,
                                                   t.v2.x, t.v2.y, t.v2.z, t.uv[0], t.uv[1], t.uv[2], t.uv[3], t.uv[4], t.uv[5], t.mat);
              fclose(f);
            }
          }
          q.wait();
          hsys.playerView = hsys.player->upload(hm, hsys.assets->mats.set, *hsys.shared);
          hsys.refreshMaterials();
          hsys.playerRig0 = HumanSys::standingRig(charParams);
          if (getenv("PVC_PROFILE"))
            printf("MakeHuman body: %zu triangles, %zu textures (%.0f MB), built in %.1f ms\n", hm.tris.size(), hsys.assets->mats.set.texs.size(),
                   hsys.assets->mats.set.texels.size() * 4e-6, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        }
        if (!gch) {
        humanDrawn = hsys.on() && hHave;
        hsys.playerView.props = humanProps; hsys.playerView.who = 0;
        }
        if (!gch && humanDrawn && !getenv("PVC_HUMAN_STILL")) {  // posed as the figure is, every frame (skinned on the GPU, the BVH refitted)
          const auto t0 = std::chrono::steady_clock::now();
          hsys.player->keepPrev();
          hsys.player->pose(hsys.assets->poseMats(hsys.playerBody, poseRing[slot].rig, hsys.playerRig0), humanUnitWeights(poseRing[slot].rig));
          if (getenv("PVC_PROFILE")) {
            static double hs = 0; static int hn = 0;
            hs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (++hn % 120 == 0) { printf("  MakeHuman pose (host) %.2f ms\n", hs / 120); hs = 0; }
          }
        }
      }
      if (getenv("PVC_PROFILE")) {  // the player's bake runs outside the timed render window: timed from 4 frames back (no wait)
        static sycl::event ring[4]; static bool full[4] = {}; static double bsum = 0; static long vsum = 0; static int bn = 0;
        int r = bn & 3;
        if (full[r]) bsum += (ring[r].get_profiling_info<info::event_profiling::command_end>() - ring[r].get_profiling_info<info::event_profiling::command_start>()) * 1e-6;
        ring[r] = charBaker.lastEvent(); full[r] = true;
        vsum += charBaker.lastVoxels();
        if (++bn % 120 == 0) { printf("  player bake %.2f ms, %.2f M voxels\n", bsum / 120, vsum / 120e6); bsum = 0; vsum = 0; }
      }
      if (getenv("PVC_AUTOWALK") && (frames % 30) == 0)
        printf("player %.2f %.2f %.2f ground %d orbs %d\n", gameHost->pos.x, gameHost->pos.y, gameHost->pos.z, gameHost->onGround, gameHost->collected);
    } else {
    if (keys['w']) cam.pos = cam.pos + fwd * sp;
    if (keys['s']) cam.pos = cam.pos - fwd * sp;
    if (keys['d']) cam.pos = cam.pos + right * sp;
    if (keys['a']) cam.pos = cam.pos - right * sp;
    if (keys[' ']) cam.pos.y += sp;
    if (keys['c']) cam.pos.y -= sp;
    }

    if (!creatures.all.empty()) {  // the animals: they watch you (the camera, without the game), and run if you come close
      const V3 me = game ? gameHost->pos : cam.pos;
      static V3 last = me;
      const float mdt = animPaused ? 0.f : dt;
      const float sp = mdt > 0.f ? std::hypot(me.x - last.x, me.z - last.z) / mdt : 0.f;
      last = me;
      if (game && village.forestFriend() && sp <= 7.f) creatures.calm = std::max(creatures.calm, 0.2f);  // (the forest's friend, walking: nothing runs)
      creatures.safe = !game || fly || swimming || !openWorld || village.noWolves;  // (and this save's setting: no wolf attacks)  // (wolves: not in the air or the water; never in the village: kWolfFromHouses)
      static const bool wolfTest = getenv("PVC_WOLVES") != nullptr;  // test: the player out by a pack of wolves (with PVC_TIME at night)
      static bool wolfWarped = false;
      if (wolfTest && game && !wolfWarped && terrain) {
        wolfWarped = true;
        for (const Creature &c : creatures.all)
          if (c.kind == kWolf) {
            for (int k = 0; k < 16 && !warp; ++k) {
              const float a = cam.yaw + 3.1415927f + 0.3927f * float((k + 1) / 2) * (k % 2 ? 1.f : -1.f);  // (behind the pack from where you look: they're ahead)
              const float x = c.x + 22.f * std::sin(a), z = c.z + 22.f * std::cos(a);
              if (creatureWorld.walkable(x, z, 0.5f)) { warp = true; warpTo = V3{x, terrain->heightAt(x, z) + 0.05f, z}; printf("wolves: warp to %.1f %.1f by the pack at %.1f %.1f\n", x, z, c.x, c.z); }
            }
            break;
          }
      }
      const int bites0 = creatures.bites, stalk0 = creatures.stalking(me.x, me.z);
      creatures.bold = village.boldWolves && seasonOf(day) == kWinter;  // (the challenge option: bolder in winter)
      creatures.update(mdt, me.x, me.z, sp > 7.f, hour, creatureWorld);
      if (wolfTest) { static int f = 0; if (++f % 30 == 0) { float nd = 1e30f; int st = -1; for (const Creature &c : creatures.all) if (c.kind == kWolf && std::hypot(c.x - me.x, c.z - me.z) < nd) { nd = std::hypot(c.x - me.x, c.z - me.z); st = c.state * 10 + c.out; }
        printf("wolves: f %d nearest %.1f m (state %d out %d) stalking %d safe %d house %.0f bold %d day %d hour %.1f\n", f, nd, st / 10, st % 10, creatures.stalking(me.x, me.z), int(creatures.safe), creatureWorld.houseDist(me.x, me.z), int(creatures.bold), day, hour); } }
      if (game && stalk0 == 0 && creatures.stalking(me.x, me.z) > 0)
        say(carryUse(charParams) == kUseMelee ? "WOLVES! PRESS I TO DRIVE THEM OFF" : "WOLVES! A BLADE WOULD DRIVE THEM OFF - OR MAKE FOR THE VILLAGE", 4.f);
      if (game && toastT <= 0.f && creatures.stalking(me.x, me.z) > 0) say("WOLVES ARE CIRCLING YOU", 0.3f);  // (until they're gone)
      if (game && creatures.bites > bites0) {  // a wolf got to you: it snatches food from your bag (meat first), and the pack slinks off
        int took = -1;
        for (int it : {int(kItemMeat), int(kItemFish)}) if (took < 0 && village.bag[size_t(it)] > 0) took = it;
        for (int r = 0; r < kDishCount && took < 0; ++r) if (village.bag[size_t(dishItem(r))] > 0) took = dishItem(r);
        if (took >= 0) { --village.bag[size_t(took)]; ++village.snatched; }
        std::string m = took >= 0 ? std::string("A WOLF SNATCHES THE ") + kErrandItems[took][1] + " FROM YOUR BAG AND RUNS" : "A WOLF KNOCKS YOU BACK, FINDS NO FOOD, AND RUNS";
        for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
        say(m, 4.f);
        playerExpr = kExprSurprised; playerReactT = 2.f;
        printf("wolves: a bite, took %s\n", took >= 0 ? kErrandItems[took][0] : "nothing");
      }
    }
    if (game) {  // the spirits: out at night in their places, drifting; the forest's and the lake's leave for the night if you run at them while they're shy
      const V3 me = gameHost->pos;
      static int frames = 0; ++frames;
      static V3 last = me;
      float sp = dt > 0.f ? std::hypot(me.x - last.x, me.z - last.z) / dt : 0.f;  // (how fast you're going: not while settling after a load, nor a jump of a load or a set-down)
      if (sp > 30.f || frames <= 30) sp = 0.f;
      last = me;
      const int night = nightOf(day, hour);
      spiritHome[kSpiritHearth] = homeIdx >= 0 ? furn[kFurnStove].p + homeOut * 0.34f + V3{0.f, 0.42f, 0.f} : V3{};  // (at the stove's door)
      spiritOk[kSpiritHearth] = homeIdx >= 0 && village.homeOwned();
      if (frames == 2 && spiritOk[kSpiritHearth] && getenv("PVC_TALKLOG")) printf("hearth spirit: in the stove at %.2f %.2f %.2f\n", spiritHome[kSpiritHearth].x, spiritHome[kSpiritHearth].y, spiritHome[kSpiritHearth].z);
      spiritOut = nearSpirit = false; spiritK = -1;
      float bestD = 1e9f;
      for (int k = 0; k < kSpirits; ++k) {  // (the nearest one out: only one can be close at a time)
        if (!spiritOk[k] || !village.magicAwake() || !spiritHour(hour) || spiritGone[k] == night) continue;
        if ((k == kSpiritWind && weather < 2) || (k == kSpiritMoon && (weather > 1 || rain > 0.f))) continue;  // (the wind on blowy nights, the moon on clear ones)
        const float d = std::hypot(me.x - spiritHome[k].x, me.z - spiritHome[k].z);
        if (d < (k == kSpiritHearth ? 6.f : 45.f) && d < bestD) { bestD = d; spiritK = k; }  // (only those with the magic see them, and close: they keep to their places)
      }
      if (spiritK >= 0) {
        const int k = spiritK;
        const V3 h = spiritHome[k];
        const float t = tAnim * 0.35f;
        if (k == kSpiritHearth) spiritPos = h + V3{0.f, 0.03f * std::sin(tAnim * 3.1f), 0.f};  // (in the stove: a flicker)
        else {
          const float r = k == kSpiritLake ? 1.2f : 1.6f, up = k == kSpiritLake ? 0.9f : 1.25f;
          spiritPos = h + V3{r * std::sin(t), up, r * std::sin(t * 1.7f + 1.f)};
          const float ex = spiritPos.x - me.x, ez = spiritPos.z - me.z, el = std::hypot(ex, ez);  // (shy: it keeps a couple of metres from you)
          if (el < 2.2f) { const float f = el > 1e-3f ? 2.2f / el : 1.f; spiritPos.x = me.x + (el > 1e-3f ? ex * f : 2.2f); spiritPos.z = me.z + (el > 1e-3f ? ez * f : 0.f); }
          if (terrain) spiritPos.y = std::max(terrain->heightAt(spiritPos.x, spiritPos.z), k == kSpiritLake ? terrain->waterLevel() : -1e9f) + up + 0.18f * std::sin(tAnim * 1.1f);  // (over the ground or the water where it is)
        }
        spiritOut = true;
        if (k != kSpiritHearth && village.spiritTrust[k] < 2 && (shiftDown || autoRun) && sp > 4.f && bestD < 15.f) {  // (running: Shift, and going)
          spiritGone[k] = night; spiritOut = false; spiritK = -1; if (getenv("PVC_TALKLOG")) printf("spirit %d fled: speed %.1f at %.1f m, frame %d, you %.1f %.1f %.1f\n", k, sp, bestD, frames, me.x, me.y, me.z);
          say(k == kSpiritLake ? "THE SHIMMER SINKS INTO THE WATER - YOU CAME ON TOO FAST. TRY AGAIN TOMORROW NIGHT, SOFTLY"
              : k == kSpiritWind ? "THE LIGHT WHIRLS AWAY ON THE WIND, LAUGHING - TOO FAST! TRY AGAIN ANOTHER BLOWY NIGHT"
              : k == kSpiritMountain ? "THE LIGHT ON THE SUMMIT GOES OUT - IT DOESN'T CARE FOR HASTE. TRY AGAIN TOMORROW NIGHT"
                                     : "THE LIGHT WINKS OUT - YOU CAME ON TOO FAST. TRY AGAIN TOMORROW NIGHT, SOFTLY", 4.f);
        } else
          nearSpirit = std::hypot(me.x - spiritPos.x, me.z - spiritPos.z) < (k == kSpiritLake ? 5.f : k == kSpiritHearth ? 2.4f : 3.2f);
      }
      spiritShown = false;
      if (crowd) {  // the spirits as people (villagers at the end of the list from the day your magic woke): once one
                    // trusts you it shows itself at its place, its light at its breast; you talk to it as to anyone
        if (village.magicAwake() && village.spiritJoin < 0) { village.spiritJoin = day; syncKids(false); }
        if (village.magicAwake() && village.spiritJoin2 < 0) { village.spiritJoin2 = day; syncKids(false); }  // (the later three: now, after everyone already here)
        for (int k = 0; k < kSpirits; ++k) {
          const int i = village.spiritNpc[k];
          if (i < 0 || i >= crowd->count()) continue;
          const bool show = k == spiritK && spiritOut && village.spiritTrust[k] >= 1;
          V3 at = spiritHome[k];
          if (k == kSpiritHearth && homeIdx >= 0) {  // (on the hearthstone, beside the stove: the stove still cooks; in its room)
            const HomeRoom &R = homeRooms[0];
            const float sx = dot(furn[kFurnStove].p - homeC, homeSide);
            const float off = sx + 1.5f < R.x + R.hw - 0.3f ? 1.5f : sx - 1.5f > R.x - R.hw + 0.3f ? -1.5f
                            : std::clamp(R.x + R.hw - 0.3f - sx, 0.f, 1.5f);
            at = furn[kFurnStove].p + homeOut * (off < 1.f ? 1.0f : 0.7f) + homeSide * off;
          }
          if (k == kSpiritLake && terrain) at.y = terrain->waterLevel() + 0.04f + 0.03f * std::sin(tAnim * 0.9f);  // (standing on the water)
          crowd->setSpirit(i, show, at, k == kSpiritLake ? 1.9f : k == kSpiritForest ? 1.f : 0.f);
          if (frames == 60 && getenv("PVC_TALKLOG")) printf("spirit %d (%s, villager %d): out %d shown %d at %.2f %.2f %.2f\n", k, crowd->name(i), i, k == spiritK && spiritOut, show, at.x, at.y, at.z);
          if (!show) continue;
          float fx = me.x - at.x, fz = me.z - at.z; const float fl = std::hypot(fx, fz);
          if (fl > 1e-3f) { fx /= fl; fz /= fl; }
          spiritPos = at + V3{fx * 0.3f, k == kSpiritHearth ? 1.3f : 2.35f, fz * 0.3f};  // (its light: over its head, a little toward you)
          spiritShown = true;
          nearSpirit = false;  // (E talks to it now)
        }
      }
    }
    if (petsOn && game) {  // your pets: your footsteps, a new day's mood, a step each; what happened, said
      const V3 me = gameHost->pos;
      const float pdt = (animPaused || customizing) ? 0.f : dt;
      petWorld.home = homeIdx >= 0 && village.homeOwned();
      pets.record(me.x, me.y, me.z, gameHost->onGround && !fly, petWorld);
      static double lastS = -1.0; static float still = 0.f;  // you're on the move while your trail grows (not pushing at a wall)
      const double sNow = pets.trail.empty() ? 0.0 : pets.trail.back().s;
      if (std::fabs(sNow - lastS) > 1e-4) { lastS = sNow; still = 0.f; } else still += pdt;
      const bool moving = still < 0.45f;
      if (day != petDay) { pets.newDay(day); petDay = day; }
      pets.update(pdt, me.x, me.y, me.z, cam.yaw, moving, hour, day, petWorld);
      for (const std::string &m : pets.said) say(m, 3.f);
      pets.said.clear();
      petLookNow = {pets.pets[0].coat, pets.pets[0].marks, pets.pets[1].coat, pets.pets[1].marks};
      static const bool petLog = getenv("PVC_PETLOG") != nullptr;  // test aid: where they are and what they're doing, twice a second
      if (petLog && frames % 30 == 0)
        for (const Pet &p : pets.pets)
          printf("pet %s mode %d at %.2f %.2f %.2f yaw %.2f speed %.2f post %d/%.2f act %d free %d cur %.1f trail %.1f | you %.2f %.2f %.2f (%.2f m) pose %.2f hop %.2f\n", p.word(), p.mode, p.x, p.y,
                 p.z, p.yaw, p.speed, p.post, p.postB, p.act, int(p.free), p.cur, pets.trail.empty() ? 0.0 : pets.trail.back().s, me.x, me.y, me.z, std::hypot(p.x - me.x, p.z - me.z), p.pose(), p.hop);
    }
    // NPCs: move on the GPU, then pose and bake the ones worth drawing
    static const bool matSort = getenv("PVC_MATSORT") && atoi(getenv("PVC_MATSORT"));  // experiment, see FINDINGS
    if (wf) wf->matSort = matSort;
    static const uint32_t seedOff = getenv("PVC_SEED") ? uint32_t(atoi(getenv("PVC_SEED"))) * 7919u : 0u;  // test aid: other noise
    if (crowd) {
      float ndt = (animPaused || customizing) ? 0.f : dt;  // frozen when paused (repeatable test views)
      static const bool prof = getenv("PVC_PROFILE") != nullptr;
      auto c0 = std::chrono::steady_clock::now();
      if (game && !customizing) {
        // talking: E with someone in reach starts or continues a conversation; walking off ends it
        const V3 me = gameHost->pos;
        nearNpc = crowd->nearest(me, 2.6f);
        if (static const int tw = getenv("PVC_TALKTO") ? atoi(getenv("PVC_TALKTO")) : -2; tw >= -1)  // test: talk to this villager (-1: your newest child) wherever they are
          nearNpc = tw >= 0 ? tw : !village.children.empty() ? village.children.back().npc : nearNpc;
        if (nearNpc >= 0 && village.spiritAt(nearNpc) == kSpiritHearth && homeIdx >= 0 &&
            std::hypot(me.x - furn[kFurnStove].p.x, me.z - furn[kFurnStove].p.z) < furn[kFurnStove].reach) nearNpc = -1;  // (at the stove: E cooks; Ember's a step aside)
        // in the lake: swimming where it's deep; goggles or the diving rig take you under (goggles: as long as a breath
        // lasts, ~30 s; the rig: no limit). Down on the bed, E searches the silt: a pearl now and then
        if (terrain && openWorld) {
          const float wl = terrain->waterLevel(), bed = terrain->heightAt(me.x, me.z);
          const bool wasSwim = swimming;
          swimming = !fly && wl - me.y > kSwimDepth - 0.15f && bed < wl - 1.f;
          underwater = swimming && wl - me.y > 1.55f;  // (your head under)
          if (swimming && !wasSwim) say(village.gear & kGearDive ? "SWIMMING - C TO DIVE, SPACE UP; ON THE BED, E SEARCHES" : "SWIMMING - GOGGLES OR A DIVING RIG WOULD TAKE YOU UNDER", 3.f);
          const bool rig = village.gear & kGearRig;
          if (underwater && !rig) {
            const float b0 = breath;
            breath -= ndt / 30.f;
            if (b0 > 0.3f && breath <= 0.3f) say("RUNNING OUT OF BREATH - SWIM UP", 2.5f);
            if (breath <= 0.f) { breath = 0.f; if (!outOfBreath) say("OUT OF BREATH - UP YOU GO", 2.5f); outOfBreath = true; }
          } else {
            breath = std::fmin(1.f, breath + ndt / 4.f);
            if (!underwater && breath > 0.5f) outOfBreath = false;
          }
          static const bool autoDive = getenv("PVC_AUTODIVE") != nullptr;  // test: search the bed as soon as you're down on it
          static bool diveWarped = false;  // (test: and first, into the nearest deep water, ~3 m)
          if (autoDive && !diveWarped) {
            diveWarped = true;
            for (float r = 4.f; r < 400.f && !warp; r += 4.f)
              for (int k = 0; k < 48 && !warp; ++k) {
                const float a = 6.2831853f * float(k) / 48.f, x = me.x + r * std::cos(a), z = me.z + r * std::sin(a);
                bool deepAll = true;
                for (int q = 0; q < 8 && deepAll; ++q) deepAll = terrain->heightAt(x + 5.f * std::cos(0.785f * q), z + 5.f * std::sin(0.785f * q)) < wl - 2.5f;
                if (deepAll && terrain->heightAt(x, z) < wl - 2.8f) { warp = true; warpTo = V3{x, wl - kSwimDepth, z}; printf("dive: warp to %.1f %.1f, bed %.2f under\n", x, z, wl - terrain->heightAt(x, z)); }
              }
          }
          const bool onBed = underwater && me.y - bed < 0.7f;
          if (autoDive && onBed && bedSearched.empty()) talkPressed = true;
          if (onBed && talkPressed && nearNpc < 0 && talkNpc < 0) {
            talkPressed = false;
            if (pearlDay != day) { pearlDay = day; pearlsToday = 0; }
            const int64_t cell = (int64_t(std::floor(me.x / 4.f)) << 32) ^ (int64_t(std::floor(me.z / 4.f)) & 0xffffffff);
            auto it = bedSearched.find(cell);
            if (it != bedSearched.end() && it->second == day) say("YOU'VE SEARCHED THE SILT HERE TODAY - TRY FURTHER ALONG", 2.5f);
            else {
              bedSearched[cell] = day;
              const uint32_t h = pcg(uint32_t(cell) * 2654435761u ^ uint32_t(cell >> 32) * 40503u ^ uint32_t(day) * 977u);
              const float r = float(h % 1000) / 1000.f;
              const int it2 = r < 0.4f && pearlsToday < 5 ? kItemPearl : r < 0.6f ? kItemStone : -1;
              if (it2 < 0) say("ONLY SILT AND PEBBLES HERE", 2.f);
              else if (village.bag[size_t(it2)] >= village.bagMax()) say(std::string("YOU FIND A ") + (it2 == kItemPearl ? "PEARL" : "STONE") + " - BUT YOUR BAG HAS NO ROOM", 2.5f);
              else {
                ++village.bag[size_t(it2)];
                if (it2 == kItemPearl) { ++pearlsToday; say("A PEARL! GLEAMING IN AN OLD SHELL", 3.f); }
                else say("A SMOOTH STONE FROM THE BED", 2.f);
              }
              if (getenv("PVC_TALKLOG") || getenv("PVC_AUTODIVE")) printf("dive: searched (%.1f %.1f), found %s\n", me.x, me.z, it2 < 0 ? "nothing" : kErrandItems[it2][0]);
            }
          }
        } else swimming = underwater = false;
        wetT = swimming ? 150.f : std::max(0.f, wetT - dt);
        // you were sweet on villager `other` (act: kSoc): your sweetheart sees it from within 30 m, or one close to
        // them (Village::telltale) within 15 m of you sees it and tells them. Returns who: 0 none, 1 they saw, 2 told
        auto sweetSees = [&](const VillageCtx &cx, int other, int act) {
          const int sw = village.sweet;
          if (sw < 0 || sw == other || sw >= crowd->count()) return 0;
          V3 sd = crowd->body(sw).pos - me; sd.y = 0.f;
          if (!crowd->body(sw).hidden && len(sd) < 30.f) { village.jealous(cx, other, act); if (getenv("PVC_TALKLOG") || getenv("PVC_AUTOTALK")) printf("jealousy: %s saw it\n", crowd->name(sw)); return 1; }
          int by = -1; float best = 15.f;
          for (int j = 0; j < crowd->count(); ++j) {
            if (j == other || crowd->body(j).hidden || !village.telltale(cx, j)) continue;
            V3 d = crowd->body(j).pos - me; d.y = 0.f;
            if (len(d) < best) { best = len(d); by = j; }
          }
          static const bool jlog = getenv("PVC_TALKLOG") || getenv("PVC_AUTOTALK");
          if (jlog) printf("jealousy: %s %s\n", crowd->name(sw), by < 0 ? "didn't see (no one close to them near)" : (std::string("will hear from ") + crowd->name(by)).c_str());
          if (by < 0) return 0;
          village.jealous(cx, other, act, by);
          return 2;
        };
        static const bool autoTalk = getenv("PVC_AUTOTALK") != nullptr;  // test: press E every 45 frames, print the lines
        static const bool talkLog = autoTalk || getenv("PVC_TALKLOG");    // print conversations (and model timing) to the terminal
        static int talkFrames = 0;
        static const int autoTalkN = getenv("PVC_AUTOTALK_N") ? atoi(getenv("PVC_AUTOTALK_N")) : 1 << 30;  // (only this many presses)
        if (autoTalk && !(llm && !llm->ready() && !llm->failed()) && ++talkFrames % 45 == 0 && talkFrames / 45 <= autoTalkN) talkPressed = true;  // (waits for the model, if there is one)
        static const int autoGive = getenv("PVC_AUTOGIVE") ? atoi(getenv("PVC_AUTOGIVE")) : 0;  // test: give bag slot n (1-9) after the first line
        if (autoTalk && autoGive > 0 && talkFrames == 70) { giftMode = true; giveKey = autoGive - 1; }
        static const int autoAsk = getenv("PVC_AUTOASK") ? atoi(getenv("PVC_AUTOASK")) : 0;  // test: choose n (1-5) after the first line
        if (autoTalk && autoAsk > 0 && talkFrames == 70) giveKey = autoAsk - 1;
        static const int autoSwap = getenv("PVC_AUTOSWAP") ? atoi(getenv("PVC_AUTOSWAP")) : 0;  // test: then swap bag slot n (1-9)
        if (autoTalk && autoSwap > 0 && talkFrames == 100) giveKey = autoSwap - 1;
        static const int bookAt = getenv("PVC_BOOK_AT") ? atoi(getenv("PVC_BOOK_AT")) : 0;  // test: open the book on this frame (talk ended)
        if (autoTalk && bookAt > 0 && talkFrames == bookAt) { bookOpen = true; talkNpc = -1; talkT = 0.f; }
        bookPage = std::min(std::max(bookPage + bookTurn, 0), 2); bookTurn = 0;
        if (bookOpen && bookPage == 1) {  // the goals page: W/S choose a goal, E pursues it
          goalSel = std::min(std::max(goalSel + bookMove, 0), kGoalKinds - 1);
          if (talkPressed) {
            village.lifeGoal = goalSel;
            std::string m = village.goalSteps[goalSel] >= kGoalSteps ? std::string("DONE ALREADY: ") + kGoalName[goalSel] + " - BUT IT'S YOURS"
                                                                      : std::string("YOUR LIFE GOAL: ") + kGoalName[goalSel];
            for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
            say(m, 3.f);
          }
          talkPressed = false; giveKey = -1;
        } else if (bookOpen && bookPage == 2) {  // the reputation page: nothing to choose
          talkPressed = false; giveKey = -1;
        } else if (bookOpen) {  // the book takes E (follow), W/S (choose) and the number keys while it's open
          const std::vector<BookRow> rows = bookRows();
          bookSel = rows.empty() ? 0 : std::min(std::max(bookSel + bookMove, 0), int(rows.size()) - 1);
          if (talkPressed && !rows.empty()) {
            const BookRow r = rows[size_t(bookSel)];
            std::string m;
            if (r.kind == 0) {  // an errand: the one you're on now
              if (r.idx > 0) village.focus(r.idx - 1);
              trackNpc = -1;
              m = "FOLLOWING: " + village.hudLine(villageCtx()).substr(village.errand.story >= 0 ? 0 : 8);
              bookSel = 0;
            } else if (trackNpc == r.idx) { trackNpc = -1; m = "NO LONGER FOLLOWING " + std::string(crowd->name(r.idx)); }
            else { trackNpc = r.idx; m = "FOLLOWING " + std::string(crowd->name(r.idx)) + " ON THE COMPASS"; }
            for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
            say(m, 3.f);
          }
          talkPressed = false; giveKey = -1;
        }
        bookMove = 0;
        // life goals: milestones reached (checked twice a second), their rewards, said in turn
        static int goalTick = 0;
        if (++goalTick % 15 == 0) {
          for (int gs : village.goalUpdate(villageCtx())) {
            const int gl = gs / kGoalSteps, st = gs % kGoalSteps;
            const GoalStep &stp = kGoals[gl][st];
            std::string m = std::string(kGoalName[gl]) + ": " + stp.what + " - done!";
            if (stp.reward >= 0) m += std::string("  +") + std::to_string(stp.rewardN) + " " + kErrandItems[stp.reward][1];
            if (st == kGoalSteps - 1) m = std::string("Life goal done: ") + kGoalName[gl] + "!" + (stp.reward >= 0 ? m.substr(m.find("  +")) : "");
            for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
            goalNews.push_back(m);
            if (talkLog || getenv("PVC_GOALLOG")) printf("goal: %s\n", m.c_str());
          }
        }
        if (!goalNews.empty() && toastT <= 0.f) { say(goalNews.front(), 4.f); goalNews.erase(goalNews.begin()); }
        if (trackNpc >= 0 && (trackNpc >= crowd->count() || nearNpc == trackNpc)) {  // found them
          if (trackNpc < crowd->count()) { std::string m = "YOU FOUND " + std::string(crowd->name(trackNpc)); for (char &ch : m) ch = char(std::toupper((unsigned char)ch)); say(m, 3.f); }
          trackNpc = -1;
        }
        // your pets (pet.hpp): E with one in front of you (nobody to talk to, nothing in your arms) opens
        // what you can do with it; 1-7 do it; its looks page and typing its name are pages of the same
        nearPet = -1;
        // (last frame's fire, furniture, garden, fishing, wood and pieces come first: a pet sitting beside
        // you shouldn't take E from them)
        const bool elseInReach = nearFire || nearFurn >= 0 || nearBed >= 0 || fishCan || fishState != kFishOff || (nearWood >= 0 && chopSpot < 0) || nearSite || nearPiece >= 0;
        if (petsOn && talkNpc < 0 && nearNpc < 0 && !bookOpen && !elseInReach && !(homeIdx >= 0 && village.homeOwned() && village.carried() >= 0) && sitPiece < 0)
          nearPet = pets.near(me.x, me.z, std::sin(cam.yaw), std::cos(cam.yaw));
        if (petOpen >= 0 && (std::hypot(pets.pets[petOpen].x - me.x, pets.pets[petOpen].z - me.z) > 4.f || talkNpc >= 0)) { petOpen = -1; petLooks = false; }
        static const int autoPet = getenv("PVC_AUTOPET") ? atoi(getenv("PVC_AUTOPET")) : 0;  // test: open the nearest pet's menu, then press n (1-7; 61-63: looks)
        static int autoPetT = 0;
        if (autoPet && nearPet >= 0 && petOpen < 0 && ++autoPetT == 40) talkPressed = true;
        if (autoPet && petOpen >= 0 && ++autoPetT == 70) { giveKey = (autoPet > 9 ? autoPet / 10 : autoPet) - 1; }
        if (autoPet > 9 && petLooks && ++autoPetT == 100) giveKey = autoPet % 10 - 1;
        if (naming && getenv("PVC_PETNAME")) { static int nt = 0; if (++nt == 40) { nameBuf = getenv("PVC_PETNAME"); finishName(); } }  // test: type it
        if (naming) talkPressed = false;
        if (!naming && talkPressed && petOpen >= 0) { if (petLooks) petLooks = false; else petOpen = -1; talkPressed = false; giveKey = -1; }
        else if (!naming && talkPressed && nearPet >= 0) { petOpen = nearPet; petLooks = false; talkPressed = false; giveKey = -1; }
        if (petOpen >= 0 && giveKey >= 0 && !naming) {
          Pet &p = pets.pets[petOpen];
          const int k = giveKey + 1;
          std::string m;
          auto word = [&](int it) {  // (a dish by its full name: the grilled fish, not the fish)
            std::string w = kErrandItems[it][isDish(it) ? 0 : 1];
            if (w.find(" of ") != std::string::npos) w = w.substr(w.find(" of ") + 4);
            for (char &ch : w) ch = char(std::toupper((unsigned char)ch)); return w; };
          if (petLooks) {  // its looks: coat, markings, the dog's ears
            if (k == 1) { p.coat = (p.coat + 1) % kPetCoats; m = std::string("COAT: ") + kPetCoatName[p.coat]; }
            if (k == 2) { p.marks = (p.marks + 1) % kPetMarks; m = std::string("MARKINGS: ") + kPetMarkName[p.marks]; }
            if (k == 3 && p.kind == kPetDog) { p.ears = !p.ears; m = p.ears ? "EARS: FLOPPY" : "EARS: PRICKED"; }
            if (!m.empty()) say(m, 2.f);
          } else if (!p.yours()) {  // a stray: pet it, or feed it
            if (k == 1) m = pets.pat(petOpen, day);
            if (k == 2) {
              bool adopted = false;
              village.bag.resize(size_t(kItemKinds));
              m = pets.feed(petOpen, village.bag, day, word, adopted);
              if (adopted) { naming = true; namingPet = petOpen; nameBuf.clear(); petOpen = -1; }
            }
            if (!m.empty()) say(m, 3.5f);
          } else {
            if (k == 1) m = pets.pat(petOpen, day);
            if (k == 2) { bool adopted = false; village.bag.resize(size_t(kItemKinds)); m = pets.feed(petOpen, village.bag, day, word, adopted); }
            if (k == 3) {  // play: the stick off to one side ahead (where you can see the chase past yourself), as far
                           // as there's open ground to 7 m; the other side next time (the cat: a pounce toward you)
              static int throwSide = 1;
              throwSide = -throwSide;
              float lx = me.x, lz = me.z; bool room = false;
              for (float ang : {0.5f * float(throwSide), -0.5f * float(throwSide), 0.f})
                for (float dd = 7.f; dd >= 3.f && !room && p.kind == kPetDog; dd -= 1.f) {
                  const float fx = std::sin(cam.yaw + ang), fz = std::cos(cam.yaw + ang);
                  room = true;
                  for (float t = 0.5f; t <= dd && room; t += 0.5f) room = petWorld.clear(me.x + fx * t, me.z + fz * t, 0.2f) && !petWorld.wet(me.x + fx * t, me.z + fz * t);
                  if (room) { lx = me.x + fx * dd; lz = me.z + fz * dd; }
                }
              if (p.kind == kPetCat) {
                const float dx = me.x - p.x, dz = me.z - p.z, dd = std::max(std::hypot(dx, dz), 0.1f), go = std::clamp(dd - 0.6f, 0.f, 1.f);
                lx = p.x + dx / dd * go; lz = p.z + dz / dd * go; room = true;
              }
              m = pets.play(petOpen, day, me.x, me.y, me.z, lx, terrain ? terrain->heightAt(lx, lz) : me.y, lz, room);
            }
            if (k == 4) m = pets.setMode(petOpen, p.mode == kPetFollow ? kPetStay : kPetFollow, petWorld);
            if (k == 5 && p.mode != kPetHome) m = pets.setMode(petOpen, kPetHome, petWorld);
            if (k == 6) { petLooks = true; m.clear(); }
            if (k == 7) { naming = true; namingPet = petOpen; nameBuf = p.name; petOpen = -1; }
            if (!m.empty()) say(m, 3.f);
            if (k >= 3 && k <= 5) petOpen = -1;
          }
          if (talkLog && !m.empty()) printf("pet %d key %d: %s\n", petOpen, k, m.c_str());
          giveKey = -1;
        }
        // the cooking fire: E beside it (with nobody to talk to) opens the recipes; 1-5 cooks one
        nearFurn = -1;  // at home: the bed, stove or chest in reach (the nearest)
        if (homeIdx >= 0 && village.homeOwned()) {
          float best = 1e30f;
          for (int k = 0; k < kFurnN; ++k) {
            const float dk = std::hypot(me.x - furn[k].p.x, me.z - furn[k].p.z);
            if (dk < furn[k].reach && dk < best && std::fabs(me.y - furn[k].p.y) < 1.4f) { best = dk; nearFurn = k; }
          }
        }
        // the furniture you made: carrying one, it goes where you look (E: put it down); else the one in reach
        const int carry = homeIdx >= 0 && village.homeOwned() ? village.carried() : -1;
        nearPiece = -1; nearSeat = -1; seatFirst = false;
        if (carry >= 0) {
          HomePiece &pc = village.pieces[size_t(carry)];
          float hx, hz; pieceHalf(pc.kind, hx, hz);
          const V3 t = me + V3{std::sin(cam.yaw), 0.f, std::cos(cam.yaw)} * ((pieceYard(pc.kind) ? 1.1f : 0.55f) + hz);  // (out of doors: where you can see it)
          const float q8 = 0.7853982f;  // facing you, square to the walls or diagonal
          pc.yaw = std::remainder(std::round(std::remainder(cam.yaw + 3.1415927f - homeYaw, 6.2831853f) / q8) * q8, 6.2831853f);
          pc.x = std::round(dot(t - homeC, homeSide) * 20.f) / 20.f; pc.z = std::round(dot(t - homeC, homeOut) * 20.f) / 20.f;
          const bool yard = pieceYard(pc.kind);
          int yardWhy = 0;
          if (yard) {  // for the yard: on the ground outside (a fence or gate meets the end of one nearby)
            yardSnap(village.pieces, carry);
            yardWhy = yardFits(village.pieces, carry);
            carryIn = roomAt(pc.x, pc.z, kHouseWall) >= 0;
            carryOk = yardWhy == 0; carryWhy = yardWhy;
            const V3 w = homeC + homeSide * pc.x + homeOut * pc.z;
            carryY = terrain ? terrain->heightAt(w.x, w.z) : me.y;
          } else {
            carryOk = pieceFits(village.pieces, carry, carryIn) && std::fabs(me.y - homeC.y) < 0.6f;
            carryY = carryIn && std::fabs(me.y - homeC.y) < 0.6f ? homeC.y : terrain ? terrain->heightAt(t.x, t.z) : me.y;
          }
          nearFurn = -1; chestOpen = craftOpen = shelfOpen = cookOpen = false;
          if (talkPressed && talkNpc < 0 && (carryIn || nearNpc < 0)) {  // (outside, by a villager: E talks)
            talkPressed = false;
            if (carryOk) { pc.placed = true; say("YOU PUT THE " + pieceWord(pc.kind) + " DOWN", 2.f); }
            else if (yard) say(yardWhy == 1 ? (carryIn ? "TAKE THE " + pieceWord(pc.kind) + " OUT INTO YOUR YARD" : "TOO FAR FROM YOUR HOUSE FOR THE " + pieceWord(pc.kind))
                                            : "NO ROOM FOR THE " + pieceWord(pc.kind) + " THERE", 2.f);
            else say(carryIn ? "NO ROOM FOR THE " + pieceWord(pc.kind) + " THERE" : "TAKE THE " + pieceWord(pc.kind) + " INSIDE YOUR HOUSE", 2.f);
            if (talkLog) printf("piece %d: %s at %.2f %.2f yaw %.2f\n", pc.kind, pc.placed ? "put down" : "doesn't fit", pc.x, pc.z, pc.yaw);
          }
        } else if (homeIdx >= 0 && village.homeOwned() && (std::fabs(me.y - homeC.y) < 2.f || std::hypot(me.x - homeC.x, me.z - homeC.z) < kYardR + 2.f)) {
          float best = 1e30f;
          const bool inside = inHomeWorld(me, kHouseWall);
          for (int k = 0; k < int(village.pieces.size()); ++k) {
            const HomePiece &pc = village.pieces[size_t(k)];
            if (pieceYard(pc.kind) == inside) continue;  // (inside the house's own, out in the yard the yard's)
            const V3 w = homeC + homeSide * pc.x + homeOut * pc.z;
            float dk = std::hypot(me.x - w.x, me.z - w.z);
            if (pieceYard(pc.kind)) {  // the yard's: how far from its footprint (a fence is 2 m long)
              float hx, hz; pieceHalf(pc.kind, hx, hz);
              const float c = std::cos(pc.yaw), sn = std::sin(pc.yaw), lx = dot(me - homeC, homeSide) - pc.x, lz = dot(me - homeC, homeOut) - pc.z;
              const float ax = std::fabs(c * lx - sn * lz) - hx, az = std::fabs(sn * lx + c * lz) - hz;
              dk = std::hypot(std::max(ax, 0.f), std::max(az, 0.f)) + 0.3f;
            }
            if (dk < (pc.kind == kPieceRug ? 0.7f : pc.kind == kPieceTable ? 1.1f : 0.9f) && dk < best) { best = dk; nearPiece = k; }
          }
          if (nearPiece >= 0 && nearFurn >= 0) {  // the nearer of the two
            const float df = std::hypot(me.x - furn[nearFurn].p.x, me.z - furn[nearFurn].p.z);
            if (df < best) nearPiece = -1; else nearFurn = -1;
          }
          // a free chair in reach (not your guest's): E sits, if it's nearer than anyone to talk to
          nearSeat = -1; float bestSeat = 0.9f;
          const bool guestIn = guestWho >= 0 && crowd->guest(guestWho);
          for (int k = 0; k < int(village.pieces.size()) && sitPiece < 0; ++k) {
            const HomePiece &pc = village.pieces[size_t(k)];
            if ((pc.kind != kPieceChair && pc.kind != kPieceBench) || !pc.placed || (guestIn && k == guestChair)) continue;
            const V3 w = homeC + homeSide * pc.x + homeOut * pc.z;
            const float dk = std::hypot(me.x - w.x, me.z - w.z);
            if (dk < bestSeat) { bestSeat = dk; nearSeat = k; }
          }
          seatFirst = nearSeat >= 0 && talkNpc < 0 && (nearNpc < 0 || bestSeat < len(crowd->body(nearNpc).pos - me));
          if (seatFirst && talkPressed) {
            talkPressed = false;
            sitPiece = nearSeat;
            if (talkLog) printf("sit: chair %d\n", sitPiece);
          }
          if (sitPiece >= 0) nearPiece = -1;
          static const bool autoInvent = getenv("PVC_AUTOINVENT") != nullptr;  // test: E on the invention in reach, on frame 40
          { static int f = 0; if (autoInvent && ++f == 40 && nearPiece >= 0 && pieceInvention(village.pieces[size_t(nearPiece)].kind)) talkPressed = true; }
          if (nearPiece >= 0 && talkPressed && nearNpc < 0 && talkNpc < 0 && village.pieceBroken(nearPiece)) {  // worn out (the challenge option): E mends it
            talkPressed = false;
            const std::string w = pieceWord(village.pieces[size_t(nearPiece)].kind);
            const int res = village.mendPiece(nearPiece);
            say(res == 0 ? "YOU MEND THE " + w + " - IT WORKS AGAIN" : "THE " + w + " HAS WORN OUT - MENDING IT TAKES " + std::to_string(kMendWood) + " FIREWOOD", 3.5f);
            if (talkLog) printf("piece %d: mend %d\n", village.pieces[size_t(nearPiece)].kind, res);
          }
          if (nearPiece >= 0 && talkPressed && nearNpc < 0 && talkNpc < 0 && pieceInvention(village.pieces[size_t(nearPiece)].kind)) {  // E: use it (Q picks it up)
            talkPressed = false;
            village.pieceUse(nearPiece);
            const HomePiece &pc = village.pieces[size_t(nearPiece)];
            const V3 w = homeC + homeSide * pc.x + homeOut * pc.z;
            if (pc.kind == kPieceMusicBox) {  // a tune: anyone about dances, or claps along
              musicT = 25.f;
              const int n = crowd ? crowd->playerEmote(kGestDance, me, true, village.isEnchanted(kEnchMusic) ? 40.f : 12.f) : 0;
              if (partyNow) ++village.partyDanced;  // (music at your party)
              playerExpr = kExprHappy; playerGest = kGestDance; playerReactT = 6.f; socialWho = -1;
              const std::string tune = village.isEnchanted(kEnchMusic) ? "THE MUSIC BOX'S WALTZ CARRIES ACROSS THE VILLAGE" : "THE MUSIC BOX PLAYS A WALTZ";
              say(n > 0 ? tune + " - " + std::to_string(n) + (n == 1 ? " DANCES ALONG" : " DANCE ALONG") : tune, 4.f);
              if (talkLog) printf("music box: %d dance\n", n);
            } else if (pc.kind == kPieceClock) {  // the clock: set the hour it wakes you (5-10)
              village.wakeHour = village.wakeHour >= 10 ? 5 : village.wakeHour + 1;
              say("YOU SET THE CLOCK TO WAKE YOU AT " + std::to_string(village.wakeHour) + " IN THE MORNING", 3.5f);
              if (talkLog) printf("clock: wake at %d\n", village.wakeHour);
            } else if (pc.kind == kPieceVane) {  // the weathervane: tomorrow's weather, by the way the wind's turned
              const int tw = dayWeather(terrainEntry ? terrainEntry->seed : 1u, day + 1, seasonOf(day + 1));
              static const char *kWind[8] = {"NORTH", "NORTHEAST", "EAST", "SOUTHEAST", "SOUTH", "SOUTHWEST", "WEST", "NORTHWEST"};
              const char *wind = kWind[talkHash(uint32_t(day + 1) * 2246822519u + 7u) % 8u];
              std::string f = tw == 3 && seasonOf(day + 1) == kWinter ? "SNOW" : kForecast[tw];
              for (char &ch : f) ch = char(std::toupper((unsigned char)ch));
              say(std::string("THE ROOSTER SWINGS ROUND TO THE ") + wind + " - " + f + " TOMORROW", 4.f);
              if (talkLog) printf("weathervane: tomorrow %d (%s)\n", tw, f.c_str());
            } else if (pc.kind == kPieceCart) {  // the cart: what it does for you
              say("YOUR CART - FIREWOOD, STONE AND ORE COME HOME TWO AT A TIME", 3.5f);
            } else if (pc.kind == kPieceBall || pc.kind == kPieceMirror) {  // the enchanted pieces: each E the next villager you know, fondest first
              const VillageCtx vc = villageCtx();
              const std::vector<int> who = village.gazeList(vc);
              int &at = pc.kind == kPieceBall ? ballAt : mirrorAt;
              std::string m;
              if (who.empty()) m = pc.kind == kPieceBall ? "THE BALL CLOUDS OVER - THERE'S NOBODY YOU KNOW TO LOOK FOR YET" : "THE MIRROR SHOWS ONLY YOU - TALK TO SOMEONE FIRST";
              else {
                at = (at + 1) % int(who.size());
                const int i = who[size_t(at)];
                if (pc.kind == kPieceMirror) m = village.mirrorLine(vc, i);
                else {  // where they are and what they're doing; and on your compass
                  const V3 b = crowd->body(i).pos;
                  const bool night = hour >= 21.f || hour < 6.f;
                  std::string doing;
                  if (crowd->body(i).hidden) doing = night ? "asleep indoors" : "indoors";
                  else if (crowd->atStall(i)) doing = "at the market stall";
                  else if (crowd->atWork(i) && village.job(i) != kJobNone) doing = std::string("at work, the ") + kJobName[village.job(i)];
                  else if (pump.on && village.pumpUp() && std::hypot(b.x - pump.p.x, b.z - pump.p.z) < 4.f) doing = "chatting by the pump";
                  else if (fireOn && nearFireAt(b.x, b.z, 10.f)) doing = "by the fire";
                  else {
                    const int g = crowd->groupOf(i);
                    const V3 gh = crowd->group(g).home;
                    doing = std::hypot(b.x - gh.x, b.z - gh.z) < 30.f ? "out on the green at " + titleCase(crowd->group(g).name) : "out walking";
                  }
                  const float dx = b.x - me.x, dz = b.z - me.z;
                  m = std::string("In the ball: ") + crowd->name(i) + ", " + doing + " - " + std::to_string(int(std::hypot(dx, dz) / 10.f + 0.5f) * 10) + " m " +
                      compassWord(dx, dz) + ". On your compass now";
                  trackNpc = i;
                }
              }
              say(caps(m), pc.kind == kPieceMirror ? 7.f : 5.f);
              if (talkLog) printf("%s: %s\n", pc.kind == kPieceBall ? "crystal ball" : "mirror", m.c_str());
            } else {  // the telescope: the view through it (up past the roof, at the sky it points to)
              scopeT = kScopeTime; scopeLine = 0;
              scopeAt = w + V3{0.f, 6.5f, 0.f};
              scopeYaw = homeYaw + pc.yaw + 3.1415927f;  // (it points out along its local -z, the way it was set down)
              scopeYaw0 = cam.yaw; scopePitch0 = cam.pitch;
              if (talkLog) printf("telescope: looking at yaw %.2f\n", scopeYaw);
            }
          }
          const bool pickE = nearPiece >= 0 && talkPressed && nearNpc < 0 && talkNpc < 0 && village.pieces[size_t(nearPiece)].kind != kPieceChair &&
                             village.pieces[size_t(nearPiece)].kind != kPieceBench && !pieceInvention(village.pieces[size_t(nearPiece)].kind);
          if (nearPiece >= 0 && (pickPressed || pickE)) {
            talkPressed = pickPressed = false;
            village.pieces[size_t(nearPiece)].placed = false;
            say("YOU PICK UP THE " + pieceWord(village.pieces[size_t(nearPiece)].kind) + " - E  PUT IT DOWN", 2.5f);
            seatFirst = false; nearSeat = -1;
            if (talkLog) printf("piece %d: picked up\n", village.pieces[size_t(nearPiece)].kind);
            nearPiece = -1;
          }
        }
        if (sitPiece >= 0) {  // sitting: where the seat is; a move key (or E with nobody to talk to) stands you up
          const bool ok = homeIdx >= 0 && village.homeOwned() && sitPiece < int(village.pieces.size()) && village.pieces[size_t(sitPiece)].placed &&
                          village.carried() < 0;
          if (ok) {
            const HomePiece &pc = village.pieces[size_t(sitPiece)];
            sitAt = homeC + homeSide * pc.x + homeOut * pc.z; sitAt.y = homeC.y; sitYaw = homeYaw + pc.yaw;
            if (pc.kind == kPieceBench && terrain) sitAt.y = terrain->heightAt(sitAt.x, sitAt.z) - 0.03f;  // (the garden bench: on the ground)
          }
          const bool up = (!bookOpen && (keys['w'] || keys['a'] || keys['s'] || keys['d'] || keys[' '] || jumpPressed)) || getenv("PVC_AUTOWALK") ||
                          (talkPressed && nearNpc < 0 && talkNpc < 0 && !mealOpen);
          if (!ok || up) {
            if (talkPressed && nearNpc < 0) talkPressed = false;
            jumpPressed = false;
            if (talkLog) printf("stand up from chair %d\n", sitPiece);
            sitPiece = -1;
          }
          nearFurn = -1; nearPiece = -1; nearSeat = -1; seatFirst = false;
          chestOpen = craftOpen = shelfOpen = cookOpen = false;
        }
        gateSwing.resize(village.pieces.size(), 0.f);  // your yard's gates swing open as you (or a villager) come up to them
        for (size_t k = 0; k < village.pieces.size(); ++k) {
          const HomePiece &pc = village.pieces[k];
          if (pc.kind != kPieceGate || !pc.placed) { gateSwing[k] = 0.f; continue; }
          V3 w = homeC + homeSide * pc.x + homeOut * pc.z; w.y = me.y;
          const bool near = std::hypot(me.x - w.x, me.z - w.z) < 2.f || (crowd && crowd->nearest(w, 2.f) >= 0);
          gateSwing[k] = std::min(std::max(gateSwing[k] + (near ? 1.5f : -1.f) * dt, 0.f), 1.f);
        }
        // a meal: sitting at the table your guest sits at (before you've eaten together today), 1-5 serves a dish
        mealOpen = false;
        if (sitPiece >= 0 && guestWho >= 0 && crowd->seated(guestWho) && mealDish < 0 && mealDay != day && talkNpc < 0) {
          const HomePiece &me0 = village.pieces[size_t(sitPiece)], &gc = village.pieces[size_t(guestChair)];
          int table = -1;
          for (int k = 0; k < int(village.pieces.size()) && table < 0; ++k) {
            const HomePiece &t = village.pieces[size_t(k)];
            if (t.placed && t.kind == kPieceTable && std::hypot(t.x - me0.x, t.z - me0.z) < 1.2f && std::hypot(t.x - gc.x, t.z - gc.z) < 1.2f) table = k;
          }
          mealOpen = table >= 0;
          if (mealOpen && giveKey >= 0 && giveKey < int(mealList().size())) {
            const int r = mealList()[size_t(giveKey)]; giveKey = -1;
            if (village.bag[size_t(dishItem(r))] > 0) {
              --village.bag[size_t(dishItem(r))];
              mealDish = r; mealTable = table; mealChair = sitPiece; mealEaten = 0.f; mealDone = false; mealDay = day; mealOpen = false;
              std::string m = std::string(crowd->name(guestWho)) + ": " + (r == 3 ? "TEA? HOW LOVELY. I'LL POUR." : std::string("YOU COOKED ") + kErrandItems[dishItem(r)][0] + "? IT SMELLS WONDERFUL. LET'S EAT!");
              for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
              say(m, 4.f);
              if (talkLog) printf("meal: %s with %s\n", kErrandItems[dishItem(r)][0], crowd->name(guestWho));
            } else {
              std::string m = std::string("NO ") + kErrandItems[dishItem(r)][1] + " IN YOUR BAG - COOK IT AT THE STOVE";
              for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
              say(m, 2.5f);
            }
          }
        }
        nearBed = -1;  // your garden: the bed in reach
        if (nearFurn < 0 && carry < 0 && village.homeOwned()) {
          float best = 1.3f;
          for (size_t b = 0; b < gardenBeds.size(); ++b) {
            const float db = std::hypot(me.x - gardenBeds[b].p.x, me.z - gardenBeds[b].p.z);
            if (db < best) { best = db; nearBed = int(b); }
          }
        }
        nearFire = nearFireAt(me.x, me.z, 2.4f) || nearFurn == kFurnStove;  // (the stove cooks like the fire)
        ctxByFire = nearFireAt(me.x, me.z, 4.5f) || nearFurn == kFurnStove || (getenv("PVC_BYFIRE") != nullptr);
        ctxByGarden = false;
        if (village.homeOwned()) for (const auto &gb : gardenBeds) ctxByGarden = ctxByGarden || std::hypot(me.x - gb.p.x, me.z - gb.p.z) < 9.f;
        if (!nearFire) cookOpen = false;
        if (nearFurn != kFurnChest) chestOpen = false;
        if (nearFurn != kFurnBench) craftOpen = false;
        if (nearFurn != kFurnShelf) shelfOpen = false;
        { static int sf = 0; if (++sf == 40 && getenv("PVC_AUTOSPIRIT") && nearSpirit) talkPressed = true; }  // test: E at the spirit on frame 40
        // a visit to a spirit (before fishing: the lake's is by the water; at the stove, the hearth's comes before cooking until you've been tonight)
        if (talkPressed && nearSpirit && nearNpc < 0 && talkNpc < 0 && !cookOpen && (spiritK == kSpiritHearth ? village.spiritNight[kSpiritHearth] != nightOf(day, hour) : !nearFire)) {
          talkPressed = false;
          std::string line;
          const int r = village.visitSpirit(spiritK, nightOf(day, hour), line);
          say(line, r == 2 ? 7.f : 5.f);
          if (talkLog) printf("spirit %d: %d trust %d at %.1f %.1f %.1f (you %.1f %.1f %.1f) %s\n", spiritK, r, village.spiritTrust[spiritK], spiritPos.x, spiritPos.y, spiritPos.z, gameHost->pos.x, gameHost->pos.y, gameHost->pos.z, line.c_str());
        }
        if (talkPressed && nearNpc < 0 && talkNpc < 0 && nearFurn == kFurnWardrobe) {  // the wardrobe: your clothes, in the customizer
          talkPressed = false;
          customizing = wardrobeOpen = true; custTab = kTabClothes; custCamYaw = cam.yaw; previewSpin = 0.f;
          custStatus = "CLICK WHAT YOU WANT TO WEAR"; resetAccum = true;
        }
        const bool noTalk = nearNpc < 0 && talkNpc < 0;
        if (talkPressed && noTalk && nearFurn == kFurnBed) {  // sleep: from 8 pm, till 7 in the morning; then save
          talkPressed = false;
          if (hour >= 20.f || hour < 5.f) {
            if (hour >= 20.f) ++day;
            hour = village.pieceCount(kPieceClock) > 0 ? float(village.wakeHour) : 7.f; resetAccum = resetHistory = true;  // (your clock: the hour you set it to)
            if (village.isEnchanted(kEnchBed)) { village.refill(day); village.power = village.powerMax() + 1; }  // the enchanted bed: a power more today
            const bool saved = saveOn && saveGame();
            say(std::string(saved ? "YOU SLEPT TILL MORNING - GAME SAVED" : "YOU SLEPT TILL MORNING") + (village.isEnchanted(kEnchBed) ? " - YOU WAKE BRIMMING WITH MAGIC" : ""), 3.5f);
            if (talkLog) printf("slept: day %d hour %.1f%s\n", day, hour, saved ? " (saved)" : "");
          } else say("NOT TIRED YET - BEDTIME IS AFTER 8 PM", 3.f);
        }
        if (talkPressed && noTalk && nearBed >= 0) {  // plant, water or harvest
          talkPressed = false;
          const int crop = village.garden[size_t(nearBed)].crop >= 0 ? village.garden[size_t(nearBed)].crop : gardenCrop(day);
          const int res = village.gardenAct(nearBed, day, rain > 0.5f);
          const std::string what = crop >= 0 ? kGrownPlural[crop - kItemCarrots] : "";
          std::string m = res == kGardenPlanted ? "YOU PLANTED " + what + (rain > 0.5f ? " - THE RAIN WATERS THEM" : " - WATER THEM EACH DAY")
                        : res == kGardenWatered ? "YOU WATERED THE " + what
                        : res == kGardenHarvested ? "YOU HARVESTED " + std::to_string(kGardenYield) + " " + (crop == kItemPumpkin ? "pumpkins" : crop == kItemTomatoes ? "baskets of tomatoes" : "bunches of carrots")
                        : res == kGardenFull ? "NO ROOM IN THE BAG FOR MORE " + what
                        : res == kGardenWinter ? "NOTHING WILL GROW TILL SPRING" : "THE " + what + " ARE WATERED FOR TODAY";
          for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
          say(m, 3.f);
          if (talkLog) printf("garden %d: %s\n", nearBed, m.c_str());
        }
        {  // deadwood: E beside a fallen branch splits it with the axe; a move key stops
          static const bool autoChop = getenv("PVC_AUTOCHOP") != nullptr;  // test: press E at the first deadwood in reach
          nearWood = -1;
          if (terrain && !forage.spots.empty() && noTalk && carry < 0 && nearPiece < 0 && !fly && lendWho < 0 && fishState == kFishOff && chopSpot < 0) {
            static std::vector<int> wn;
            forage.nearest(me.x, me.z, 2.4f, day, 8, wn);  // (an outcrop is broad, and on a slope: further, and further up or down)
            for (int k : wn) {
              const ForageSpot &f = forage.spots[size_t(k)];
              const bool rock = isMined(f.kind);
              if ((f.kind == kItemFirewood || rock) && std::fabs(me.y - f.y) < (rock ? 2.5f : 1.5f) && (rock || std::hypot(me.x - f.x, me.z - f.z) < 1.8f)) { nearWood = k; break; }
            }
          }
          if (chopSpot >= 0) {
            const bool moved = (!bookOpen && (keys['w'] || keys['a'] || keys['s'] || keys['d'] || keys[' '])) || customizing || !noTalk;
            if (moved) { say(chopSpot == kSiteSpot ? "YOU STOP WORKING" : isMined(forage.spots[size_t(chopSpot)].kind) ? "YOU STOP DIGGING" : "YOU STOP CHOPPING", 2.f); chopSpot = -1; if (talkLog) printf("chop stopped after %.1f s\n", chopT); }
            else if (chopSpot == kSiteSpot) {
              if ((chopT += dt * (village.gear & kGearHammer ? 1.5f : 1.f)) >= kChopTime) {  // a spell's work at the bridge: a good part of a day's (a hammer: sooner)
                chopSpot = -1;
                const int st = village.projStage;
                const bool done = village.projWorkOn(0.f, true, day);
                say(done ? projDoneSaid(st) : "YOU LENT A HAND AT THE BRIDGE", 3.5f);
                village.repAdd(kRepWork, 3.f, 0);
                if (talkLog) printf("bridge: lent a hand, stage %d work %.2f, helped %d\n", village.projStage, village.projWork, village.life.projHelp);
              }
            } else if ((chopT += dt * (village.isEnchanted(isMined(forage.spots[size_t(chopSpot)].kind) ? kEnchPick : kEnchAxe) ? 2.f : 1.f)
                                    * (village.mountainFriend() && isMined(forage.spots[size_t(chopSpot)].kind) ? 2.f : 1.f)  // (the mountain's friend)
                                    * (village.hasIron(isMined(forage.spots[size_t(chopSpot)].kind) ? kIronPick : kIronAxe) ? kIronSpeed : 1.f)) >= kChopTime && isMined(forage.spots[size_t(chopSpot)].kind)) {  // (an enchanted pick or axe: twice as fast)  // an outcrop: a chunk of stone, a lump of ore
              const int it = forage.spots[size_t(chopSpot)].kind;
              forage.picked[size_t(chopSpot)] = day;
              const bool two = village.hasCart() && village.bag[size_t(it)] + 2 <= village.bagMax();  // (your cart: two at a time)
              village.bag[size_t(it)] += two ? 2 : 1; village.mined += two ? 2 : 1;
              say(it == kItemOre ? (two ? "DUG OUT TWO LUMPS OF IRON ORE - INTO THE CART" : "DUG OUT A LUMP OF IRON ORE") : (two ? "BROKE OFF TWO CHUNKS OF STONE - INTO THE CART" : "BROKE OFF A CHUNK OF STONE"), 3.f);
              if (talkLog) printf("mine: spot %d done, %s %d, mined %d\n", chopSpot, kErrandItems[it][1], village.bag[size_t(it)], village.mined);
              chopSpot = -1;
            } else if (chopT >= kChopTime) {
              forage.picked[size_t(chopSpot)] = day;
              const bool two = (village.hasCart() || village.tradeBonus(kJobWoodcutter)) && village.bag[size_t(kItemFirewood)] + 2 <= village.bagMax();  // (your cart: two at a time; a woodcutter's skill)
              village.bag[size_t(kItemFirewood)] += two ? 2 : 1;
              village.woodChopped += two ? 2 : 1; village.life.gathered |= 1 << kItemFirewood; village.doneInterest(kIntWood);
              say(two ? "SPLIT TWO BUNDLES OF FIREWOOD - INTO THE CART" : "SPLIT A BUNDLE OF FIREWOOD", 3.f);
              if (talkLog) printf("chop: spot %d done, firewood %d, chopped %d\n", chopSpot, village.bag[size_t(kItemFirewood)], village.woodChopped);
              chopSpot = -1;
            }
          } else if (nearWood >= 0 && (talkPressed || (autoChop && (isMined(forage.spots[size_t(nearWood)].kind) ? village.pick : village.axe)))) {
            talkPressed = false;
            const int wk = forage.spots[size_t(nearWood)].kind;
            if (isMined(wk) && !village.pick) say(wk == kItemOre ? "IRON ORE IN THE ROCK - YOU'D NEED A PICK" : "GOOD STONE - YOU'D NEED A PICK", 3.f);
            else if (isMined(wk) && village.bag[size_t(wk)] >= village.bagMax()) say(std::string("NO ROOM FOR MORE ") + kErrandItems[wk][1], 2.5f);
            else if (!isMined(wk) && !village.axe) say("DEADWOOD - THE WOODCUTTER'S AXE WOULD SPLIT IT", 3.f);
            else if (!isMined(wk) && village.bag[size_t(kItemFirewood)] >= village.bagMax()) say("NO ROOM FOR MORE FIREWOOD", 2.5f);
            else {  // stand beside the branch's middle, on your side of it, facing it (an outcrop: at its edge, on your side)
              const ForageSpot &f = forage.spots[size_t(nearWood)];
              const V3 perp{std::sin(f.yaw), 0.f, std::cos(f.yaw)};  // (across the branch: its local z)
              const float sg = dot(me - V3{f.x, me.y, f.z}, perp) >= 0.f ? 1.f : -1.f;
              const float tx = me.x - f.x, tz = me.z - f.z, tl = std::max(std::hypot(tx, tz), 1e-3f);
              lendAt = isMined(wk) ? V3{f.x + tx / tl * 1.1f, 0.f, f.z + tz / tl * 1.1f} : V3{f.x, 0.f, f.z} + perp * (0.8f * sg);
              lendAt.y = terrain->heightAt(lendAt.x, lendAt.z) + (me.y - terrain->heightAt(me.x, me.z));
              lendYaw = std::atan2(f.x - lendAt.x, f.z - lendAt.z);
              chopSpot = nearWood; chopT = 0.f;
              if (talkLog) printf("chop: spot %d at %.2f %.2f %.2f\n", chopSpot, f.x, f.y, f.z);
            }
          }
        }
        {  // the mill's site: E puts in what it wants from the bag (the stage stands the next morning)
          nearMill = false;
          if (mill.on && village.millBuilding() && noTalk && carry < 0 && nearPiece < 0 && !fly && lendWho < 0 && chopSpot < 0 && nearWood < 0)
            nearMill = std::hypot(me.x - mill.site.x, me.z - mill.site.z) < 3.f && std::fabs(me.y - mill.site.y) < 1.5f;
          static const bool autoMill = getenv("PVC_AUTOMILL") != nullptr;  // test: press E at the mill's site on frame 30
          { static int f = 0; if (autoMill && nearMill && ++f == 30) talkPressed = true; }
          if (nearMill && talkPressed) {
            talkPressed = false;
            const int st = village.millStage;
            const std::string before = village.millWants();
            const int n = village.millGive(day);
            say(village.millReady() ? (n > 0 ? "YOU BROUGHT THE LAST OF IT - " : std::string()) + upperS(kMill[st].name) + " WILL STAND BY MORNING"
                : n > 0 ? "YOU BROUGHT " + std::to_string(n) + " - THE MILL STILL WANTS " + upperS(village.millWants())
                        : "FOR " + upperS(kMill[st].name) + " THE MILL WANTS " + upperS(before), 3.5f);
            if (talkLog) printf("mill: gave %d, stage %d got %d %d\n", n, st, village.millGot[0], village.millGot[1]);
          }
        }
        {  // the plot's board: E opens the designer for the new house; once it's staked out, puts in what it wants from the bag
          nearPlot = false;
          if (plotIdx >= 0 && village.homeOwned() && !village.plotDone() && noTalk && carry < 0 && nearPiece < 0 && !fly && lendWho < 0 && chopSpot < 0 &&
              nearWood < 0 && !nearMill)
            nearPlot = std::hypot(me.x - plotBoard.x, me.z - plotBoard.z) < 2.2f && std::fabs(me.y - plotBoard.y) < 1.5f;
          static const bool autoPlot = getenv("PVC_AUTOPLOT") != nullptr;  // test: press E at the plot's board on frame 30
          { static int f = 0; if (autoPlot && nearPlot && ++f == 30) talkPressed = true; }
          if (nearPlot && talkPressed) {
            talkPressed = false;
            if (village.plotStage < 0) designOpenNow(true);
            else {
              const int st = village.plotStage;
              const std::string before = village.plotWants();
              const int n = village.plotGive(day);
              say(village.plotReady() ? (n > 0 ? "YOU BROUGHT THE LAST OF IT - " : std::string()) + upperS(kPlotStageName[st]) + " WILL BE UP BY MORNING"
                  : n > 0 ? "YOU BROUGHT " + std::to_string(n) + " - THE NEW HOUSE STILL WANTS " + upperS(village.plotWants())
                          : "FOR " + upperS(kPlotStageName[st]) + " THE NEW HOUSE WANTS " + upperS(before), 3.5f);
              if (talkLog) printf("plot: gave %d, stage %d got %d %d\n", n, st, village.plotGot[0], village.plotGot[1]);
            }
          }
        }
        {  // the village pump: E fills buckets enough to water every planted bed in your garden, once a day
          nearPump = false;
          if (pump.on && village.pumpUp() && noTalk && carry < 0 && nearPiece < 0 && !fly && lendWho < 0 && chopSpot < 0 && nearWood < 0)
            nearPump = std::hypot(me.x - pump.p.x, me.z - pump.p.z) < 1.7f && std::fabs(me.y - pump.p.y) < 1.5f;
          static const bool autoPump = getenv("PVC_AUTOPUMP") != nullptr;  // test: press E at the pump on frame 30
          { static int f = 0; if (autoPump && nearPump && ++f == 30) talkPressed = true; }
          if (nearPump && talkPressed) {
            talkPressed = false;
            const int n = village.pumpWater(day);
            say(n > 0 ? "YOU FILL BUCKETS AT THE PUMP AND WATER YOUR GARDEN - " + std::to_string(n) + (n == 1 ? " BED" : " BEDS")
                : n == -1 ? std::string("YOU'VE WATERED YOUR GARDEN FROM THE PUMP TODAY")
                          : std::string("YOU DRINK FROM THE PUMP - COLD AND CLEAR. NOTHING IN YOUR GARDEN NEEDS WATER"), 3.5f);
            if (talkLog) printf("pump: watered %d, day %d\n", n, day);
          }
        }
        {  // the forge: E forges the next iron tool you've the old one for, from ore and firewood
          nearForge = false;
          if (shop.on && shop.forgeOk && village.forgeUp() && noTalk && carry < 0 && nearPiece < 0 && !fly && lendWho < 0 && chopSpot < 0 && nearWood < 0)
            nearForge = std::hypot(me.x - shop.forge.x, me.z - shop.forge.z) < 1.7f && std::fabs(me.y - shop.forge.y) < 1.5f;
          static const bool autoForge = getenv("PVC_AUTOFORGE") != nullptr;  // test: press E at the forge on frame 30
          { static int f = 0; if (autoForge && nearForge && ++f == 30) talkPressed = true; }
          if (nearForge && talkPressed) {
            talkPressed = false;
            const int k = village.nextIron();
            const int r = k >= 0 ? village.forgeIron(k) : -1;
            say(k < 0 ? (village.iron ? std::string("YOU'VE FORGED ALL THE IRON TOOLS YOU HAVE OLD ONES FOR") : std::string("THE FORGE - BRING AN OLD TOOL'S WORTH: AN AXE, A PICK OR A ROD"))
                : r == 0 ? "YOU WORK THE BELLOWS AND HAMMER OUT AN " + upperS(kIronName[k]) + (k == kIronHook ? " - THE FISH BITE SOONER" : k == kIronAxe ? " - IT CHOPS FASTER" : " - IT DIGS FASTER")
                         : "AN " + upperS(kIronName[k]) + " WANTS " + upperS(Village::ironCostText(k)), 4.f);
            if (talkLog) printf("forge: tool %d result %d, iron %d, ore %d firewood %d\n", k, r, village.iron, village.have(kItemOre), village.have(kItemFirewood));
          }
        }
        {  // the tinker's workshop, the path lamps or the forge asked for: E puts in what they want from the bag (up the next morning)
          nearShopGive = false;
          if (shop.on && (village.lampsAsked() || village.forgeAsked() || village.pumpAsked()) && !nearForge && noTalk && carry < 0 && nearPiece < 0 && !fly && lendWho < 0 && chopSpot < 0 && nearWood < 0 && !nearMill)
            nearShopGive = std::hypot(me.x - shop.c.x, me.z - shop.c.z) < 3.2f && std::fabs(me.y - shop.c.y) < 1.5f;
          static const bool autoLamps = getenv("PVC_AUTOLAMPS") != nullptr;  // test: press E at the workshop on frame 30
          { static int f = 0; if (autoLamps && nearShopGive && ++f == 30) talkPressed = true; }
          if (nearShopGive && talkPressed && village.pumpAsked() && !village.lampsAsked() && !village.forgeAsked()) {  // (the pump)
            talkPressed = false;
            const std::string before = village.pumpWants();
            const int n = village.pumpGive(day);
            say(village.pumpReady() ? (n > 0 ? std::string("YOU BROUGHT THE LAST OF IT - ") : std::string()) + "THE PUMP WILL STAND BY MORNING"
                : n > 0 ? "YOU BROUGHT " + std::to_string(n) + " - THE PUMP STILL WANTS " + upperS(village.pumpWants())
                        : "FOR THE PUMP THE TINKER WANTS " + upperS(before), 3.5f);
            if (talkLog) printf("pump: gave %d, got %d %d\n", n, village.pumpGot[0], village.pumpGot[1]);
          }
          if (nearShopGive && talkPressed && !village.lampsAsked()) {  // (the forge)
            talkPressed = false;
            const std::string before = village.forgeWants();
            const int n = village.forgeGive(day);
            say(village.forgeReady() ? (n > 0 ? std::string("YOU BROUGHT THE LAST OF IT - ") : std::string()) + "THE FORGE WILL STAND BY MORNING"
                : n > 0 ? "YOU BROUGHT " + std::to_string(n) + " - THE FORGE STILL WANTS " + upperS(village.forgeWants())
                        : "FOR THE FORGE THE TINKER WANTS " + upperS(before), 3.5f);
            if (talkLog) printf("forge: gave %d, got %d %d\n", n, village.forgeGot[0], village.forgeGot[1]);
          }
          if (nearShopGive && talkPressed) {
            talkPressed = false;
            const std::string before = village.lampsWants();
            const int n = village.lampsGive(day);
            say(village.lampsReady() ? (n > 0 ? std::string("YOU BROUGHT THE LAST OF IT - ") : std::string()) + "THE LAMP POSTS WILL STAND BY MORNING"
                : n > 0 ? "YOU BROUGHT " + std::to_string(n) + " - THE LAMPS STILL WANT " + upperS(village.lampsWants())
                        : "FOR THE LAMP POSTS THE TINKER WANTS " + upperS(before), 3.5f);
            if (talkLog) printf("lamps: gave %d, got %d %d\n", n, village.lampGot[0], village.lampGot[1]);
          }
        }
        {  // the finished mill's door (on its land end): E takes the day's flour
          nearMillDoor = false;
          if (mill.on && village.millDone() && noTalk && carry < 0 && nearPiece < 0 && !fly && !nearMill) {
            const V3 door = mill.o - mill.n * 2.3f;
            nearMillDoor = std::hypot(me.x - door.x, me.z - door.z) < 1.8f;
          }
          static const bool autoFlour = getenv("PVC_AUTOFLOUR") != nullptr;  // test: press E at the mill's door on frame 30
          { static int f = 0; if (autoFlour && nearMillDoor && ++f == 30) talkPressed = true; }
          if (nearMillDoor && talkPressed) {
            talkPressed = false;
            const int n = village.takeFlour(day);
            const std::string who = village.miller >= 0 && crowd ? upperS(crowd->name(village.miller)) : std::string("THE MILLER");
            say(n > 0 ? who + " GIVES YOU " + std::to_string(n) + " SACKS OF FLOUR - BAKE WITH IT AT THE FIRE"
                : village.flourDay == day ? std::string("YOU'VE HAD TODAY'S FLOUR - COME BACK TOMORROW") : std::string("NO ROOM IN YOUR BAG FOR FLOUR"), 3.5f);
            if (talkLog) printf("flour: %d, bag %d\n", n, village.have(kItemFlour));
          }
        }
        {  // the bridge's building site: E puts in what it wants from the bag; when it's all there, lends a hand
          nearSite = false;
          if (bridge.on && village.projBuilding() && noTalk && carry < 0 && nearPiece < 0 && !fly && lendWho < 0 && chopSpot < 0 && nearWood < 0)
            nearSite = std::hypot(me.x - bridge.site.x, me.z - bridge.site.z) < 3.f && std::fabs(me.y - bridge.site.y) < 1.5f;
          static const bool autoSite = getenv("PVC_AUTOSITE") != nullptr;  // test: press E at the site every 90 frames
          static int siteFrames = 0;
          if (autoSite && nearSite && ++siteFrames % 90 == 0) talkPressed = true;
          if (nearSite && talkPressed) {
            talkPressed = false;
            const int st = village.projStage;
            if (village.projReady()) {  // to work beside the near end, facing the posts
              lendAt = bridge.lend; lendAt.y += me.y - terrain->heightAt(me.x, me.z);
              lendYaw = std::atan2(bridge.lendFace.x - lendAt.x, bridge.lendFace.z - lendAt.z);
              chopSpot = kSiteSpot; chopT = 0.f;
              if (talkLog) printf("bridge: lending a hand at %.2f %.2f\n", lendAt.x, lendAt.z);
            } else {
              const std::string before = village.projWants();
              const int n = village.projGive();
              say(n > 0 ? (village.projReady() ? "YOU BROUGHT THE LAST OF IT - WORK ON " + upperS(kProj[st].name) + " CAN START"
                                               : "YOU BROUGHT " + std::to_string(n) + " - STILL WANTED: " + upperS(village.projWants()))
                        : "FOR " + upperS(kProj[st].name) + " THE SITE WANTS " + upperS(before), 3.5f);
              if (talkLog) printf("bridge: gave %d, stage %d got %d %d\n", n, st, village.projGot[0], village.projGot[1]);
            }
          }
        }
        {  // fishing: facing the water with the rod, E casts; E again when the float dips
          static const bool autoFish = getenv("PVC_AUTOFISH") != nullptr;  // test: cast, and pull a moment into each bite; prints the catch
          static int fishFrame = 0; ++fishFrame;  // (for the test's prints)
          const GameState &gs = *gameHost;
          const float spd = std::hypot(gs.vel.x, gs.vel.z), dtF = dt;
          const bool free = noTalk && nearFurn < 0 && nearBed < 0 && !nearFire && !fly && terrain && carry < 0 && nearPiece < 0;
          fishCan = false;
          const bool onJetty = onDeck(decksUp, me);  // (out on a jetty: deep water, big ones bite more often)
          if (village.rod && free && lendWho < 0 && chopSpot < 0 && nearWood < 0 && fishState == kFishOff && gs.onGround && spd < 0.4f && (onJetty || terrain->heightAt(me.x, me.z) > terrain->waterLevel() - 0.5f)) {
            // water 1-5 m ahead where you look (wading at the edge is fine), a cast up to 3 m past the edge. A little
            // to one side (else the other, else straight): cast straight, the float hides behind you on screen
            const float water = terrain->waterLevel();
            for (const float off : {0.3f, -0.3f, 0.f}) {
              const float fx = std::sin(cam.yaw + off), fz = std::cos(cam.yaw + off);
              for (float t = 1.f; t <= 5.f && !fishCan; t += 0.25f)
                if (terrain->heightAt(me.x + fx * t, me.z + fz * t) < water - 0.15f) {
                  float c = t + 3.f;  // as far out as is deep enough: 3 m past the edge, else 2, 1
                  while (c > t + 0.5f && terrain->heightAt(me.x + fx * c, me.z + fz * c) > water - 0.3f) c -= 1.f;
                  if (c < t + 0.5f) break;  // (too shallow out there)
                  const float cx = me.x + fx * c, cz = me.z + fz * c;
                  fishCan = true; fishSpot = {cx, water, cz};
                  // winter: is it ice there? (scene.hpp applyWater's edge, without its noise: the ice reaches
                  // 2.5 m of depth by midwinter)
                  fishSpotIce = snowCover > 0.45f && water - terrain->heightAt(cx, cz) < 2.5f * snowCover - 0.6f;
                }
              if (fishCan) break;
            }
          }
          if (autoFish && ((fishCan && fishState == kFishOff && village.bag[size_t(kItemFish)] < village.bagMax()) || (fishState == kFishBite && fishT > 0.3f))) talkPressed = true;
          const bool press = talkPressed && free;
          if (fishState != kFishOff && (!free || spd > 0.6f)) {  // walked off (or started talking): reel in
            fishState = kFishOff;
          } else if (fishState == kFishOff && press && fishCan && village.bag[size_t(kItemFish)] >= village.bagMax()) {
            talkPressed = false;
            say("NO ROOM IN THE BAG FOR MORE FISH", 2.f);
          } else if (fishState == kFishOff && press && fishCan) {
            talkPressed = false;
            fishState = kFishCast; fishT = 0.f; fishAt = fishSpot; fishIce = fishSpotIce; fishJetty = onJetty; ++fishCasts;
            fishYaw = std::atan2(fishAt.x - me.x, fishAt.z - me.z);
            say(fishIce ? "YOU CUT A HOLE IN THE ICE AND DROP YOUR LINE" : "YOU CAST YOUR LINE", 2.f);
            if (talkLog || autoFish) printf("fish: cast %d at %.1f %.1f%s\n", fishCasts, fishAt.x, fishAt.z, fishIce ? " (ice)" : "");
          } else if (fishState == kFishCast) {
            if ((fishT += dtF) >= kCastTime) {
              fishState = kFishWait; fishT = 0.f;
              fishWaitT = fishWait(talkHash(uint32_t(day) * 7919u + uint32_t(fishCasts) * 104729u + uint32_t(hour * 61.f)), hour, rain > 0.5f) * (village.gear & kGearFish ? 0.7f : 1.f) * (village.anglerOn(day) ? 0.4f : village.isEnchanted(kEnchRod) ? 0.55f : 1.f) * (village.lakeFriend() ? 0.7f : 1.f) * (village.hasIron(kIronHook) ? kIronHookWait : 1.f);  // (the lake spirit's friend: sooner; an iron hook too)
            }
          } else if (fishState == kFishWait) {
            fishT += dtF;
            if (press) { talkPressed = false; fishState = kFishOff; say("YOU REEL IN - NOTHING ON THE HOOK", 2.f); }
            else if (fishT >= fishWaitT) {
              fishState = kFishBite; fishT = 0.f;
              if (talkLog || autoFish) printf("fish: a bite, frame %d\n", fishFrame);
            }
          } else if (fishState == kFishBite) {
            fishT += dtF;
            if (press) {
              talkPressed = false;
              const bool big = talkHash(uint32_t(day) * 31u + uint32_t(fishCasts) * 7717u) % uint32_t(village.anglerOn(day) ? (village.lakeFriend() ? 1 : kAnglerOdds) : fishJetty ? kBigFishOddsJetty : kBigFishOdds) == 0u;
              const int n = village.landFish(big);
              if (n > 0) village.life.fishSeasons |= 1 << seasonOf(day);
              const std::string m = n == 0 ? "NO ROOM IN THE BAG FOR MORE FISH - YOU LET IT GO"
                                  : big ? "A BIG ONE! " + std::string(n == 2 ? "TWO FISH'S WORTH" : "ROOM IN THE BAG FOR ONE FISH OF IT")
                                  : "YOU CAUGHT A FISH";
              say(m, 3.f);
              if (talkLog || autoFish) printf("fish: %s (caught %d, cast %d, bit after %.1f s)\n", m.c_str(), village.fishCaught, fishCasts, fishWaitT);
              fishState = kFishOff; fishStrike = 1.f;
            } else if (fishT > kBiteWindow) {
              say("IT GOT AWAY", 2.f);
              if (talkLog || autoFish) printf("fish: got away (cast %d)\n", fishCasts);
              fishState = kFishWait; fishT = 0.f;
              fishWaitT = fishWait(talkHash(uint32_t(day) * 7919u + uint32_t(++fishCasts) * 104729u), hour, rain > 0.5f) * (village.hasIron(kIronHook) ? kIronHookWait : 1.f);
            }
          }
          fishStrike = std::max(0.f, fishStrike - dtF * 1.5f);
        }
        if (talkPressed && noTalk && nearFurn == kFurnChest) { chestOpen = !chestOpen; talkPressed = false; }
        if (chestOpen && giveKey >= 0) {  // 1-9: put one of that bag slot in; Shift: take one of that chest slot out
          const int it = shiftDown ? village.takeOut(giveKey) : village.putAway(giveKey);
          const int which = shiftDown ? village.chestSlot(giveKey) : village.bagSlot(giveKey);
          std::string m = it >= 0 ? std::string(shiftDown ? "TOOK OUT A " : "PUT AWAY A ") + kErrandItems[it][0]
                        : it == -1 ? std::string(shiftDown ? "NOTHING THERE IN THE CHEST" : "NOTHING THERE IN THE BAG")
                        : std::string(shiftDown ? "NO ROOM IN THE BAG FOR MORE " : "NO ROOM IN THE CHEST FOR MORE ") + kErrandItems[which][1];
          for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
          say(m, 2.5f);
          if (talkLog) printf("chest %d%s: %s\n", giveKey + 1, shiftDown ? " (shift)" : "", m.c_str());
          giveKey = -1;
        }
        if (talkPressed && noTalk && nearFurn == kFurnShelf) { shelfOpen = !shelfOpen; talkPressed = false; }
        if (shelfOpen && giveKey >= 0) {  // 1-4: put that up (from the bag), or take it down
          if (giveKey < kCraftCount) {
            const int r = giveKey, res = village.showToggle(r);
            const std::string what = kErrandItems[kItemCraft + r][0];
            std::string m = res == 0 ? (r == 0 ? "HUNG THE " + what + " ON YOUR DOOR" : "PUT THE " + what + " ON THE SHELF")
                          : res == 1 ? "TOOK DOWN THE " + what : res == -2 ? "NO ROOM IN THE BAG" : "YOU HAVE NO " + what + " - MAKE ONE AT THE BENCH";
            for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
            say(m, 3.f);
            if (talkLog) printf("shelf %d: %s\n", r, m.c_str());
          }
          giveKey = -1;
        }
        static const int autoYard = getenv("PVC_CRAFTYARD") ? atoi(getenv("PVC_CRAFTYARD")) : -1;  // test: the yard's page; n (1-6): make that a moment after
        if (talkPressed && noTalk && nearFurn == kFurnBench) { craftOpen = !craftOpen; craftYard = craftOpen && autoYard >= 0; talkPressed = false; }
        if (!craftOpen) craftYard = craftTinker = false;
        static const int autoTinker = getenv("PVC_CRAFTTINKER") ? atoi(getenv("PVC_CRAFTTINKER")) : -1;  // test: the inventions page; n (1-2): make that a moment after
        if (craftOpen && autoTinker >= 0 && !craftTinker) { craftTinker = true; craftYard = false; }
        { static int open = 0; open = craftYard ? open + 1 : 0; if (open == 30 && autoYard >= 1) giveKey = autoYard - 1; }
        { static int open = 0; open = craftTinker ? open + 1 : 0; if (open == 30 && autoTinker >= 1) giveKey = autoTinker - 1; }
        const int pieceKey = !craftOpen || giveKey < 0 ? -1 : craftTinker ? (giveKey < kPieceKinds - kPieceInvent0 ? kPieceInvent0 + giveKey : -1)
                           : craftYard ? (giveKey < kPieceYardEnd - kPieceYard0 ? kPieceYard0 + giveKey : -1)
                           : giveKey >= kCraftCount && giveKey < kCraftCount + kPieceYard0 ? giveKey - kCraftCount : -1;
        if (craftOpen && (craftYard || craftTinker) && pieceKey < 0) giveKey = -1;
        if (pieceKey >= 0) {  // 5-7: make furniture for the house (the yard's page: 1-6 for the yard), into your arms
          const int k = pieceKey, res = village.makePiece(k);
          const std::string w = pieceWord(k);
          std::string m = res == 0 ? (k == kPieceArbor ? "YOU MADE AN " : "YOU MADE A ") + w + (pieceYard(k) ? " - TAKE IT OUT TO YOUR YARD" : " - CARRY IT WHERE YOU LIKE, E  PUT IT DOWN")
                        : res == 1 ? "YOU NEED " + Village::pieceText(k) : res == 2 ? std::string("YOUR HANDS ARE FULL")
                        : res == 3 ? (pieceYard(k) ? "YOUR YARD HAS ENOUGH OF THOSE" : pieceInvention(k) ? "YOU HAVE ONE ALREADY" : "THE HOUSE HAS ENOUGH OF THOSE")
                        : res == 5 ? std::string("THE TINKER HASN'T SHOWN YOU HOW YET")
                        : std::string(pieceYard(k) ? "YOUR YARD IS FULL" : "THE HOUSE IS FULL");
          say(m, res == 0 ? 4.f : 3.f);
          if (talkLog) printf("make piece %d: %s\n", k, m.c_str());
          if (res == 0) craftOpen = false;
          giveKey = -1;
        }
        if (mendKey && craftOpen) {  // M: mend your worn-out tools (challenge: things wear out)
          const std::string what = village.wornWords();
          const int res = village.mendGear();
          std::string m = res == 0 ? "YOU MEND YOUR " + what + " - GOOD AS NEW" : res == 2 ? "MENDING YOUR " + what + " TAKES " + std::to_string(kMendWood * __builtin_popcount(unsigned(village.wornMask()))) + " FIREWOOD" : std::string("NOTHING NEEDS MENDING");
          for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
          say(m, 3.f);
          if (talkLog) printf("mend: %s\n", m.c_str());
        }
        mendKey = false;
        if (craftOpen && giveKey >= 0) {  // 1-4: make one
          if (giveKey < kCraftCount) {
            const int r = giveKey, res = village.craft(r);
            std::string m = res == 0 ? std::string("MADE A ") + kErrandItems[kItemCraft + r][0]
                          : res == 1 ? "YOU NEED " + Village::craftText(r) : std::string("NO ROOM FOR MORE ") + kErrandItems[kItemCraft + r][1];
            for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
            say(m, 3.f);
            if (talkLog) printf("craft %d: %s\n", r, m.c_str());
          }
          giveKey = -1;
        }
        if (talkPressed && nearFire && noTalk) { cookOpen = !cookOpen; brewPage = false; brewPg = 0; cookPg = 0; talkPressed = false; }
        if (cookOpen && zeroKey) { brewPage = !brewPage; brewPg = 0; zeroKey = false; }
        if (cookOpen && brewPage && giveKey == 8 && int(brewList().size()) > 8) { brewPg = (brewPg + 1) % int((brewList().size() + 7) / 8); giveKey = -1; }  // 9: the next page
        if (cookOpen && brewPage && giveKey >= 0) {  // brewing: hedge magic (keys 1-8: this page of the list)
          const std::vector<int> bl = brewList();
          if (giveKey < 8 && brewPg * 8 + giveKey < int(bl.size())) {
            const int r = bl[size_t(brewPg * 8 + giveKey)], res = village.brew(r);
            if (res == 0)
              for (WorkThing &w : workThings) if (w.shape == 18) w.amt = std::max(w.amt - 1.f, 0.f);
            int learned = -1;
            for (int k = 0; k < kSpells; ++k) if (res == 0 && village.brewed == kSpellLearn[k]) learned = k;
            const int newBrew = res == 0 ? village.brewLearnedNow() : -1;
            std::string m = learned == 0 ? std::string("YOU BREWED A ") + kErrandItems[potionItem(r)][0] + " - THE MAGIC WAKES IN YOU: M FOR SPELLS"
                          : newBrew >= 0 ? std::string("YOU BREWED A ") + kErrandItems[potionItem(r)][0] + " - AND WORKED OUT A NEW BREW: " + kErrandItems[potionItem(newBrew)][0]
                          : learned > 0 ? std::string("YOU BREWED A ") + kErrandItems[potionItem(r)][0] + " - YOU'VE LEARNED A SPELL: " + kSpellName[learned]
                          : res == 0 ? std::string("YOU BREWED A ") + kErrandItems[potionItem(r)][0] + " - C TO USE YOUR CHARMS"
                          : res == 1 ? "YOU NEED " + Village::brewText(r)
                          : res == 3 ? std::string("ONLY ") + kSpiritPerson[kBrewTeacher[r]] + " KNOWS HOW TO BREW THAT - BECOME " + (kBrewTeacher[r] == kSpiritLake ? "HIS" : "HER") + " FRIEND"
                          : res == 4 ? "YOU HAVEN'T WORKED THAT ONE OUT YET - KEEP BREWING (" + std::to_string(village.brewed) + " OF " + std::to_string(kBrewAfter[r]) + ")"
                                     : std::string("NO ROOM FOR ANOTHER ") + kErrandItems[potionItem(r)][1];
            for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
            say(m, 3.f);
            if (talkLog) printf("brew %d: %s\n", r, m.c_str());
          }
          giveKey = -1;
        }
        if (charmOpen && (talkNpc >= 0 || cookOpen || chestOpen || craftOpen || emoteMode || petOpen >= 0)) charmOpen = false;
        if (spellOpen && (talkNpc >= 0 || cookOpen || chestOpen || craftOpen || emoteMode || petOpen >= 0)) spellOpen = false;
        {  // tests: PVC_CHARMS=1 opens the charms menu at the start; PVC_AUTOCHARM=k uses charm k (1-8) on frame 20;
          static int charmFrame = 0; ++charmFrame;
          static const int autoCharm = getenv("PVC_AUTOCHARM") ? atoi(getenv("PVC_AUTOCHARM")) : 0;
          if (charmFrame == 2 && getenv("PVC_CHARMS")) { charmOpen = true; charmPg = atoi(getenv("PVC_CHARMS")) - 1; }  // (2: its second page)
          static const int brewTest = getenv("PVC_BREWPAGE") ? atoi(getenv("PVC_BREWPAGE")) : 0;  // PVC_BREWPAGE=1: the cook menu opens on the brew page (2: its second page)
          if (brewTest && cookOpen && !brewPage) { brewPage = true; brewPg = brewTest - 1; }
          static const int cookTest = getenv("PVC_COOKPAGE") ? atoi(getenv("PVC_COOKPAGE")) : 0;  // PVC_COOKPAGE=2: the cook menu, once open, on its second page
          if (cookTest > 0 && cookOpen && !brewPage && charmFrame < 400) cookPg = cookTest - 1;
          if (charmFrame == 20 && autoCharm > 0) { charmOpen = true; charmPick = autoCharm - 1; }  // (k: the brew's number, not the menu's)
          // PVC_SPELLS=1 opens the spells menu on frame 30; PVC_AUTOCAST=k casts spell k (1-4) on frame 20
          static const int autoCast = getenv("PVC_AUTOCAST") ? atoi(getenv("PVC_AUTOCAST")) : 0;
          if (charmFrame == 30 && getenv("PVC_SPELLS")) { spellOpen = true; spellPg = atoi(getenv("PVC_SPELLS")) - 1; }  // (after any cast; 2: the second page)
          if (charmFrame == 20 && autoCast > 0) { spellOpen = true; charmOpen = false; spellPick = autoCast - 1; }  // (k: the spell's number)
          static const int autoAim = getenv("PVC_AUTOAIM") ? atoi(getenv("PVC_AUTOAIM")) : 1;  // test: then on whom (n: the n-th listed; 0: leave the list showing)
          if (charmFrame == 24 && autoCast > 0 && autoAim > 0 && spellAim >= 0) giveKey = autoAim - 1;
          // PVC_ENCHANT=0 opens the enchanting page on frame 30; k (1-10) enchants k on frame 20
          static const int autoEnch = getenv("PVC_ENCHANT") ? atoi(getenv("PVC_ENCHANT")) : -1;
          if (charmFrame == 20 && autoEnch > 0) { spellOpen = true; charmOpen = false; enchPick = autoEnch - 1; }
          if (charmFrame == 30 && autoEnch == 0) { spellOpen = true; enchPage = true; }
        }
        if (charmOpen && giveKey == 8 && int(charmList().size()) > 8) { charmPg = (charmPg + 1) % int((charmList().size() + 7) / 8); giveKey = -1; }  // 9: the next page
        if (charmOpen && giveKey >= 0) {  // keys 1-8: this page of the list
          const std::vector<int> cl = charmList();
          if (giveKey < 8 && charmPg * 8 + giveKey < int(cl.size())) charmPick = cl[size_t(charmPg * 8 + giveKey)];
          giveKey = -1;
        }
        if (charmOpen && charmPick >= 0) {  // using a charm
          const int k = charmPick;
          charmPick = -1;
          if (k < kPotionCount) {
            const bool tooYoung = k == kPotYouth && charParams.age <= 18.5f;
            const int res = tooYoung ? -1 : village.useCharm(k, day);
            std::string m;
            if (res == 0 && k == kPotYouth) {  // a year younger (growing old: from the younger age on)
              charParams.age = std::max(18.f, charParams.age - 1.f);
              if (village.youGrow) village.youAge0 -= 1.f;
            }
            if (tooYoung) m = "YOU'RE AS YOUNG AS YOU CAN BE - SAVE IT FOR LATER";
            else if (res == 0) {
              if (k == kPotBloom) m = "THE GARDEN STIRS - EVERYTHING YOU PLANTED IS RIPE";
              else if (k == kPotFair) { m = weather == 0 ? "THE SKY WAS CLEAR ALREADY - IT STAYS THAT WAY" : "YOU BREAK THE CHARM - THE CLOUDS BEGIN TO PART"; weather = 0; resetAccum = true; }
              else if (k == kPotGlow) m = "A SOFT LIGHT GATHERS ABOUT YOU - IT WILL LAST UNTIL DAWN";
              else if (k == kPotWild) m = "THE WOOD SMELLS GREENER - TODAY ALL YOU PICK COMES IN TWOS";
              else if (k == kPotMoon) m = "COOL AS A SPRING - YOUR POWER IS FULL, AND ONE MORE (" + std::to_string(village.power) + ")";
              else if (k == kPotLaugh) m = "YOU CAN'T STOP SMILING - TODAY EVERY JOKE AND TEASE WILL LAND";
              else if (k == kPotYouth) m = "THE YEARS SLIP AWAY - YOU'RE A YEAR YOUNGER (" + std::to_string(int(charParams.age + 0.5f)) + ")";
              else if (k == kPotFleet) m = "YOUR FEET FEEL LIGHT AS AIR - TODAY YOU RUN LIKE THE WIND";
              else if (k == kPotFeather) m = "YOU FEEL AS LIGHT AS A LEAF - TODAY YOU LEAP HIGH AND FLOAT DOWN";
              else if (k == kPotLuck) m = "A FOUR-LEAF FEELING - TODAY EVERY GIFT YOU GIVE WILL BE JUST THE THING";
              else m = "YOU TIE THE ANGLER'S CHARM TO YOUR LINE - THE FISH WILL BITE TODAY";
              charmOpen = false;
            } else m = res == 1 ? std::string("YOU HAVE NO ") + kErrandItems[potionItem(k)][0]
                     : res == 2 ? std::string("A ") + kErrandItems[potionItem(k)][0] + " IS A GIFT - GIVE IT TO SOMEONE"
                     : k == kPotBloom ? "NOTHING IN YOUR GARDEN FOR IT TO RIPEN" : k == kPotMoon ? "YOUR POWER IS ALREADY BRIMMING" : "ONE IS ALREADY WORKING";
            for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
            say(m, 3.f);
            if (talkLog) printf("charm %d: %d %s\n", k, res, m.c_str());
          }
        }
        if (spellOpen && zeroKey && village.enchantKnown()) { enchPage = !enchPage; enchPg = 0; zeroKey = false; }  // 0: enchanting, and back
        if (!spellOpen) { enchPage = false; spellAim = -1; spellOn = -1; aimTarget = -1; }
        if (spellOpen && spellAim >= 0 && giveKey >= 0) {  // on whom: 1-8 from the list
          if (giveKey < int(aimList.size())) { aimTarget = aimList[size_t(giveKey)]; spellPick = spellAim; }
          spellAim = -1; giveKey = -1;
        }
        if (spellOpen && enchPage && giveKey == 8) { enchPg = (enchPg + 1) % ((kEnchKinds + 7) / 8); giveKey = -1; }
        if (spellOpen && enchPage && giveKey >= 0) { if (giveKey < 8 && enchPg * 8 + giveKey < kEnchKinds) enchPick = enchPg * 8 + giveKey; giveKey = -1; }
        if (spellOpen && enchPick >= 0) {  // enchanting something
          const int k = enchPick; enchPick = -1;
          const int r = village.enchant(k, enchOwns(k), day);
          std::string m = r == 0 ? std::string("YOU BIND THE ") + kErrandItems[potionItem(kEnchCharm[k])][0] + " INTO YOUR " + kEnchName[k] + " - " + kEnchWhat[k]
                        : r == 1 ? std::string("YOU DON'T KNOW HOW TO ENCHANT YET - AFTER ") + std::to_string(kEnchantAfter) + " BREWS"
                        : r == 2 ? std::string("YOU HAVE NO ") + kEnchName[k] + " TO ENCHANT"
                        : r == 3 ? std::string("YOUR ") + kEnchName[k] + (k == kEnchLamp || k == kEnchPlanter || k == kEnchGarden ? " ARE" : " IS") + " ENCHANTED ALREADY"
                        : r == 4 ? std::string("IT TAKES A ") + kErrandItems[potionItem(kEnchCharm[k])][0]
                                 : "NOT ENOUGH POWER - IT TAKES " + std::to_string(kEnchantPower) + ", AND COMES BACK OVERNIGHT";
          for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
          say(m, 4.f);
          if (talkLog) printf("enchant %d: %d %s\n", k, r, m.c_str());
          if (r == 0) spellOpen = false;  // (the yard's lamps follow: applyYard)
        }
        if (spellOpen && !enchPage && spellAim < 0 && giveKey == 8 && kSpells > 8) { spellPg = (spellPg + 1) % ((kSpells + 7) / 8); giveKey = -1; }  // 9: the next page
        if (spellOpen && !enchPage && spellAim < 0 && giveKey >= 0) { if (giveKey < 8 && spellPg * 8 + giveKey < kSpells) spellPick = spellPg * 8 + giveKey; giveKey = -1; }
        if (spellOpen && spellPick >= 0) {  // casting a spell
          const int k = spellPick;
          spellPick = -1;
          if (k == kSpellSwap && swapNpc >= 0) {  // cast again: undone (no power spent)
            crowd->setLook(swapNpc, swapTheirs); village.swapEnded(swapNpc); swapNpc = -1; resetAccum = true;
            say("YOU SAY THE WORDS BACKWARDS - YOU'RE YOURSELF AGAIN", 3.f);
            if (talkLog) printf("swap: undone\n");
          } else if (k < kSpells) {
            const V3 me = gameHost->pos;
            int res = village.canCast(k, day);
            int regrown = 0;
            if (res == 0 && k == kSpellGrow && !(regrown = forage.regrowNear(me.x, me.z, 30.f, day))) res = 3;
            if (res == 0 && k == kSpellUnearth && !(regrown = forage.regrowNear(me.x, me.z, 40.f, day, true))) res = 3;
            int dreamers = 0;
            if (res == 0 && k == kSpellDream && crowd) {
              for (int i = 0; i < crowd->count(); ++i)
                if (!village.passed(i) && !crowd->body(i).hidden && village.spiritAt(i) < 0 && std::hypot(crowd->body(i).pos.x - me.x, crowd->body(i).pos.z - me.z) < kDreamRange) ++dreamers;
              if (!dreamers) res = 4;
            }
            int target = -1;  // charm, prank, body swap, come hither: on someone you pick (or the one you were talking to)
            const bool aimed = k == kSpellCharm || k == kSpellPrank || k == kSpellSwap || k == kSpellCall;
            auto canAim = [&](int i) {
              if (i < 0 || i >= crowd->count() || village.passed(i) || crowd->body(i).hidden) return false;
              if (k == kSpellSwap && (crowd->age(i) < 16.f || village.spiritAt(i) >= 0)) return false;
              V3 d = crowd->body(i).pos - me; d.y = 0.f;
              return len(d) < (k == kSpellCall ? kCallRange : kSpellReach) && (k != kSpellCall || len(d) >= 3.f || i == spellOn);  // (no calling one beside you)
            };
            bool waiting = false;
            if (res == 0 && aimed && crowd) {
              const int pre = aimTarget >= 0 ? aimTarget : spellOn;
              aimTarget = -1;
              if (pre >= 0) { if (canAim(pre)) target = pre; else res = 9; }
              else {  // who could it be: the one you face first, then the nearest
                const V3 fw{std::sin(cam.yaw), 0.f, std::cos(cam.yaw)};
                std::vector<std::pair<float, int>> c;
                for (int i = 0; i < crowd->count(); ++i) {
                  if (!canAim(i)) continue;
                  V3 d = crowd->body(i).pos - me; d.y = 0.f;
                  const float l = std::max(len(d), 0.01f), a = std::acos(std::clamp(dot(d, fw) / l, -1.f, 1.f));
                  c.push_back({a < std::fmax(0.3f, std::atan(1.5f / l)) ? l * 0.01f : l + 1000.f, i});
                }
                std::sort(c.begin(), c.end());
                aimList.clear();
                for (size_t q = 0; q < c.size() && q < 8; ++q) aimList.push_back(c[q].second);
                if (aimList.empty()) res = 4;
                else { spellAim = k; waiting = true; }
              }
              if (target >= 0 && k == kSpellCall) {
                if (len(crowd->body(target).pos - me) < 3.f) res = 7;
                else if (!crowd->canCome(target) || callWho >= 0) res = 8;
              }
            }
            if (waiting) { if (talkLog) printf("spell %s: on whom? %zu in reach\n", kSpellName[k], aimList.size()); }
            else {
            if (res == 0 && k == kSpellHome && !(village.homeOwned() && homeIdx >= 0)) res = 5;
            if (res == 0 && k == kSpellBlossom && village.bag[size_t(kItemFlowers)] >= village.bagMax()) res = 6;
            std::string m;
            bool reacted = false;  // (the spell's own target reacts: no bystander)
            if (res == 0) {
              village.spend(k);
              if (k == kSpellLight) {  // an orb 4 m ahead, above head height
                lightT = kLightSecs;
                lightAt = me + V3{std::sin(cam.yaw) * 4.f, 2.6f, std::cos(cam.yaw) * 4.f};
                m = "A BALL OF LIGHT RISES FROM YOUR HANDS AND HANGS IN THE AIR";
              } else if (k == kSpellGrow) {
                m = "GREEN SHOOTS UNFURL AROUND YOU - " + std::to_string(regrown) + (regrown == 1 ? " PLANT GROWS BACK" : " PLANTS GROW BACK");
              } else if (k == kSpellSky) {
                const bool sun = weather >= 2;
                weather = sun ? 0 : 3; resetAccum = true;
                m = sun ? "YOU CALL THE SUN - THE CLOUDS BEGIN TO PART" : "YOU CALL THE RAIN - CLOUDS GATHER OVERHEAD";
              } else if (k == kSpellHome) {  // to your door, outside it, facing out
                warp = true; warpTo = homeDoor + homeOut * 1.5f; warpTo.y = terrain ? terrain->heightAt(warpTo.x, warpTo.z) + 0.05f : homeDoor.y;
                m = "LEAVES WHIRL ABOUT YOU - AND YOU'RE HOME";
              } else if (k == kSpellBlossom) {
                const int n = std::min(3, village.bagMax() - village.bag[size_t(kItemFlowers)]);
                village.bag[size_t(kItemFlowers)] += n;
                m = "WILDFLOWERS SPRING UP AT YOUR FEET - YOU GATHER " + std::to_string(n);
              } else if (k == kSpellCharm || k == kSpellPrank) {
                std::string how;
                const VillageCtx vc = villageCtx();
                const int kind = int(pcg(uint32_t(day) * 977u + uint32_t(village.casts) * 31u) & 3u);
                const int r = k == kSpellCharm ? village.charmSpell(vc, target, how) : village.prankSpell(vc, target, kind, how);
                static const char *kTrick[4] = {"A GUST WHISKS OFF ", "WITH EVERY STEP, THE SHOES SQUEAK - ", "A SHOWER OF PETALS FALLS ON ", "A FROG CROAKS FROM THE POCKET OF "};
                const std::string nm = crowd->name(target);
                if (k == kSpellCharm) {
                  m = r == 1 ? nm + " HAS BEEN CHARMED ALREADY TODAY" : "A WARM GLIMMER - " + nm + " " + how;
                  if (r == 0) crowd->react(target, kExprHappy, magicTaste(vc.traitOf(target)) > 0 ? kGestClap : kGestNone, 2.5f);
                } else {
                  m = r == 3 ? nm + " " + how : std::string(kTrick[kind]) + (kind == 0 ? nm + "'S HAT - " + nm + " " : kind == 1 ? nm + " " : nm + " - " + nm + " ") + how;
                  if (kind == 3 && r != 3) m = std::string(kTrick[3]) + nm + " - " + nm + " " + how;
                  if (r != 3) crowd->react(target, r == 0 ? kExprLaugh : r == 2 ? kExprCross : kExprSurprised, r == 0 ? kGestLaugh : r == 2 ? kGestNone : kGestShrug, 3.f);
                }
                if (talkLog) printf("spell on %s: %d %s\n", nm.c_str(), r, how.c_str());
                reacted = true;
              } else if (k == kSpellSpark) {
                sparkT = kSparkSecs; sparkAt = me + V3{std::sin(cam.yaw) * 3.f, 1.4f, std::cos(cam.yaw) * 3.f};  // (ahead of you, where you'd see them)
                m = "SPARKS FOUNTAIN FROM YOUR HANDS - RED, GOLD, GREEN AND BLUE";
                if (crowd) {  // those near enough to see cheer, by their nature
                  int n = 0;
                  for (int i = 0; i < crowd->count(); ++i) {
                    if (village.passed(i) || crowd->body(i).hidden) continue;
                    const V3 b = crowd->body(i).pos;
                    if (std::hypot(b.x - me.x, b.z - me.z) > 25.f) continue;
                    const int mt = magicTaste(villageCtx().traitOf(i));
                    crowd->react(i, mt < 0 ? kExprSurprised : kExprLaugh, mt < 0 ? kGestNone : kGestCheer, 3.f);
                    ++n;
                  }
                  if (n) m += " - " + std::to_string(n) + (n == 1 ? " WATCHES" : " WATCH");
                  reacted = n > 0;
                }
              } else if (k == kSpellSwap) {  // you show their looks, they yours, till dawn
                std::string how;
                const VillageCtx vc = villageCtx();
                const int r = village.swapSpell(vc, target, how);
                const std::string nm = crowd->name(target);
                if (r == 3) m = nm + " " + how;
                else {
                  swapTheirs = crowd->params(target); swapSet = youWear; swapNpc = target; swapDay = hour < 6.f ? day - 1 : day;
                  crowd->setLook(target, swapSet); resetAccum = true;
                  m = "THE WORLD LURCHES - YOU'RE WEARING " + nm + "'S FACE, AND " + nm + " " + how;
                  crowd->react(target, r == 0 ? kExprLaugh : r == 2 ? kExprCross : kExprSurprised, r == 0 ? kGestLaugh : r == 2 ? kGestNone : kGestShrug, 3.f);
                }
                if (talkLog) printf("swap with %s: %d %s\n", nm.c_str(), r, how.c_str());
                reacted = true;
              } else if (k == kSpellCall) {  // they hear you, and come
                const std::string nm = crowd->name(target);
                crowd->setApproach(target, true); callWho = target; callT = 0.f;
                crowd->react(target, kExprSurprised, kGestNone, 1.2f);
                m = "YOU CALL " + nm + "'S NAME ON THE WIND - " + nm + " LOOKS UP, AND COMES";
                if (talkLog) printf("call %s\n", nm.c_str());
                reacted = true;
              } else if (k == kSpellUnearth) {
                m = "THE GROUND RUMBLES SOFTLY - " + std::to_string(regrown) + (regrown == 1 ? " DUG ROCK IS WHOLE AGAIN" : " DUG ROCKS ARE WHOLE AGAIN");
              } else if (k == kSpellTailwind) {
                windT = kTailwindSecs;
                m = "A GUST GATHERS AT YOUR BACK - RUN!";
              } else if (k == kSpellDream) {  // those near you (not spirits) wake happy tomorrow
                const int wake = hour < 6.f ? day : day + 1;
                village.dreamDay.resize(size_t(crowd->count()), -1);
                std::string first;
                for (int i = 0; i < crowd->count(); ++i)
                  if (!village.passed(i) && !crowd->body(i).hidden && village.spiritAt(i) < 0 && std::hypot(crowd->body(i).pos.x - me.x, crowd->body(i).pos.z - me.z) < kDreamRange) {
                    village.dreamDay[size_t(i)] = wake;
                    if (first.empty()) first = crowd->name(i);
                  }
                m = "SILVER DUST DRIFTS FROM YOUR HANDS - " + (dreamers == 1 ? first + " WILL DREAM SWEETLY TONIGHT" : std::to_string(dreamers) + " NEARBY WILL DREAM SWEETLY TONIGHT");
                if (talkLog) printf("sweet dreams: %d, waking day %d\n", dreamers, wake);
              } else if (k == kSpellFloat) {
                floatT = kFloatSecs; jumpPressed = true;
                m = "YOU FEEL LIGHT AS THISTLEDOWN - JUMP, AND DRIFT";
              } else {
                creatures.calm = kCalmSecs;
                m = "THE ANIMALS HEAR YOU - THEY WON'T RUN FROM YOU FOR A WHILE";
                if (petsOn) {  // the nearest pet has something to say
                  int best = -1; float bd = 15.f;
                  for (int p = 0; p < kPets; ++p) {
                    const Pet &pt = pets.pets[size_t(p)];
                    const float d = std::hypot(pt.x - me.x, pt.z - me.z);
                    if (d < bd) { bd = d; best = p; }
                  }
                  if (best >= 0) {
                    const Pet &pt = pets.pets[size_t(best)];
                    const std::string who = pt.yours() && !pt.name.empty() ? pt.name : pt.kind == kPetDog ? "The dog" : "The cat";
                    m = who + " says: \"" + petSpeaks(pt, uint32_t(day) * 2654435761u + uint32_t(village.casts)) + "\"";  // (as said: not in capitals)
                  }
                }
              }
              if (crowd && !reacted && k != kSpellHome) {  // the nearest villager who saw it reacts, by their nature
                int w = -1; float wd = 14.f;
                for (int i = 0; i < crowd->count(); ++i) {
                  const V3 b = crowd->body(i).pos;
                  const float d = std::hypot(b.x - me.x, b.z - me.z);
                  if (d < wd && !village.passed(i)) { wd = d; w = i; }
                }
                if (w >= 0) {
                  const int mt = magicTaste(villageCtx().traitOf(w));
                  crowd->react(w, mt > 0 ? kExprHappy : mt < 0 ? kExprCross : kExprSurprised, mt > 0 ? kGestClap : mt < 0 ? kGestShrug : kGestNone, 2.5f);
                  if (k != kSpellBeasts || m.rfind("THE ANIMALS", 0) == 0)  // (a pet's words stand alone)
                    m += std::string(" - ") + crowd->name(w) + (mt > 0 ? " CLAPS, DELIGHTED" : mt < 0 ? " LOOKS UNEASY" : " STARES");
                }
              }
              if (const int nl = village.spellLearnedNow(); nl >= 0) m += std::string(" - AND YOU'VE LEARNED A NEW SPELL: ") + kSpellName[nl];
              spellOpen = false;
            } else m = res == 1 ? std::string("YOU HAVEN'T LEARNED THAT SPELL YET")
                     : res == 2 ? "NOT ENOUGH POWER - IT COMES BACK OVERNIGHT"
                     : res == 4 ? (k == kSpellCall ? "NOBODY THERE TO CALL - FACE THE ONE YOU WANT" : "NOBODY NEAR ENOUGH TO CAST IT ON")
                     : res == 7 ? std::string(crowd->name(target)) + " IS RIGHT BESIDE YOU ALREADY"
                     : res == 8 ? (callWho >= 0 ? std::string("SOMEONE IS ON THEIR WAY TO YOU ALREADY") : std::string(crowd->name(target)) + " HEARS YOU, BUT CAN'T COME JUST NOW")
                     : res == 5 ? "YOU HAVE NO HOME TO GO TO YET" : res == 6 ? "YOUR BAG IS FULL OF FLOWERS ALREADY"
                     : res == 9 ? (spellOn >= 0 && spellOn < crowd->count() ? std::string(crowd->name(spellOn)) + (k == kSpellSwap && crowd->age(spellOn) < 16.f ? " IS TOO YOUNG FOR THAT SPELL" : " IS OUT OF REACH OF IT") : std::string("THEY'RE OUT OF REACH OF IT"))
                     : k == kSpellUnearth ? "NOTHING DUG NEAR HERE TO MEND" : "NOTHING PICKED NEAR HERE TO GROW BACK";
            if (m.find(" says: \"") == std::string::npos) for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
            say(m, 3.5f);
            if (talkLog) printf("spell %d: %d power %d %s\n", k, res, village.power, m.c_str());
            }
          }
        }
        if (cookOpen && !brewPage && giveKey == 8 && int(cookList().size()) > 8) { cookPg = (cookPg + 1) % int((cookList().size() + 7) / 8); giveKey = -1; }  // 9: the next page
        if (cookOpen && !brewPage && giveKey >= 0) {
          const std::vector<int> cl = cookList();
          if (giveKey < 8 && cookPg * 8 + giveKey < int(cl.size())) {
            const int r = cl[size_t(cookPg * 8 + giveKey)], res = village.cook(r, nearFurn == kFurnStove);
            if (res == 0)
              for (WorkThing &w : workThings) if (w.shape == 18) w.amt = std::max(w.amt - 1.f, 0.f);  // a log on the fire
            std::string m = res == 0 ? std::string("COOKED A ") + kErrandItems[dishItem(r)][0]
                          : res == 1 ? "YOU NEED " + Village::recipeText(r) : std::string("NO ROOM FOR MORE ") + kErrandItems[dishItem(r)][1];
            for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
            say(m, 3.f);
            if (talkLog) printf("cook %d: %s\n", r, m.c_str());
          }
          giveKey = -1;
        }
        if (autoTalk && talkFrames == 1)
          for (int i = 0; i < crowd->count(); ++i)
            printf("npc %d %s age %.0f at %.1f %.1f %.1f wake %.1f bed %.1f\n", i, crowd->name(i), crowd->age(i), crowd->body(i).pos.x,
                   crowd->body(i).pos.y, crowd->body(i).pos.z, crowd->brain(i).wake, crowd->brain(i).bed);
        // What to say. E: hello, then "any news" (as before). While talking, 1-5 choose:
        // 1 what did you need, 2 any news, 3 what do you like, 4 give a gift (then 1-9 give), 5 goodbye.
        int ask = -1;  // 0 E, 1 need, 2 news, 3 like
        {  // moods, twice a second: their faces (a shy one meeting you is shy, whatever the mood)
          static float moodT = 0.f;
          moodT -= dt;
          if (moodT <= 0.f || animPaused) {
            moodT = 0.5f;
            const VillageCtx mc = villageCtx();
            moods.assign(size_t(crowd->count()), kMoodContent);
            for (int i = 0; i < crowd->count(); ++i) {
              const Mood md = village.mood(mc, i);
              moods[size_t(i)] = md.kind;
              int f = moodFace(md.kind);
              if (i == talkNpc && md.kind == kMoodContent && mc.traitOf(i) == kTraitShy && village.level(i) < 1) f = kExprShy;
              crowd->setMoodFace(i, f, village.sweet == i ? 4 : village.level(i));  // (4: your sweetheart)
            }
          }
        }
        auto caps = [](std::string m) { for (char &ch : m) ch = char(std::toupper((unsigned char)ch)); return m; };
        const VillageCtx soc = villageCtx();
        const bool festive = soc.festival >= 3 || soc.feast >= 3 || soc.midwinter >= 3;
        // Doing something together (kSoc act with villager w; invited: their idea): how it goes, both of you
        // react, and the longer ones (catch, a picnic, a song) start: they step to their place and it runs a while
        auto doSocial = [&](int w, int act, bool invited) {
          SocialResult r;
          const int act0 = act;
          const std::string actName = village.socName(soc, w, act);  // (before: holding the baby renames it)
          const int st0 = village.sweet == w ? village.sweetStage : -1;  // (romance: what it was before)
          const bool was = village.upset(w);
          village.social(soc, w, act, r, invited);
          if (!was && village.upset(w)) say(caps(std::string(crowd->name(w)) + " IS UPSET WITH YOU"), 3.5f);
          if (r.res == 0 && village.sweet >= 0 && village.sweet != w) {  // your sweetheart saw that (or will hear of it)
            const bool upset0 = village.upset(village.sweet);
            const int how = sweetSees(soc, w, act);
            if (!upset0 && village.upset(village.sweet)) say(caps(std::string(crowd->name(village.sweet)) + (how == 2 ? " HEARD ABOUT THAT - AND IS UPSET WITH YOU" : " SAW THAT - AND IS UPSET WITH YOU")), 4.f);
          }
          talkText = r.line; talkT = kTalkHold;
          if (!r.toast.empty()) say(caps(r.toast), 4.f);
          if (act == kSocVows && r.res == 0)  // renewing your vows: those about clap and cheer
            for (int i = 0; i < crowd->count(); ++i) {
              if (i == w || village.passed(i) || crowd->body(i).hidden) continue;
              V3 dv = crowd->body(i).pos - me; dv.y = 0.f;
              if (len(dv) < 25.f) crowd->react(i, kExprHappy, i % 3 ? kGestClap : kGestCheer, 4.f);
            }
          if (act == kSocIntroduce && r.res != 2 && !r.group.empty()) {  // whom you introduced: their side of it
            const int o = r.group[0];
            crowd->react(o, r.npcExpr, r.res == 0 ? (r.npcGest == kGestLaugh ? kGestLaugh : kGestWave) : kGestNod, 3.f);
            crowd->setFriends(w, village.friendsOf(soc, w)); crowd->setFriends(o, village.friendsOf(soc, o));
            if (talkLog) printf("group: introduced %s to %s (rel %d)\n", crowd->name(w), crowd->name(o), village.rel(soc, w, o));
          }
          if (act == kSocSpeech && r.res != 2) {  // your few words: everyone about takes it their way
            const int k = std::clamp(village.groupPick, 0, kSpeechKinds - 1);
            for (int a : r.group) if (a != w) crowd->react(a, k == kSpeechStory ? kExprLaugh : kExprHappy, k == kSpeechStory ? kGestLaugh : (a % 2 ? kGestClap : kGestCheer), 3.5f);
            for (int a : r.cool) if (a != w) crowd->react(a, kExprNeutral, kGestShrug, 2.f);
            if (talkLog) printf("group: speech '%s' - %zu loved it, %zu didn't\n", kSpeechName[k], r.group.size(), r.cool.size());
          }
          if (act == kSocJoinGame && r.res == 0) { talkT = 2.5f; talkBye = true; }  // (back to the game: off they run)
          std::vector<int> picnicExtra;  // a picnic with friends: a picnic, with more round the blanket
          if ((act == kSocGroupPicnic || act == kSocFamMeal) && r.res == 0) { picnicExtra = r.group; act = kSocPicnic; }
          if (act == kSocPlay && r.res == 0 && crowd->age(w) >= 5.f) act = kSocCatch;  // (playing with your child: catch, from five)
          if (act == kSocRead && r.res == 0) act = kSocStories;                       // (a story: sitting side by side)
          auto secs = [](int g) { return g == kGestDance ? 6.f : g == kGestHug ? 3.5f : g == kGestNone ? 2.f : 2.5f; };
          const float dur = r.res == 0 ? socialSecs(act) : 0.f;
          if (dur > 0.f) {
            if (together.act >= 0) { crowd->setActivity(together.who, false); crowd->setGestT(together.who, -1.f); }
            for (int e : together.extra) if (e >= 0) crowd->setActivity(e, false);
            together = Together{};
            together.act = act; together.who = w; together.dur = dur; together.from = me; together.won = r.won; together.orig = act0;
            const V3 np = crowd->body(w).pos;
            V3 d = np - me; d.y = 0.f;
            d = len(d) > 1e-3f ? norm(d) : V3{0.f, 0.f, 1.f};
            auto ground = [&](V3 p) { if (terrain) p.y = terrain->heightAt(p.x, p.z); else p.y = me.y; return p; };
            together.spirit = act == kSocPicnic ? village.spiritAt(w) : -1;
            if (together.spirit >= 0) {  // a spirit's own thing: they stay where they are; you sit down facing them
              together.spot = crowd->brain(w).spiritAt; together.ready = true; together.said = 1;
            } else if (act == kSocCatch) together.spot = ground(me + d * (village.gear & kGearRacket ? 5.f : 2.6f));  // (tennis: further apart)
            else if (act == kSocSlow) together.spot = ground(me + d * 0.5f);  // (a slow dance: close, facing you)
            else if (act == kSocSpar) together.spot = ground(me + d * 1.5f);  // (a spar: squared up, a stride apart)
            else if (act == kSocGame) {  // across a rug, facing each other, the board between
              together.spot = ground(me + d * 1.5f);
              together.rug = ground(me + d * 0.75f); together.rugYaw = std::atan2(-d.z, d.x);
            } else if (act == kSocStories || act == kSocCook) {  // side by side, facing the fire if one's near (else the camera)
              V3 f = V3{-std::sin(cam.yaw), 0.f, -std::cos(cam.yaw)};
              float best = 15.f;
              for (const V3 &fp : fires) { V3 e = fp - me; e.y = 0.f; if (len(e) < best && len(e) > 1.f) { best = len(e); f = norm(e); } }
              const V3 right{f.z, 0.f, -f.x};
              together.face = me + f * 4.f; together.spot = ground(me + right * (act == kSocStories ? 0.9f : 0.7f));
            }
            else if (act == kSocCuddle) {  // side by side on the grass, at your right, both facing the camera
              const V3 f = V3{-std::sin(cam.yaw), 0.f, -std::cos(cam.yaw)}, right{f.z, 0.f, -f.x};
              together.face = me + f * 4.f; together.spot = ground(me + right * 0.5f);
            } else if (act == kSocPicnic) {  // on a blanket, facing each other across it
              together.spot = ground(me + d * 1.9f);
              together.rug = ground(me + d * 0.95f); together.rugYaw = std::atan2(-d.z, d.x);
            } else {  // a song: side by side, facing the fire if there's one near, else you (the camera)
              V3 f = V3{-std::sin(cam.yaw), 0.f, -std::cos(cam.yaw)};
              float best = 15.f;
              for (const V3 &fp : fires) { V3 e = fp - me; e.y = 0.f; if (len(e) < best && len(e) > 1.f) { best = len(e); f = norm(e); } }
              together.face = me + f * 4.f;
              V3 side{f.z, 0.f, -f.x};
              if (dot(side, d) < 0.f) side = side * -1.f;
              together.spot = ground(me + side * 0.85f);
            }
            if (act == kSocPicnic && together.spirit < 0)  // friends along: at the blanket's sides (and a corner), facing in
              for (size_t k = 0; k < picnicExtra.size() && k < 3; ++k) {
                const V3 side{d.z, 0.f, -d.x};
                const V3 at = together.rug + (k == 0 ? side * 1.f + d * 0.3f : k == 1 ? side * -1.f + d * 0.3f : side * 1.f - d * 0.5f);
                const int e = picnicExtra[k];
                together.extra[k] = e;
                crowd->setActivity(e, true, ground(at), together.rug, true);
                crowd->react(e, kExprHappy, kGestNone, dur + 30.f);
                if (talkLog) printf("group: %s joins the picnic\n", crowd->name(e));
              }
            if (together.spirit < 0) crowd->setActivity(w, true, together.spot, act == kSocSing || act == kSocCuddle || act == kSocStories || act == kSocCook ? together.spot + (together.face - me) : me,
                                                    act == kSocPicnic || act == kSocCuddle || act == kSocGame || act == kSocStories);
            crowd->react(w, r.npcExpr, r.npcGest, dur + 30.f);  // (held until it's over)
            playerExpr = r.playerExpr; playerGest = r.playerGest; playerReactT = dur + 30.f; socialWho = w;
            if (act == kSocSing && crowd->playerEmote(kGestSing, me, festive) > 0) say("OTHERS JOIN IN THE SONG", 2.5f);
            talkT = 4.f;  // (their word, then the talk box makes way for the game)
            if (together.spirit >= 0) { talkT = 4.5f; talkBye = true; }  // (a spirit talks on as you sit: no choices meanwhile)
          } else {
            crowd->react(w, r.npcExpr, r.npcGest, secs(r.npcGest));
            playerExpr = r.playerExpr; playerGest = r.playerGest; playerReactT = secs(r.playerGest); socialWho = w;
            if (r.res == 0 && act == kSocDance) crowd->playerEmote(kGestDance, me, festive);  // (the others clap, or join in)
          }
          if (socDrama(act) && r.res == 1) {  // a row: a shove back, a new rival; a shove is seen
            if (r.shoved) say(caps(std::string(crowd->name(w)) + " SHOVES YOU"), 3.f);
            else if (r.rivalNow) say(caps(std::string(crowd->name(w)) + " IS NOW YOUR RIVAL"), 3.5f);
            if (act == kSocShove) {
              int saw = 0;
              for (int j = 0; j < crowd->count() && size_t(j) < village.mem.size(); ++j) {
                if (j == w || crowd->body(j).hidden || !village.mem[size_t(j)].talks || crowd->age(j) < 4.f) continue;
                V3 dj = crowd->body(j).pos - me; dj.y = 0.f;
                if (len(dj) > 14.f) continue;
                village.mem[size_t(j)].friendship = std::max(0, village.mem[size_t(j)].friendship - 3); ++saw;
                crowd->react(j, kExprSurprised, kGestNone, 2.f);
              }
              if (saw && !r.shoved) say(caps(std::string(r.rivalNow ? std::string(crowd->name(w)) + " IS NOW YOUR RIVAL - " : "") + (saw == 1 ? "SOMEONE SAW THAT" : "OTHERS SAW THAT")), 3.5f);
              if (talkLog) printf("drama: shoved %s, %d saw\n", crowd->name(w), saw);
            }
            if (r.rivalNow) crowd->setFriends(w, village.friendsOf(soc, w));
          }
          if (act == kSocHands && r.res == 0) {  // hand in hand: a walk, close beside you
            if (walkWho != w) {
              crowd->setPlayerHeading(V3{std::sin(cam.yaw), 0.f, std::cos(cam.yaw)}, true);
              crowd->setCompanion(w, true);
              if (crowd->companion(w)) { walkWho = w; walkT = 0.f; walkSayT = 25.f; walkFindT = 45.f; walkPois = 0; walkMet = 0; walkLine = day; }
            }
            if (walkWho == w) { walkHands = true; crowd->setCompanionGap(w, 0.56f); say(caps(std::string("HAND IN HAND WITH ") + crowd->name(w)), 3.f); }
            playerReactT = 0.f; socialWho = -1; talkT = 3.f;  // (their word, then off you go)
          }
          if (act == kSocNight && r.res == 0) { nightT = 0.f; nightWho = w; nightKind = 0; nightDone = false; talkT = 3.f; }
          if (act == kSocKiss && r.res == 0 && village.memoryOf(w, kMemKiss) && village.memoryOf(w, kMemKiss)->day == day && village.memoryOf(w, kMemKiss)->n == 1)
            say(caps(std::string("YOUR FIRST KISS WITH ") + crowd->name(w)), 3.5f);
          else if (act == kSocRomance && r.res == 0 && village.sweet == w)  // you're walking out together, or engaged
            say(caps(st0 < 0 ? "YOU AND " + std::string(crowd->name(w)) + " ARE SWEETHEARTS"
                     : st0 == kCourting ? "ENGAGED! THE WEDDING IS IN " + std::to_string(village.sweetWed - day) + " DAYS, AT 3 ON THE GREEN"
                     : std::string(crowd->name(w)) + " BLUSHES"), 4.f);
          else if (act == kSocPart && r.res == 1) say(caps("YOU AND " + std::string(crowd->name(w)) + " ARE FRIENDS AGAIN"), 3.5f);
          else if (socGroup(act0) || ((socParent(act0) || socSample(act0) || socClone(act0) || socCarry(act0)) && !r.toast.empty())) {}  // (group moments, a hair for the lab, a clone: their own toast, said above)
          else if (act == kSocFamily && r.res == 0) say("A BABY ON THE WAY - IN " + std::to_string(village.expecting.empty() ? Village::kExpectDays : village.expecting.back().due - day) + " DAYS", 4.f);
          else if (r.res == 0 && r.other >= 0) say(caps(std::string(crowd->name(w)) + " WILL MAKE IT UP WITH " + crowd->name(r.other)), 3.f);
          else if (r.res == 0 && r.food >= 0 && act == kSocCook) say(caps(std::string("YOU MADE ") + kErrandItems[r.food][0] + " WITH " + crowd->name(w)), 3.f);
          else if (r.res == 0 && act == kSocGarden) say(caps(std::string(crowd->name(w)) + " HELPED WATER YOUR GARDEN (" + std::to_string(r.count) + (r.count == 1 ? " BED)" : " BEDS)")), 3.f);
          else if (r.res == 0 && act == kSocPrank && r.target >= 0) say(caps(std::string("YOU AND ") + crowd->name(w) + " PRANKED " + crowd->name(r.target)), 3.f);
          else if (r.res == 0 && r.food >= 0) say(caps(std::string("YOU SHARED THE ") + kErrandItems[r.food][0]), 2.5f);
          else if (r.res == 0 && r.friendDelta > 0 && dur <= 0.f) say(std::string(crowd->name(w)) + " ENJOYED THAT", 2.5f);
          else if (r.res == 1 && r.friendDelta < 0 && !socDrama(act)) say("THAT DIDN'T GO DOWN WELL", 2.5f);
          else if (r.res == 1 && socDrama(act) && toastT <= 0.f) say(caps(std::string("A ROW WITH ") + crowd->name(w)), 2.5f);
          if (r.other >= 0) crowd->setFriends(r.other, village.friendsOf(soc, r.other)), crowd->setFriends(w, village.friendsOf(soc, w));
          if (talkLog) printf("talk %s (%s%s: %s, friendship %+d, mood %s): %s\n", crowd->name(w), actName.c_str(), invited ? ", their idea" : "",
                              r.res == 0 ? "went well" : r.res == 1 ? "went badly" : "not now", r.friendDelta, kMoodName[r.npcMood], r.line.c_str());
        };
        static const int socMenu = getenv("PVC_SOCMENU") ? atoi(getenv("PVC_SOCMENU")) : 0;  // test: open the social menu at page n (1: the first)
        if (autoTalk && socMenu > 0 && talkFrames == 70 && talkNpc >= 0) { socialMode = true; socialPage = std::min(socMenu - 1, socLast(talkNpc)); talkT = std::max(talkT, kTalkHold); }
        static const int talkSpell = getenv("PVC_TALKSPELL") ? atoi(getenv("PVC_TALKSPELL")) : 0;  // test: M while talking, then cast spell k on them
        if (autoTalk && talkSpell > 0 && talkFrames == 70 && talkNpc >= 0 && village.magicAwake()) {
          spellOpen = true; spellPg = 0; charmOpen = false; spellAim = -1; spellOn = talkNpc; talkNpc = -1; talkT = 0.f;
          socialMode = giftMode = askMode = proposing = false; spellPick = talkSpell - 1;
        }
        static const int autoSocial = getenv("PVC_AUTOSOCIAL") ? atoi(getenv("PVC_AUTOSOCIAL")) : 0;  // test: do something (1-13: kSoc + 1) after the first line
        if (autoTalk && autoSocial > 0 && talkFrames == 70 && talkNpc >= 0) {
          socialMode = true; socialPage = (autoSocial - 1) / kSocPage;
          village.socAlwaysGood = getenv("PVC_SOCGOOD") != nullptr;
          const std::vector<int> sh = shownActs(talkNpc, socialPage);
          giveKey = int(std::find(sh.begin(), sh.end(), autoSocial - 1) - sh.begin()); if (getenv("PVC_TALKLOG")) printf("autosocial: page %d, %zu shown, key %d\n", socialPage, sh.size(), giveKey);
        }
        if (talkPressed && socialMode) { socialMode = false; talkPressed = false; talkT = std::max(talkT, kTalkHold); }  // E: back to the choices
        if (talkNpc < 0) socialMode = false;
        static const int autoAbout = getenv("PVC_AUTOABOUT") ? atoi(getenv("PVC_AUTOABOUT")) : 0;  // test: ask about (1-5: kAsk + 1; 9: just open the page) after the first line
        if (autoTalk && autoAbout > 0 && talkFrames == 70 && talkNpc >= 0) { askMode = true; if (autoAbout <= kAskKinds) giveKey = autoAbout - 1; }
        if (talkPressed && askMode) { askMode = false; talkPressed = false; talkT = std::max(talkT, kTalkHold); }  // E: back to the choices
        // a date or an outing: where to (1-4), then at the place three moments, 1-3 each
        static const int autoDate = getenv("PVC_AUTODATE") ? atoi(getenv("PVC_AUTODATE")) : 0;  // test: ask them out to place n (1-4) after the first line
        static const char *autoDateChoice = getenv("PVC_DATECHOICE");  // test: the moments' choices, e.g. 123
        static const bool dateHere = getenv("PVC_DATEHERE") != nullptr;  // test: the place is where you stand
        if (autoTalk && autoDate > 0 && talkFrames == 70 && talkNpc >= 0) { dateMenu = true; giveKey = autoDate - 1; }
        if (talkNpc < 0) dateMenu = false;
        if (dateMenu && talkPressed) { dateMenu = false; talkPressed = false; talkT = std::max(talkT, kTalkHold); }  // E: back to the choices
        if (dateMenu && giveKey >= 0 && giveKey < kDatePlaces && !talkReq) {
          const int w = talkNpc, p = giveKey;
          giveKey = -1;
          const int can = walkWho >= 0 ? -1 : village.dateCan(soc, w, p);
          std::string line;
          if (can < 0) say("YOU'RE OUT WALKING WITH " + caps(crowd->name(walkWho)), 2.5f);
          else if (can > 0) say(Village::dateWhyNot(can), 2.5f);
          else {
            dateMenu = false;
            const bool rom = village.dateRomantic(soc, w);
            const bool yes = village.dateAsk(soc, w, p, line);
            talkText = line; talkT = kTalkHold;
            V3 spot = me;
            if (!dateHere && p == kDateWalk && terrain) {  // the nearest shore
              const float wl = terrain->waterLevel();
              bool found = false;
              for (float r = 8.f; r <= 400.f && !found; r += 8.f)
                for (int a = 0; a < 32 && !found; ++a) {
                  const float an = float(a) * 6.2831853f / 32.f, x = me.x + r * std::sin(an), z = me.z + r * std::cos(an), h = terrain->heightAt(x, z);
                  if (h > wl + 0.3f && h < wl + 1.4f) { spot = {x, h, z}; found = true; }
                }
            } else if (!dateHere && p == kDateStars && terrain) {  // the highest ground near
              float best = -1e30f;
              for (float x = -150.f; x <= 150.f; x += 10.f)
                for (float z = -150.f; z <= 150.f; z += 10.f) {
                  const float h = terrain->heightAt(me.x + x, me.z + z);
                  if (h > best) { best = h; spot = {me.x + x, h, me.z + z}; }
                }
            } else if (!dateHere && p == kDateDinner) spot = porch;
            else if (!dateHere && p == kDateDance) {
              float best = 1e30f;
              for (const V3 &f : fires) if (len(f - me) < best) { best = len(f - me); spot = f; }
            }
            if (yes) {
              crowd->setPlayerHeading(V3{std::sin(cam.yaw), 0.f, std::cos(cam.yaw)}, true);
              crowd->setCompanion(w, true);
              if (crowd->companion(w)) {
                dateWho = w; datePlace = p; dateStage = 1; dateK = dateScore = 0; dateSpot = spot; dateT = 0.f;
                say(caps(std::string(crowd->name(w)) + (rom ? " SAID YES - " : " IS COMING - ") + kDateWhere[p]), 3.5f);
                crowd->react(w, rom ? kExprShy : kExprHappy, kGestNod, 2.f);
                if (rom && village.sweet >= 0 && village.sweet != w) {  // out courting another: your sweetheart may hear of it
                  const bool upset0 = village.upset(village.sweet);
                  sweetSees(soc, w, kSocFlirt);
                  if (!upset0 && village.upset(village.sweet)) say(caps(std::string(crowd->name(village.sweet)) + " HEARD YOU ASKED " + crowd->name(w) + " OUT - AND IS UPSET WITH YOU"), 3.5f);
                }
              } else talkText = "Oh - not just now. Another night?";
            } else crowd->react(w, kExprCross, kGestShrug, 1.5f);
            if (talkLog) printf("date: asked %s to %s (%s): %s -> %s at %.1f %.1f %.1f\n", crowd->name(w), kDateName[p], rom ? "a date" : "an outing", yes ? "yes" : "no", line.c_str(), spot.x, spot.y, spot.z);
          }
        }
        if (dateMenu) giveKey = -1;
        if (dateWho >= 0 && dateStage >= 2) {  // the moments: 1-3; E leaves early
          const int w = dateWho;
          talkNpc = w; talkT = std::max(talkT, kTalkHold); talkReq = 0;
          if (autoDateChoice && dateStage == 2 && dateT > 1.5f && dateK < int(strlen(autoDateChoice))) giveKey = autoDateChoice[dateK] - '1';
          const bool leave = talkPressed || len(V3{me.x - dateSpot.x, 0.f, me.z - dateSpot.z}) > 14.f;
          talkPressed = false;
          bool done = false;
          if (leave) { dateScore -= 3; done = true; }
          else if (dateStage == 2 && giveKey >= 0 && giveKey < 3) {
            std::string line;
            const int sc = village.dateMoment(soc, w, datePlace, dateK, giveKey, line);
            dateScore += sc;
            talkText = line; dateStage = 3; dateT = 0.f;
            crowd->react(w, sc >= 2 ? (kDateMoments[datePlace][dateK].style[giveKey] == kStyleFunny ? kExprLaugh : kExprHappy) : sc >= 0 ? kExprNeutral : kExprCross,
                         sc >= 2 ? (kDateMoments[datePlace][dateK].style[giveKey] == kStyleFunny ? kGestLaugh : kGestNod) : sc >= 0 ? kGestNone : kGestShrug, 3.f);
            if (talkLog) printf("date moment %d: \"%s\" -> %d: %s\n", dateK + 1, kDateMoments[datePlace][dateK].opt[giveKey], sc, line.c_str());
          } else if (dateStage == 3 && dateT > 4.f) {
            if (++dateK >= 3) done = true;
            else { dateStage = 2; dateT = 0.f; talkText = std::string("*") + kDateMoments[datePlace][dateK].scene + "*"; }
          }
          giveKey = -1;
          dateT += dt;
          if (done) {
            std::string line;
            const bool rom = village.dateRomantic(soc, w);
            const int res = village.dateEnd(soc, w, datePlace, dateScore, line);
            talkText = line; talkT = 6.f;
            crowd->setActivity(w, false);
            crowd->react(w, res == 0 ? kExprHappy : res == 1 ? kExprHappy : kExprSad, res == 0 ? (rom ? kGestHug : kGestCheer) : res == 1 ? kGestWave : kGestNone, 3.f);
            static const char *kRes[3] = {"A WONDERFUL ", "A NICE ", "AN AWKWARD "};
            say(caps(std::string(kRes[res]) + (rom ? "DATE WITH " : "OUTING WITH ") + crowd->name(w)), 4.f);
            crowd->setFriends(w, village.friendsOf(soc, w));
            if (talkLog) printf("date: over with %s, score %d -> %s%s\n", crowd->name(w), dateScore, kRes[res], line.c_str());
            dateWho = -1; dateStage = 0;
          }
        }
        if (talkNpc < 0) askMode = false;
        if (askMode && giveKey >= 0 && !talkReq) {  // asking about their family, themselves, their friends, you, who's courting
          if (giveKey < kAskKinds) { ask = 10 + giveKey; askMode = false; }
          else if (giveKey == kAskKinds) {  // 6: say something of your own
            if (llm && llm->ready()) { typing = true; typeBuf.clear(); askMode = false; talkT = std::max(talkT, kTalkHold); }
            else say(llm ? "THE LANGUAGE MODEL IS STILL LOADING" : "TYPING NEEDS THE LANGUAGE MODEL", 3.f);
          }
          giveKey = -1;
        }
        static const char *autoSay = getenv("PVC_AUTOSAY");  // test: type this to them after the first line (| between lines: one each time they answer)
        static std::string autoSayLeft = [] { std::string s = autoSay ? autoSay : ""; for (char &c : s) if (c == ':') c = ' '; return s; }();  // (':' for a space, as in scripts)
        static int autoSayAt = 0;  // the frame for the next line (waits for the model to load, and for each answer)
        if (autoTalk && !autoSayLeft.empty() && talkFrames >= 70 && talkNpc >= 0 && talkReq == 0 && !typing && !chatSend && llm && llm->ready()) {
          if (talkFrames >= autoSayAt) {  // (the last one answered, and a moment to read it)
            const size_t bar = autoSayLeft.find('|');
            typeBuf = autoSayLeft.substr(0, bar); autoSayLeft = bar == std::string::npos ? "" : autoSayLeft.substr(bar + 1);
            chatSend = true; autoSayAt = talkFrames + 30;
          }
        }
        static const char *typeBox = getenv("PVC_TYPEBOX");  // test view: the typing line open with this typed (no model needed)
        if (autoTalk && typeBox && talkFrames == 70 && talkNpc >= 0) { typing = true; typeBuf = typeBox; for (char &c : typeBuf) if (c == ':') c = ' '; }
        if (talkNpc < 0) typing = false;
        if (typing) { talkT = std::max(talkT, kTalkHold); giveKey = -1; talkPressed = false; }
        if (chatSend) {
          chatSend = false;
          if (talkNpc >= 0 && !talkReq && llm && llm->ready()) {
            chatLine = chatSaid(typeBuf);
            chatToneNow = chatTone(chatLine);
            if (talkLog) printf("typed to %s: \"%s\" (tone: %s)\n", crowd->name(talkNpc), chatLine.c_str(), kToneName[chatToneNow]);
            // offering help, saying sorry, goodbye: what the talk menu's own choices do (1, 7, 5)
            if (chatToneNow == kToneHelp) ask = 1;
            else if (chatToneNow == kToneSorry && village.upset(talkNpc) && !crowd->atStall(talkNpc)) giveKey = 6;
            else if (chatToneNow == kToneBye) giveKey = 4;
            else ask = 20;
          }
          typeBuf.clear();
        }
        if (socialMode && giveKey == 8) { socialPage = socialPage >= socLast(talkNpc) ? 0 : socialPage + 1; giveKey = -1; talkT = std::max(talkT, kTalkHold); }  // 9: the next page
        if (socialMode && giveKey >= 0 && !talkReq) {  // doing something together: how it goes, and both of you react
          const std::vector<int> sh = shownActs(talkNpc, socialPage);
          const int act = giveKey < int(sh.size()) ? sh[size_t(giveKey)] : -1, w = talkNpc;
          giveKey = -1;
          if (act == kSocDate && !village.socialCan(soc, w, act)) { dateMenu = true; socialMode = false; talkT = std::max(talkT, kTalkHold); }
          else if (act == kSocLabCare && !village.socialCan(soc, w, act)) { labMenu = true; village.labPage = 0; socialMode = false; talkText = "Of course. Tell me what you'd like, and we'll see to it."; talkT = kTalkHold; labKeysPending = true; }
          else if (((act == kSocCompliment || act == kSocTease || socClone(act)) && !village.socialCan(soc, w, act)) || ((act == kSocSpeech || act == kSocTeach) && !village.socialCan(soc, w, act))) { topicAct = act; socialMode = false; talkT = std::max(talkT, kTalkHold); }
          else if (act >= 0) { doSocial(w, act, false); socialMode = false; }
        }
        // a compliment or a tease: on what (1-4: their looks, cooking, work, way with magic); E back to the choices
        static const int autoTopic = getenv("PVC_SOCTOPIC") ? atoi(getenv("PVC_SOCTOPIC")) : 0;  // test: the topic (1-4) when PVC_AUTOSOCIAL picks one
        if (talkNpc < 0) topicAct = -1;
        if (topicAct >= 0 && talkPressed) { topicAct = -1; socialMode = true; talkPressed = false; talkT = std::max(talkT, kTalkHold); }
        if (topicAct >= 0 && autoTopic > 0 && giveKey < 0 && !talkReq) giveKey = autoTopic - 1;
        if (topicAct >= 0 && giveKey >= 0 && giveKey < (socClone(topicAct) ? std::min(8, int(village.samples.size())) : kTopics) && !talkReq) {
          const int a = topicAct;
          topicAct = -1;
          if (socClone(a)) { countAct = a; countPick = giveKey; giveKey = -1; talkT = std::max(talkT, kTalkHold); }  // (a clone: then how many)
          else {
            village.socTopic = giveKey; giveKey = -1;
            if (talkLog) printf("social topic: %s\n", a == kSocSpeech ? kSpeechName[village.socTopic] : a == kSocTeach ? kKidSkillName[village.socTopic] : kTopicName[village.socTopic]);
            doSocial(talkNpc, a, false);
          }
        }
        if (topicAct >= 0) giveKey = -1;
        // a clone: how many at once (1-4; the makings for each); E back
        static const int autoCount = getenv("PVC_SOCCOUNT") ? atoi(getenv("PVC_SOCCOUNT")) : 1;  // test: how many clones when PVC_AUTOSOCIAL grows them
        if (talkNpc < 0) countAct = -1;
        if (countAct >= 0 && talkPressed) { countAct = -1; socialMode = true; talkPressed = false; talkT = std::max(talkT, kTalkHold); }
        if (countAct >= 0 && autoTopic > 0 && autoCount > 0 && giveKey < 0 && !talkReq) giveKey = std::min(autoCount, kCloneMax) - 1;  // (0: leave the question open)
        if (countAct >= 0 && giveKey >= 0 && giveKey < kCloneMax && !talkReq) {
          const int a = countAct;
          countAct = -1; village.socTopic = countPick; village.socCount = giveKey + 1; giveKey = -1;
          if (talkLog) printf("social topic: a sample, %d at once\n", village.socCount);
          doSocial(talkNpc, a, false);
        }
        if (countAct >= 0) giveKey = -1;
        // the lab's baby care: 1-5 change a choice (the staff say what it means); E done
        static const char *autoLabKeys = getenv("PVC_LABKEYS");  // test: the choices to press (e.g. 1122) when it opens
        if (talkNpc < 0 || (labMenu && village.labCareCan(villageCtx(), talkNpc))) labMenu = false;
        if (labMenu && labKeysPending) {
          labKeysPending = false;
          if (autoLabKeys) for (const char *q = autoLabKeys; *q; ++q) if (const std::vector<int> o = village.labCareOpts(villageCtx()); *q >= '1' && *q - '1' < int(o.size())) { talkText = village.labCareSet(villageCtx(), talkNpc, o[size_t(*q - '1')]); if (talkLog) printf("lab care %c: %s\n", *q, talkText.c_str()); }
        }
        if (labMenu && talkPressed && village.labPage == 1) { village.labPage = 0; talkPressed = false; talkT = std::max(talkT, kTalkHold); }  // (shaping: E back to the choices)
        else if (labMenu && talkPressed) { labMenu = false; talkPressed = false; talkT = std::max(talkT, kTalkHold); socialMode = true; }
        if (labMenu && giveKey >= 0 && giveKey < village.labCareRows(villageCtx()) && !talkReq) {
          talkText = village.labCareSet(villageCtx(), talkNpc, village.labCareOpts(villageCtx())[size_t(giveKey)]); talkT = kTalkHold;
          if (talkLog) printf("lab care %d: %s\n", giveKey + 1, talkText.c_str());
          giveKey = -1;
        }
        if (!village.labToast.empty()) { say(village.labToast, 4.5f); if (talkLog) printf("lab: %s\n", village.labToast.c_str()); village.labToast.clear(); }  // (a baby begun)
        if (labMenu) giveKey = -1;
        // their suggestion (they came over to you): 1 yes, 2 no thanks; E talks instead
        if (proposing && (talkNpc != proposeWho || talkT <= 0.f)) proposing = false;
        static const int autoPropose = getenv("PVC_AUTOPROPOSE") ? atoi(getenv("PVC_AUTOPROPOSE")) : 0;  // test: answer their suggestion (1 yes, 2 no) a moment after
        static float proposedT = 0.f;
        proposedT = proposing ? proposedT + dt : 0.f;
        if (proposing && autoPropose > 0 && proposedT > 1.5f && giveKey < 0) giveKey = autoPropose - 1;
        if (proposing && talkPressed) proposing = false;
        if (proposing && giveKey >= 0 && !talkReq && isLifeAsk(proposeAct)) {  // their life: your answer (advice: 1-4; else 1 yes, 2 no)
          const int w = proposeWho, nOpt = int(village.lifeAskOpts(proposeAct, soc, w).size());
          if (giveKey < nOpt) {
            const Village::AskResult ar = village.lifeAnswer(soc, w, proposeAct, giveKey);
            talkText = ar.line; talkT = kTalkHold; proposing = false;
            if (proposeAct == kAskIntro) { const int v = village.mem[size_t(w)].impress; crowd->react(w, v >= 2 ? kExprLaugh : v >= 0 ? kExprHappy : kExprCross, v >= 2 ? kGestLaugh : v >= 0 ? kGestNod : kGestShrug, 2.f); }  // (how you met)
            else if (proposeAct == kAskQuestion) crowd->react(w, ar.good ? kExprHappy : kExprNeutral, ar.good ? kGestNod : kGestShrug, 2.f);  // (a question: interested either way)
            else if (proposeAct == kAskJoin) {  // joining a chat: the one you sided with cheers; a joke that lands, both laugh
              const int j = village.joinJ, win = giveKey == 1 ? j : w, lose = giveKey == 1 ? w : j;
              if (giveKey <= 1) { crowd->react(win, kExprLaugh, kGestCheer, 2.5f); crowd->react(lose, kExprNeutral, kGestShrug, 2.f); }
              else { crowd->react(w, ar.good ? kExprLaugh : kExprNeutral, ar.good ? kGestLaugh : kGestShrug, 2.5f); crowd->react(j, ar.good ? kExprLaugh : kExprNeutral, ar.good ? kGestLaugh : kGestShrug, 2.5f); }
            }
            else crowd->react(w, ar.good ? (proposeAct == kAskAdvice ? kExprHappy : kExprLaugh) : kExprSad, ar.good ? (proposeAct == kAskAdvice ? kGestNod : kGestCheer) : kGestShrug, 2.5f);
            if (!ar.toast.empty()) say(caps(ar.toast), 4.f);
            if (talkLog) printf("talk %s (%s, answer %d): %s%s%s\n", crowd->name(w), kAskWhat[proposeAct - kAskAdvice], giveKey + 1, talkText.c_str(),
                                ar.toast.empty() ? "" : " | ", ar.toast.c_str());
          }
          giveKey = -1;
        }
        if (proposing && giveKey >= 0 && !talkReq) {
          const int w = proposeWho;
          if (giveKey == 0) doSocial(w, proposeAct, true);
          else if (giveKey == 1 && proposeAct == kSocRomance) {  // no to being asked out (or to marry): gently taken
            talkText = village.romanceDeclined(soc, w); talkT = kTalkHold;
            crowd->react(w, kExprShy, kGestNod, 2.5f);
            if (talkLog) printf("talk %s (declined %s): %s\n", crowd->name(w), village.romanceName(w), talkText.c_str());
          } else if (giveKey == 1 && proposeAct == kSocFamily) {  // not yet, to a family
            talkText = village.familyDeclined(soc, w); talkT = kTalkHold;
            crowd->react(w, kExprShy, kGestNod, 2.5f);
          } else if (giveKey == 1 && proposeAct == kSocArgue) {  // a rival's row: you walk away
            talkText = village.mem[size_t(w)].rival == 2 ? "That's right, walk away. You'll lose them anyway." : "Running off? Typical."; talkT = 3.f; talkBye = true;
            crowd->react(w, kExprCross, kGestNone, 2.f);
            if (talkLog) printf("talk %s (walked away from a row): %s\n", crowd->name(w), talkText.c_str());
          } else if (giveKey == 1) {
            const bool was = village.upset(w);
            village.declined(soc, w, proposeAct);
            if (!was && village.upset(w)) say(caps(std::string(crowd->name(w)) + " IS UPSET WITH YOU"), 3.5f);
            talkText = village.level(w) >= 2 ? "Oh. Another time, then." : "Ah - no matter. Another time!"; talkT = kTalkHold;
            crowd->react(w, kExprSad, kGestShrug, 2.f);
            if (talkLog) printf("talk %s (declined %s): %s\n", crowd->name(w), kSocName[proposeAct], talkText.c_str());
          }
          if (giveKey <= 1) proposing = false;
          giveKey = -1;
        }
        // Z: an emote, 1-8 (the villagers about look over; those who know you answer it, or join in)
        if (emoteMode && (talkNpc >= 0 || bookOpen)) emoteMode = false;
        if (emoteMode && talkPressed) { emoteMode = false; talkPressed = false; }
        static const int autoEmote = getenv("PVC_EMOTE") ? atoi(getenv("PVC_EMOTE")) : 0;  // test: emote k (1-8; 9-13 the second page) on frame 60
        if (autoEmote > 0 && talkFrames == 60) { emoteMode = true; emotePage = autoEmote > 8; giveKey = autoEmote > 8 ? autoEmote - 9 : autoEmote - 1; }
        static const bool emoteMenu2 = getenv("PVC_EMOTEPAGE") != nullptr;  // test view: the emote menu open at its second page
        if (emoteMenu2 && talkFrames == 60) { emoteMode = true; emotePage = 1; }
        static const int autoWaveBack = getenv("PVC_WAVEBACK") ? atoi(getenv("PVC_WAVEBACK")) : 0;  // test: answer the first greeting with emote k (as PVC_EMOTE)
        if (talkLog && talkFrames == 30) { const VillageCtx yc = villageCtx(); printf("you, as villagers see you: carrying %s (use %d), odd %d, wet %d\n", yc.youCarryName.empty() ? "nothing" : yc.youCarryName.c_str(), yc.youCarry, yc.youOdd, int(yc.youWet));
          printf("near you:"); for (size_t k = 0; k < yc.nearYou.size(); ++k) printf(" %s%s", crowd->name(yc.nearYou[k]), yc.nearFree[k] ? "" : "(busy)");
          printf("%s\n", yc.gathering ? " - a gathering" : ""); }
        if (crowd) if (const int g = crowd->takeGreeting(); g >= 0) {
          waveWho = g; waveT = 6.f;
          if (talkLog) printf("greeted by %s\n", crowd->name(g));
          static bool wavedBack = false;
          if (autoWaveBack > 0 && !wavedBack && talkNpc < 0) { wavedBack = true; emoteMode = true; emotePage = autoWaveBack > 8; giveKey = autoWaveBack > 8 ? autoWaveBack - 9 : autoWaveBack - 1; }
        }
        waveT = std::max(0.f, waveT - dt);
        if (emoteMode && giveKey == 8) { emotePage ^= 1; giveKey = -1; }  // 9: the other page
        if (!emoteMode && !emoteMenu2) emotePage = 0;
        if (emoteMode && giveKey >= 0) {
          if (giveKey < (emotePage ? 5 : 8)) {
            static const int kEm[2][8] = {{kGestWave, kGestCheer, kGestDance, kGestClap, kGestLaugh, kGestBow, kGestShrug, kGestThink},
                                          {kGestKiss, kGestBeckon, kGestNod, kGestArgue, kGestSing}};
            static const int kEmFace[2][8] = {{kExprHappy, kExprLaugh, kExprLaugh, kExprHappy, kExprLaugh, kExprNeutral, kExprNeutral, kExprNeutral},
                                              {kExprShy, kExprHappy, kExprNeutral, kExprCross, kExprHappy}};
            const int gk = kEm[emotePage][giveKey];
            playerExpr = kEmFace[emotePage][giveKey]; playerGest = gk; playerReactT = gk == kGestDance ? 6.f : gk == kGestThink || gk == kGestSing ? 3.f : 2.2f; socialWho = -1;
            if (gk == kGestBeckon) {  // beckon: the friend you face (within 15 m) comes over
              int best = -1; float bd = 1e30f;
              const V3 fw{std::sin(cam.yaw), 0.f, std::cos(cam.yaw)};
              for (int i = 0; i < crowd->count(); ++i) {
                V3 d = crowd->body(i).pos - me; d.y = 0.f;
                const float l = len(d);
                if (l < 2.5f || l > 15.f || crowd->body(i).hidden || village.level(i) < 1 || village.spiritAt(i) >= 0 || dot(d, fw) < 0.75f * l) continue;
                if (l < bd) { bd = l; best = i; }
              }
              if (best >= 0 && callWho < 0 && crowd->canCome(best)) {
                crowd->setApproach(best, true); callWho = best; callT = 0.f; callBeckon = true;
                crowd->react(best, kExprHappy, kGestNod, 1.2f);
                say(caps(std::string(crowd->name(best)) + " SEES YOU BECKON, AND COMES OVER"), 2.5f);
              } else say(best >= 0 ? caps(std::string(crowd->name(best)) + " CAN'T COME JUST NOW") : std::string("NO FRIEND THERE TO BECKON - FACE THEM"), 2.5f);
              if (talkLog) printf("beckon: %s%s\n", best >= 0 ? crowd->name(best) : "nobody", best >= 0 && callWho == best ? " (comes)" : best >= 0 ? " (can't come)" : "");
            }
            if (waveT > 0.f && waveWho >= 0 && (gk == kGestWave || gk == kGestCheer || gk == kGestBow || gk == kGestKiss || gk == kGestNod) &&
                std::hypot(crowd->body(waveWho).pos.x - me.x, crowd->body(waveWho).pos.z - me.z) < 25.f) {  // answering their wave (or kiss)
              const int w = waveWho;
              waveT = 0.f; waveWho = -1;
              const bool sw = village.sweet == w;
              crowd->react(w, gk == kGestKiss && sw ? kExprShy : kExprLaugh, gk == kGestKiss && sw ? kGestKiss : kGestLaugh, 1.8f);
              if (size_t(w) < village.mem.size() && village.mem[size_t(w)].wavedDay != day) {
                village.mem[size_t(w)].wavedDay = day;
                village.mem[size_t(w)].friendship = std::min(100, village.mem[size_t(w)].friendship + 1);
              }
              say(caps(std::string(crowd->name(w)) + (gk == kGestKiss ? (sw ? " CATCHES YOUR KISS, AND BLOWS ONE BACK" : " LAUGHS AND BLUSHES") : " SMILES - YOU ANSWERED THEIR WAVE")), 2.5f);
              if (talkLog) printf("answered %s's greeting (emote %d)\n", crowd->name(w), gk);
            }
            const int n = crowd->playerEmote(gk, me, festive);
            if (n > 0 && (gk == kGestDance || gk == kGestCheer)) say(n == 1 ? "SOMEONE JOINS IN" : std::to_string(n) + " VILLAGERS JOIN IN", 2.f);
            if (gk == kGestDance && partyNow && std::hypot(me.x - partyAt.x, me.z - partyAt.z) < 10.f) ++village.partyDanced;  // (dancing at your party)
            else if (n > 0 && (gk == kGestWave || gk == kGestBow)) say(n == 1 ? "SOMEONE ANSWERS YOU" : std::to_string(n) + " VILLAGERS ANSWER YOU", 2.f);
            if (talkLog) printf("emote %d: %d villagers react\n", giveKey + 1, n);
            emoteMode = false; emotePage = 0;
          }
          giveKey = -1;
        }
        // I: use what's in your hands (wardrobe.hpp itemUse)
        static const int autoUse = getenv("PVC_AUTOUSE") ? atoi(getenv("PVC_AUTOUSE")) : 0;  // test: press I on frame autoUse
        if (autoUse > 0 && talkFrames == autoUse) useKey = true;
        const int useWho = talkNpc >= 0 ? talkNpc : nearNpc;
        if (useKey && (village.gear & kGearHealer) && useWho >= 0 && village.spiritAt(useWho) < 0) {  // a healer's things: see to whoever's by you
          useKey = false;
          TalkSpecial ts;
          if (village.tend(villageCtx(), useWho, ts)) {
            if (talkNpc != useWho) talkLine = 0;
            talkNpc = useWho; talkText = ts.written; talkT = kTalkHold; giftMode = socialMode = askMode = false;
            playerGest = kGestWave; playerReactT = 1.5f;
            if (talkLog) printf("use: tend %s: %s\n", crowd->name(useWho), talkText.c_str());
          }
        }
        if (useKey && carryUse(charParams) == kUseRacket && useWho >= 0) {
          useKey = false; say(std::string("TALK TO ") + caps(crowd->name(useWho)) + " AND CHOOSE PLAY TENNIS", 2.5f);
        }
        if (useKey) {
          useKey = false;
          switch (carryUse(charParams)) {
            case kUseHammer: useT = 2.4f; say("YOU HAMMER AWAY", 1.5f); break;
            case kUseMusic: {
              playerExpr = kExprHappy; playerGest = kGestSing; playerReactT = 6.f; socialWho = -1;
              const int n = crowd->playerEmote(kGestDance, me, true);  // (those about dance to it, as at a festival)
              say(n == 0 ? "YOU PLAY A TUNE" : n == 1 ? "YOU PLAY - SOMEONE DANCES TO IT" : "YOU PLAY - " + std::to_string(n) + " VILLAGERS DANCE TO IT", 2.5f);
              if (partyNow && std::hypot(me.x - partyAt.x, me.z - partyAt.z) < 10.f) ++village.partyDanced;  // (music at your party)
              if (talkLog) printf("use: music, %d dance\n", n);
              break;
            }
            case kUseMagic:
              if (village.magicAwake()) { spellOpen = true; spellPg = 0; charmOpen = false; }
              else say("THE SCEPTRE SITS QUIET IN YOUR HAND - THE MAGIC ISN'T AWAKE IN YOU YET", 3.f);
              break;
            case kUseBow: case kUseMelee: {  // hunting: a bow shoots along your view; a blade drives wolves off, or takes what's in reach
              const bool bow = carryUse(charParams) == kUseBow;
              const V3 f{std::sin(cam.yaw), 0.f, std::cos(cam.yaw)};
              playerGest = kGestWave; playerReactT = 1.2f;
              int fled = 0;
              if (!bow) { float wd = 1e30f; creatures.stalking(me.x, me.z, &wd); fled = wd < 14.f ? creatures.scare(me.x, me.z, 14.f) : 0; }
              if (!bow && fled == 0)  // (no wolves stalking: any close by at all)
                for (const Creature &c : creatures.all) if (c.kind == kWolf && c.out && std::hypot(c.x - me.x, c.z - me.z) < 10.f) { fled = creatures.scare(me.x, me.z, 10.f); break; }
              if (fled > 0) {
                ++village.wolvesOff;
                { const VillageCtx wc = villageCtx(); const int g = village.hereGroup(wc); village.repAdd(kRepBrave, 6.f * float(fled), g); village.deed(wc, kDeedWolves, -1, -1, g); }
                say(fled == 1 ? "YOU DRIVE THE WOLF OFF - IT RUNS FOR THE TREES" : "YOU DRIVE THE WOLVES OFF - THEY RUN FOR THE TREES", 3.f);
                if (talkLog) printf("use: drove %d wolves off\n", fled);
                break;
              }
              const int hit = creatures.hunt(me.x, me.z, f.x, f.z, bow ? 38.f : 2.4f, bow ? 0.06f : 0.6f);
              if (hit < 0) { say(bow ? "THE ARROW FLIES WIDE" : "A FEW PRACTICE SWINGS", 1.5f); break; }
              const bool deer = creatures.all[size_t(hit)].kind == kDeer;
              const int meat = std::min(deer ? 2 : 1, std::max(0, village.bagMax() - village.bag[kItemMeat]));
              const int hide = deer && village.bag[kItemHide] < village.bagMax() ? 1 : 0;
              village.bag[kItemMeat] += meat; village.bag[kItemHide] += hide; ++village.hunted;
              village.repAdd(kRepBrave, deer ? 2.f : 1.f, village.hereG);
              say(std::string(deer ? "A DEER" : "A RABBIT") + (meat + hide == 0 ? " - BUT YOUR BAG HAS NO ROOM" : meat == 0 ? " - A HIDE" : hide ? " - MEAT AND A HIDE" : " - MEAT FOR THE POT"), 3.f);
              if (talkLog) printf("use: hunted a %s, meat %d hide %d\n", deer ? "deer" : "rabbit", meat, hide);
              break;
            }
            case kUseNone: say("NOTHING IN YOUR HANDS TO USE", 2.f); break;
            default: playerGest = kGestWave; playerReactT = 1.2f; say("A FEW PRACTICE SWINGS", 1.5f); break;
          }
        }
        // something together that takes a while: on until it's done or you walk off
        if (together.act >= 0) {
          const int w = together.who;
          V3 mv = me - together.from; mv.y = 0.f;
          V3 nd = crowd->body(w).pos - together.spot; nd.y = 0.f;
          if (!together.ready && (len(nd) < 0.35f || (together.wait += dt) > 4.f)) together.ready = true;
          if (together.ready) together.t += dt;
          if (together.spirit >= 0 && together.said < 4 && together.t >= 4.5f * float(together.said)) {  // a spirit talks on: the next of its lines
            talkNpc = w; talkText = kSpiritActSays[together.spirit][together.said++]; talkT = 4.5f; talkBye = true;
            talkReq = 0; giftMode = false; socialMode = false; askMode = false; swapK = -1;
            if (talkLog) printf("together: %s says: %s\n", crowd->name(w), talkText.c_str());
          }
          const bool walked = len(mv) > (together.spirit >= 0 ? 1.6f : 0.8f) || crowd->body(w).hidden;  // (a spirit's: sitting on a shore's slope drifts a little)
          if (together.t >= together.dur || walked) {
            const char *nm = crowd->name(w);
            if (!walked && together.orig == kSocFamMeal) say("A LOVELY MEAL WITH THE FAMILY", 3.f);
            else if (!walked && together.orig == kSocRead) say(caps(std::string("YOU READ A STORY TO ") + nm), 3.f);
            else if (!walked && together.orig == kSocPlay) say(caps(std::string("A GOOD GAME OF CATCH WITH ") + nm), 3.f);
            else if (!walked) say(caps(together.spirit >= 0 ? std::string(kSpiritActDone[together.spirit]) + nm
                                  : together.act == kSocCatch ? std::string(village.gear & kGearRacket ? "A GOOD GAME OF TENNIS WITH " : "A GOOD GAME OF CATCH WITH ") + nm : together.act == kSocPicnic ? std::string("A LOVELY PICNIC WITH ") + nm + (together.extra[0] >= 0 ? " AND FRIENDS" : "")
                                  : together.act == kSocCuddle ? std::string("A CUDDLE WITH ") + nm : together.act == kSocSlow ? std::string("A SLOW DANCE WITH ") + nm
                                  : together.act == kSocGame ? std::string("A BOARD GAME WITH ") + nm + (together.won == 1 ? " - YOU WON" : together.won == 2 ? " - A DRAW" : " - " + std::string(nm) + " WON")
                                  : together.act == kSocSpar ? std::string("A GOOD SPAR WITH ") + nm + (together.won == 1 ? " - YOU WON" : " - " + std::string(nm) + " WON")
                                  : together.act == kSocStories ? std::string("STORIES BY THE FIRE WITH ") + nm : together.act == kSocCook ? std::string("YOU COOKED TOGETHER WITH ") + nm
                                  : std::string("YOU SANG TOGETHER WITH ") + nm), 3.f);
            if (talkLog && walked) printf("together: moved %.2f m, hidden %d\n", len(mv), int(crowd->body(w).hidden));
            if (talkLog) printf("together: %s with %s %s after %.1f s\n", village.socName(soc, w, together.act), nm, walked ? "stopped" : "done", together.t);
            crowd->setActivity(w, false); crowd->setGestT(w, -1.f);
            crowd->react(w, kExprHappy, kGestNone, 0.f);
            for (int e : together.extra) if (e >= 0) { crowd->setActivity(e, false); crowd->react(e, kExprHappy, kGestNone, 0.f); }
            playerReactT = 0.f; socialWho = -1;
            together = Together{}; ballLeg = -1;
          } else {
            playerReactT = std::fmax(playerReactT, 1.f);
            if (together.act == kSocCatch) {  // in step: you throw first, they half a throw later; before they're in place, both ready
              crowd->setGestT(w, together.ready ? together.t + 0.5f * kCatchCycle : 1.5f);
              V3 nh[2] = {handW[0], handW[1]};
              crowd->handAt(w, 0, nh[0]); crowd->handAt(w, 1, nh[1]);
              const V3 myMid = (handW[0] + handW[1]) * 0.5f, theirMid = (nh[0] + nh[1]) * 0.5f;
              const float u = std::fmod(together.t, kCatchCycle), half = 0.5f * kCatchCycle;
              const int leg = !together.ready ? -1 : u < kCatchToss ? 0 : u < half ? 1 : u < half + kCatchToss ? 2 : 3;
              if (leg != ballLeg && (leg == 1 || leg == 3)) ballFrom = ballP;  // (let go: it flies from where it left the hand)
              ballLeg = leg;
              auto fly = [&](V3 a, V3 b, float f) { return a + (b - a) * f + V3{0.f, 0.75f * 4.f * f * (1.f - f), 0.f}; };
              ballP = leg < 0 ? myMid : leg == 0 ? handW[1] : leg == 2 ? nh[1]
                    : leg == 1 ? fly(ballFrom, theirMid, std::fmin((u - kCatchToss) / kCatchFly, 1.f))
                               : fly(ballFrom, myMid, std::fmin((u - half - kCatchToss) / kCatchFly, 1.f));
            }
          }
        }
        {  // villagers among themselves: who their friends are (now and then), and the chats they stop for
          static float relT = 0.f;
          if ((relT -= dt) <= 0.f || animPaused) {
            relT = 5.f;
            for (int i = 0; i < crowd->count(); ++i) crowd->setFriends(i, village.friendsOf(soc, i));
          }
          static std::vector<std::pair<int, int>> mt;
          static int meetA = -1, meetB = -1;  // test: villagers a and b stop to talk at once (PVC_MEET=a,b)
          if (getenv("PVC_MEET") && meetA < 0 && sscanf(getenv("PVC_MEET"), "%d,%d", &meetA, &meetB) == 2) crowd->startMeet(meetA, meetB);
          crowd->takeMeets(mt);
          static const bool forceQuarrel = getenv("PVC_QUARREL") && atoi(getenv("PVC_QUARREL"));  // test: every chat a quarrel
          for (auto [i, j] : mt) {
            int r = village.chatTogether(soc, i, j);
            if (forceQuarrel && r == 0) { village.quarrels.push_back(Village::Quarrel{std::min(i, j), std::max(i, j), day}); village.addGossip(kGossipQuarrel, i, j, day); r = 1; }
            crowd->meetResult(i, j, r == 1);
            if (r == 0 && village.partnerOf(soc, i) == j) {  // sweethearts: a hug, a kiss, by turns
              const int g = (talkHash(uint32_t(frameCounter) + uint32_t(i) * 31u) & 1u) ? kGestKiss : kGestHug;
              crowd->react(i, kExprHappy, g, 2.5f); crowd->react(j, kExprHappy, g, 2.5f);
            }
            if (r == 1) {
              crowd->setFriends(i, village.friendsOf(soc, i)); crowd->setFriends(j, village.friendsOf(soc, j));
              V3 d = crowd->body(i).pos - me; d.y = 0.f;
              if (len(d) < 20.f) say(caps(std::string(crowd->name(i)) + " AND " + crowd->name(j) + (village.partnerOf(soc, i) == j ? " ARE HAVING A LOVERS' TIFF" : " ARE QUARRELLING")), 3.f);
            }
            if (talkLog || getenv("PVC_NPCLOG")) printf("chat: %s and %s %s (now %d)\n", crowd->name(i), crowd->name(j), r == 1 ? "quarrel" : r == 0 ? "get on" : "won't talk", village.rel(soc, i, j));
          }
        }
        if (swapNpc >= 0) {  // the body swap: till dawn (or they're gone); their look kept up with yours
          const int w = swapNpc;
          if ((day > swapDay && hour >= 6.f) || day > swapDay + 1 || village.passed(w) || w >= crowd->count()) {
            if (w < crowd->count()) crowd->setLook(w, swapTheirs);
            if (!village.passed(w)) village.swapEnded(w);
            swapNpc = -1; resetAccum = true;
            say(caps("THE SPELL WEARS OFF - YOU'RE YOURSELF AGAIN, AND " + std::string(crowd->name(w)) + " HAS THEIR OWN FACE BACK"), 3.f);
            if (talkLog) printf("swap: worn off\n");
          } else {
            if (memcmp(&crowd->params(w), &swapSet, sizeof swapSet)) swapTheirs = crowd->params(w);  // (their look moved on: growing old)
            if (memcmp(&swapSet, &youWear, sizeof swapSet) || memcmp(&crowd->params(w), &swapSet, sizeof swapSet)) { swapSet = youWear; crowd->setLook(w, swapSet); }
          }
        }
        if (callWho >= 0) {  // come hither: on their way to you
          const int w = callWho;
          callT += dt;
          if (crowd->approached(w) && talkNpc < 0 && together.act < 0) {
            crowd->setApproach(w, false); callWho = -1;
            talkNpc = w; talkText = callBeckon ? (talkHash(uint32_t(frameCounter) + uint32_t(w)) & 1u ? "You waved me over? Here I am - what is it?" : "You called? What's on your mind?")
                                               : village.calledLine(villageCtx(), w);
            callBeckon = false; talkT = kTalkHold; talkLine = 1; talkReq = 0;
            giftMode = false; socialMode = false; askMode = false; swapK = -1;
            crowd->react(w, kExprHappy, kGestWave, 1.5f);
            if (talkLog) printf("called %s: %s\n", crowd->name(w), talkText.c_str());
          } else if (callT > 90.f || crowd->body(w).hidden || village.passed(w) || !crowd->approaching(w)) {
            crowd->setApproach(w, false); callWho = -1; callBeckon = false;
            say(caps(std::string(crowd->name(w)) + " COULDN'T FIND THE WAY TO YOU"), 3.f);
            if (talkLog) printf("call: %s gives up\n", crowd->name(w));
          }
        }
        {  // the children's games: now and then (by day, dry) children out together start a game of tag or hide and seek
          KidGame &kg = kidGame;
          static const int forceGame = getenv("PVC_KIDGAME") ? atoi(getenv("PVC_KIDGAME")) : 0;  // test: start this game (1 tag, 2 hide and seek) at once
          auto ground = [&](V3 p) { if (terrain) p.y = terrain->heightAt(p.x, p.z); return p; };
          auto rnd = [&](uint32_t k) { return float(talkHash(uint32_t(frameCounter) * 2654435761u + k * 97u) % 10000u) / 10000.f; };
          auto endGame = [&](float cool) {
            for (int k : kg.kids) if (k >= 0 && k < crowd->count()) { crowd->setActivity(k, false); crowd->setActRun(k, false); }
            if (talkLog && kg.kind) printf("kids: the game ends after %.0f s\n", kg.t);
            kg = KidGame{}; kg.cool = cool;
          };
          auto hideSpots = [&]() {  // the hiders scatter 7-11 m out; the seeker counts at the middle, facing away
            kg.spot.assign(kg.kids.size(), kg.c);
            for (size_t q = 0; q < kg.kids.size(); ++q) {
              if (int(q) == kg.it) continue;
              const float a = 6.2831853f * (float(q) / float(kg.kids.size()) + 0.3f * rnd(uint32_t(q))), r = 7.f + 4.f * rnd(uint32_t(q) + 50u);
              kg.spot[q] = ground(kg.c + V3{std::cos(a), 0.f, std::sin(a)} * r);
              crowd->setActivity(kg.kids[q], true, kg.spot[q], kg.c, false); crowd->setActRun(kg.kids[q], true);
            }
            const int sk = kg.kids[size_t(kg.it)];
            crowd->setActivity(sk, true, kg.c, kg.c + V3{1.f, 0.f, 0.f} * 5.f, false); crowd->setActRun(sk, false);
            kg.phase = 0.f; kg.seekK = 0;
          };
          if (kg.kind == kKidGameNone) {
            if (((kg.cool -= dt) <= 0.f && !animPaused) || (forceGame && kg.cool > -1e8f && frameCounter > 20)) {
              kg.cool = 15.f;
              if (forceGame || (hour >= 9.f && hour < 18.5f && rain <= 0.f)) {
                std::vector<int> free;
                for (int i = 0; i < crowd->count(); ++i)
                  if (crowd->age(i) >= 4.f && crowd->age(i) < 13.f && crowd->isFree(i) && !crowd->body(i).hidden && i != talkNpc) free.push_back(i);
                std::sort(free.begin(), free.end(), [&](int x, int y) {  // (those nearest you first: the games you'd see)
                  return std::hypot(crowd->body(x).pos.x - me.x, crowd->body(x).pos.z - me.z) < std::hypot(crowd->body(y).pos.x - me.x, crowd->body(y).pos.z - me.z); });
                for (int a : free) {
                  std::vector<int> grp;
                  for (int b : free) {
                    V3 dv = crowd->body(b).pos - crowd->body(a).pos; dv.y = 0.f;
                    if (crowd->groupOf(b) == crowd->groupOf(a) && len(dv) < 25.f && grp.size() < 6) grp.push_back(b);
                  }
                  if (grp.size() < 2 || (!forceGame && rnd(uint32_t(a)) < 0.5f)) continue;
                  kg.kind = forceGame ? std::clamp(forceGame, 1, 2) : grp.size() >= 3 && rnd(uint32_t(a) + 7u) < 0.5f ? kKidGameHide : kKidGameTag;
                  if (kg.kind == kKidGameHide && grp.size() < 3 && !forceGame) kg.kind = kKidGameTag;
                  kg.kids = grp; kg.c = crowd->body(a).pos; kg.t = 0.f; kg.step = 0.f; kg.it = 0;
                  if (forceGame) kg.c = ground(me + V3{std::sin(cam.yaw), 0.f, std::cos(cam.yaw)} * 3.5f + V3{std::cos(cam.yaw), 0.f, -std::sin(cam.yaw)} * 2.5f);  // (test: in front of you, to be seen)
                  if (kg.kind == kKidGameHide) hideSpots();
                  if (talkLog) { printf("kids: %s:", kg.kind == kKidGameTag ? "tag" : "hide and seek"); for (int k : grp) printf(" %s", crowd->name(k)); printf("\n"); }
                  if (forceGame) kg.cool = -1e9f;  // (once)
                  break;
                }
              }
            }
          } else {
            kg.t += dt;
            for (size_t q = 0; q < kg.kids.size();) {  // gone in, or off to something else: out of the game
              const int k = kg.kids[q];
              if (k < 0 || k >= crowd->count() || crowd->body(k).hidden || village.passed(k)) { crowd->setActivity(k, false); kg.kids.erase(kg.kids.begin() + long(q)); if (!kg.spot.empty()) kg.spot.erase(kg.spot.begin() + long(q)); kg.it = 0; continue; }
              ++q;
            }
            if (talkNpc >= 0 && std::find(kg.kids.begin(), kg.kids.end(), talkNpc) != kg.kids.end() && crowd->brain(talkNpc).act) { crowd->setActivity(talkNpc, false); crowd->setActRun(talkNpc, false); }  // (talking to you: a pause)
            if (kg.kids.size() < 2 || kg.t > 80.f || (hour >= 19.f && !forceGame)) endGame(40.f);
            else if (kg.kind == kKidGameTag) {
              if ((kg.step -= dt) <= 0.f) {  // every second or so: everyone dodges somewhere new; whoever's it runs at the nearest
                kg.step = 1.3f;
                if (getenv("PVC_KIDLOG")) { printf("kids: c %.1f %.1f me %.1f %.1f:", kg.c.x, kg.c.z, me.x, me.z); for (int k : kg.kids) printf(" %s %.1f %.1f act %d", crowd->name(k), crowd->body(k).pos.x, crowd->body(k).pos.z, int(crowd->brain(k).act)); printf("\n"); }
                if (int(kg.t / 7.f) != int((kg.t - dt) / 7.f) || kg.it >= int(kg.kids.size())) {  // tagged: someone else is it
                  kg.it = (kg.it + 1) % int(kg.kids.size());
                  crowd->react(kg.kids[size_t(kg.it)], kExprLaugh, kGestLaugh, 1.5f);
                }
                const int itK = kg.kids[size_t(kg.it)];
                for (size_t q = 0; q < kg.kids.size(); ++q) {
                  const int k = kg.kids[q];
                  if (k == talkNpc) continue;
                  V3 to;
                  if (int(q) == kg.it) {
                    float bd = 1e30f; to = kg.c;
                    for (int o : kg.kids) if (o != itK) { V3 dv = crowd->body(o).pos - crowd->body(itK).pos; dv.y = 0.f; if (len(dv) < bd) { bd = len(dv); to = crowd->body(o).pos; } }
                  } else {
                    const float a = 6.2831853f * rnd(uint32_t(k) * 3u), r = 1.5f + 4.f * rnd(uint32_t(k) * 3u + 1u);
                    to = ground(kg.c + V3{std::cos(a), 0.f, std::sin(a)} * r);
                  }
                  crowd->setActivity(k, true, to, to + (to - crowd->body(k).pos), false); crowd->setActRun(k, true);
                }
              }
            } else {  // hide and seek: count to twenty, then off to find each in turn
              kg.phase += dt;
              const int sk = kg.kids[size_t(std::min(kg.it, int(kg.kids.size()) - 1))];
              if (kg.phase > 8.f && sk != talkNpc) {
                while (kg.seekK < int(kg.kids.size()) && kg.seekK == kg.it) ++kg.seekK;
                if (kg.seekK >= int(kg.kids.size())) { kg.it = (kg.it + 1) % int(kg.kids.size()); hideSpots(); if (talkLog) printf("kids: all found; %s seeks\n", crowd->name(kg.kids[size_t(kg.it)])); }
                else {
                  const int hk = kg.kids[size_t(kg.seekK)];
                  const V3 hp = crowd->body(hk).pos;
                  if (!crowd->brain(sk).act || len(crowd->brain(sk).actSpot - hp) > 0.5f) { crowd->setActivity(sk, true, hp, hp, false); crowd->setActRun(sk, true); }
                  V3 dv = hp - crowd->body(sk).pos; dv.y = 0.f;
                  if (len(dv) < 1.4f) {  // found!
                    crowd->react(hk, kExprLaugh, kGestLaugh, 2.f); crowd->react(sk, kExprHappy, kGestCheer, 1.5f);
                    const V3 back = ground(kg.c + V3{std::cos(float(kg.seekK)), 0.f, std::sin(float(kg.seekK))} * 1.6f);
                    crowd->setActivity(hk, true, back, kg.c, false); crowd->setActRun(hk, false);
                    if (talkLog) printf("kids: %s finds %s\n", crowd->name(sk), crowd->name(hk));
                    ++kg.seekK;
                  }
                }
              }
            }
          }
        }
        {  // your child lost in the woods: off among the trees (mushrooms, deadwood) 40-120 m out, on your compass; find them before dark
          static int lostPlaced = -1; static V3 lostAt{};
          const int lk = village.lostKid;
          const int ln = lk >= 0 && size_t(lk) < village.children.size() ? village.children[size_t(lk)].npc : -1;
          if (lk >= 0 && (ln < 0 || ln >= crowd->count())) village.lostKid = -1;
          else if (lk >= 0 && lostPlaced != village.lostDay) {
            const V3 from = crowd->body(ln).pos;
            float best = 1e30f; lostAt = from + V3{60.f, 0.f, 0.f};
            for (const ForageSpot &fs : forage.spots) {
              if (fs.kind != kItemMushrooms && fs.kind != kItemFirewood) continue;
              const float dd = std::hypot(fs.x - from.x, fs.z - from.z);
              const float want = std::fabs(dd - 70.f) + float(talkHash(uint32_t(&fs - forage.spots.data()) * 31u + uint32_t(day)) % 20u);
              if (dd > 40.f && dd < 120.f && want < best) { best = want; lostAt = V3{fs.x + 1.2f, fs.y, fs.z}; }
            }
            if (terrain) lostAt.y = terrain->heightAt(lostAt.x, lostAt.z);
            crowd->placeAt(ln, lostAt); crowd->setActivity(ln, true, lostAt, lostAt + V3{0.f, 0.f, 1.f}, true);
            lostPlaced = village.lostDay; trackNpc = ln;
            if (talkLog) printf("family: %s lost at %.1f %.1f (%.0f m out)\n", crowd->name(ln), lostAt.x, lostAt.z, std::hypot(lostAt.x - from.x, lostAt.z - from.z));
          } else if (lk >= 0) {
            V3 dv = lostAt - me; dv.y = 0.f;  // (the spot: the body moves there a frame or two later)
            const bool found = len(dv) < 3.f, late = hour >= 20.f || village.lostDay != day;
            if (found || late) {
              crowd->setActivity(ln, false);
              NpcMemory &lm = village.mem[size_t(ln)];
              lm.friendship = std::clamp(lm.friendship + (found ? 8 : -3), 0, 100);
              const std::string nm = village.children[size_t(lk)].name;
              if (found) { village.repAdd(kRepKind, 10.f, crowd->groupOf(ln)); village.deed(villageCtx(), kDeedChild, ln, -1, crowd->groupOf(ln)); }
              if (found) { crowd->react(ln, kExprHappy, kGestHug, 3.f); playerGest = kGestHug; playerExpr = kExprHappy; playerReactT = 3.f; say(caps("YOU FOUND " + nm + " - SAFE AND SOUND. THEY HUG YOU TIGHT"), 4.f); }
              else say(caps("A NEIGHBOUR FOUND " + nm + " AND BROUGHT THEM HOME"), 4.f);
              if (trackNpc == ln) trackNpc = -1;
              village.lostKid = -1;
              if (talkLog) printf("family: %s %s\n", nm.c_str(), found ? "found by you" : "brought home by a neighbour");
            } else if (crowd->brain(ln).act == false) crowd->setActivity(ln, true, lostAt, lostAt + V3{0.f, 0.f, 1.f}, true);  // (stay put, sniffling)
          }
        }
        if (village.holdKid >= 0) {  // your baby in your arms: back to your partner if you wander off, they go in, or the baby's walking now
          const int hk = village.holdKid;
          const Child &hc = village.children[size_t(hk)];
          const int pw = hc.pa == kYou ? hc.pb : hc.pa;
          V3 dv = pw >= 0 && pw < crowd->count() ? crowd->body(pw).pos - me : V3{1e3f, 0.f, 0.f}; dv.y = 0.f;
          if (pw < 0 || pw >= crowd->count() || crowd->body(pw).hidden || len(dv) > 25.f || hc.npc >= 0 || childAgeAt(hc, day, hour) >= 1.f) {
            village.holdKid = -1;
            if (pw >= 0 && pw < crowd->count()) say(caps(hc.name + " GOES BACK TO " + crowd->name(pw)), 3.f);
            if (talkLog) printf("family: %s handed back\n", hc.name.c_str());
          }
        }
        {  // friends chatting nearby now and then wave you over to join them (once a day a pair)
          static std::set<long long> wavedOver;
          static float waveOverT = 0.f;
          static const bool forceWave = getenv("PVC_WAVEOVER") != nullptr;  // test: every chatting pair in range waves you over
          if (talkNpc < 0 && together.act < 0 && !animPaused && (waveOverT -= dt) <= 0.f) {
            waveOverT = 2.f;
            for (int i = 0; i < crowd->count(); ++i) {
              const int j = crowd->chatPartner(i);
              if (j <= i || size_t(j) >= village.mem.size()) continue;
              V3 dv = crowd->body(i).pos - me; dv.y = 0.f;
              if (len(dv) < 4.f || len(dv) > 12.f) continue;
              const int fond = village.level(i) >= village.level(j) ? i : j;
              if (village.level(fond) < 1 || village.upset(fond)) continue;
              const long long key = (long long)day * 1000000LL + i * 1000LL + j;
              if (!wavedOver.insert(key).second) continue;
              if (!forceWave && talkHash(uint32_t(key) * 2654435761u) % 2u) continue;
              crowd->react(fond, kExprHappy, kGestBeckon, 2.5f);
              say(caps(std::string(crowd->name(i)) + " AND " + crowd->name(j) + " WAVE YOU OVER - COME AND JOIN THEM"), 3.5f);
              if (talkLog) printf("join: %s and %s wave you over\n", crowd->name(i), crowd->name(j));
              break;
            }
          }
        }
        {  // villagers come to you: now and then one who knows you comes over with something in mind
          const bool busy = talkNpc >= 0 || together.act >= 0 || fishState != kFishOff || sitPiece >= 0 || lendWho >= 0 || chopSpot >= 0 || walkWho >= 0 || dateWho >= 0 ||
                            bookOpen || guestWho >= 0 || emoteMode;
          static const int forceApproach = getenv("PVC_APPROACH") ? atoi(getenv("PVC_APPROACH")) : -1;  // test: villager n comes over at once
          const float nowH = float(day) * 24.f + hour;
          if (proposeAt.size() < size_t(crowd->count())) proposeAt.resize(size_t(crowd->count()), -1e9f);
          if (approachWho >= 0) {
            const int w = approachWho;
            approachT += dt;
            V3 d = crowd->body(w).pos - me; d.y = 0.f;
            if (crowd->approached(w) && talkNpc < 0 && !busy) {  // here: what they had in mind
              crowd->setApproach(w, false);
              talkNpc = w; talkText = proposeLine; talkT = kTalkHold; talkLine = 1; talkReq = 0; giftMode = false; socialMode = false; askMode = false; swapK = -1;
              proposing = true; proposeWho = w; approachWho = -1; approachCool = village.askPace == 0 ? 320.f : village.askPace == 2 ? 70.f : 150.f;  // (about five game hours before the next; the option: rarely, often)
              const bool missed = village.missing(soc, w) > 0;
              village.cameToYou(villageCtx(), w);
              if (proposeAct == kAskScrape) crowd->react(w, kExprCross, kGestArgue, 2.f);  // (cross about the window)
              else crowd->react(w, missed ? kExprLaugh : kExprHappy, missed ? kGestCheer : kGestWave, missed ? 2.2f : 1.5f);
              if (talkLog) printf("propose %s (%s): %s\n", crowd->name(w), isLifeAsk(proposeAct) ? kAskWhat[proposeAct - kAskAdvice] : kSocName[proposeAct], proposeLine.c_str());
            } else if (approachT > 40.f || len(d) > 40.f || crowd->body(w).hidden || (busy && talkNpc != w)) {
              crowd->setApproach(w, false); approachWho = -1; approachCool = 30.f;
              if (talkLog) printf("propose: %s gives up coming over\n", crowd->name(w));
            }
          } else if (!busy && !animPaused && ((approachCool -= dt) <= 0.f || (forceApproach >= 0 && talkFrames == 30))) {
            approachCool = 5.f;
            int pick = -1;
            for (int k = 0; k < crowd->count() && pick < 0; ++k) {
              const bool scrape = forceApproach < 0 && k == 0 && village.scrapePending(day) && village.scrapeBy < crowd->count() && crowd->isFree(village.scrapeBy);  // (a neighbour with a broken window: first)
              const int i = forceApproach >= 0 ? forceApproach : scrape ? village.scrapeBy : int((talkHash(frameCounter * 31u) + uint32_t(k)) % uint32_t(crowd->count()));
              if (forceApproach < 0 && (nowH - proposeAt[size_t(i)] < 3.f || !crowd->isFree(i))) continue;
              V3 d = crowd->body(i).pos - me; d.y = 0.f;
              const bool missed = village.missing(soc, i) > 0;  // days apart: they come looking for you, from farther off
              if (forceApproach < 0 && (len(d) < 4.f || len(d) > (missed || scrape ? 60.f : 25.f))) continue;
              if (forceApproach < 0 && !missed && !scrape && float(talkHash(frameCounter * 7u + uint32_t(i)) % 1000u) > 1000.f * (0.02f + 0.04f * float(village.level(i)) + (i == village.bestFriend ? 0.08f : 0.f) + (i == village.sweet && village.honeymoon(day) ? 0.12f : 0.f))) continue;  // (your best friend, a honeymoon: more often)
              const V3 np = crowd->body(i).pos;
              const bool gath = festive && fireOn && nearFireAt(np.x, np.z, 12.f), fire = fireOn && nearFireAt(np.x, np.z, 10.f);
              std::string line;
              static const int forceAsk = getenv("PVC_LIFEASK") ? kAskAdvice + atoi(getenv("PVC_LIFEASK")) : -1;  // test: they come with this (0 advice, 1 supper, 2 party, 3 best friend, 4 godparent, 5 a question)
              static const int forceQ = getenv("PVC_QUESTION") ? atoi(getenv("PVC_QUESTION")) : -1;  // test: (with PVC_LIFEASK=5) the question (0-5: kQ)
              village.forceQ = forceQ;
              village.forceAsk = forceAsk;
              const int act = village.propose(soc, i, gath, fire, line);
              if (act >= 0) { pick = i; proposeAct = act; proposeLine = line; }
              if (forceApproach >= 0) break;
            }
            if (pick >= 0) {
              crowd->setApproach(pick, true);
              approachWho = pick; approachT = 0.f; proposeAt[size_t(pick)] = nowH;
              if (talkLog) printf("propose: %s comes over (%s)\n", crowd->name(pick), isLifeAsk(proposeAct) ? kAskWhat[proposeAct - kAskAdvice] : kSocName[proposeAct]);
            }
          }
        }
        if (talkPressed && giftMode) { giftMode = false; talkPressed = false; talkT = std::max(talkT, kTalkHold); }  // E: back to the choices
        if (zeroKey && (giftMode || swapK >= 0)) { bagPage = village.bagSlot((bagPage + 1) * 9) >= 0 ? bagPage + 1 : 0; zeroKey = false; talkT = std::max(talkT, kTalkHold); }  // 0: the bag's next page
        if (talkPressed && swapK >= 0) { swapK = -1; talkPressed = false; talkT = std::max(talkT, kTalkHold); }
        if (talkNpc < 0 || !crowd->atStall(talkNpc)) swapK = -1;
        if (swapK >= 0 && giveKey >= 0 && !talkReq) {  // at a market stall: swap that bag slot for their good
          const int item = village.bagSlot(bagPage * 9 + giveKey), w = talkNpc;
          giveKey = -1;
          if (item >= 0) {
            int got = 0; std::string r;
            const int good = stallGood(village.job(w), seasonOf(day), swapK);
            const int res = village.swap(villageCtx(), w, swapK, item, got, r);
            talkText = r; talkT = kTalkHold;
            if (res == 0) {
              std::string m = std::string("SWAPPED A ") + kErrandItems[item][0] + " FOR " + (got > 1 ? std::string("TWO ") + kErrandItems[good][1] : std::string("A ") + kErrandItems[good][0]);
              for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
              say(m, 3.5f);
              swapK = -1;
            }
            if (talkLog) printf("talk %s (swap %s for %s: %d, got %d): %s\n", crowd->name(w), kErrandItems[item][0], kErrandItems[good][0], res, got, r.c_str());
          }
        }
        if (talkBye && (talkNpc < 0 || talkPressed)) { if (talkPressed) { talkNpc = -1; talkT = 0.f; talkPressed = false; } talkBye = false; }  // (E: off you go)
        if (talkPressed && nearNpc >= 0 && !talkReq) ask = 0;
        static const bool autoInvite = getenv("PVC_AUTOINVITE") != nullptr;  // test: ask whoever you talk to, on frame 70 of the talk
        if (autoInvite && talkNpc >= 0 && talkFrames == 70) zeroKey = true;
        if (talkNpc < 0) partyPick = false;
        std::vector<int> partyKinds;  // (the kinds you can throw this evening, as the picker numbers them)
        for (int k = 0; k < kPartyKinds; ++k) if (village.partyKindOk(villageCtx(), k)) partyKinds.push_back(k);
        bool inviteNow = false;
        if (partyPick && talkPressed) { partyPick = false; talkPressed = false; talkT = std::max(talkT, kTalkHold); }  // (E: never mind)
        if (partyPick && giveKey >= 0) {
          if (size_t(giveKey) < partyKinds.size()) { village.partyPlan(villageCtx(), partyKinds[size_t(giveKey)]); inviteNow = true; partyPick = false; }
          giveKey = -1;
        }
        if (zeroKey && talkNpc >= 0 && talkT > 0.f && !talkReq && !giftMode && swapK < 0 && !socialMode && !askMode && !talkBye && !typing && !partyPick &&
            village.canInvite(villageCtx(), talkNpc) && !village.partyPlanned(villageCtx())) {  // what kind of party?
          static const int forceKind = getenv("PVC_PARTYKIND") ? atoi(getenv("PVC_PARTYKIND")) : -1;  // test: this kind, no picker
          if (forceKind >= 0) { village.partyPlan(villageCtx(), forceKind); inviteNow = true; }
          else { partyPick = true; talkT = std::max(talkT, kTalkHold); }
          zeroKey = false;
        }
        if ((zeroKey || inviteNow) && talkNpc >= 0 && talkT > 0.f && !talkReq && !giftMode && swapK < 0 && !socialMode && !askMode && !talkBye && !typing && !partyPick) {
          const int w = talkNpc;
          std::string line;
          const int r = village.invite(villageCtx(), w, line);
          if (r >= 0) {
            talkText = line; talkT = kTalkHold;
            crowd->react(w, r == 1 ? kExprHappy : kExprNeutral, r == 1 ? kGestNod : kGestShrug, 1.8f);
            if (r == 1) say(caps(std::string(crowd->name(w)) + " IS COMING TO " + village.partyKindLabel(village.partyKind, village.partyDay) + " - " + (village.partyDay == day ? "TONIGHT AT SIX" : "TOMORROW AT SIX")), 3.f);
            if (talkLog) printf("party: invited %s for day %d: %s - %s\n", crowd->name(w), village.partyEvening(villageCtx()), r == 1 ? "yes" : "no", line.c_str());
          }
        }
        zeroKey = false;
        if (talkNpc >= 0 && talkT > 0.f && !talkReq && !giftMode && swapK < 0 && !socialMode && !askMode && !talkBye && !partyPick && giveKey >= 0) {
          const int ch = giveKey + 1;
          giveKey = -1;
          if (ch <= 3) ask = ch;
          else if (ch == 8) { socialMode = true; socialPage = 0; talkT = std::max(talkT, kTalkHold); }
          else if (ch == 9) { askMode = true; talkT = std::max(talkT, kTalkHold); }
          else if (ch == 4 && village.bagSlot(0) >= 0) { giftMode = true; talkT = std::max(talkT, kTalkHold); }
          else if (ch == 7 && village.upset(talkNpc) && !crowd->atStall(talkNpc)) {  // say sorry
            const int w = talkNpc;
            std::string r;
            const int res = village.sorry(villageCtx(), w, r);
            talkText = r; talkT = kTalkHold;
            if (res == 0) {
              crowd->react(w, kExprHappy, kGestNod, 2.5f);
              say(caps(std::string("YOU AND ") + crowd->name(w) + " HAVE MADE UP"), 3.5f);
            } else crowd->react(w, res == 1 ? kExprSad : kExprCross, kGestNone, 1.5f);
            if (talkLog) printf("talk %s (sorry: %d, written): %s\n", crowd->name(w), res, r.c_str());
          }
          else if (ch == 5) {  // goodbye: friends and your sweetheart see you off
            std::string fw;
            if (village.farewell(villageCtx(), talkNpc, fw)) {
              talkText = fw; talkT = 2.5f; talkBye = true;
              crowd->react(talkNpc, kExprHappy, kGestWave, 1.6f);
              if (talkLog) printf("talk %s (goodbye, written): %s\n", crowd->name(talkNpc), fw.c_str());
            } else { talkNpc = -1; talkT = 0.f; }
          }
          else if ((ch == 6 || ch == 7) && crowd->atStall(talkNpc)) {  // at the market: swap for their goods
            if (stallGood(village.job(talkNpc), seasonOf(day), ch - 6) >= 0 && village.bagSlot(0) >= 0) { swapK = ch - 6; talkT = std::max(talkT, kTalkHold); }
          }
          else if (ch == 6 && crowd->atWork(talkNpc) && village.job(talkNpc) != kJobNone && lendWho != talkNpc) {  // lend a hand
            const int w = talkNpc;
            std::string r;
            const bool busy = fishState != kFishOff || sitPiece >= 0 || (homeIdx >= 0 && village.carried() >= 0) || walkWho >= 0 || dateWho >= 0;
            if (busy) r = "Your hands look full already!";
            else if (village.lendOffer(villageCtx(), w, r)) {
              // where you stand: beside them, at the same work; for the woodcutter, round the trunk, facing it
              const V3 W0 = crowd->body(w).pos, Fp = crowd->workFaceNow(w);
              V3 f = Fp - W0; f.y = 0.f; f = len(f) > 1e-3f ? norm(f) : V3{0, 0, 1};
              const V3 side{f.z, 0.f, -f.x};
              lendPose = crowd->workKind(w);
              const bool deck = onDeck(decksUp, W0);
              V3 at[2]; float yaw[2];
              for (int k = 0; k < 2; ++k) {
                const float sg = k ? -1.f : 1.f;
                if (lendPose == kWorkChop) {  // the tree: a quarter of the way round it from them
                  V3 r0 = W0 - Fp; r0.y = 0.f;
                  const float rl = std::fmax(len(r0), 0.75f);
                  r0 = len(r0) > 1e-3f ? norm(r0) : f * -1.f;
                  const float a = 1.45f * sg;
                  at[k] = Fp + (r0 * std::cos(a) + V3{r0.z, 0.f, -r0.x} * std::sin(a)) * rl;
                  yaw[k] = std::atan2(Fp.x - at[k].x, Fp.z - at[k].z);
                } else {
                  at[k] = W0 + (deck ? f * -0.8f + side * (0.4f * sg) : side * (1.1f * sg));
                  yaw[k] = std::atan2(f.x, f.z);
                }
                at[k].y = W0.y + (deck || !terrain ? 0.f : terrain->heightAt(at[k].x, at[k].z) - terrain->heightAt(W0.x, W0.z));
              }
              const V3 me0 = gameHost->pos;
              const int k = len(at[0] - me0) <= len(at[1] - me0) ? 0 : 1;
              lendWho = w; lendT = 0.f; lendAt = at[k]; lendYaw = yaw[k];
              if (talkLog) printf("lend: %s (pose %d) at %.2f %.2f %.2f yaw %.2f\n", crowd->name(w), lendPose, lendAt.x, lendAt.y, lendAt.z, lendYaw);
            }
            talkText = r; talkT = lendWho == w ? 5.f : kTalkHold;  // (helping: their word, then the work)
            if (talkLog) printf("talk %s (lend): %s\n", crowd->name(w), r.c_str());
          }
          else if (ch == 6 && village.level(talkNpc) >= 3) {  // a walk together (or the end of one)
            const int w = talkNpc;
            if (walkedDay.size() < size_t(crowd->count())) walkedDay.resize(size_t(crowd->count()), -1);
            std::string r;
            if (walkWho == w) { r = "All right, I'll head back. Thank you - that was lovely."; walkEnd = 1; }
            else if (walkWho >= 0) r = std::string("Aren't you out walking with ") + crowd->name(walkWho) + "? Another day!";
            else if (dateWho >= 0) r = "Aren't you meant to be somewhere tonight?";
            else if (crowd->spirit(w)) r = "I can't go far from my place, you know that. But stay here with me a while?";
            else if (village.ailing(w)) r = "I'm not well enough for a walk today. Another time?";
            else if (crowd->guest(w)) r = "Let's sit a while first.";
            else if (crowd->workHours(w)) r = "I'd love to, but there's work to do. Ask me when I'm done.";
            else if (hour >= 18.5f || hour < 6.5f) r = "It's getting late for a walk. Tomorrow?";
            else if (walkedDay[size_t(w)] == day) r = "We've had our walk today. My legs have had enough!";
            else {
              crowd->setPlayerHeading(V3{std::sin(cam.yaw), 0.f, std::cos(cam.yaw)}, true);
              crowd->setCompanion(w, true);
              if (crowd->companion(w)) {
                walkWho = w; walkT = 0.f; walkSayT = 25.f; walkFindT = 45.f; walkPois = 0; walkMet = 0; walkLine = day;
                r = "A walk? I'd love to. Lead the way!";
                if (talkLog) printf("walk: %s comes along\n", crowd->name(w));
              } else r = "Not just now. Another time?";
            }
            talkText = r; talkT = kTalkHold;
            if (talkLog) printf("talk %s (walk): %s\n", crowd->name(w), r.c_str());
          }
        }
        if (ask == 0 && nearNpc >= 0 && (talkT <= 0.f || nearNpc != talkNpc) && !proposing) {  // they're chatting with a friend: you join in
          const int j = crowd->chatPartner(nearNpc);
          std::string jl;
          if (j >= 0 && village.joinStart(villageCtx(), nearNpc, j, jl)) {
            chatLog.clear(); chatWho = nearNpc;
            talkNpc = nearNpc; talkText = jl; talkT = kTalkHold; talkLine = 1; talkReq = 0; giftMode = false; socialMode = false; askMode = false; swapK = -1;
            proposing = true; proposeAct = kAskJoin; proposeWho = nearNpc; ask = -1;
            crowd->react(nearNpc, kExprHappy, kGestWave, 1.5f); crowd->react(j, kExprHappy, kGestNod, 1.5f);
            if (talkLog) printf("join: %s and %s (topic %d): %s\n", crowd->name(nearNpc), crowd->name(j), village.joinTopic, jl.c_str());
          }
        }
        if (ask == 0 && nearNpc >= 0 && (talkT <= 0.f || nearNpc != talkNpc) && !proposing && village.introCan(villageCtx(), nearNpc)) {  // meeting someone: they say hello, you choose how to answer
          chatLog.clear(); chatWho = nearNpc;
          talkNpc = nearNpc; talkText = village.introLine(villageCtx(), nearNpc); talkT = kTalkHold; talkLine = 1; talkReq = 0; giftMode = false; socialMode = false; askMode = false; swapK = -1;
          proposing = true; proposeAct = kAskIntro; proposeWho = nearNpc; ask = -1;
          crowd->react(nearNpc, kExprHappy, kGestWave, 1.5f);
          if (talkLog) printf("intro %s: %s\n", crowd->name(nearNpc), talkText.c_str());
        }
        if (ask >= 0) {
          const int who = ask == 0 ? nearNpc : talkNpc;
          const bool fresh = talkT <= 0.f || who != talkNpc;  // a new conversation starts with hello
          if (fresh) { chatLog.clear(); chatWho = who; }      // (and its typed turns start over)
          talkNpc = who;
          talkLine = fresh ? 0 : ask == 0 || ask == 2 ? talkLine + 1 : talkLine;  // (counts hello and news)
          const NpcBody &ns = crowd->body(talkNpc);
          TalkInfo ti{};
          ti.name = crowd->name(talkNpc); ti.age = crowd->age(talkNpc); ti.trait = crowd->trait(talkNpc);
          if (const int sk = village.spiritAt(talkNpc); sk >= 0) {  // a spirit: who it is, for the model (no age, no village)
            static const char *kWho[kSpirits] = {"the spirit of the forest, ancient, dreamy and gentle, an antlered woman with moth wings who speaks of trees, owls and deer",
                                                 "the spirit of the lake, ancient, wise and calm, a pale man who stands on the water and speaks of depths, fish and weather",
                                                 "the spirit of the traveller's own hearth, small, warm and full of jokes, who lives in their stove",
                                                 "the spirit of the mountain, ancient, gruff and few-worded but kind underneath, a huge grey-skinned bearded man who speaks of rock, snow, goats and the valley below",
                                                 "the spirit of the wind on the hill, playful, restless and full of mischief, a slight white-haired woman with dragonfly wings who speaks of gusts, clouds, kites and far places",
                                                 "the spirit of the moon, shy, gentle and a little lonely, a silver-skinned man who walks the meadow on clear nights and speaks of moonlight, dreams, moths and owls"};
            ti.spirit = kWho[sk]; ti.trait = kWho[sk];
          }
          ti.goingHome = crowd->brain(talkNpc).phase == kNpcGoingHome;
          if (village.job(talkNpc) != kJobNone) ti.job = kJobName[village.job(talkNpc)];
          else if (talkNpc == village.miller) ti.job = "miller";
          ti.atWork = crowd->atWork(talkNpc) ? jobDoing(village.job(talkNpc), seasonOf(day)) : nullptr;
          static std::vector<std::string> villageNames;  // (title case: "Willowmere")
          if (villageNames.empty()) for (int g = 0; g < crowd->groups(); ++g) villageNames.push_back(titleCase(crowd->group(g).name));
          const int away = crowd->awayIn(talkNpc), own = crowd->groupOf(talkNpc);
          if (away >= 0 && !villageNames[size_t(away)].empty() && !villageNames[size_t(own)].empty()) {  // on a day out
            ti.away = villageNames[size_t(away)].c_str(); ti.own = villageNames[size_t(own)].c_str();
          } else if (own > 0 && !villageNames[size_t(own)].empty() && !villageNames[0].empty()) {
            ti.village = villageNames[size_t(own)].c_str(); ti.from = villageNames[0].c_str();  // (you're the visitor there)
          }
          static std::string stallWords;  // at a market stall: what they sell ("bread and honey")
          if (crowd->atStall(talkNpc)) {
            const int g0 = stallGood(village.job(talkNpc), seasonOf(day), 0), g1 = stallGood(village.job(talkNpc), seasonOf(day), 1);
            stallWords = g0 < 0 ? "" : std::string(kErrandItems[g0][1]) + (g1 >= 0 ? std::string(" and ") + kErrandItems[g1][1] : std::string());
            if (g1 == kItemCraft + 3) stallWords = std::string(kErrandItems[g0][1]) + " and spoons";
            if (!stallWords.empty()) ti.stall = stallWords.c_str();
          }
          if ((isMarketDay(day) || getenv("PVC_MARKET")) && hour < kMarketTo) {
            const int host = marketHost(day, crowd->groups());
            if (!villageNames[size_t(host)].empty()) ti.market = villageNames[size_t(host)].c_str();
          }
          ti.boated = crowd->boatedToday(talkNpc) && hour < 18.f;
          for (int j = 0; j < crowd->count() && !ti.boated; ++j)  // (a fisher of their village out in the boat now)
            if (j != talkNpc && crowd->boatStage(j) >= 3 && crowd->groupOf(j) == crowd->groupOf(talkNpc)) ti.boatOut = crowd->name(j);
          static std::string famWords;
          famWords = village.familySummary(villageCtx(), talkNpc);
          if (!famWords.empty()) ti.family = famWords.c_str();
          static std::string memWords;
          memWords = village.memorySummary(villageCtx(), talkNpc);
          if (!memWords.empty()) ti.shared = memWords.c_str();
          static std::string toldWords;  // what you've said to them before (not what's in this talk already)
          {
            std::vector<std::string> skip;
            if (chatWho == talkNpc) for (auto &e : chatLog) skip.push_back(e.first);
            if (ask == 20) skip.push_back(chatLine);
            toldWords = village.toldSummary(villageCtx(), talkNpc, skip);
            ti.told = toldWords.empty() ? nullptr : toldWords.c_str();
          }
          static std::string tasteWords;  // what they know you love and can't abide
          tasteWords = village.interestSummary(villageCtx(), talkNpc);
          ti.tastes = tasteWords.empty() ? nullptr : tasteWords.c_str();
          NpcMemory &mem = village.mem[size_t(talkNpc)];
          ti.met = mem.talks > 0;
          ti.you = !playerName.empty() && (ti.met || talkLine == 0) ? playerName.c_str() : nullptr;  // (your name: at a first hello you tell them)
          // what about: an errand or a memory first, then the usual topics (greeting, orb, place, small talk)
          if (talkLine == 0) talkNormal = 0;
          const int favorsBefore = village.favors;
          {
            VillageCtx vc = villageCtx();
            if (ask == 1) ti.special = village.askNeed(vc, talkNpc, ti.sp);
            else if (ask == 3) { village.askLike(vc, talkNpc, ti.sp); ti.special = true; }
            else if (ask == 20) {  // your own words: the model answers (dialogue.hpp chatTask)
              if (chatWho != talkNpc) { chatLog.clear(); chatWho = talkNpc; }
              std::vector<std::pair<std::string, std::string>> recent(chatLog.end() - std::min<ptrdiff_t>(2, ptrdiff_t(chatLog.size())), chatLog.end());
              ti.sp = TalkSpecial{}; ti.special = true; ti.sp.chat = true; ti.sp.typed = true; ti.sp.said = chatLine;
              const bool wasUpset = village.upset(talkNpc);
              ti.sp.earlier = recent;
              int lFrom = -1;  // what they know you love and can't abide, if you're asking what to do
              const int lk = chatAsksPlans(chatLine) ? village.interestKnown(vc, talkNpc, lFrom) : -1, hk = chatAsksPlans(chatLine) ? village.dislikeKnown(vc, talkNpc) : -1;
              ti.sp.task = chatTask(chatLine, chatToneTask(chatToneNow, village.sweet == talkNpc, village.level(talkNpc), wasUpset,
                                                           village.young(vc, talkNpc) ? -1 : Village::heartOf(vc, talkNpc)),
                                    lk >= 0 ? kInterestWord[lk] : nullptr, hk >= 0 ? kInterestWord[hk] : nullptr);
              {  // how it came across: friendship, their face, a word on screen; your sweetheart may see you flirting
                SocialResult tr;
                village.chatTone(vc, talkNpc, chatToneNow, tr);
                if (tr.npcExpr != kExprNeutral || tr.npcGest != kGestNone) crowd->react(talkNpc, tr.npcExpr, tr.npcGest, 3.f);
                const std::string nm = crowd->name(talkNpc);
                if (!wasUpset && village.upset(talkNpc)) say(caps(nm + " IS UPSET WITH YOU"), 3.5f);
                else if (chatToneNow == kToneRude) say(caps(nm + " TOOK THAT BADLY"), 3.f);
                else if (tr.friendDelta > 0) say(caps(nm + (chatToneNow == kToneFlirt ? " BLUSHES" : " LIKED THAT")), 2.5f);
                if (chatToneNow == kToneFlirt && village.sweet >= 0 && village.sweet != talkNpc) {
                  const bool upset0 = village.upset(village.sweet);
                  sweetSees(vc, talkNpc, kSocCompliment);
                  if (!upset0 && village.upset(village.sweet)) say(caps(std::string(crowd->name(village.sweet)) + " HEARD THAT - AND IS UPSET WITH YOU"), 4.f);
                }
                if (talkLog) printf("typed: %s, friendship %+d\n", kToneName[chatToneNow], tr.friendDelta);
              }
              ti.sp.written = chatFallback(ti, talkHash(frameCounter * 7u + uint32_t(chatLog.size())), chatToneNow);
              static std::string bondWords, likeWords;
              const int lv = village.level(talkNpc);
              bondWords = village.sweet == talkNpc ? (village.sweetStage == kMarried ? "your husband or wife" : village.sweetStage == kEngaged ? "your fiance" : "your sweetheart")
                        : lv >= 3 ? "a close friend of yours" : lv == 2 ? "your friend" : lv == 1 ? "someone you know a little" : "almost a stranger to you";
              if (village.upset(talkNpc)) bondWords += ", and you are upset with them just now";
              ti.bond = bondWords.c_str();
              {  // how they take flirting, and how much company they like (what the model is told; tone already scored)
                static std::string heartWords;
                static const char *kHeartSay[4] = {"In love you are steady: kind, sincere, in no hurry.",
                                                   "In love you are slow to warm: flirting flusters you unless you know someone very well.",
                                                   "In love you are bold: you enjoy a bit of flirting and give as good as you get.",
                                                   "You would rather stay friends with everyone: you turn flirting aside kindly, with a smile."};
                static const char *kCompanySay[3] = {"", " You love company and seeing friends every day.", " You like your own company and some room between visits."};
                heartWords = std::string(kHeartSay[Village::heartOf(vc, talkNpc)]) + kCompanySay[Village::companyOf(vc, talkNpc)];
                ti.heart = village.young(vc, talkNpc) ? nullptr : heartWords.c_str();
                ti.heartKind = village.young(vc, talkNpc) ? -1 : Village::heartOf(vc, talkNpc);
              }
              likeWords = std::string(kErrandItems[Village::likes(vc, talkNpc)][0]) + "; you can't stand being given a " + kErrandItems[Village::dislikes(vc, talkNpc)][0];
              ti.likes = likeWords.c_str();
              if (!villageNames[size_t(own)].empty()) ti.home = villageNames[size_t(own)].c_str();
              village.noteSaid(vc, talkNpc, chatToneNow, chatLine);  // (they'll remember it)
            }
            else if (ask >= 10) { village.askAbout(vc, talkNpc, ask - 10, ti.sp); ti.special = true; }
            else if (talkLine > 0 && village.kidLine(vc, talkNpc, ti.sp, talkLine)) ti.special = true;  // (a child chatters on in their own way)
            else ti.special = talkLine == 0 ? (village.greeting(vc, talkNpc, ti.sp) || village.toldLine(vc, talkNpc, ti.sp))  // (or what you said the other day)
                                            : talkLine == 1 && (village.toldLine(vc, talkNpc, ti.sp, false) || village.secondLine(vc, talkNpc, ti.sp, false));
          }
          ti.line = ask == 1 || ask == 3 || ask >= 10 ? 1 : talkLine == 0 ? 0 : ti.special ? 1 : ++talkNormal;
          {
            std::string m;
            if (village.favors > favorsBefore) m = "FAVOR DONE: " + std::string(crowd->name(talkNpc)) + " THANKS YOU";
            int gi, gf;
            if (village.takeGift(gi, gf)) m = std::string(crowd->name(gf)) + " GAVE YOU A " + kErrandItems[gi][0];
            for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
            if (!m.empty()) say(m, 4.f);
          }
          ti.mood = size_t(talkNpc) < moods.size() ? moods[size_t(talkNpc)] : 0;
          if (ti.sp.chat) ti.sp.written = chatFallback(ti, talkHash(frameCounter * 7u + uint32_t(chatLog.size())), chatToneNow);  // (cross ones are short with you)
          ti.hour = hour; ti.weather = weather; ti.rain = rain > 0.f; ti.season = seasonOf(day);  // (in winter, rain is snow: dialogue.hpp)
          ti.won = gameHost->won && !village.noOrbs; ti.orbsLeft = village.noOrbs ? 0 : kOrbs - gameHost->collected;
          ti.orbDist = -1.f;
          auto bearing = [&](V3 p) { return std::atan2(p.x - ns.pos.x, p.z - ns.pos.z) * 57.29578f; };
          auto flat = [&](V3 p) { float dx = p.x - ns.pos.x, dz = p.z - ns.pos.z; return std::sqrt(dx * dx + dz * dz); };
          int orbK = -1, poiK = -1;
          for (int k = 0; k < kOrbs && !village.noOrbs; ++k) {  // (no orb hunt: nobody points you to one)
            if (!(gameHost->alive >> k & 1u)) continue;
            int oi = k / kOrbGrid - kOrbGrid / 2, oj = k % kOrbGrid - kOrbGrid / 2;
            V3 op{orbOrigin.x + orbSpacing * oi, 0.f, orbOrigin.z + orbSpacing * oj};
            if (ti.orbDist < 0.f || flat(op) < ti.orbDist) { ti.orbDist = flat(op); ti.orbBearing = bearing(op); orbK = k; }
          }
          const std::string &ownName = crowd->group(crowd->groupOf(talkNpc)).name;  // (not their own village: they'd hardly send you there)
          for (size_t k = 0; k < pois.size(); ++k)
            if (!(discovered >> k & 1u) && (!ti.poiName || flat(pois[k].p) < ti.poiDist) &&
                !(ownName.size() && strcasecmp(pois[k].name.c_str(), ownName.c_str()) == 0)) {
              ti.poiName = pois[k].name.c_str(); ti.poiDist = flat(pois[k].p); ti.poiBearing = bearing(pois[k].p); poiK = int(k);
            }
          // they'll remember what they pointed you to
          if (!ti.special && talkKind(ti.line) == kTalkOrb && !ti.won && orbK >= 0) mem.orbTold = orbK;
          if (!ti.special && talkKind(ti.line) == kTalkPlace && poiK >= 0) mem.poiTold = poiK;
          {  // everyone's name, for the reply checks (a reply may name only those it was told of)
            auto &nn = npcNames(); nn.clear();
            for (int k = 0; k < crowd->count(); ++k) { std::string n = crowd->name(k); for (char &ch : n) ch = char(std::tolower((unsigned char)ch)); if (n.size() > 1) nn.push_back(n); }
          }
          talkInfo = ti;
          talkFallback = npcSay(ti);
          ++mem.talks;
          talkT = kTalkHold;
          if (llm && llm->ready() && !(ti.special && ti.sp.writtenOnly)) {
            talkReq = llm->ask(npcPrompt(ti), 60, talkHash(frameCounter));
            static const bool promptLog = getenv("PVC_PROMPTLOG") != nullptr;  // test: print what the model was told (the last turn)
            if (promptLog) { const std::string pr = npcPrompt(ti); const size_t at = pr.rfind("<|im_start|>user"); printf("prompt: %s\n", pr.substr(at).c_str()); }
            talkAsked = std::chrono::steady_clock::now();
            talkText = "...";
          } else {
            talkText = talkFallback;
            if (talkLog) printf("talk %s (line %d, written): %s\n", crowd->name(talkNpc), talkLine, talkText.c_str());
          }
        }
        static const float llmWait = getenv("PVC_LLM_WAIT") ? float(atof(getenv("PVC_LLM_WAIT"))) : 5.f;  // seconds before the written line instead (a bigger model needs longer)
        if (talkReq && !llm) { talkText = talkFallback; talkReq = 0; }  // (the model was turned off while it thought)
        if (talkReq) {  // the model's answer: shown if it passes the checks, else the written line
          std::string reply;
          float waited = std::chrono::duration<float>(std::chrono::steady_clock::now() - talkAsked).count();
          if (llm->poll(talkReq, reply)) {
            std::string c = npcClean(reply, talkInfo.name);
            bool ok = npcCheck(talkInfo, c);
            talkText = ok ? c : talkFallback;
            talkReq = 0; talkT = kTalkHold;
            if (talkInfo.sp.typed) { chatLog.push_back({talkInfo.sp.said, talkText}); if (chatLog.size() > 6) chatLog.erase(chatLog.begin()); }
            if (talkLog && talkInfo.sp.typed) printf("talk %s (you said \"%s\"; model %.0f ms%s): %s\n", talkInfo.name, talkInfo.sp.said.c_str(), waited * 1000.f, ok ? "" : ", failed checks: written line", ok ? talkText.c_str() : (talkText + "  [model: " + c + "]").c_str());
            else if (talkLog) printf("talk %s (line %d, model %.0f ms%s): %s\n", talkInfo.name, talkLine, waited * 1000.f, ok ? "" : ", failed checks: written line", ok ? talkText.c_str() : (talkText + "  [model: " + c + "]").c_str());
          } else if (waited > llmWait) {
            talkText = talkFallback; talkReq = 0; talkT = kTalkHold;  // too slow: its answer is dropped
            if (talkInfo.sp.typed) { chatLog.push_back({talkInfo.sp.said, talkText}); if (chatLog.size() > 6) chatLog.erase(chatLog.begin()); }
            if (talkLog) printf("talk %s (line %d, model too slow: written): %s\n", talkInfo.name, talkLine, talkText.c_str());
          } else talkT = std::max(talkT, kTalkHold);
        }
        if (giveKey >= 0 && !talkReq) {  // a gift from the bag, to whoever you're talking to (or is in reach)
          const int who = talkNpc >= 0 && talkT > 0.f ? talkNpc : nearNpc, item = village.bagSlot(bagPage * 9 + giveKey);
          TalkSpecial gs;
          const int favorsBefore = village.favors;
          if (who >= 0 && item >= 0 && village.give(villageCtx(), who, item, gs)) {
            village.repAdd(kRepKind, village.favors > favorsBefore ? 3.f : 1.f, crowd->groupOf(who));
            if (talkNpc != who) talkLine = 0;
            talkNpc = who; talkText = gs.written; talkT = kTalkHold; giftMode = false;
            std::string m = std::string(village.favors > favorsBefore ? "FAVOR DONE: " : "") + "GAVE " + crowd->name(who) + " THE " + kErrandItems[item][0];
            for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
            say(m, 4.f);
            if (talkLog) printf("talk %s (gift %s, written): %s\n", crowd->name(who), kErrandItems[item][0], talkText.c_str());
          }
        }
        if (talkNpc >= 0) {
          V3 d = crowd->body(talkNpc).pos - me; d.y = 0.f;
          talkT -= dt;
          if (len(d) > 3.5f || talkT <= 0.f || crowd->body(talkNpc).hidden) { talkNpc = -1; talkT = 0.f; talkReq = 0; giftMode = false; }
        }
        if (lendWho >= 0) {  // lending a hand: the work goes on until it's done, you move, or they stop
          const bool moved = (!bookOpen && (keys['w'] || keys['a'] || keys['s'] || keys['d'] || keys[' '])) || customizing;
          V3 d = crowd->body(lendWho).pos - me; d.y = 0.f;
          const bool on = crowd->atWork(lendWho) && !crowd->body(lendWho).hidden && len(d) < 4.f;
          if (!moved && on) lendT += dt * (village.gear & kGearHammer ? 1.6f : 1.f);  // (a hammer: quicker work)
          if (lendT >= kLendTime || (!on && !moved && lendT >= 0.6f * kLendTime)) {  // done (or near enough when they call it a day)
            std::string r;
            const int it = village.lendDone(villageCtx(), lendWho, r);
            village.repAdd(kRepWork, 4.f, crowd->groupOf(lendWho));
            std::string m = std::string("YOU HELPED ") + crowd->name(lendWho) + (it >= 0 ? std::string(" - GOT A ") + kErrandItems[it][0] : std::string());
            for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
            say(m, 4.f);
            if (on) { talkNpc = lendWho; talkText = r; talkT = kTalkHold; talkLine = 1; talkReq = 0; giftMode = false; }
            if (talkLog) printf("lend done: %s (item %d): %s\n", crowd->name(lendWho), it, r.c_str());
            lendWho = -1;
          } else if (moved || !on) {
            if (talkLog) printf("lend stopped: %s after %.1f s\n", crowd->name(lendWho), lendT);
            std::string m = on ? "YOU STOP HELPING" : std::string(crowd->name(lendWho)) + " HAS STOPPED WORK";
            for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
            say(m, 2.5f);
            lendWho = -1;
          }
        }
      }
      talkPressed = pickPressed = false; giveKey = -1;
      // market day (errand.hpp isMarketDay): who keeps which stall, who walks over to look round; once a day
      static const bool marketAll = getenv("PVC_MARKET") && atoi(getenv("PVC_MARKET"));  // test aid: market today, every stall kept already
      if (!stallThings.empty() && (game || marketAll)) {
        static int marketPlanned = -1;
        if (marketPlanned != day) {
          marketPlanned = day;
          const int nv = crowd->groups(), host = marketHost(day, nv);
          for (std::vector<StoryThing> &v : stallThings) for (StoryThing &t : v) t.who = -1;
          for (int i = 0; i < crowd->count(); ++i) crowd->setStall(i, -1, V3{}, V3{}, 0.f, 0.f);
          crowd->setMarket(-1, {}, {}, 0.f, 0.f);
          std::vector<StoryThing> &v = stallThings[size_t(host)];
          if ((isMarketDay(day) || marketAll) && !v.empty()) {
            const uint32_t seed = terrainEntry ? terrainEntry->seed : 1u;
            if (!getenv("PVC_TRIP")) for (int i = 0; i < crowd->count(); ++i) crowd->setTrip(i, -1, 0.f, 0.f);  // (the market's the day out)
            std::vector<V3> fronts, centers;
            size_t k = 0;
            for (int o = 0; o < nv; ++o) {  // the host village's stalls first, then those walking over
              const int g = (host + o) % nv;
              if (g != host && !crowd->hasRoad(g, host)) continue;
              std::vector<int> sellers;
              for (int jb : {kJobFisher, kJobFarmer, kJobWoodcutter, kJobKeeper}) {
                if (k >= v.size()) break;
                int who = -1;
                for (int i = 0; i < crowd->count() && who < 0; ++i)
                  if (crowd->groupOf(i) == g && village.job(i) == jb && !village.ailing(i)) who = i;
                if (who < 0) continue;
                StoryThing &t = v[k++];
                t.who = who; t.amt = float(stallLook(jb));
                const V3 f{std::sin(t.yaw), 0.f, std::cos(t.yaw)};
                V3 spot = t.p - f * 1.f; spot.y = terrain->heightAt(spot.x, spot.z);
                crowd->setStall(who, host, spot, t.p + f * 4.f, kStallFrom, kMarketTo);
                if (g != host) crowd->setTrip(who, host, 6.f, kMarketTo + 0.3f);
                V3 fr = t.p + f * 1.25f; fr.y = terrain->heightAt(fr.x, fr.z);
                fronts.push_back(fr); centers.push_back(t.p);
                sellers.push_back(who);
                if (getenv("PVC_NPCLOG") || getenv("PVC_TALKLOG")) printf("market: %s (%s) keeps stall %zu in village %d\n", crowd->name(who), kJobName[jb], k - 1, host);
              }
              if (g == host) continue;
              std::vector<int> cand;  // and two more come along to look round
              for (int i = 0; i < crowd->count(); ++i)
                if (crowd->groupOf(i) == g && !village.ailing(i) && std::find(sellers.begin(), sellers.end(), i) == sellers.end() && i != walkWho && i != lendWho) cand.push_back(i);
              const uint32_t h = talkHash(seed * 0x9E3779B9u + uint32_t(day) * 7919u + uint32_t(g) * 104729u);
              for (int n = 0; n < 2 && !cand.empty(); ++n) {
                const size_t c = (h >> (8 * n)) % cand.size();
                crowd->setTrip(cand[c], host, 7.f + 0.5f * float(n), kMarketTo);
                if (getenv("PVC_NPCLOG") || getenv("PVC_TALKLOG")) printf("market: %s walks over to look round\n", crowd->name(cand[c]));
                cand.erase(cand.begin() + long(c));
              }
            }
            crowd->setMarket(host, fronts, centers, kMarketFrom, kMarketTo);
            if (marketAll) for (const StoryThing &t : v) if (t.who >= 0) crowd->startAtStall(t.who);
          }
        }
      }
      // the fisher's boat (StoryThing shape 23): out on the lake two mornings in three, not in winter (ice) nor on a
      // market day they keep a stall; along one of its ways out to open water (lake.hpp), a different one most days.
      // And what each worker carries home (errand.hpp jobLoad), by the season
      static const int boatTest = getenv("PVC_BOAT") ? atoi(getenv("PVC_BOAT")) : 0;  // test aid (with PVC_STORYALL=1): out today, 1 fishing now, 2 rowing out, 3 off when due
      if (game || boatTest) {
        static int boatPlanned = -1;
        if (boatPlanned != day && terrain) {
          boatPlanned = day;
          const uint32_t seed = terrainEntry ? terrainEntry->seed : 1u;
          for (int i = 0; i < crowd->count(); ++i) {
            const int jb = village.job(i);
            crowd->setLoads(i, jobLoad(jb, seasonOf(day), false), jobLoad(jb, seasonOf(day), true));
          }
          for (StoryThing &t : storyThings) {
            if (t.shape != 23 || !t.boardOk) continue;
            const bool built = village.storyDone(t.who) || (getenv("PVC_STORYALL") && atoi(getenv("PVC_STORYALL")));  // (PVC_BOAT tests: with PVC_STORYALL)
            if (built != t.boatSet) { crowd->setBoat(t.who, built, t.p, t.yaw, t.board); t.boatSet = built; }
            const uint32_t h = talkHash(seed * 0x51ED27u + uint32_t(day) * 7919u + uint32_t(t.who) * 31u);
            float from = -1.f, latest = -1.f, fish = 1.f;
            std::vector<V3> way;
            if (built && !t.routes.empty() && (boatTest || ((h & 255u) < 171u && seasonOf(day) != kWinter && !village.ailing(t.who) && crowd->brain(t.who).stallAt < 0))) {
              way = t.routes[(h >> 8) % uint32_t(t.routes.size())];  // (a different way out most days)
              from = 6.5f + 0.8f * float((h >> 16) & 255u) / 255.f; latest = 10.5f; fish = 1.f + 0.6f * float((h >> 24) & 255u) / 255.f;
            }
            crowd->setBoatDay(t.who, from, latest, fish, way);
            if (getenv("PVC_NPCLOG") || getenv("PVC_TALKLOG")) {
              if (from >= 0.f) printf("boat: %s rows out from %.1f (by %.1f), fishing %.1f h, %zu legs to %.1f %.1f\n", crowd->name(t.who), from, latest, fish, way.size(), way.back().x, way.back().z);
              else printf("boat: %s stays ashore today\n", crowd->name(t.who));
            }
            if (boatTest && boatTest <= 2 && from >= 0.f) crowd->startBoat(t.who, boatTest == 1 ? 4 : 3, 0.5f);
          }
        }
      }
      {  // children: the new walkers join; looks as they grow (each game hour); babies in a parent's arms; the little ones keep near a parent
        static int grownAt = -1;
        const int hk = day * 24 + int(hour);
        if (hk != grownAt) {
          grownAt = hk; syncKids(false); kidsGrow();
          if (village.holdKid >= 0 && size_t(village.holdKid) < village.children.size()) village.children[size_t(village.holdKid)].care = std::min(60, village.children[size_t(village.holdKid)].care + 1);  // (an hour in your arms)
        }
        village.stockUp();  // (settings, unlimited supplies: the bag topped up)
        {  // with child: the belly shows as she goes along (CharacterParams::bump, in sixteenths: a body rebuilt now and then)
          static bool anyBump = false;
          if (village.expecting.empty()) { youCarry = 0.f; youEased = false; }
          if (!village.expecting.empty() || anyBump) {
            VillageCtx bc; bc.day = day; bc.hour = hour; bc.youWoman = charParams.sex > 0.5f;
            for (int i = 0; i < crowd->count(); ++i) bc.women.push_back(crowd->look(i).sex > 0.5f ? 1 : 0);
            auto q = [](float p) { return std::floor(p * 16.f) / 16.f; };
            anyBump = false;
            for (int i = 0; i < crowd->count(); ++i) {
              const float bp = village.passed(i) ? 0.f : q(village.carryShow(bc, i));
              anyBump = anyBump || bp > 0.f;
              if (crowd->look(i).bump != bp) { CharacterParams lk = crowd->look(i); lk.bump = bp; crowd->setLook(i, lk); }
            }
            const float yb = q(village.carryShow(bc, kYou));
            youCarry = village.carryProgress(bc, kYou); youEased = village.carryEased(bc, kYou);
            anyBump = anyBump || yb > 0.f;
            if (charParams.bump != yb) charParams.bump = yb;
          }
        }
        static std::vector<std::string> passNews;  // (said once the screen is clear: the season's own word comes first)
        if (!passNews.empty() && toastT <= 0.f) { say(passNews.front(), 7.f); passNews.erase(passNews.begin()); }
        if (day / kSeasonDays != agedSeason) {  // a new season: everyone a year older; work handed on; the very old may pass on
          passedNow.clear();
          settleAge(true);
          homeSaid.clear();
          settleHomes(true);
          for (const std::string &m : homeSaid) passNews.push_back(m);
          auto caps = [](std::string m) { for (char &ch : m) ch = char(std::toupper((unsigned char)ch)); return m; };
          for (int i : passedNow) {
            const int age = village.passedAge[size_t(i)];
            const std::string nm = crowd->name(i);
            passNews.push_back(i == village.sweetLostWho && village.sweetLost == day ? caps("YOUR PARTNER " + nm + " HAS PASSED ON, AT " + std::to_string(age) + ". REST WELL.")
                                                                                    : caps(nm + " HAS PASSED ON, AT " + std::to_string(age) + " - A GATHERING AT THE FIRE TONIGHT"));
            if (getenv("PVC_LOVELOG") || getenv("PVC_AGELOG")) printf("passed: %s at %d, day %d\n", nm.c_str(), age, day);
          }
          if (getenv("PVC_AGELOG") && village.youGrow) printf("you: age %.0f\n", double(charParams.age));
          if (getenv("PVC_AGELOG"))
            for (int i = 0; i < crowd->count(); ++i)
              if (size_t(i) < village.retiredJob.size() && village.retiredJob[size_t(i)] != kJobNone)
                printf("retired: %s (%s), work to %s\n", crowd->name(i), kJobName[village.retiredJob[size_t(i)]], village.heirOf[size_t(i)] >= 0 ? crowd->name(village.heirOf[size_t(i)]) : "nobody");
        }
      }
      std::vector<int> kidVisit(size_t(crowd->count()), -1);
      for (int i = 0; i < crowd->count(); ++i) crowd->setBabe(i, false);
      for (const Child &c : village.children) {
        const float age = childAgeAt(c, day, hour);
        if (village.holdKid >= 0 && &c == &village.children[size_t(village.holdKid)]) continue;  // (in your arms)
        if (c.npc < 0 && age >= 0.f && age < 1.f) {  // in arms: a parent with no work now (else the first)
          int who = c.pa;
          if (c.pb >= 0 && c.pa >= 0 && crowd->workHours(c.pa) && !crowd->workHours(c.pb)) who = c.pb;
          if (who >= 0 && who < crowd->count()) crowd->setBabe(who, true);
        }
        if (c.npc >= 0 && c.npc < crowd->count() && age < 4.f) {
          int p = c.pa >= 0 && c.pa < crowd->count() && !crowd->workHours(c.pa) ? c.pa : c.pb >= 0 && c.pb < crowd->count() ? c.pb : c.pa;
          if (p >= 0 && p < crowd->count() && crowd->tripLeg(p) == 0) kidVisit[size_t(c.npc)] = p;
        }
      }
      for (int i = 0; i < crowd->count(); ++i) crowd->setFollow(i, game ? kidVisit[size_t(i)] : -1);
      if (game) {  // needs change the routine: the ill keep to their door, friends visit
        int ma = -1, mb = -1;
        const bool meet = village.meeting(day, ma, mb);
        for (int i = 0; i < crowd->count(); ++i) crowd->setNeeds(i, village.ailing(i), meet && i == ma ? mb : -1);
        static int tripDay = -1;  // a day out: most days someone from each village spends a few hours in the other
        if (tripDay != day && !getenv("PVC_TRIP") && !isMarketDay(day) && !marketAll) {  // (market day: planned above)
          tripDay = day;
          const uint32_t seed = terrainEntry ? terrainEntry->seed : 1u;
          for (int i = 0; i < crowd->count(); ++i) crowd->setTrip(i, -1, 0.f, 0.f);  // (yesterday's plans are off)
          const int vis = homeIdx >= 0 ? village.visiting(day) : -1;
          for (int g = 0; g < crowd->groups(); ++g) {
            const uint32_t h = talkHash(seed * 0x2545F491u + uint32_t(day) * 7919u + uint32_t(g) * 104729u);
            if ((h & 0xffu) >= 154u) continue;  // (60% of days)
            int to = -1;
            for (int k = 1; k < crowd->groups() && to < 0; ++k) { const int o = (g + k) % crowd->groups(); if (crowd->hasRoad(g, o)) to = o; }
            if (to < 0) continue;
            std::vector<int> cand;
            for (int i = 0; i < crowd->count(); ++i)
              if (crowd->groupOf(i) == g && !village.ailing(i) && i != vis && !(meet && (i == ma || i == mb)) && i != walkWho && i != lendWho) cand.push_back(i);
            if (cand.empty()) continue;
            const int who = cand[(h >> 8) % uint32_t(cand.size())];
            const float from = 9.f + 2.5f * float((h >> 16) & 255u) / 255.f, until = from + 3.f + 1.5f * float((h >> 24) & 255u) / 255.f;
            crowd->setTrip(who, to, from, until);
            if (getenv("PVC_NPCLOG") || getenv("PVC_TALKLOG")) printf("trip: %s to village %d, %.1f to %.1f\n", crowd->name(who), to, from, until);
          }
        }
        // a friend calling on you at home: to your porch in the afternoon, until they've said hello
        const int vis = homeIdx >= 0 ? village.visiting(day) : -1;
        const bool callNow = vis >= 0 && hour >= 13.5f && hour < 17.5f;
        for (int i = 0; i < crowd->count(); ++i) crowd->setCall(i, callNow && i == vis ? &porch : nullptr);
        static int announced = -1;  // (the day it was said)
        if (callNow && announced != day && len(crowd->body(vis).pos - porch) < 3.f) {
          announced = day;
          std::string m = std::string(crowd->name(vis)) + " HAS COME TO SEE YOU AT HOME";
          for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
          say(m, 4.f);
        }
        // after their hello, they come in and sit a while on one of your chairs (one at a table if
        // there is one, else the nearest the door), till two hours on (6 pm at the latest), or till
        // you go off (or move the chair); without a chair they go on with their day
        static int guestDay = -1, guestSaid = -1;
        static float guestUntil = 0.f;
        static const bool guestNow = getenv("PVC_GUEST") && atoi(getenv("PVC_GUEST"));  // test aid: a friend who's said hello is already sitting
        if (village.visitDay == day && village.visitDone && guestDay != day && homeIdx >= 0 && village.visitor >= 0 &&
            village.visitor < crowd->count() && hour < 18.f && (guestNow || len(crowd->body(village.visitor).pos - porch) < 6.f)) {
          guestDay = day; guestChair = -1;
          float best = 1e30f;
          GuestSeat gs{};
          for (int k = 0; k < int(village.pieces.size()); ++k) {
            const HomePiece &pc = village.pieces[size_t(k)];
            if (pc.kind != kPieceChair || !pc.placed) continue;
            const float fx = std::sin(pc.yaw), fz = std::cos(pc.yaw);  // its front and side, in the house's frame
            bool table = false;
            for (const HomePiece &o : village.pieces)
              table = table || (o.placed && o.kind == kPieceTable && std::hypot(o.x - pc.x, o.z - pc.z) < 1.2f);
            // a spot beside it to come from: in front, either side, behind; inside the walls, clear of things
            const float cand[4][2] = {{fx, fz}, {fz, -fx}, {-fz, fx}, {-fx, -fz}};
            int ok = -1;
            for (int c = 0; c < 4 && ok < 0; ++c) {
              Rect r{pc.x + cand[c][0] * 0.62f, pc.z + cand[c][1] * 0.62f, 0.f, 0.2f, 0.2f};
              bool clear = roomAt(r.x, r.z, -0.35f) >= 0;
              for (size_t f = 0; f + 1 < homeFixed.size() && clear; ++f) clear = !rectsOverlap(r, homeFixed[f]);  // (not the doorway: that's fine)
              for (int j = 0; j < int(village.pieces.size()) && clear; ++j) {
                const HomePiece &o = village.pieces[size_t(j)];
                if (j == k || !o.placed || o.kind == kPieceRug) continue;
                Rect orr{o.x, o.z, o.yaw, 0.f, 0.f}; pieceHalf(o.kind, orr.hx, orr.hz);
                clear = !rectsOverlap(r, orr);
              }
              if (clear) ok = c;
            }
            if (ok < 0) continue;
            const float score = std::hypot(pc.x - homeDoorX, pc.z - homeD) - (table ? 100.f : 0.f);
            if (score >= best) continue;
            best = score; guestChair = k;
            auto at = [&](float x, float z) { V3 w = homeC + homeSide * x + homeOut * z; w.y = homeC.y; return w; };
            gs.doorOut = homeDoor + homeOut * 0.9f; gs.doorOut.y = terrain->heightAt(gs.doorOut.x, gs.doorOut.z);
            gs.doorIn = at(homeDoorX, homeD - 0.75f);
            gs.near = at(pc.x + cand[ok][0] * 0.62f, pc.z + cand[ok][1] * 0.62f);
            gs.seat = at(pc.x, pc.z);
            gs.nVia = 0;
            {  // in another room: through its doorway (either side of it)
              const HouseInfo &hin = world.houses[size_t(homeIdx)].info;
              const float nx = pc.x + cand[ok][0] * 0.62f, nz = pc.z + cand[ok][1] * 0.62f;
              const bool wingC = roomAt(nx, nz) == homeWingRoom && homeWingRoom >= 0;
              auto through = [&](float wx, float wz, float s) { gs.via[gs.nVia++] = at(wx - s * 0.55f, wz); gs.via[gs.nVia++] = at(wx + s * 0.55f, wz); };
              if (hin.bedroom && (nx < hin.bedWallX || (wingC && hin.wing < 0))) through(hin.bedWallX, hin.bedDoorZ, -1.f);
              if (hin.workroom && (nx > hin.workWallX || (wingC && hin.wing > 0))) through(hin.workWallX, hin.workDoorZ, 1.f);
              if (wingC) through(float(hin.wing) * (hin.w * 0.5f - 0.5f * kHouseWall), hin.wingDoorZ, float(hin.wing));
            }
            gs.yaw = homeYaw + pc.yaw; gs.seatH = 0.49f;
          }
          if (guestChair >= 0) {
            guestWho = village.visitor; guestUntil = std::min(hour + 2.f, 18.f);
            crowd->setGuest(guestWho, &gs, guestNow);
            if (getenv("PVC_TALKLOG") || getenv("PVC_AUTOTALK")) printf("guest %s: to chair %d at %.2f %.2f %.2f yaw %.2f\n", crowd->name(guestWho), guestChair, gs.seat.x, gs.seat.y, gs.seat.z, gs.yaw);
            if (getenv("PVC_TALKLOG")) for (int v = 0; v < gs.nVia; ++v) printf("  by %.2f %.2f\n", gs.via[v].x, gs.via[v].z);
          }
        }
        if (guestWho >= 0 && crowd->guest(guestWho)) {
          const bool chairOk = guestChair < int(village.pieces.size()) && village.pieces[size_t(guestChair)].placed;
          const bool eating = mealDish >= 0 && !mealDone && hour < 19.f;  // (a meal on the table: they stay to finish it)
          const bool stay = guestDay == day && (hour < guestUntil || eating) && chairOk && std::hypot(gameHost->pos.x - homeC.x, gameHost->pos.z - homeC.z) < 30.f;
          if (!stay) crowd->setGuest(guestWho, nullptr);
          static float remarkT = -1.f;  // then a word about your furniture
          if (crowd->seated(guestWho) && guestSaid != day) {
            guestSaid = day;
            std::string m = std::string(crowd->name(guestWho)) + " SITS DOWN FOR A WHILE";
            for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
            say(m, 3.5f); remarkT = 3.6f;
          }
          if (remarkT > 0.f && (remarkT -= ndt) <= 0.f && crowd->seated(guestWho) && mealDish < 0) {
            int tables = 0, rugs = 0, chairs = 0;
            for (const HomePiece &o : village.pieces)
              if (o.placed) { tables += o.kind == kPieceTable; rugs += o.kind == kPieceRug; chairs += o.kind == kPieceChair; }
            const int v = (day + guestWho) % 2;
            const char *r = tables && rugs ? (v ? "WHAT A LOVELY ROOM YOU'VE MADE. THE RUG, THE TABLE... ALL YOUR OWN WORK?" : "IT FEELS LIKE A HOME IN HERE NOW. I LOVE THE RUG.")
                          : tables ? (v ? "WHAT A FINE TABLE. DID YOU MAKE IT YOURSELF?" : "A TABLE OF YOUR OWN! WE COULD HAVE A MEAL HERE ONE DAY.")
                          : rugs ? "THIS RUG IS SO COSY UNDERFOOT. YOU MADE IT?"
                          : chairs > 1 ? "A CHAIR FOR ME AND ONE FOR YOU. VERY THOUGHTFUL." : "A COMFORTABLE CHAIR. YOU'VE MADE THE PLACE YOUR OWN.";
            std::string m = std::string(crowd->name(guestWho)) + ": " + r;
            for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
            say(m, 4.5f);
            if (getenv("PVC_TALKLOG") || getenv("PVC_AUTOTALK")) printf("guest remark: %s\n", m.c_str());
          }
          // the meal: eaten while you both sit at its table; then their thanks
          if (mealDish >= 0 && !mealDone) {
            const bool both = crowd->seated(guestWho) && sitPiece == mealChair && charAnim.sitAmt > 0.9f;
            if (both) mealEaten += ndt / kMealSecs;
            if (mealEaten >= 1.f) {
              mealDone = true; mealEaten = 1.f; ++village.life.meals;
              NpcMemory &gm = village.mem[size_t(guestWho)];
              gm.friendship = std::min(100, gm.friendship + kFriendMeal); gm.giftDay = day;
              const char *t = mealDish == 3 ? "THAT WAS JUST WHAT I NEEDED. A CUP OF TEA AT A FRIEND'S TABLE." : "THAT WAS DELICIOUS. THANK YOU FOR HAVING ME - I'LL REMEMBER THIS.";
              say(std::string(crowd->name(guestWho)) + ": " + t, 5.f);
              for (char &ch : toast) ch = char(std::toupper((unsigned char)ch));
              if (getenv("PVC_TALKLOG") || getenv("PVC_AUTOTALK")) printf("meal eaten: %s friendship %d\n", crowd->name(guestWho), gm.friendship);
            }
          }
        }
        if (mealDish >= 0 && (guestWho < 0 || !crowd->guest(guestWho))) mealDish = mealTable = mealChair = -1;  // they've gone: the table cleared
        {  // test aids: PVC_SIT=1 you're sitting at the free chair nearest the guest's; PVC_MEAL=1-5 a dish is served (PVC_MEAL_EATEN: this much eaten)
          static bool sitDone = false;
          static const bool sitNow = getenv("PVC_SIT") && atoi(getenv("PVC_SIT"));
          if (sitNow && !sitDone && guestWho >= 0 && crowd->guest(guestWho) && guestChair >= 0) {
            sitDone = true;
            const HomePiece &gc = village.pieces[size_t(guestChair)];
            float best = 1e30f;
            for (int k = 0; k < int(village.pieces.size()); ++k) {
              const HomePiece &pc = village.pieces[size_t(k)];
              if (k == guestChair || !pc.placed || pc.kind != kPieceChair) continue;
              const float dk = std::hypot(pc.x - gc.x, pc.z - gc.z);
              if (dk < best) { best = dk; sitPiece = k; }
            }
            if (sitPiece >= 0) {
              const HomePiece &pc = village.pieces[size_t(sitPiece)];
              sitAt = homeC + homeSide * pc.x + homeOut * pc.z; sitAt.y = homeC.y; sitYaw = homeYaw + pc.yaw;
              if (getenv("PVC_TALKLOG")) printf("sit (test): chair %d at %.2f %.2f %.2f yaw %.2f\n", sitPiece, sitAt.x, sitAt.y, sitAt.z, sitYaw);
              static const int mealNow = getenv("PVC_MEAL") ? atoi(getenv("PVC_MEAL")) : 0;
              for (int k = 0; k < int(village.pieces.size()) && mealNow >= 1 && mealNow <= kDishCount; ++k) {
                const HomePiece &t = village.pieces[size_t(k)];
                if (t.placed && t.kind == kPieceTable && std::hypot(t.x - pc.x, t.z - pc.z) < 1.2f) {
                  mealDish = mealNow - 1; mealTable = k; mealChair = sitPiece; mealDay = day; mealDone = false;
                  mealEaten = getenv("PVC_MEAL_EATEN") ? float(atof(getenv("PVC_MEAL_EATEN"))) : 0.f;
                  break;
                }
              }
            }
          }
        }
        static const bool talkLog = getenv("PVC_TALKLOG") || getenv("PVC_AUTOTALK");
        if (walkWho >= 0) {  // a walk with a close friend: on till it's dark, you go home, or you send them home
          const GameState &gs = *gameHost;
          const float spd = std::hypot(gs.vel.x, gs.vel.z);
          const V3 me = gs.pos;
          const bool ashore = !terrain || (terrain->heightAt(me.x, me.z) > terrain->waterLevel() - 0.3f && !onDeck(decksUp, me));  // (out on a jetty too: no room beside you)
          if (spd > 0.5f) crowd->setPlayerHeading(V3{gs.vel.x / spd, 0.f, gs.vel.z / spd}, true, spd, ashore);
          else crowd->setPlayerHeading(V3{0, 0, 1}, false, 0.f, ashore);
          const bool inHome = homeIdx >= 0 && village.homeOwned() && inHomeWorld(me);
          std::string bye;
          if (walkEnd) bye = "-";
          else if (!crowd->companion(walkWho)) bye = "-";
          else if (hour >= (walkHands ? 23.f : 19.5f) || hour < 6.f) bye = walkHands ? "IT'S LATE, LOVE - I'D BETTER GET SOME SLEEP." : "IT'S GETTING DARK - I'LL HEAD HOME. THANK YOU FOR THE WALK!";
          else if (inHome) bye = "I'LL LEAVE YOU AT YOUR DOOR. THANK YOU FOR THE WALK - LET'S GO AGAIN SOON.";
          else if (village.ailing(walkWho)) bye = "I DON'T FEEL SO WELL. I'D BETTER GO HOME.";
          if (!bye.empty()) {
            const int w = walkWho;
            crowd->setCompanion(w, false);
            if (walkedDay.size() < size_t(crowd->count())) walkedDay.resize(size_t(crowd->count()), -1);
            const bool counts = walkT >= 60.f && walkedDay[size_t(w)] != day;
            walkedDay[size_t(w)] = day;
            if (counts) { NpcMemory &m = village.mem[size_t(w)]; m.friendship = std::min(100, m.friendship + kFriendWalk); village.remember(w, kMemWalk, day); }
            if (bye != "-") say(std::string(crowd->name(w)) + ": " + bye, 4.5f);
            for (char &ch : toast) ch = char(std::toupper((unsigned char)ch));
            if (talkLog) printf("walk: %s goes home after %.0f s%s\n", crowd->name(w), walkT, counts ? " (friendship up)" : "");
            walkWho = -1; walkEnd = 0; walkHands = false;
          } else {
            walkT += ndt;
            if (walkHands) {  // hand in hand: your hand and theirs, the sides you're on (once they're beside you)
              const V3 fp0 = crowd->body(walkWho).pos;
              const bool rgt = crowd->companionRight(walkWho), near = len(V3{fp0.x - me.x, 0.f, fp0.z - me.z}) < 1.2f && talkNpc != walkWho;
              if (near) {
                playerGest = rgt ? kGestHoldR : kGestHoldL; playerExpr = kExprHappy; playerReactT = std::max(playerReactT, 0.3f); socialWho = -1;
                crowd->react(walkWho, kExprHappy, rgt ? kGestHoldL : kGestHoldR, 0.3f);
              }
            }
            const bool chatting = talkNpc == walkWho;
            const V3 fp = crowd->body(walkWho).pos;
            const bool close = len(V3{fp.x - me.x, 0.f, fp.z - me.z}) < 6.f;
            // a word now and then: a place you've come to, someone you pass, the view, the weather, the hour, how they are
            if ((walkSayT -= ndt) <= 0.f && !chatting && close && toastT <= 0.f) {
              walkSayT = 30.f + 20.f * float((walkLine * 7 + 3) % 10) / 10.f;
              std::string m;
              for (size_t k = 0; k < pois.size() && m.empty(); ++k)
                if (!(walkPois >> k & 1u) && std::hypot(me.x - pois[k].p.x, me.z - pois[k].p.z) < 16.f) {
                  walkPois |= 1u << k;
                  const char *t[] = {"%s! I haven't been out here in years.", "%s. My father used to bring me here.", "Look - %s. Isn't it something?"};
                  char b[160]; snprintf(b, sizeof b, t[(walkLine + int(k)) % 3], pois[k].name.c_str()); m = b;
                }
              for (int j = 0; j < crowd->count() && m.empty(); ++j) {
                if (j == walkWho || j >= 64 || (walkMet >> j & 1u) || crowd->body(j).hidden || len(crowd->body(j).pos - me) > 8.f) continue;
                walkMet |= uint64_t(1) << j;
                m = std::string("There's ") + crowd->name(j) + (crowd->atWork(j) ? ". Hard at work, as always." : ". Shall we say hello?");
              }
              if (m.empty()) {
                const int k = walkLine++ % 6;
                const bool high = terrain && me.y - terrain->waterLevel() > 35.f;
                m = high && k < 3 ? "What a view from up here. You can see half the island."
                  : k == 0 && rain > 0.5f ? (snowCover > 0.3f ? "Listen to the snow under our feet." : "A little rain never hurt anyone. Well, not much.")
                  : k == 1 && hour >= 17.f ? "The light goes so golden this time of day."
                  : k == 1 ? (seasonOf(day) == kSpring ? "Everything's coming up green. I love the spring." : seasonOf(day) == kSummer ? "Smell that? Warm grass. Summer's the best of it."
                              : seasonOf(day) == kAutumn ? "The leaves are turning. It goes so quickly." : "Cold enough for you? I like the quiet of winter.")
                  : k == 2 ? "It's good to get out. I spend too long at home."
                  : k == 3 ? "I'm glad you asked me. Not many people do."
                  : k == 4 ? "Do you walk out here often? You know the way better than I do."
                  : "We should do this again.";
              }
              m = std::string(crowd->name(walkWho)) + ": " + m;
              for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
              say(m, 5.f);
              if (talkLog) printf("walk remark: %s\n", m.c_str());
            }
            // sometimes they find something for you on the way: whatever grows wild now
            if ((walkFindT -= ndt) <= 0.f && close && !chatting) {
              walkFindT = 50.f + 30.f * float((walkLine * 5 + 1) % 10) / 10.f;
              int wild[4], nw = 0;
              for (int k = kItemHerbs; k <= kItemBerries; ++k) if (inSeason(k, day) && village.bag[size_t(k)] < village.bagMax()) wild[nw++] = k;
              if (nw > 0 && (walkLine + int(walkT)) % 5 < 3) {
                const int it = wild[(walkLine * 3 + int(walkT)) % nw];
                ++village.bag[size_t(it)];
                std::string m = std::string(crowd->name(walkWho)) + " FOUND " + kErrandItems[it][0] + " FOR YOU";
                for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
                say(m, 4.f);
                if (talkLog) printf("walk find: %s\n", kErrandItems[it][0]);
              }
            }
          }
        }
        if (dateWho >= 0 && dateStage == 1) {  // on the way to a date: they walk beside you to the place
          const GameState &gs = *gameHost;
          const float spd = std::hypot(gs.vel.x, gs.vel.z);
          const V3 me = gs.pos;
          const bool ashore = !terrain || (terrain->heightAt(me.x, me.z) > terrain->waterLevel() - 0.3f && !onDeck(decksUp, me));
          if (spd > 0.5f) crowd->setPlayerHeading(V3{gs.vel.x / spd, 0.f, gs.vel.z / spd}, true, spd, ashore);
          else crowd->setPlayerHeading(V3{0, 0, 1}, false, 0.f, ashore);
          const int w = dateWho;
          dateT += dt;
          std::string bye;
          if (!crowd->companion(w)) bye = "-";
          else if (village.ailing(w)) bye = "I DON'T FEEL SO WELL. ANOTHER NIGHT?";
          else if (dateT > 420.f) bye = "IT'S GETTING LATE - WE'LL NEVER GET THERE. ANOTHER NIGHT?";
          const V3 fp = crowd->body(w).pos;
          const float toSpot = len(V3{me.x - dateSpot.x, 0.f, me.z - dateSpot.z}), toThem = len(V3{fp.x - me.x, 0.f, fp.z - me.z});
          if (!bye.empty()) {
            crowd->setCompanion(w, false);
            if (bye != "-") say(caps(std::string(crowd->name(w)) + ": " + bye), 4.5f);
            if (talkLog) printf("date: %s goes home before you got there\n", crowd->name(w));
            dateWho = -1; dateStage = 0;
          } else if (toSpot < (datePlace == kDateDinner ? 4.f : 7.f) && toThem < 6.f) {  // there: the first moment
            crowd->setCompanion(w, false);
            V3 f{std::sin(cam.yaw), 0.f, std::cos(cam.yaw)};
            const V3 at = me + f * 1.3f;
            crowd->setActivity(w, true, at, me, datePlace == kDateStars);
            if (datePlace == kDateDinner)  // (the dish you cook for them)
              for (int r = 0; r < kDishCount; ++r) if (village.bag[size_t(dishItem(r))] > 0) { --village.bag[size_t(dishItem(r))]; break; }
            talkNpc = w; talkLine = 0; talkT = kTalkHold; talkReq = 0; giftMode = socialMode = askMode = false;
            talkText = std::string("*") + kDateMoments[datePlace][0].scene + "*";
            dateStage = 2; dateK = 0; dateT = 0.f;
            if (talkLog) printf("date: at %s with %s\n", kDateWhere[datePlace], crowd->name(w));
          }
        }
        if (!village.dramaNews.empty() && toastT <= 0.f) {  // what happened overnight (a rival, a love rival, someone leaving you)
          say(village.dramaNews.front(), 5.f);
          if (talkLog) printf("drama news: %s\n", village.dramaNews.front().c_str());
          village.dramaNews.erase(village.dramaNews.begin());
        }
        if (!village.lifeNews.empty() && toastT <= 0.f) {  // the morning's news: your birthday
          say(village.lifeNews.front(), 5.f);
          if (talkLog) printf("life news: %s\n", village.lifeNews.front().c_str());
          village.lifeNews.erase(village.lifeNews.begin());
        }
        if (village.lifeGift >= 0) {  // a birthday present (already in the bag)
          if (crowd && village.lifeGiftFrom >= 0 && village.lifeGiftFrom < crowd->count()) say(caps(std::string(crowd->name(village.lifeGiftFrom)) + " GAVE YOU " + kErrandItems[village.lifeGift][0] + " FOR YOUR BIRTHDAY"), 4.f);
          village.lifeGift = village.lifeGiftFrom = -1;
        }
        {  // a supper (or birthday party) at a villager's you said yes to: a reminder at half past six, then come to their door
          const VillageCtx sc = villageCtx();
          const int w = village.dinnerWho;
          if (gameHost && crowd && w >= 0 && w < crowd->count() && village.supperDue(sc) && nightT < 0.f) {
            const V3 door = crowd->homeDoor(w);
            V3 d = door - gameHost->pos; d.y = 0.f;
            if (supperToldDay != day && toastT <= 0.f) {
              supperToldDay = day;
              say(caps(std::string(village.dinnerKind ? "THE PARTY AT " : "SUPPER AT ") + crowd->name(w) + "'S - THEIR DOOR IS " + std::to_string(int(len(d) + 0.5f)) + " M TO THE " + compassWord(d.x, d.z)), 5.f);
              if (talkLog) printf("supper: reminder, %s's door at %.1f %.1f %.1f\n", crowd->name(w), door.x, door.y, door.z);
            }
            V3 dn = crowd->body(w).pos - gameHost->pos; dn.y = 0.f;
            if ((len(d) < 4.5f || (len(dn) < 4.f && crowd->atHome(w, hour))) && talkNpc < 0 && together.act < 0) {
              nightT = 0.f; nightWho = w; nightKind = 1; nightDone = false;
              if (walkWho >= 0) walkEnd = 1;
              if (talkLog) printf("supper: at %s's (%s)\n", crowd->name(w), village.dinnerKind ? "party" : "supper");
            }
          }
        }
        if (nightT >= 0.f && nightKind == 1) {  // an evening at theirs: a fade, two hours on, the fade lifts
          nightT += dt;
          if (nightT >= 3.f && !nightDone) {
            nightDone = true;
            int dish = -1;
            const std::string t = village.supperHave(villageCtx(), dish);
            hour = std::min(hour + 2.f, 23.8f); resetAccum = resetHistory = true;
            if (!t.empty()) say(caps(t), 5.f);
            if (talkLog) printf("supper: %s (hour %.1f)\n", t.c_str(), hour);
          }
          if (nightT > 6.5f) { nightT = -1.f; nightWho = -1; nightKind = 0; }
        }
        if (nightT >= 0.f && nightKind == 0) {  // the night together: their word, a fade to black, morning (then the fade lifts)
          nightT += dt;
          if (nightT >= 3.f && !nightDone) {
            nightDone = true;
            if (hour >= 12.f) ++day;
            hour = village.pieceCount(kPieceClock) > 0 ? float(village.wakeHour) : 7.f; resetAccum = resetHistory = true;
            if (homeIdx >= 0 && village.homeOwned()) { warp = true; warpTo = homeDoor + homeOut * 1.5f; warpTo.y = terrain ? terrain->heightAt(warpTo.x, warpTo.z) + 0.05f : homeDoor.y; }
            if (walkWho >= 0) walkEnd = 1;
            talkNpc = -1; talkT = 0.f; socialMode = false;
            const bool saved = saveOn && saveGame();
            say(caps(std::string("THE NEXT MORNING") + (saved ? " - GAME SAVED" : "")), 3.5f);
            if (talkLog) printf("night: with %s; morning, day %d hour %.1f%s\n", nightWho >= 0 ? crowd->name(nightWho) : "?", day, hour, saved ? " (saved)" : "");
          }
          if (nightT > 6.5f) { nightT = -1.f; nightWho = -1; }
        }
        {  // test aid: PVC_WALK=n villager n is out walking with you (beside you at once; also with the clock paused)
          static bool walkDone = false;
          static const int walkNow = getenv("PVC_WALK") ? atoi(getenv("PVC_WALK")) : -1;
          if (walkNow >= 0 && !walkDone && walkNow < crowd->count()) {
            walkDone = true;
            const V3 f{std::sin(cam.yaw), 0.f, std::cos(cam.yaw)};
            crowd->setPlayerHeading(f, true);
            crowd->setCompanion(walkNow, true, &gameHost->pos);
            if (crowd->companion(walkNow)) { walkWho = walkNow; walkT = 0.f; walkSayT = 20.f; walkFindT = 40.f; walkPois = 0; walkMet = 0; walkLine = day; }
            if (talkLog) printf("walk (test): %s %s\n", crowd->name(walkNow), walkWho == walkNow ? "comes along" : "can't come");
          }
        }
        static int festSaid = -1, festRise = -1;  // lantern night: said once each
        if (festPhase == 3 && festSaid != day) { festSaid = day; say("LANTERN NIGHT - THE VILLAGE IS GATHERING ROUND THE FIRE", 4.5f); }
        static int feastSaid = -1, seasonSaid = day;  // the harvest feast, a new season: said once each
        static int winterSaid = -1;
        static int annivSaid = -1;  // your wedding anniversary: the day before, and the day
        if (annivSaid != day && hour >= 6.f && village.sweet >= 0 && (village.annivYears(day) || village.annivYears(day + 1)) && village.annivDone != day) {
          annivSaid = day;
          const std::string nm = caps(crowd->name(village.sweet));
          say("YOUR ANNIVERSARY WITH " + nm + (village.annivYears(day) ? " IS TODAY" : " IS TOMORROW"), 4.5f);
        }
        if (mwPhase == 3 && winterSaid != day) { winterSaid = day; say("MIDWINTER NIGHT - THE VILLAGE IS GATHERING ROUND THE FIRE", 4.5f); }
        if (fireOn && feastPhase(day, hour) == 3 && feastSaid != day) { feastSaid = day; say("THE HARVEST FEAST - THE VILLAGE IS EATING TOGETHER ON THE GREEN", 4.5f); }
        if (seasonSaid != day) {
          if (seasonOf(day) != seasonOf(seasonSaid)) say(std::string(kSeasonName[seasonOf(day)]) + " HAS COME", 4.f);
          seasonSaid = day;
        }
        if (festPhase == 3 && hour >= kFestivalRelease && festRise != day) { festRise = day; say("THE LANTERNS ARE RISING", 4.f); }
        static bool owned = false;
        if (village.homeOwned() != owned) {
          if (!owned && homeIdx >= 0 && village.homeDay == day && !first) say("THE HOUSE BY THE PATH IS YOURS NOW", 4.f);
          owned = village.homeOwned();
          if (homeLight >= 0) {  // the lantern inside: lit while it's yours
            PointLight L = world.state.lights[homeLight];
            L.radius = owned ? 0.06f : 0.f; L.emit = owned ? V3{1.f, 0.66f, 0.36f} * 110.f : V3{0, 0, 0};
            world.state.lights[homeLight] = L;  // (lightMask reads it)
            q.memcpy(gWorld, stage(&L, sizeof L), sizeof L, offsetof(WorldState, lights) + sizeof(PointLight) * size_t(homeLight));
            if (homeLightUp >= 0) {  // and upstairs, if there is one
              PointLight &U = world.state.lights[homeLightUp];
              const bool up = homeIdx >= 0 && world.houses[size_t(homeIdx)].info.upper;
              U.radius = up ? L.radius : 0.f; U.emit = up ? L.emit : V3{0, 0, 0};
              q.memcpy(gWorld, stage(&U, sizeof U), sizeof U, offsetof(WorldState, lights) + sizeof(PointLight) * size_t(homeLightUp));
            }
            world.state.homeLight = owned ? homeLight : -1;
            q.memcpy(gWorld, stage(&world.state.homeLight, sizeof(int)), sizeof(int), offsetof(WorldState, homeLight));
            resetAccum = true;
          }
        }
      }
      {  // lantern night, the harvest feast: everyone round the fire
        static const bool feastAll = getenv("PVC_FEAST") && atoi(getenv("PVC_FEAST"));
        const int fp = !fireOn ? 0 : feastAll ? (hour >= kFeastFrom && hour < kFeastTo ? 3 : 0) : feastPhase(day, hour);
        // love (errand.hpp Village::couples, match): a wedding on the green, a date by the fire
        auto caps = [](std::string m) { for (char &ch : m) ch = char(std::toupper((unsigned char)ch)); return m; };
        static const bool loveLog = getenv("PVC_TALKLOG") || getenv("PVC_NPCLOG") || getenv("PVC_LOVELOG");
        const VillageCtx lc = villageCtx();
        int wk = -1;
        const int wph = village.weddingPhase(lc, &wk);
        std::vector<V3> wedC(groupFire.size(), V3{0.f, -1e9f, 0.f});
        wedAt.y = -1e9f;
        auto byFire = [&](int who, float out, V3 &at, V3 &side) {  // clear ground `out` m from their village's fire, toward its green
          const int g = crowd->groupOf(who);
          if (size_t(g) >= groupFire.size() || groupFire[size_t(g)].y < -1e8f) return false;
          static std::map<std::pair<int, int>, std::pair<V3, V3>> found;  // (worked out once per village and distance)
          const auto key = std::make_pair(g, int(out * 10.f));
          if (auto it = found.find(key); it != found.end()) { at = it->second.first; side = it->second.second; return true; }
          const V3 f = groupFire[size_t(g)], h = crowd->group(g).home;
          V3 d0{h.x - f.x, 0.f, h.z - f.z};
          d0 = len(d0) > 0.5f ? norm(d0) : V3{1.f, 0.f, 0.f};
          for (int k = 0; k < 18; ++k) {  // toward the green, else a little round either way
            const float a = 0.35f * float((k + 1) / 2) * (k % 2 ? 1.f : -1.f), ca = std::cos(a), sa = std::sin(a);
            const V3 d{d0.x * ca - d0.z * sa, 0.f, d0.x * sa + d0.z * ca};
            at = f + d * out; side = V3{d.z, 0.f, -d.x};
            bool ok = !lc.clearSpot;
            if (!ok) { ok = true; for (float t : {-1.2f, -0.5f, 0.f, 0.5f, 1.2f}) ok = ok && lc.clearSpot(at.x + side.x * t, at.z + side.z * t); }
            for (float t : {-0.5f, 0.5f}) {  // (and the spots either side can be walked to from the green)
              const V3 p{at.x + side.x * t, f.y, at.z + side.z * t};
              ok = ok && crowd->canWalk(g, h, p);
            }
            if (ok || k == 17) break;
            if (k == 16) { at = f + d0 * out; side = V3{d0.z, 0.f, -d0.x}; break; }  // (nowhere clear: the first way)
          }
          at.y = terrain ? terrain->heightAt(at.x, at.z) : f.y;
          found[key] = {at, side};
          return true;
        };
        static int wedCouple[2] = {-1, -1};
        if (wph >= 2 && wk >= 0) {
          const Village::Couple &e = village.couples[size_t(wk)];
          V3 at, side;
          if (byFire(e.a, 5.f, at, side)) {
            const V3 f = groupFire[size_t(crowd->groupOf(e.a))];
            wedAt = at; wedYaw = std::atan2(at.x - f.x, at.z - f.z);
            if (wph == 3 || hour >= kWedFrom - 1.f) {  // the couple under the arbor (an hour early, before the green fills)
              crowd->setDate(e.a, true, at - side * 0.4f, at + side * 0.4f, kWedTo);
              crowd->setDate(e.b, true, at + side * 0.4f, at - side * 0.4f, kWedTo);
              wedCouple[0] = e.a; wedCouple[1] = e.b;
            }
            if (wph == 3) {  // now: everyone of that village round the arbor
              wedC[size_t(crowd->groupOf(e.a))] = at;
              static int wedSaid = -1;
              if (wedSaid != day) {
                wedSaid = day; say(caps("A WEDDING ON THE GREEN - " + std::string(crowd->name(e.a)) + " AND " + crowd->name(e.b)), 4.5f);
                if (loveLog) printf("wedding: %s and %s under the arbor at %.1f %.1f %.1f\n", crowd->name(e.a), crowd->name(e.b), at.x, at.y, at.z);
              }
              const V3 me = game ? gameHost->pos : cam.pos;
              if (std::hypot(me.x - at.x, me.z - at.z) < 14.f && village.weddingSeen != e.wedDay) {  // you came
                village.weddingSeen = e.wedDay; ++village.life.weddings;
                village.remember(e.a, kMemWedding, day, -1, e.b); village.remember(e.b, kMemWedding, day, -1, e.a);
              }
              static float logT = 0.f;
              if (loveLog && (logT += dt) > 5.f) {
                logT = 0.f;
                for (int w : {e.a, e.b})
                  printf("wedding: %s at %.1f %.1f %s hour %.2f -> %.1f %.1f ok %d blocked %d\n", crowd->name(w), crowd->body(w).pos.x, crowd->body(w).pos.z, crowd->atDate(w) ? "there" : "not there", hour,
                         crowd->brain(w).target.x, crowd->brain(w).target.z, crowd->body(w).targetOk, crowd->body(w).blocked);
              }
              static float vowT = 0.f;  // after the vows: a hug under the arbor, and the green cheers
              if (hour >= kWedVows && (vowT += dt) > 6.f && crowd->atDate(e.a) && crowd->atDate(e.b)) {
                vowT = 0.f;
                crowd->react(e.a, kExprHappy, kGestHug, 3.f); crowd->react(e.b, kExprHappy, kGestHug, 3.f);
                for (int i = 0; i < crowd->count(); ++i)
                  if (i != e.a && i != e.b && crowd->groupOf(i) == crowd->groupOf(e.a))
                    crowd->react(i, kExprHappy, (i + int(hour * 10.f)) % 3 == 0 ? kGestCheer : kGestClap, 2.5f);
              }
            }
          }
        } else if (wedCouple[0] >= 0) {
          crowd->setDate(wedCouple[0], false); crowd->setDate(wedCouple[1], false); wedCouple[0] = wedCouple[1] = -1;
        }
        bool wph3Sweet = false;  // (your wedding, now: the village gathers)
        {  // your own wedding: your sweetheart under the arbor (an hour early), the village round it at three;
           // stand with them and you're married. Married: they live in your house (a parting: back to theirs).
          const int sw = village.sweet;
          const bool justWed = sw >= 0 && village.sweetStage == kMarried && village.sweetDay == day && hour >= kWedFrom && hour < kWedTo;  // (the green celebrates on)
          const int sph = justWed ? 3 : village.sweetWeddingPhase(lc);
          static int sweetUnder = -1, sweetSaid = -1;
          V3 at, side;
          if (sph >= 2 && sw >= 0 && byFire(sw, 5.f, at, side)) {
            const V3 f = groupFire[size_t(crowd->groupOf(sw))];
            wedAt = at; wedYaw = std::atan2(at.x - f.x, at.z - f.z);
            if (sph == 2 && sweetSaid != day * 4 + 2) { sweetSaid = day * 4 + 2; say("YOUR WEDDING IS TODAY - AT 3, BY THE FIRE ON THE GREEN", 4.5f); }
            if (sph == 3 || hour >= kWedFrom - 1.f) { crowd->setDate(sw, true, at - side * 0.4f, at + side * 0.4f, kWedTo); sweetUnder = sw; }
            if (sph == 3) {
              wedC[size_t(crowd->groupOf(sw))] = at; wph3Sweet = true;
              if (sweetSaid != day * 4 + 3 && !justWed) { sweetSaid = day * 4 + 3; say(caps("YOUR WEDDING - STAND WITH " + std::string(crowd->name(sw)) + " UNDER THE ARBOR"), 4.5f); }
              const V3 me = game ? gameHost->pos : cam.pos;
              if (!justWed && std::hypot(me.x - at.x, me.z - at.z) < 2.2f && crowd->atDate(sw)) {
                village.sweetMarry(lc);
                crowd->react(sw, kExprLaugh, kGestHug, 4.f);
                playerExpr = kExprHappy; playerGest = kGestHug; playerReactT = 3.5f; socialWho = sw;
                for (int i = 0; i < crowd->count(); ++i)
                  if (i != sw && crowd->groupOf(i) == crowd->groupOf(sw)) crowd->react(i, kExprHappy, i % 3 ? kGestClap : kGestCheer, 4.f);
                say(caps("YOU AND " + std::string(crowd->name(sw)) + " ARE MARRIED! - " + std::to_string(kHoneymoonDays) + " DAYS OF HONEYMOON"), 5.f);
                if (loveLog) printf("wedding: you and %s are married\n", crowd->name(sw));
              }
            }
          } else if (sweetUnder >= 0 && (sph == 0 || sweetUnder != sw)) {
            crowd->setDate(sweetUnder, false); sweetUnder = -1;
          }
          for (int i = 0; i < crowd->count() && size_t(i) < npcHouse0.size(); ++i) {
            const bool ours = ((i == sw && village.sweetStage == kMarried) || i == village.housemate) && homeIdx >= 0 && village.homeOwned();  // (your partner, your housemate)
            if (ours) crowd->setHouse(i, homeIdx);
            else if (homeIdx >= 0 && crowd->house(i) == homeIdx && npcHouse0[size_t(i)] != homeIdx) crowd->setHouse(i, npcHouse0[size_t(i)]);
          }
        }
        const bool gatherAll = festPhase == 3 || fp == 3 || mwPhase == 3;
        int remWho = -1;  // a remembrance: the evening someone passed on, their village round its fire
        for (int i : village.passings) if (village.passedDay[size_t(i)] == day && hour >= kRememberFrom && hour < kRememberTo) remWho = i;
        static int remSaid = -1;
        if (remWho >= 0 && remSaid != day) { remSaid = day; say(caps("THE VILLAGE GATHERS AT THE FIRE TO REMEMBER " + std::string(crowd->name(remWho))), 5.f); }
        if (remWho >= 0 && !gatherAll && !((wph == 3 && wk >= 0) || wph3Sweet)) {
          std::vector<V3> rc(groupFire.size(), V3{0.f, -1e9f, 0.f});
          const int g = crowd->groupOf(remWho);
          if (size_t(g) < rc.size()) rc[size_t(g)] = groupFire[size_t(g)];
          crowd->setGather(true, rc, kRememberTo);
        } else if (((wph == 3 && wk >= 0) || wph3Sweet) && !gatherAll) crowd->setGather(true, wedC, kWedTo);
        else crowd->setGather(gatherAll, groupFire, fp == 3 ? kFeastTo : mwPhase == 3 ? kMidwinterTo : kFestivalTo);  // (each village at its own fire)
        {  // your party: the guests gather before your door from six; each one fed from your bag as they come; over at ten
          const bool can = homeIdx >= 0 && village.homeOwned() && terrain;
          if (can) { partyAt = homeDoor + homeOut * 5.f; partyAt.y = terrain->heightAt(partyAt.x, partyAt.z); }
          const bool on = can && village.partyDay == day && hour >= Village::kPartyFrom && hour < Village::kPartyTo;
          static bool was = false;
          static int saidDay = -1;
          if (on != was) {
            crowd->setParty(on, partyAt, on ? village.partyGuests(day) : std::vector<int>{}, Village::kPartyTo);
            if (on && saidDay != day) {
              saidDay = day;
              const size_t n = village.partyGuests(day).size();
              const std::string what = village.partyKindLabel(village.partyKind, day);
              say(caps(n == 0 ? what + " - NOBODY'S COMING TONIGHT" : what + " - " + std::to_string(n) + (n == 1 ? " GUEST IS" : " GUESTS ARE") + " ON THEIR WAY"), 4.f);
            }
            if (on && getenv("PVC_TALKLOG")) printf("party: on at %.1f %.1f %.1f, %zu guests\n", partyAt.x, partyAt.y, partyAt.z, village.partyGuests(day).size());
          }
          if (on)
            for (int i : village.partyGuests(day)) {
              if (i >= crowd->count() || crowd->body(i).hidden) continue;
              const V3 p = crowd->body(i).pos;
              if (std::hypot(p.x - partyAt.x, p.z - partyAt.z) > 7.5f) continue;
              const int dish = village.partyArrive(i);
              if (dish == -2) continue;  // (here already)
              const std::string nm = crowd->name(i);
              const int gift = village.partyGiftNow;
              const std::string pres = gift >= 0 ? std::string(" - A PRESENT FOR YOU: ") + kErrandItems[gift][0] : std::string();
              if (dish >= 0) { crowd->react(i, kExprLaugh, kGestCheer, 2.5f); say(caps(nm + " ARRIVES AND TUCKS INTO YOUR " + kErrandItems[dish][0] + pres), 3.f); }
              else { crowd->react(i, kExprHappy, kGestWave, 2.f); say(caps(nm + " ARRIVES AT YOUR PARTY" + pres), 2.5f); }
              if (getenv("PVC_TALKLOG")) printf("party: %s arrived, %s\n", nm.c_str(), dish >= 0 ? kErrandItems[dish][0] : "nothing to eat");
            }
          static float mingleAt = -1.f;  // the guests mingle every half hour (two of them: getting on, hitting it off, a row)
          if (on && hour >= mingleAt) {
            if (mingleAt >= 0.f && mingleAt < Village::kPartyTo) {
              int a = -1, b = -1;
              const std::string m = village.partyMingle(villageCtx(), a, b);
              if (a >= 0 && b >= 0 && a < crowd->count() && b < crowd->count()) {
                const bool row = m.find("WORDS") != std::string::npos;
                for (int k : {a, b}) crowd->react(k, row ? kExprCross : m.empty() ? kExprHappy : kExprLaugh, row ? kGestShrug : kGestCheer, 2.5f);
                if (!m.empty()) say(caps(std::string(crowd->name(a)) + " AND " + crowd->name(b) + " " + m), 3.5f);
                if (getenv("PVC_TALKLOG")) printf("party: mingle %s and %s: %s\n", crowd->name(a), crowd->name(b), m.empty() ? "(chatted)" : m.c_str());
              }
            }
            mingleAt = (mingleAt < 0.f ? std::max(hour, Village::kPartyFrom) : mingleAt) + 0.5f;
          }
          if (!on) mingleAt = -1.f;
          if (village.partyDay >= 0 && (day > village.partyDay || (day == village.partyDay && hour >= Village::kPartyTo))) {  // over (or slept through)
            std::string res;
            const int came = village.partyEnd(villageCtx(), res);
            if (on || was) crowd->setParty(false, partyAt, {}, 0.f);
            say(caps(res), 6.f);
            if (getenv("PVC_TALKLOG")) printf("party: over, %d came: %s\n", came, res.c_str());
          }
          was = on && village.partyDay == day;
          partyNow = was;
        }
        village.weddingsDone(lc);
        for (const Village::Couple &e : village.couples) {  // the newlyweds: the younger moves in with the other (and after a load)
          if (e.stage != kMarried) continue;
          const int mv = village.mover(lc, e), other = mv == e.a ? e.b : e.a;
          if (crowd->house(other) >= 0) crowd->setHouse(mv, crowd->house(other));
        }
        {  // the date: the two by the fire from kDateFrom; at kDateAsk, the asking
          const Village::Match &mt = village.match;
          static int dateOn[2] = {-1, -1};
          V3 at, side;
          const bool keep = mt.stage == 5 && mt.result == 1 && mt.day == day && hour < kDateTo;  // (yes: a while longer together)
          if ((village.dateTonight(lc) || keep) && byFire(mt.a, 2.6f, at, side)) {
            crowd->setDate(mt.a, true, at - side * 0.5f, at + side * 0.5f, kDateTo);
            crowd->setDate(mt.b, true, at + side * 0.5f, at - side * 0.5f, kDateTo);
            dateOn[0] = mt.a; dateOn[1] = mt.b;
            const bool both = crowd->atDate(mt.a) && crowd->atDate(mt.b);
            static float logT = 0.f;
            if (loveLog && (logT += dt) > 5.f) {
              logT = 0.f;
              for (int w : {mt.a, mt.b})
                printf("date: %s at %.1f %.1f %s hour %.2f -> %.1f %.1f (spot %.1f %.1f)\n", crowd->name(w), crowd->body(w).pos.x, crowd->body(w).pos.z, crowd->atDate(w) ? "there" : "not there", hour,
                       crowd->brain(w).target.x, crowd->brain(w).target.z, at.x, at.z);
            }
            static float shyT = 0.f;
            if (mt.stage == 4 && both && (shyT += dt) > 5.f) { shyT = 0.f; crowd->react(mt.a, kExprShy, kGestNone, 3.f); crowd->react(mt.b, kExprShy, kGestNone, 3.f); }
            if (mt.stage == 4 && hour >= kDateAsk && (both || hour >= kDateAsk + 0.5f)) {
              const V3 me = game ? gameHost->pos : cam.pos;
              const bool there = std::hypot(me.x - at.x, me.z - at.z) < 15.f;
              const std::string a = crowd->name(mt.a), b = crowd->name(mt.b);
              const bool yes = village.dateAsk(lc, there);
              if (yes) { crowd->react(mt.a, kExprLaugh, kGestHug, 4.f); crowd->react(mt.b, kExprHappy, kGestHug, 4.f); }
              else { crowd->react(mt.a, kExprSad, kGestShrug, 4.f); crowd->react(mt.b, kExprSad, kGestPat, 4.f); }
              if (there) say(caps(a + " ASKED " + b + (yes ? " OUT - THEY SAID YES!" : " OUT - THEY SAID NO")), 4.5f);
              if (loveLog) printf("date: %s asked %s: %s (rel %d)\n", a.c_str(), b.c_str(), yes ? "yes" : "no", village.rel(lc, mt.a, mt.b));
            }
          } else if (dateOn[0] >= 0) {
            crowd->setDate(dateOn[0], false); crowd->setDate(dateOn[1], false); dateOn[0] = dateOn[1] = -1;
          }
        }
        {  // villagers' own dates: a couple by their village's fire of an evening (kCoupleDateFrom to kCoupleDateTo), dancing close
          static std::vector<std::pair<int, int>> on;
          static int toldDay = -1;
          std::vector<std::pair<int, int>> now;
          if (hour >= kCoupleDateFrom && hour < kCoupleDateTo && fp != 3 && festPhase != 3 && mwPhase != 3)
            for (int g = 0; g < int(groupFire.size()); ++g) {
              int a, b;
              V3 at, side;
              if (!village.coupleDate(lc, g, a, b) || a >= crowd->count() || b >= crowd->count() || !byFire(a, 4.2f, at, side)) continue;
              crowd->setDate(a, true, at - side * 0.45f, at + side * 0.45f, kCoupleDateTo);
              crowd->setDate(b, true, at + side * 0.45f, at - side * 0.45f, kCoupleDateTo);
              now.push_back({a, b});
              const bool both = crowd->atDate(a) && crowd->atDate(b);
              static float sway = 0.f;
              if (both && (sway += dt) > 6.f) {  // (a slow dance, a kiss now and then)
                sway = 0.f;
                const int gg = (talkHash(uint32_t(frameCounter)) % 3u) ? kGestSlow : kGestKiss;
                crowd->react(a, kExprHappy, gg, 5.f); crowd->react(b, kExprHappy, gg, 5.f);
              }
              const V3 me = game ? gameHost->pos : cam.pos;
              if (both && toldDay != day && std::hypot(me.x - at.x, me.z - at.z) < 25.f) {
                toldDay = day;
                say(caps(std::string(crowd->name(a)) + " AND " + crowd->name(b) + " ARE ON A DATE BY THE FIRE"), 4.f);
              }
              if (loveLog) { static float lt = 0.f; if ((lt += dt) > 5.f) { lt = 0.f; printf("couple date: %s and %s %s (at %.1f %.1f)\n", crowd->name(a), crowd->name(b), both ? "there" : "on the way", at.x, at.z); } }
            }
          for (auto [a, b] : on)
            if (std::find(now.begin(), now.end(), std::make_pair(a, b)) == now.end()) { crowd->setDate(a, false); crowd->setDate(b, false); }
          on = now;
        }
        crowd->setWinter(snowCover > 0.3f);  // coats on while the snow lies (last frame's season)
        crowd->setLanterns(lampsNow > 0.35f);  // and lanterns out after dark, like yours
      }
      { const auto w0 = std::chrono::steady_clock::now();
        crowd->setHelper(lendWho);
        crowd->setView(V3{std::sin(cam.yaw), 0.f, std::cos(cam.yaw)});  // (camera convention: forward (sin yaw, cos yaw))
        crowd->tick(ndt, game ? gameHost->pos : cam.pos, cam.pos, tAnim, hour, talkNpc == lendWho && lendWho >= 0 ? -1 : talkNpc);  // (helping: they work on while you talk)
        hostWaitNpc += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - w0).count(); }
      static const bool npcLog = getenv("PVC_NPCLOG") != nullptr;  // each villager's routine, every 2 s of game time
      static float npcLogT = 0.f;
      if (npcLog && (npcLogT += ndt) >= 2.f) {
        npcLogT = 0.f;
        static const char *kPhase[] = {"out", "going home", "indoors", "entering", "leaving", "at home"};
        printf("hour %.2f\n", hour);
        for (int i = 0; i < crowd->count(); ++i) {
          const NpcBrain &b = crowd->brain(i); const NpcBody &s = crowd->body(i);
          printf("  %-7s %-10s house %2d at %6.1f %6.1f -> %6.1f %6.1f%s%s wait %.1f door %.1f m%s", crowd->name(i), kPhase[b.phase], b.house, s.pos.x,
                 s.pos.z, b.target.x, b.target.z, s.targetOk ? "" : " (unreachable)", s.blocked ? " (blocked)" : "", b.wait,
                 std::hypot(s.pos.x - b.door.x, s.pos.z - b.door.z), b.ailing ? " ill" : "");
          if (b.visit >= 0) printf(" visiting %s %.1f m", crowd->name(b.visit), len(crowd->body(b.visit).pos - s.pos));
          if (b.atWork) printf(" working"); else if (b.toWork) printf(" to work");
          if (b.guest) printf(b.seated ? " guest, seated" : " guest, %s %d of %d", b.guestOut ? "out" : "in", b.guestK + 1, b.guestN);
          if (b.path.size() > 1) printf(" (waypoint %d of %zu)", b.pathK + 1, b.path.size());
          printf("\n");
        }
      }
      if (houseLight0 >= 0) {  // a villager's house: the lantern inside lit while someone is home and awake
        static std::vector<int> lit;
        lit.resize(world.houses.size(), -1);
        for (int h = 0; h < int(world.houses.size()); ++h) {
          static const bool allLit = getenv("PVC_HOUSELIT") != nullptr;  // test aid: every villager's lantern lit
          const int on = !world.houses[size_t(h)].home && (allLit || crowd->lampsOn(h, hour)) ? 1 : 0;
          if (on == lit[h]) continue;
          lit[h] = on;
          PointLight &L = world.state.lights[houseLight0 + h];
          L.radius = on ? 0.06f : 0.f; L.emit = on ? V3{1.f, 0.62f, 0.3f} * 110.f : V3{0, 0, 0};
          q.memcpy(gWorld, stage(&L, sizeof L), sizeof L, offsetof(WorldState, lights) + sizeof(PointLight) * size_t(houseLight0 + h));
          if (npcLog) printf("house %d: lantern %s at %.2f\n", h, on ? "lit" : "out", hour);
        }
      }
      auto c1 = std::chrono::steady_clock::now();
      if (exprTest[0] >= 0) { crowd->testExpr = int(exprTest[0]); crowd->testGest = int(exprTest[1]); crowd->testGestT = exprTest[2]; }
      // villagers look at you (your head: the camera in first person, your character's otherwise),
      // and move their mouths while their line is new
      crowd->lookOn = true;
      crowd->lookAt = game && thirdPerson ? gameHost->pos + V3{0.f, 0.93f * charParams.height, 0.f} : cam.pos;
      {
        static std::string spoke; static int spokeNpc = -1;
        if (talkNpc < 0) { spoke.clear(); spokeNpc = -1; }
        else if (ndt > 0.f && !talkText.empty() && (talkText != spoke || talkNpc != spokeNpc)) { crowd->speak(talkNpc, talkText.size()); spoke = talkText; spokeNpc = talkNpc; }
      }
      static std::vector<int> humanWanted;  // the nearest villagers last bake (MakeHuman bodies: theirs, once built)
      hsys.init(q, wf != nullptr);
      if (hsys.on() && !hsys.gltfOf)  // villagers as glTF characters (Settings, Interface, Villagers' bodies): a few, half or all, each one of the folders' models
        hsys.gltfOf = [&](int i) -> std::string {
          static std::vector<std::string> files; static int share = -1;
          const int sh = getenv("PVC_NPC_CHARS") ? std::clamp(atoi(getenv("PVC_NPC_CHARS")), 0, 3) : settings.villagerChars;
          if (sh != share) { share = sh; files = characterFiles(); }  // (the folders read again when the setting changes)
          if (!sh || files.empty()) return std::string();
          uint32_t h = uint32_t(i) * 2654435761u; h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
          if (int(h % 4u) >= (sh == 1 ? 1 : sh == 2 ? 2 : 4)) return std::string();
          return files[(h >> 8) % files.size()];
        };
      if (hsys.on()) crowd->clearHuman();  // (then the ones with a body, among the nearest)
      if (hsys.on())
        for (auto &[i, e] : hsys.npcs) {
          if (i >= crowd->count()) { e.ready = false; continue; }  // (a new village: fewer people)
          if (e.ready && memcmp(&e.params, &crowd->params(i), sizeof(CharacterParams))) e.ready = false;  // (a new look: rebuilt)
          if (e.ready && hsys.gltfOf && e.gPath != hsys.gltfOf(i)) e.ready = false;  // (Settings, Villagers' bodies changed: rebuilt)
          crowd->setHuman(i, e.ready && std::find(humanWanted.begin(), humanWanted.end(), i) != humanWanted.end());
        }
      { static const bool lod = !getenv("PVC_NPC_LOD") || atoi(getenv("PVC_NPC_LOD")); crowd->setLod(lod); }  // (PVC_NPC_LOD=0: every one posed every frame)
      crowd->bake(ndt, cam.pos);
      if (hsys.on()) {  // their bodies posed as their figures are; the next one wanted built on the worker
        const auto t0 = std::chrono::steady_clock::now();
        hsys.n = 0;
        humanWanted.clear();
        for (int k = 0; k < crowd->drawn() && int(humanWanted.size()) < hsys.maxNpcs; ++k) humanWanted.push_back(crowd->drawnIndex(k));
        if (!hsys.paramsOf) hsys.paramsOf = [&](int i) { return crowd->params(i); };
        {  // what to build: the drawn first (nearest first), then (prebuild) everyone else, nearest first
          static std::vector<int> order; static std::vector<std::pair<float, int>> rest;
          order = humanWanted;
          if (hsys.prebuild) {
            rest.clear();
            for (int i = 0; i < crowd->count(); ++i)
              if (std::find(humanWanted.begin(), humanWanted.end(), i) == humanWanted.end()) rest.push_back({len(crowd->body(i).pos - cam.pos), i});
            std::sort(rest.begin(), rest.end());
            for (auto &r : rest) order.push_back(r.second);
          }
          hsys.serviceNpcs(q, order, ++hsys.frame);
          static bool allDone = false; static auto tStart = std::chrono::steady_clock::now();
          if (!allDone && hsys.prebuild && hsys.built >= crowd->count()) {
            allDone = true;
            printf("MakeHuman: all %d villagers' bodies built, %.1f s after the first\n", crowd->count(), std::chrono::duration<double>(std::chrono::steady_clock::now() - tStart).count());
          }
        }
        HumanSys::Npc *posed[kHumanSlots]; int posedI[kHumanSlots];
        for (int k = 0; k < crowd->drawn() && hsys.n < kHumanSlots - 1; ++k) {
          const int i = crowd->drawnIndex(k);
          if (!crowd->human(i)) continue;  // (drawn as a figure this bake)
          auto it = hsys.npcs.find(i);
          if (it == hsys.npcs.end() || !it->second.ready) continue;
          HumanSys::Npc &e = it->second;
          e.used = hsys.frame;
          e.view.who = 1 + k; e.view.props = 0;
          posed[hsys.n] = &e; posedI[hsys.n] = i;
          hsys.views[1 + hsys.n++] = e.view;
        }
        if (!getenv("PVC_HUMAN_STILL")) {  // the bones on all cores (a third of a ms a body), then each body skinned on the GPU
          static std::vector<HBoneM> M[kHumanSlots]; static std::vector<float> W[kHumanSlots];
          int sk[kHumanSlots], ns = 0;  // (far ones only on the frames their figure is posed: crowd LOD)
          for (int s = 0; s < hsys.n; ++s) posed[s]->gpu->keepPrev();  // (last frame's triangles: motion for the denoiser and upscaler; still ones too, so theirs match)
          for (int s = 0; s < hsys.n; ++s) if (crowd->posedNow(posedI[s]) || !posed[s]->skinned) sk[ns++] = s;
          auto bones = [&](int j) {
            const int s = sk[j];
            HumanSys::Npc &e = *posed[s];
            if (e.g) {  // a glTF character: its clips by what they're doing; what they hold to its hands (next bake)
              const float gdt = e.play.lastT < 0.0 ? 0.f : float(std::fmax(double(tAnim) - e.play.lastT, 0.0)); e.play.lastT = tAnim;
              M[j] = e.g->animate(e.play, std::fmin(gdt, 0.5f), gltfMoveOf(crowd->anim(posedI[s]))); W[j] = humanUnitWeights(crowd->pose(posedI[s]).rig);
              V3 hd[2];
              if (e.g->hands(M[j], hd)) crowd->setHands(posedI[s], hd); else crowd->clearHands(posedI[s]);
              return;
            }
            crowd->clearHands(posedI[s]);
            const CharRig &rig = crowd->pose(posedI[s]).rig;
            M[j] = hsys.assets->poseMats(e.body, rig, e.rig0); W[j] = humanUnitWeights(rig);
          };
          tbb::parallel_for(0, ns, bones);
          HumanGPU *g[kHumanSlots];
          for (int j = 0; j < ns; ++j) { g[j] = posed[sk[j]]->gpu.get(); posed[sk[j]]->skinned = true; }
          if (ns) hsys.poser->pose(g, M, W, ns);
        }
        if (prof) {
          static double hs = 0; static int hn = 0;
          hs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
          if (++hn % 120 == 0) { printf("  MakeHuman villagers: %d drawn, %zu built; pose (host) %.2f ms\n", hsys.n, hsys.npcs.size(), hs / 120); hs = 0; }
        }
      }
      if (wf) wf->npcs = crowd->drawn();  // their ray passes run only when some are drawn
      if (npcLight0 >= 0) {  // the villagers' lanterns: the nearest few lit (a candle's flicker each)
        PointLight now[kNpcLanterns];
        const std::vector<V3> &ls = crowd->lanterns();
        for (int k = 0; k < kNpcLanterns; ++k) {
          PointLight L = world.state.lights[npcLight0 + k]; L.radius = 0.03f;
          if (k < int(ls.size())) {
            const float fl = 0.92f + 0.05f * std::sin(tAnim * 13.f + 2.1f * k) + 0.03f * std::sin(tAnim * 29.f + 1.f + 1.7f * k);
            L.pos = ls[size_t(k)]; L.postY = L.pos.y; L.emit = V3{1.f, 0.66f, 0.3f} * (60.f * 1.25f * fl);
          } else {
            L.emit = V3{0, 0, 0};
          }
          now[k] = L;
        }
        if (openWorld && village.glowing(day, hour)) {  // the glow charm: a soft blue-green light floating over your shoulder (in place of the farthest lantern)
          PointLight &L = now[kNpcLanterns - 1];
          const float bob = 0.08f * std::sin(tAnim * 1.7f);
          float fx = gameHost->pos.x - cam.pos.x, fz = gameHost->pos.z - cam.pos.z;  // (over the shoulder the camera sees: right of the player, a little toward you)
          const float fl = std::sqrt(fx * fx + fz * fz); if (fl > 1e-3f) { fx /= fl; fz /= fl; } else { fx = 0.f; fz = 1.f; }
          L.pos = gameHost->pos + V3{-fz * 0.6f - fx * 0.25f + 0.12f * std::cos(tAnim * 0.9f), 1.85f + bob, fx * 0.6f - fz * 0.25f + 0.12f * std::sin(tAnim * 0.9f)};
          L.postY = L.pos.y;
          L.emit = V3{0.3f, 0.9f, 1.f} * (90.f * (0.95f + 0.05f * std::sin(tAnim * 5.f))); L.radius = 0.07f;  // (a wisp you can see)
        }
        if (lightT > 0.f && kNpcLanterns >= 2) {  // the light spell: a bright warm-white orb, gently bobbing (fading its last ten seconds)
          lightT = std::max(0.f, lightT - (animPaused ? 0.f : dt));
          PointLight &L = now[kNpcLanterns - 2];
          L.pos = lightAt + V3{0.f, 0.12f * std::sin(tAnim * 1.3f), 0.f}; L.postY = L.pos.y; L.radius = 0.12f;
          L.emit = V3{1.f, 0.93f, 0.8f} * (160.f * std::min(1.f, lightT / 10.f));
        }
        if (sparkT > 0.f && kNpcLanterns >= 4) {  // the sparks spell: a burst rising and changing color (in place of the nearest lantern)
          sparkT = std::max(0.f, sparkT - (animPaused ? 0.f : dt));
          PointLight &L = now[kNpcLanterns - 4];
          const float t = kSparkSecs - sparkT, ph = std::fmod(t * 1.6f, 4.f);
          static const V3 kCol[4] = {V3{1.f, 0.25f, 0.15f}, V3{1.f, 0.8f, 0.2f}, V3{0.3f, 1.f, 0.35f}, V3{0.35f, 0.5f, 1.f}};
          const int ci = int(ph);
          L.pos = sparkAt + V3{0.4f * std::sin(t * 5.f), 0.5f + 1.2f * std::fmod(t * 1.6f, 1.f), 0.4f * std::cos(t * 4.f)}; L.postY = L.pos.y; L.radius = 0.14f;  // (big enough to see as a burst)
          L.emit = kCol[ci] * (70.f * (1.f - 0.6f * std::fmod(t * 1.6f, 1.f)) * std::min(1.f, sparkT));
        }
        if (spiritOut && kNpcLanterns >= 3) {  // a spirit: a soft light, brighter as it trusts you, breathing (forest green-gold, lake moon-blue, hearth ember)
          PointLight &L = now[kNpcLanterns - 3];
          const float tr = float(village.spiritTrust[spiritK]) / float(kSpiritMax);
          static const V3 kCol[kSpirits] = {V3{0.65f, 1.f, 0.45f}, V3{0.3f, 0.6f, 1.f}, V3{1.f, 0.5f, 0.18f}, V3{1.f, 0.82f, 0.5f}, V3{0.7f, 0.95f, 1.f}, V3{0.75f, 0.75f, 1.f}};
          L.pos = spiritPos; L.postY = L.pos.y; L.radius = spiritK == kSpiritHearth ? 0.08f : 0.2f;
          L.emit = kCol[spiritK] * ((spiritShown ? 0.45f : 1.f) * (45.f + 55.f * tr) * (spiritK == kSpiritHearth ? 0.4f + 0.12f * std::sin(tAnim * 7.3f) * std::sin(tAnim * 3.1f) : 0.85f + 0.15f * std::sin(tAnim * 2.2f)));
        }
        if (std::memcmp(now, &world.state.lights[npcLight0], sizeof now) != 0) {
          std::memcpy(&world.state.lights[npcLight0], now, sizeof now);
          q.memcpy(gWorld, stage(now, sizeof now), sizeof now, offsetof(WorldState, lights) + sizeof(PointLight) * size_t(npcLight0));
        }
        npcLit = !ls.empty() || (openWorld && village.glowing(day, hour)) || lightT > 0.f || spiritOut || sparkT > 0.f;
        setLamp0();
      }
      if (prof && crowd->drawn()) {  // the batched bake, timed from 4 frames back
        static sycl::event ring[4]; static bool full[4] = {}; static double nsum = 0; static int nn = 0;
        int r = nn & 3;
        if (full[r]) nsum += (ring[r].get_profiling_info<info::event_profiling::command_end>() - ring[r].get_profiling_info<info::event_profiling::command_start>()) * 1e-6;
        ring[r] = crowd->lastEvent(); full[r] = true;
        if (++nn % 120 == 0) { printf("  NPC bake %.2f ms, %.2f M voxels\n", nsum / 120, crowd->lastVoxels() / 1e6); nsum = 0; }
      }
      auto c2 = std::chrono::steady_clock::now();
      static double tickMs = 0, bakeMs = 0; static int nFrames = 0;
      tickMs += std::chrono::duration<double, std::milli>(c1 - c0).count();
      bakeMs += std::chrono::duration<double, std::milli>(c2 - c1).count();
      if (prof && ++nFrames % 120 == 0) {
        long np; float pt, pm; crowd->pathStats(np, pt, pm);
        printf("  NPCs (CPU): tick + readback %.2f ms, pose + enqueue bakes %.2f ms; %d drawn, %d indoors, hour %.2f; %ld paths, %.2f ms each, longest %.2f ms\n",
               tickMs / 120, bakeMs / 120, crowd->drawn(), crowd->indoors(), hour, np, np ? pt / np : 0.f, pm);
        tickMs = bakeMs = 0;
      }
    }

    if (hsys.on()) {  // every MakeHuman body drawn this frame: [0] the player's (off till built), then the villagers'
      static HumanView last[kHumanSlots]; static int lastN = -1;
      hsys.views[0] = hsys.playerView;
      const int n = 1 + (crowd ? hsys.n : 0);
      if (n != lastN || memcmp(last, hsys.views, sizeof(HumanView) * size_t(n))) {
        memcpy(last, hsys.views, sizeof(HumanView) * size_t(n)); lastN = n;
        q.memcpy(gWorld, stage(hsys.views, sizeof(HumanView) * size_t(n)), sizeof(HumanView) * size_t(n), offsetof(WorldState, humans));
        q.memcpy(gWorld, stage(&n, sizeof n), sizeof n, offsetof(WorldState, humanN));
      }
    }

    // footprints in the snow (footprints.hpp): a print every step on snowy ground, yours and the
    // villagers'. The ones near you go up when there's a new one, you move on, or they fill in.
    if (openWorld && terrain) {
      static Footprints prints;
      static SnowPrints up;  // (large)
      static uint32_t upSerial = ~0u; static float upClock = -1e9f, upX0 = 1e9f, upZ0 = 1e9f; static int upN = -1;
      const float water = terrain->waterLevel();
      auto onSnow = [&](V3 p) {  // feet on snowy ground: not in the water, on a floor or a rock, in a house
        if (snowCover < 0.15f) return false;
        const float gy = terrain->heightAt(p.x, p.z);
        if (gy < water + 0.05f || std::fabs(p.y - gy) > 0.12f) return false;
        for (const HousePlaced &h : world.houses) {
          const V3 d = p - h.center, side{h.out.z, 0.f, -h.out.x};
          if (std::fabs(dot(d, side)) < h.info.w * 0.5f + 0.3f && std::fabs(dot(d, h.out)) < h.info.d * 0.5f + 0.3f) return false;
        }
        return true;
      };
      const bool clockOn = dayCycle && !animPaused && !customizing;
      prints.tick(float(day), hour, clockOn ? dt * 24.f / dayLength : 0.f, snowCover > 0.3f ? rain : 0.f);
      const V3 me = game ? gameHost->pos : cam.pos;
      if (game) {
        const GameState &g = *gameHost;
        prints.step(0, g.pos.x, g.pos.z, std::hypot(g.vel.x, g.vel.z), g.onGround && !fly && !customizing && onSnow(g.pos));
      }
      if (crowd)
        for (int i = 0; i < crowd->count(); ++i) {
          const NpcBody &b = crowd->body(i);
          prints.step(1 + i, b.pos.x, b.pos.z, b.speed, !b.hidden && len(b.pos - me) < 80.f && onSnow(b.pos));
        }
      static const char *trail = getenv("PVC_TRAIL");  // test aid: two trails walked in front of the camera
      static bool laid = false;
      if (trail && !laid && snowCover >= 0.15f) {
        laid = true;
        for (int t = 0; t < 2; ++t) {
          const float fy = cam.yaw, rx = std::cos(fy), rz = -std::sin(fy);
          float x = cam.pos.x + std::sin(fy) * (t ? 7.f : 1.5f) - rx * (t ? 6.f : 0.f), z = cam.pos.z + std::cos(fy) * (t ? 7.f : 1.5f) - rz * (t ? 6.f : 0.f);
          float hd = t ? fy + 1.4f : fy + 0.35f;
          for (int s = 0; s < 160; ++s) {
            prints.step(1000 + t, x, z, 1.4f, onSnow(V3{x, terrain->heightAt(x, z), z}));
            x += std::sin(hd) * 0.1f; z += std::cos(hd) * 0.1f; hd -= t ? 0.004f : 0.01f;
          }
        }
        printf("Trail: %zu prints\n", prints.size());
      }
      const float half = 0.5f * kPrintN * kPrintCell;
      const float x0 = std::floor((me.x - half) / 2.f) * 2.f, z0 = std::floor((me.z - half) / 2.f) * 2.f;
      if (prints.size() && (prints.serial() != upSerial || x0 != upX0 || z0 != upZ0 || std::fabs(prints.clock() - upClock) > 0.25f)) {
        const size_t bytes = prints.build(up, me.x, me.z);
        if (up.n || upN != 0) {
          q.memcpy(gWorld, stage(&up, bytes), bytes, offsetof(WorldState, prints));
          if (!game) resetAccum = true;
        }
        upSerial = prints.serial(); upClock = prints.clock(); upX0 = x0; upZ0 = z0; upN = up.n;
      }
      static int fpN = 0;
      if (profile && ++fpN % 120 == 0) printf("  footprints: %zu kept, %d near you (snow %.2f)\n", prints.size(), upN, snowCover);
    }

    // sky and light for this frame (open world): the table is recomputed on the GPU, in order with rendering
    float exposure = 0.6f, night = 0.f;
    if (openWorld) {
      float playerTop = (game ? gameHost->pos.y : cam.pos.y) + 2.5f;
      SkyState &st = skyRing[skySlot++ & 7];
      st = skyForTime(hour, skyLut->lut, skyLut->w, skyLut->h, std::max(worldTop, playerTop), 0.00035f);
      st.cam = cam.pos; st.grassR = grassR;
      // cover eases toward the chosen weather (about 20 s), clouds drift with the wind
      if (!getenv("PVC_CLOUDS")) cover += (kWeather[weather] - cover) * std::min(1.f, dt * 0.15f);
      st.clouds = cloudMap->map; st.cloudN = cloudMap->n; st.cloudCell = cloudMap->cell;
      st.cover = cover; st.cloudOffX = -14.f * tAnim; st.cloudOffZ = -6.f * tAnim; st.cloudTime = tAnim;
      // overcast: rain, wet ground, thicker haze
      rain = std::fmin(std::fmax((cover - 0.85f) / 0.1f, 0.f), 1.f);
      wetness += (rain - wetness) * std::min(1.f, dt * 0.1f);
      if (getenv("PVC_CLOUDS")) wetness = rain;
      st.wet = wetness;
      {  // the season (errand.hpp): PVC_SEASON=phase pins it (0 spring, 1 summer, 2 autumn, 3 winter; 3.5 midwinter)
        static const char *seasonEnv = getenv("PVC_SEASON");
        const float ph = seasonEnv ? std::fmod(float(atof(seasonEnv)), 4.f) : (float(day % kYearDays) + hour / 24.f) / float(kSeasonDays);
        const SeasonLook sl = seasonLook(ph);
        st.fresh = sl.fresh; st.dry = sl.dry; st.turn = sl.turn; st.wither = sl.wither; st.snow = sl.snow; st.bloom = sl.bloom;
        snowCover = sl.snow;
        st.wet *= 1.f - sl.snow;  // (snow doesn't wet the ground)
      }
      if (!game && !getenv("PVC_ITEM") && (fireOn || homeIdx >= 0 || !workThings.empty())) uploadItems(cam.pos, &cam);  // (views: the fishers' floats, the ice; uploaded only when changed)
      st.fog *= 1.f + 5.f * rain;
      // atmosphere: valley fog thickest around dawn, some at night and in rain; haze for light shafts
      {
        auto sm = [](float a, float b, float x) { float u = std::fmin(std::fmax((x - a) / (b - a), 0.f), 1.f); return u * u * (3 - 2 * u); };
        float morning = sm(4.5f, 6.5f, hour) * (1.f - sm(8.5f, 11.f, hour));
        static const float vScale = getenv("PVC_VALLEYFOG") ? atof(getenv("PVC_VALLEYFOG")) : 1.f;
        static const bool atmoOn = !(getenv("PVC_ATMO") && atoi(getenv("PVC_ATMO")) == 0);
        st.valley = atmoOn ? vScale * (0.002f + 0.016f * morning + 0.006f * st.night + 0.01f * rain) : 0.f;
        st.shaft = atmoOn ? 0.0025f * (1.f + 1.5f * morning + 2.f * rain) : 0.f;
        if (wf) {
          wf->atmosphere = atmoOn;
          V3 L = st.lightDir;
          V3 U = std::fabs(L.y) > 0.98f ? V3{1, 0, 0} : norm(cross(V3{0, 1, 0}, L));
          V3 Vv = cross(L, U);
          float tex = 2.f * kShadowR / kShadowN;
          float cu = std::round(dot(cam.pos, U) / tex) * tex, cv = std::round(dot(cam.pos, Vv) / tex) * tex;
          st.shMap = wf->sunShadowMap(); st.shN = kShadowN; st.shTexel = tex;
          st.shU = U; st.shV = Vv; st.shC = U * cu + Vv * cv + L * dot(cam.pos, L);
          static const bool farOn = !(getenv("PVC_FARSHADOW") && atoi(getenv("PVC_FARSHADOW")) == 0);
          const WavefrontPT::FarShadow fs = wf->farShadowFrame(L, cam.pos, atmoOn && farOn && (st.valley + st.shaft > 0.f));
          st.shFar = fs.map; st.shFarTexel = fs.texel; st.shFarC = fs.C; st.shFarU = fs.U; st.shFarV = fs.V; st.shFarL = fs.L;
        }
      }
      static const bool furnace = getenv("PVC_FURNACE") && atoi(getenv("PVC_FURNACE")) == 1;  // (2: only measure the scene as it is)
      if (furnace) {  // white furnace test: a uniform white sky, no sun, fog, clouds or lamps; every surface white
        st.furnace = 1; st.lightCol = st.sunDisk = st.moonDisk = V3{0, 0, 0};
        st.fog = st.valley = st.shaft = 0.f; st.cover = 0.f; st.clouds = nullptr; st.night = 0.f; st.lamps = 0.f;
        if (wf) wf->atmosphere = false;
        world.state.lamp0 = world.state.nLights;
        q.memcpy(gWorld, stage(&world.state.lamp0, sizeof(int)), sizeof(int), offsetof(WorldState, lamp0));
      }
      lampsNow = st.lamps;
      skyLut->update(st.sunDir, st.moonDir);
      q.memcpy(gWorld, stage(&st, sizeof(SkyState)), sizeof(SkyState), offsetof(WorldState, sky));
      exposure = st.exposure; night = st.night;
    }

    cam.focalAdj = fovFocal(kFovChoice[settings.fov]) - 1.5f;  // (the field of view: settings, Controls)
    if (!(cam == lastCam)) resetAccum = true;
    lastCam = cam;
    applyPathLamps(village.lampsUp());
    if (crowd && pump.on && (village.pumpUp() != pumpCrowdOn)) { pumpCrowdOn = village.pumpUp(); crowd->setPump(0, pump.p, pumpCrowdOn, pump.fwd); }  // (villagers stroll to it)
    lightMask(cam.pos, lampsNow);
    if (resetAccum) accumFrames = 0;

    // Blend weight: true running average while static; with animation on, keep a
    // floor so moving objects don't smear forever (exponential moving average).
    float blend = 1.f / float(accumFrames + 1);
    if (!animPaused) blend = std::fmax(blend, 0.2f);

    // The rain and snow are streaks drawn over the picture: none while the camera's under a roof (in a house, or in
    // the tinker's workshop), or it rained indoors.
    auto underRoof = [&](V3 p) {
      for (const HousePlaced &h : world.houses) {
        const V3 d = p - h.center, side{h.out.z, 0.f, -h.out.x};
        if (houseCovers(h.info, dot(d, side), dot(d, h.out)) && d.y > -0.5f && d.y < h.info.h + 1.f) return true;
      }
      if (shop.on && village.shopOpen()) {  // (scene.hpp shape 66: walls at x +-1.8, back at z -1.3, the roof's front edge past the posts at 1.15)
        const V3 d = p - shop.c;
        if (std::fabs(dot(d, shop.ax)) < 1.8f && dot(d, shop.az) > -1.3f && dot(d, shop.az) < 1.25f && d.y > -0.5f && d.y < 2.4f) return true;
      }
      return false;
    };
    const float rainHere = openWorld && rain > 0.f && underRoof(cam.pos) ? 0.f : rain;
    FrameParams fp{cam, tAnim, W, H, pathTrace ? 1 : 0, spp, pcg(++frameCounter + seedOff), blend, exposure, snowCover > 0.3f ? 0.f : rainHere, snowCover > 0.3f ? rainHere : 0.f, night,
                   scopeT > 0.f ? std::fmin(1.f, std::fmin(scopeT, kScopeTime - scopeT) * 4.f) : 0.f};
    if (terrain && game && gameHost) {  // under the water: the camera below the surface (where you are: not out over the lake)
      const V3 cp = cam.pos;
      const float dep = terrain->waterLevel() - cp.y;
      if (dep > 0.f && terrain->heightAt(cp.x, cp.z) < terrain->waterLevel()) fp.underwater = std::fmin(1.f, dep * 4.f);
    }
    uint32_t *out = dev[cur];
    V3 *acc = accum;
    MeshView mesh = meshView;
    event renderEv[1];
    if (pathTrace && wavefront) {
      V3 *wfRad = wf->radiance;
      const V3 *dnOut = nullptr;
      wf->item = itemsUp.n > 0;  // the items' ray passes
      static const float playHistory = getenv("PVC_MAXHIST") ? float(atof(getenv("PVC_MAXHIST"))) : 12.f;  // frames the denoiser averages while the game runs (test: PVC_MAXHIST)
      static const float playUpHistory = getenv("PVC_UPHIST") ? float(atof(getenv("PVC_UPHIST"))) : 12.f;  // and the upscaler (test: PVC_UPHIST)
      if (upscaler) {
        // internal resolution + fixed jitter -> (denoise) -> upscale to the window
        sycl::float2 jit = upscaler->nextJitter();
        GBufferView gb = denoiser->gbuffer();
        renderStart[cur] = wf->render(cam, tAnim, meshView, spp, fp.frameSeed, gb, jit);
        if (game && tickEarly && !tickPending) submitTick(true);  // the next frame's game step, ahead of this one's denoise/upscale/post
        const V3 *img = wfRad; float scale = 1.f / spp;
        if (denoise) {
          denoiser->run(wfRad, spp, denoiseCam, denoiseReset || resetHistory, animPaused ? 64.f : playHistory);
          img = denoiser->out; scale = 1.f;
        }
        upscaler->run(img, scale, gb, cam, denoiseCam, denoiseReset || resetHistory, animPaused ? 32.f : playUpHistory);
        dnOut = upscaler->out;
        denoiseCam = cam; denoiseReset = false;
      } else if (denoise) {
        // The denoiser does its own (reprojected) temporal accumulation, so it
        // replaces the running average. Longer history when nothing animates.
        renderStart[cur] = wf->render(cam, tAnim, meshView, spp, fp.frameSeed, denoiser->gbuffer());
        if (game && tickEarly && !tickPending) submitTick(true);  // the next frame's game step, ahead of this one's denoise/upscale/post
        denoiser->run(wfRad, spp, denoiseCam, denoiseReset || resetHistory, animPaused ? 64.f : playHistory);
        dnOut = denoiser->out;
        denoiseCam = cam; denoiseReset = false;
      } else {
        renderStart[cur] = wf->render(cam, tAnim, meshView, spp, fp.frameSeed);
        if (game && tickEarly && !tickPending) submitTick(true);  // the next frame's game step, ahead of this one's denoise/upscale/post
        denoiseReset = true;
      }
      // the villager you're talking to sits for their portrait (they face you): a few samples a
      // frame for PortraitStudio::kFrames frames, once settled in, when there's none or it's stale
      if (studio && crowd) {
        const bool sitting = talkNpc >= 0 && talkNpc < crowd->count() && !crowd->body(talkNpc).hidden;
        portraitWait = sitting && talkNpc == portraitWho ? portraitWait + 1 : 0;
        portraitWho = sitting ? talkNpc : -1;
        static const bool pall = getenv("PVC_PORTRAIT_ALL") != nullptr;  // (test: everyone not indoors, one after another, as they stand)
        if (studio->busy() && !pall && studio->capturing() != portraitWho) studio->cancel();  // (they walked off mid-portrait)
        if (portraitWho >= 0) {
          auto it = hsys.npcs.find(portraitWho);
          const bool human = hsys.on() && it != hsys.npcs.end() && it->second.ready;
          uint32_t key = portraitKey(portraitWho);
          static const bool ploop = getenv("PVC_PORTRAIT_LOOP") != nullptr;  // (test: retaken nonstop, for timing)
          if (ploop) key ^= frameCounter;
          // (a MakeHuman body still being built: wait for it)
          const bool settled = portraitWait >= 20 && (human || !hsys.on() || hsys.maxNpcs == 0 || portraitWait >= 240);
          static const bool plog = getenv("PVC_TALKLOG") || getenv("PVC_AUTOTALK") || getenv("PVC_PROFILE");
          if (plog && portraitWait % 30 == 1) printf("portrait %s: wait %d human %d busy %d wants %d\n", crowd->name(portraitWho), portraitWait, human, studio->busy(), studio->wants(portraitWho, key));
          if (settled && !studio->busy() && studio->wants(portraitWho, key)) studio->begin(portraitWho, key);
        }
        if (pall && !studio->busy() && portraitWho < 0 && frameCounter > 20)
          for (int i = 0; i < crowd->count(); ++i)
            if (!crowd->body(i).hidden && studio->wants(i, portraitKey(i))) { studio->begin(i, portraitKey(i)); break; }
        if (studio->busy()) {
          const int who = studio->capturing();
          const NpcBody &bd = crowd->body(who);
          WavefrontPT &pt = studio->tracer();
          pt.npcs = wf->npcs; pt.player = wf->player; pt.item = false; pt.limits = wf->limits; pt.useEmbree = wf->useEmbree;
          const V3 at = crowd->brain(who).spirit ? crowd->brain(who).spiritAt : bd.pos;  // (a spirit: where it's drawn - Marin's body waits on the lake bed)
          const Camera pcam = PortraitStudio::framing(at + V3{0.f, 0.925f * crowd->params(who).height, 0.f}, bd.yaw);
          static const bool ptime = getenv("PVC_PORTRAIT_TIME") != nullptr;  // (test: each capture frame's GPU time, the queue drained around it)
          auto t0 = std::chrono::steady_clock::now();
          if (ptime) { q.wait(); t0 = std::chrono::steady_clock::now(); }
          const bool took = studio->frame(pcam, tAnim, meshView, fp.frameSeed, fp.exposure, lastAutoExpo);
          if (ptime) { q.wait(); printf("portrait frame %.3f ms\n", std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count()); }
          if (took && (getenv("PVC_TALKLOG") || getenv("PVC_AUTOTALK") || getenv("PVC_PROFILE")))
          {
            printf("portrait %s: taken\n", crowd->name(who));
            if (const char *pd = getenv("PVC_PORTRAIT_DUMP")) { q.wait(); studio->writePPM(studio->slotOf(who, portraitKey(who)), pd); }  // (test)
          }
        }
      }
      if (static const int furnaceN = getenv("PVC_FURNACE") && atoi(getenv("PVC_FURNACE")) ? (getenv("PVC_FURNACE_FRAMES") ? atoi(getenv("PVC_FURNACE_FRAMES")) : 256) : 0; furnaceN > 0 && !upscaler) {
        // White furnace: average the raw radiance (no denoiser) over furnaceN frames; every pixel should be 1
        static std::vector<double> acc(size_t(W) * H * 3, 0.0);
        static std::vector<V3> host(size_t(W) * H);
        static int done = 0;
        q.memcpy(host.data(), wfRad, sizeof(V3) * host.size()).wait();
        for (size_t k = 0; k < host.size(); ++k) { acc[3 * k] += host[k].x / spp; acc[3 * k + 1] += host[k].y / spp; acc[3 * k + 2] += host[k].z / spp; }
        if (++done == furnaceN) {
          std::vector<double> lum(host.size());
          double sum = 0;
          for (size_t k = 0; k < host.size(); ++k) { lum[k] = (acc[3 * k] + acc[3 * k + 1] + acc[3 * k + 2]) / (3.0 * furnaceN); sum += lum[k]; }
          std::vector<double> sorted = lum; std::sort(sorted.begin(), sorted.end());
          auto pct = [&](double p) { return sorted[size_t(p * double(sorted.size() - 1))]; };
          size_t in1 = 0, in5 = 0;
          for (double v : lum) { in1 += std::fabs(v - 1.0) < 0.01; in5 += std::fabs(v - 1.0) < 0.05; }
          printf("FURNACE %d frames x %d spp: mean %.4f | min %.3f p1 %.3f p10 %.3f median %.4f p90 %.3f p99 %.3f max %.3f | within 1%%: %.1f%%, 5%%: %.1f%%\n",
                 furnaceN, spp, sum / double(lum.size()), sorted.front(), pct(0.01), pct(0.1), pct(0.5), pct(0.9), pct(0.99), sorted.back(),
                 100.0 * double(in1) / double(lum.size()), 100.0 * double(in5) / double(lum.size()));
          if (const char *fo = getenv("PVC_FURNACE_OUT")) {  // deviation map: grey = 1, darker = energy lost, red = gained
            FILE *f = fopen(fo, "wb");
            if (f) {
              fprintf(f, "P6 %d %d 255\n", W, H);
              for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                  const double v = lum[size_t(y) * W + x];
                  const int g = int(std::clamp(128.0 * v, 0.0, 255.0)), r = v > 1.02 ? 255 : g;
                  fputc(r, f); fputc(g, f); fputc(g, f);
                }
              fclose(f);
            }
          }
          fflush(stdout);
          std::exit(0);
        }
      }
      // the final HDR image: denoised/upscaled, or the running average
      if (!dnOut) {
        q.parallel_for(range<1>(size_t(W) * H), [=](sycl::id<1> id) {
          size_t idx = id[0];
          V3 sum = wfRad[idx] * (1.f / fp.spp);
          acc[idx] = acc[idx] + (sum - acc[idx]) * fp.blend;
        });
      }
      const V3 *hdr = dnOut ? dnOut : acc;
      PostView pv = post->run(hdr, fp.exposure, fp.night, std::min(dt, 0.1f), postOn, postOn && autoExpo);
      lastAutoExpo = pv.autoExpo;
      renderEv[0] = q.parallel_for(range<1>(size_t(W) * H), [=](sycl::id<1> id) {
        size_t idx = id[0];
        int px = int(idx % fp.w), py = int(idx / fp.w);
        V3 a = hdr[idx];
        if (pv.bloom) a = a + (bloomAt(pv, px, py) - a) * pv.bloomStrength;
        float e = fp.exposure * (pv.autoExpo ? *pv.autoExpo : 1.f);
        V3 col = acesTonemap(a * e);
        if (pv.bloom) col = gradeColor(col, px, py, fp.w, fp.h, fp.night);
        if (fp.underwater > 0.f) {  // under the lake: light filtered green-blue, dimmer toward the edges
          const float ex = (px + 0.5f) / fp.w - 0.5f, ey = (py + 0.5f) / fp.h - 0.5f, r2 = ex * ex + ey * ey;
          const V3 lit{col.x * 2.1f / (1.f + 0.9f * col.x), col.y * 2.1f / (1.f + 0.9f * col.y), col.z * 2.1f / (1.f + 0.9f * col.z)};  // (brighter: the bed is lit dimly through the surface)
          const V3 uw = mul(lit, V3{0.78f, 0.97f, 1.f}) * (1.f - 0.6f * r2) + V3{0.01f, 0.05f, 0.06f};
          col = col + (uw - col) * fp.underwater;
        }
        if (fp.rain > 0.f) col = rainStreaks(col, px, py, fp.h, fp.t, fp.rain);
        if (fp.snowfall > 0.f) col = snowFlakes(col, px, py, fp.h, fp.t, fp.snowfall);
        if (fp.scope > 0.f) {  // the telescope's eyepiece: a soft-edged circle, dimming to its rim
          const float ex = (px + 0.5f - 0.5f * fp.w) / (0.5f * fp.h), ey = (py + 0.5f - 0.5f * fp.h) / (0.5f * fp.h), r = sycl::sqrt(ex * ex + ey * ey);
          const float m = (1.f - sycl::smoothstep(0.8f, 0.92f, r)) * (1.f - 0.35f * r * r);
          col = col * (1.f + (m - 1.f) * fp.scope);
        }
        col = {sycl::sqrt(sycl::clamp(col.x, 0.f, 1.f)), sycl::sqrt(sycl::clamp(col.y, 0.f, 1.f)),
               sycl::sqrt(sycl::clamp(col.z, 0.f, 1.f))};
        out[idx] = (uint32_t(col.x * 255) << 16) | (uint32_t(col.y * 255) << 8) | uint32_t(col.z * 255);
      });
    } else {
      renderEv[0] = q.parallel_for(range<2>(H, W), [=](item<2> it) {
      int y = it.get_id(0), x = it.get_id(1);
      int idx = y * fp.w + x;
      V3 col;
      if (!fp.pathTrace) {
        col = shadeRaymarch(mesh, fp.cam.pos, primaryDir(fp.cam, x + 0.5f, y + 0.5f, fp.w, fp.h), fp.t);
      } else {
        Rng rng{pcg(uint32_t(idx) ^ fp.frameSeed)};
        V3 sum{0, 0, 0};
        for (int s = 0; s < fp.spp; ++s) {
          V3 rd = primaryDir(fp.cam, x + rng.next(), y + rng.next(), fp.w, fp.h);
          sum = sum + tracePath(mesh, fp.cam.pos, rd, fp.t, rng);
        }
        sum = sum * (1.f / fp.spp);
        V3 prev = acc[idx];
        V3 a = prev + (sum - prev) * fp.blend;
        acc[idx] = a;
        col = acesTonemap(a * fp.exposure);
      }
      col = {sycl::sqrt(sycl::clamp(col.x, 0.f, 1.f)), sycl::sqrt(sycl::clamp(col.y, 0.f, 1.f)),
             sycl::sqrt(sycl::clamp(col.z, 0.f, 1.f))};
      out[idx] = (uint32_t(col.x * 255) << 16) | (uint32_t(col.y * 255) << 8) | uint32_t(col.z * 255);
      });
      renderStart[cur] = renderEv[0];
      denoiseReset = true;
    }
    if (game) {
      UiList &L = uiRenderer.begin(uiUnit);
      UiBuilder ui(L, mouse, uiActive, uiUnit);
      const GameState &g = *gameHost;
      if (customizing) {
        // in the open world the CLOTHES tab is your wardrobe: what you own (errand.hpp Garment), changed at home
        static WardrobeView wv;
        wv.on = openWorld; wv.canChange = wardrobeOpen; wv.slot = wardSlot;
        wv.items.clear();
        for (const Garment &gm : village.clothes) wv.items.push_back({gm.slot, gm.style, V3{gm.rgb[0], gm.rgb[1], gm.rgb[2]}});
        for (int sl = 0; sl < kWearSlots; ++sl) {
          wv.worn[sl] = village.worn[sl];
          for (int st = 0; st < 5; ++st) {
            int item; wv.sewCost[sl][st] = sewCost(sl, st, item);
            wv.sewHave[sl][st] = wv.sewCost[sl][st] >= 0 && village.have(item) >= wv.sewCost[sl][st];
          }
        }
        for (int d = 0; d < kDyeCount; ++d) {
          wv.dye[d] = V3{kDyes[d].rgb[0], kDyes[d].rgb[1], kDyes[d].rgb[2]}; wv.dyeHave[d] = village.have(kDyes[d].item) > 0;
          wv.dyeTip[d] = std::string(kDyes[d].name) + ": " + kErrandItems[kDyes[d].item][1];
          for (char &ch : wv.dyeTip[d]) ch = char(std::toupper((unsigned char)ch));
        }
        wv.sewWhat = "SEW: HERBS (STRAW: FLOWERS)";
        int youAge = village.youGrow, elders = village.passingOn;  // growing old: the game's options
        wv.youAge = nullptr; wv.elders = nullptr;  // (now in Settings, the Life page)
        static std::vector<std::string> bodyFiles, bodyNames; static double bodyScan = -1e9;  // your body: MakeHuman or a rigged model
        {
          const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
          if (now - bodyScan > 2.0) {  // (a file dropped in: seen in a moment)
            bodyScan = now; bodyFiles = characterFiles();
            bodyNames = {"Your own (MakeHuman)"};
            for (const std::string &f : bodyFiles) bodyNames.push_back(characterName(f));
          }
          wv.bodies = hsys.on() && !getenv("PVC_CHAR") && !bodyFiles.empty() ? &bodyNames : nullptr;
          wv.body = 0;
          for (size_t i = 0; i < bodyFiles.size(); ++i) if (bodyFiles[i] == settings.character) wv.body = int(i) + 1;
          if (getenv("PVC_CHAR") && hsys.on()) wv.body = 1;  // (a test's model: its paints shown)
          wv.paints.clear();
          const std::string cur = getenv("PVC_CHAR") ? getenv("PVC_CHAR") : settings.character;
          if (auto it = hsys.models.find(cur); !cur.empty() && it != hsys.models.end() && it->second->error.empty())
            for (const auto &pt : it->second->paints) {
              std::string nm = pt.name.substr(0, 12);
              for (char &ch : nm) ch = ch == '_' ? ' ' : char(std::toupper((unsigned char)ch));
              wv.paints.push_back(nm);
            }
        }
        CustomizerResult cr = customizerPanel(ui, charParams, custStatus.c_str(), custTab, &wv);
        if (cr.body >= 0 && size_t(cr.body) <= bodyFiles.size()) {
          settings.character = cr.body > 0 ? bodyFiles[size_t(cr.body - 1)] : std::string();
          saveSettings(settingsPath, settings);
          custStatus = cr.body > 0 ? bodyNames[size_t(cr.body)] : "YOUR OWN BODY";
          for (char &ch : custStatus) ch = char(std::toupper((unsigned char)ch));
        }
        if ((youAge != 0) != village.youGrow) { village.youGrow = youAge != 0; village.youAge0 = charParams.age; village.youFrom = day; }
        else if (village.youGrow) village.youAge0 = charParams.age - float((day - village.youFrom) / kSeasonDays);  // (the slider moved: from there)
        if ((elders != 0) != village.passingOn) { village.passingOn = elders != 0; say(village.passingOn ? "ELDERS WILL PASS ON IN TIME" : "ELDERS WILL LIVE ON", 3.f); }
        wardSlot = wv.slot;
        auto upper = [](std::string m) { for (char &ch : m) ch = char(std::toupper((unsigned char)ch)); return m; };
        if (cr.wearSlot >= 0) {
          village.wear(cr.wearSlot, cr.wearItem);
          wardSlot = cr.wearSlot;
          custStatus = cr.wearItem < 0 ? (cr.wearSlot == kWearHat ? "NO HAT" : "BARE FEET")
                                       : upper("YOU PUT ON YOUR " + std::string(kStyleWord[cr.wearSlot][village.clothes[size_t(cr.wearItem)].style]));
        }
        if (cr.dye >= 0) {
          const int res = village.dye(wardSlot, cr.dye);
          const int k = village.worn[wardSlot];
          const std::string what = k >= 0 ? kStyleWord[wardSlot][village.clothes[size_t(k)].style] : "";
          custStatus = upper(res == 0 ? "YOU DYED YOUR " + what + " " + kDyes[cr.dye].name
                           : res == 1 ? std::string("NO ") + kErrandItems[kDyes[cr.dye].item][1] + " FOR THE DYE"
                           : res == 2 ? std::string("YOU'RE WEARING NO ") + (wardSlot == kWearHat ? "HAT" : "SHOES") + " TO DYE"
                                      : "IT'S " + std::string(kDyes[cr.dye].name) + " ALREADY");
        }
        if (cr.sewStyle >= 0) {
          int item; const int n = sewCost(wardSlot, cr.sewStyle, item);
          const int res = village.sew(wardSlot, cr.sewStyle);
          const std::string what = kStyleWord[wardSlot][cr.sewStyle];
          custStatus = upper(res == 0 ? "YOU SEWED A " + what + " - NOW DYE IT"
                           : res == 1 ? "A " + what + " TAKES " + std::to_string(n) + " " + kErrandItems[item][1]
                           : res == 2 ? std::string("YOUR WARDROBE IS FULL") : "THAT CAN'T BE SEWN");
        }
        if (cr.wearSlot >= 0 || cr.dye >= 0 || cr.sewStyle >= 0) { applyWorn(charParams); resetAccum = true; printf("wardrobe: %s\n", custStatus.c_str()); }
        if (cr.randomize) { charParams = randomCharacter(++charSeed * 2654435761u); if (openWorld) applyWorn(charParams); }
        if (cr.save || cr.done)
          custStatus = saveCharacter(charParams, charPath) ? "SAVED" : "COULD NOT SAVE!";
        if (cr.done) { customizing = wardrobeOpen = false; resetAccum = true; }
      } else if (menu == kMenuNone) {
        char l0[200], l1[96], l2[96];
        char clock[48] = "";
        if (openWorld && game) snprintf(clock, sizeof clock, "   %s %d  %02d:%02d  %s", kSeasonName[seasonOf(day)], day % kSeasonDays + 1, int(hour), int(std::fmod(hour, 1.f) * 60.f), rain > 0.f && snowCover > 0.3f ? "SNOW" : kWeatherName[weather]);
        else if (openWorld) snprintf(clock, sizeof clock, "   %02d:%02d  %s", int(hour), int(std::fmod(hour, 1.f) * 60.f), kWeatherName[weather]);
        char favors[24] = "";
        if (village.favors) snprintf(favors, sizeof favors, "   FAVORS %d", village.favors);
        if (openWorld) {  // your life goal's next step (errand.hpp kGoals); the orbs are one of them (refreshed twice a second)
          static std::string gl; static int glFrame = 0, glGoal = -2, glStep = -1;
          const int lg = village.lifeGoal, ls = lg >= 0 ? village.goalSteps[lg] : -1;
          if (glFrame++ % 15 == 0 || lg != glGoal || ls != glStep) {
            glGoal = lg; glStep = ls;
            gl = lg < 0 ? std::string("J  CHOOSE A LIFE GOAL")
               : ls >= kGoalSteps ? std::string(kGoalName[lg]) + " - DONE!  J  CHOOSE ANOTHER"
               : std::string(kGoalName[lg]) + ": " + village.goalNext(villageCtx(), lg);
            for (char &ch : gl) ch = char(std::toupper((unsigned char)ch));
          }
          snprintf(l0, sizeof l0, "%s%s%s%s", gl.c_str(), clock, favors, fly ? "   FLY" : "");
        } else
          if (village.noOrbs) snprintf(l0, sizeof l0, "TIME %.1f%s%s%s", g.time, clock, favors, fly ? "   FLY" : "");  // (no orb hunt: no count)
          else snprintf(l0, sizeof l0, "ORBS %d/%d   TIME %.1f%s%s%s", g.collected, kOrbs, g.time, clock, favors, fly ? "   FLY" : "");
        snprintf(l1, sizeof l1, "%s", g.won && !village.noOrbs ? "ALL ORBS FOUND!  R = PLAY AGAIN"
                                    : openWorld ? "WASD MOVE  SHIFT RUN  SPACE JUMP  F FLY  V VIEW  TAB CHARACTER"
                                                : "WASD MOVE  SPACE JUMP  V VIEW  TAB CHARACTER");
        snprintf(l2, sizeof l2, "%s", openWorld ? "[ ] TIME  G WEATHER  F5 SAVE  F9 LOAD  R NEW GAME" : "F5 SAVE  F9 LOAD  R NEW GAME");
        const int u = uiUnit;
        (void)l1; (void)l2;
        int toastX = W / 2, toastY = 12 + 14 * u;  // a message (say): under the compass and its lines, drawn last (over the rest)
        std::vector<std::array<int, 4>> boxes;      // open windows and menus (x0, y0, x1, y1): the message keeps off them
        // stats top left; controls bottom left (the compass takes the top center)
        if (!settings.minimalHud) {  // (a leading "J  " is a key: a keycap; a minimal HUD: none)
          std::string top = l0;
          const bool jk = top.rfind("J  ", 0) == 0;
          if (jk) top = top.substr(3);
          {  // each part (between two or more spaces) in sentence case on its own: "SPRING 3  10:30  FAIR" -> "Spring 3  10:30  Fair"
            std::string o;
            size_t a2 = 0;
            while (a2 < top.size()) {
              size_t e = top.find("  ", a2);
              if (e == std::string::npos) e = top.size();
              o += sent(top.substr(a2, e - a2));
              size_t f = e;
              while (f < top.size() && top[f] == ' ') ++f;
              o += top.substr(e, f - e);
              a2 = f;
            }
            top = o;
          }
          const int tw0 = jk ? UiList::hintWidth(u, "J", top.c_str()) : UiList::textWidth(top.c_str(), u);
          L.panel(12, 12, tw0 + 6 * u, 12 * u, 200);
          if (jk) L.hint(12 + 3 * u, 12 + 3 * u, "J", top.c_str(), uicol::kText);
          else L.text(12 + 3 * u, 12 + 3 * u, u, top.c_str(), uicol::kText);
        }
        // the controls: keycaps and what they do, two rows
        using Hint = std::pair<const char *, const char *>;
        const std::vector<Hint> r1 = g.won ? std::vector<Hint>{{"R", "Play again"}}
                                   : openWorld ? std::vector<Hint>{{"WASD", "Move"}, {"SHIFT", "Run"}, {"SPACE", "Jump"}, {"F", "Fly"}, {"V", "View"}, {"TAB", "Character"}}
                                               : std::vector<Hint>{{"WASD", "Move"}, {"SPACE", "Jump"}, {"V", "View"}, {"TAB", "Character"}};
        std::vector<Hint> r2 = openWorld ? std::vector<Hint>{{"[ ]", "Time"}, {"G", "Weather"}, {"F5", "Save"}, {"F9", "Load"}, menusOn ? Hint{"ESC", "Menu"} : Hint{"R", "New game"}}
                                               : std::vector<Hint>{{"F5", "Save"}, {"F9", "Load"}, {"R", "New game"}};
        if (openWorld) { bool charms = false; for (int k = 0; k < kPotionCount; ++k) charms |= village.have(potionItem(k)) > 0; if (charms) r2.insert(r2.begin() + 2, Hint{"C", "Charms"}); if (village.magicAwake()) r2.insert(r2.begin() + 2, Hint{"M", "Magic"}); if (carryUse(charParams) != kUseNone) r2.insert(r2.begin() + 2, Hint{"I", "Use"}); }
        if (openWorld && swimming && (village.gear & kGearDive)) {  // diving: how to go down and up, the bed's search, your breath
          static char air[16];
          if (underwater && !(village.gear & kGearRig)) { snprintf(air, sizeof air, "%d%%", int(breath * 100.f + 0.5f)); r2.insert(r2.begin(), Hint{"AIR", air}); }
          if (underwater && terrain && gameHost->pos.y - terrain->heightAt(gameHost->pos.x, gameHost->pos.z) < 0.7f) r2.insert(r2.begin(), Hint{"E", "Search"});
          r2.insert(r2.begin(), Hint{"C", "Dive"});
        }
        auto rowW = [&](const std::vector<Hint> &r, const char *lead) {
          int w = lead ? UiList::textWidth(lead, u, 1) + 4 * u : 0;
          for (size_t k = 0; k < r.size(); ++k) w += UiList::hintWidth(u, r[k].first, r[k].second) + (k + 1 < r.size() ? 5 * u : 0);
          return w;
        };
        const char *lead = g.won ? "ALL ORBS FOUND!" : nullptr;
        const int rowH = 11 * u;
        int tw = std::max(rowW(r1, lead), rowW(r2, nullptr)), by = H - 12 - 2 * rowH - 3 * u;
        int bottomTop = by;  // the top of what's along the bottom (controls, bag): the talk box stays above it
        const bool hintsOn = settings.hints && !settings.minimalHud;  // (the Interface page: key hints, a minimal HUD)
        if (!designOpen && hintsOn) L.panel(12, by, tw + 6 * u, 2 * rowH + 3 * u, 175);  // (the designer has its own keys)
        auto drawRow = [&](const std::vector<Hint> &r, int y, const char *ld) {
          int x = 12 + 3 * u;
          if (ld) x += L.bold(x, y, u, ld, uicol::kGold) + 4 * u;
          for (const Hint &h : r) x += L.hint(x, y, h.first, h.second, 0xd0d6e0) + 5 * u;
        };
        if (!designOpen && hintsOn) { drawRow(r1, by + 3 * u, lead); drawRow(r2, by + 3 * u + rowH, nullptr); }
        // compass: a strip at the top showing the 180 degrees ahead. Bearing 0 = +z (north), 90 = +x (east).
        struct Waypoint { V3 p; uint32_t col; std::string label; };
        std::vector<Waypoint> waypoints;  // (also marked where they are in the view, below)
        if (!settings.minimalHud) {  // (a minimal HUD: no compass, no markers)
          // centered unless that runs into the stats box: then right of it, or below it if there's no room
          const int cw = 150 * u, chh = 10 * u, statsR = 12 + UiList::textWidth(l0, u) + 4 * u + 3 * u;
          int cx = W / 2, cy = 12;
          if (cx - cw / 2 < statsR) {
            cx = statsR + cw / 2;
            if (cx + cw / 2 > W - 12) { cx = W / 2; cy = 12 + 11 * u + 3 * u; }
          }
          L.panel(cx - cw / 2 - 2 * u, cy, cw + 4 * u, chh, 190);
          L.rect(cx - u / 2, cy + u, std::max(u / 2, 1) + u / 2, chh - 2 * u, 0xffffff, 140);  // center line
          const float head = cam.yaw * 57.29578f;
          auto rel = [&](float b) { return std::remainder(b - head, 360.f); };  // -180..180, however far you've turned
          auto xOf = [&](float r) { return cx + int(r / 90.f * (cw / 2)); };
          auto bearingTo = [&](V3 p) { return std::atan2(p.x - g.pos.x, p.z - g.pos.z) * 57.29578f; };
          for (int b = 0; b < 360; b += 15) {
            float r = rel(float(b));
            if (std::fabs(r) > 86.f) continue;
            const char *lab = b == 0 ? "N" : b == 90 ? "E" : b == 180 ? "S" : b == 270 ? "W" : nullptr;
            if (lab) L.text(xOf(r) - 2 * u, cy + 2 * u, u, lab, b == 0 ? 0xff6a50 : 0xffffff);
            else L.rect(xOf(r), cy + (b % 45 ? 6 : 4) * u, std::max(u / 2, 1), (b % 45 ? 2 : 4) * u, 0xb0b0b0);
          }
          // orbs still out there: green ticks; the nearest one is bigger
          int nearest = -1; float nd = 1e30f; V3 np{};
          for (int k = 0; k < kOrbs && !village.noOrbs; ++k) {  // (no orb hunt: no ticks, no nearest)
            if (!(g.alive >> k & 1u)) continue;
            int i = k / kOrbGrid - kOrbGrid / 2, j = k % kOrbGrid - kOrbGrid / 2;
            V3 p{orbOrigin.x + orbSpacing * i, 0.f, orbOrigin.z + orbSpacing * j};
            float dx = p.x - g.pos.x, dz = p.z - g.pos.z, d = std::sqrt(dx * dx + dz * dz);
            if (d < nd) { nd = d; nearest = k; np = p; }
            float r = rel(bearingTo(p));
            if (std::fabs(r) < 88.f) L.rect(xOf(r) - u / 2, cy + chh - 3 * u, u, 2 * u, 0x50ffb0);
          }
          // points of interest: yellow once discovered, grey before
          const Poi *ahead = nullptr; float aheadR = 10.f;
          for (size_t k = 0; k < pois.size(); ++k) {
            float r = rel(bearingTo(pois[k].p));
            if (std::fabs(r) > 88.f) continue;
            bool found = discovered >> k & 1u;
            L.rect(xOf(r) - u, cy + u, 2 * u, 2 * u, found ? 0xffd040 : 0x9a9a9a);
            if (std::fabs(r) < aheadR) { aheadR = std::fabs(r); ahead = &pois[k]; }
          }
          // the errand's goal: a magenta marker, and its line under the compass
          V3 goalP{}; bool goal = false;
          if (crowd) {
            int gn, gp; bool gi;
            village.goal(villageCtx(), gn, gp, gi);
            if (gn >= 0) { goalP = crowd->body(gn).pos; goal = true; }
            if (gi) { goalP = {village.errand.ix, 0.f, village.errand.iz}; goal = true; }
            if (int gk = village.gatherKind(); gk >= 0) {  // gathering: the nearest of that kind
              static int near = -1; static float nearT = 0.f;
              if ((nearT -= dt) <= 0.f || near < 0 || !forage.available(near, day)) { near = forage.nearestOfKind(gk, g.pos.x, g.pos.z, day, 900.f); nearT = 1.f; }
              if (near >= 0) { const ForageSpot &f = forage.spots[size_t(near)]; goalP = {f.x, f.y, f.z}; goal = true; }
            }
            if (gp >= 0) { goalP = pois[size_t(gp)].p; goal = true; }
            const Errand &ce = village.errand;  // bringing firewood, with the axe: the nearest deadwood, not the woodcutter
            if (village.axe && ce.kind == kErrBring && ce.item == kItemFirewood && village.bag[size_t(kItemFirewood)] < ce.count) {
              static int nw = -1; static float nwT = 0.f;
              if ((nwT -= dt) <= 0.f || nw < 0 || !forage.available(nw, day)) { nw = forage.nearestOfKind(kItemFirewood, g.pos.x, g.pos.z, day, 400.f); nwT = 1.f; }
              if (nw >= 0) { const ForageSpot &f = forage.spots[size_t(nw)]; goalP = {f.x, f.y, f.z}; goal = true; gn = -1; }
            }
            if (dateWho >= 0 && dateStage == 1) { goalP = dateSpot; goal = true; gn = -1; }  // a date: the place
            if (goal) {
              float r = rel(bearingTo(goalP));
              r = std::fmax(-86.f, std::fmin(86.f, r));  // pinned to the edge when behind
              L.rect(xOf(r) - u, cy + u / 2, 2 * u, chh - u, 0xff60ff);
              V3 at = goalP;
              if (gn >= 0) at.y += 2.15f;  // (over their head)
              else at.y = (terrain ? terrain->heightAt(at.x, at.z) : at.y) + 0.8f;
              waypoints.push_back({at, 0xff60ff, gn >= 0 ? std::string(crowd->name(gn)) : std::string()});
            }
            if (trackNpc >= 0 && trackNpc < crowd->count()) {  // a villager you're following (the book)
              const V3 tp = crowd->body(trackNpc).pos;
              float r = rel(bearingTo(tp));
              r = std::fmax(-86.f, std::fmin(86.f, r));
              L.rect(xOf(r) - u, cy + u / 2, 2 * u, chh - u, 0x40e0ff);
              if (!crowd->body(trackNpc).hidden) waypoints.push_back({tp + V3{0.f, 2.15f, 0.f}, 0x40e0ff, crowd->name(trackNpc)});
            }
          }
          char info[96] = "";
          if (nearest >= 0) {
            float r = rel(bearingTo(np));
            if (std::fabs(r) < 88.f) L.rect(xOf(r) - u, cy + chh - 4 * u, 2 * u, 3 * u, 0x50ffb0);
            snprintf(info, sizeof info, "NEAREST ORB %d M", int(nd + 0.5f));
          }
          if (ahead) {
            float dx = ahead->p.x - g.pos.x, dz = ahead->p.z - g.pos.z;
            snprintf(info, sizeof info, "%s  %d M", ahead->name.c_str(), int(std::sqrt(dx * dx + dz * dz) + 0.5f));
          }
          int ly = cy + chh + 2 * u;
          toastX = cx; toastY = ly;
          if (info[0] && !bookOpen) {
            const std::string is = sent(info);
            int iw = UiList::textWidth(is.c_str(), u);
            L.panel(cx - iw / 2 - 4 * u, ly, iw + 8 * u, 10 * u, 170);
            L.text(cx - iw / 2, ly + 3 * u / 2, u, is.c_str(), ahead ? uicol::kGold : uicol::kHint);
            ly += 12 * u;
          }
          if (std::string el = bookOpen ? std::string() : village.hudLine(villageCtx()); !el.empty()) {
            if (goal) {
              float dx = goalP.x - g.pos.x, dz = goalP.z - g.pos.z;
              el += "  " + std::to_string(int(std::sqrt(dx * dx + dz * dz) + 0.5f)) + " M";
            }
            el = sent(el);
            int ew = UiList::textWidth(el.c_str(), u);
            L.panel(cx - ew / 2 - 4 * u, ly, ew + 8 * u, 10 * u, 170);
            L.text(cx - ew / 2, ly + 3 * u / 2, u, el.c_str(), 0xff9cf0);
            ly += 12 * u;
          }
          if (crowd && trackNpc >= 0 && trackNpc < crowd->count() && !bookOpen) {
            const V3 tp = crowd->body(trackNpc).pos;
            std::string fl = "FOLLOWING " + std::string(crowd->name(trackNpc)) + "  " + std::to_string(int(std::hypot(tp.x - g.pos.x, tp.z - g.pos.z) + 0.5f)) + " M" +
                             (crowd->body(trackNpc).hidden ? "  - INDOORS" : "");
            for (char &ch : fl) ch = char(std::toupper((unsigned char)ch));
            fl = sent(fl);
            int fw = UiList::textWidth(fl.c_str(), u);
            L.panel(cx - fw / 2 - 4 * u, ly, fw + 8 * u, 10 * u, 170);
            L.text(cx - fw / 2, ly + 3 * u / 2, u, fl.c_str(), uicol::kCyan);
            ly += 12 * u;
          }
          toastY = ly;
        }
        // waypoints in the view: a marker over each (the errand's goal magenta, a villager you follow cyan), its distance under it
        if (!bookOpen && !customizing) {
          const float cp = std::cos(cam.pitch);
          const V3 f{std::sin(cam.yaw) * cp, std::sin(cam.pitch), std::cos(cam.yaw) * cp};
          const V3 rr = norm(cross(V3{0, 1, 0}, f)), up = cross(f, rr);
          for (const Waypoint &wp : waypoints) {
            const V3 d = wp.p - cam.pos;
            const float zf = dot(d, f), dist = std::hypot(wp.p.x - g.pos.x, wp.p.z - g.pos.z);
            if (zf < 0.5f || dist < 4.f) continue;  // behind you, or there already
            const int sx = int((camFocal(cam) * dot(d, rr) / zf * float(H) + float(W)) * 0.5f), sy = int((float(H) - camFocal(cam) * dot(d, up) / zf * float(H)) * 0.5f);
            if (sx < 0 || sx >= W || sy < 0 || sy >= H) continue;
            for (int k = 0; k < 3; ++k) L.rect(sx - (3 - k) * u / 2 - u / 2, sy - 3 * u + k * u, (3 - k) * u + u, u, wp.col);  // a little arrow, pointing down
            std::string t = std::to_string(int(dist + 0.5f)) + " M";
            if (!wp.label.empty()) t = wp.label + "  " + t;
            for (char &ch : t) ch = char(std::toupper((unsigned char)ch));
            t = sent(t);
            const int tw2 = UiList::textWidth(t.c_str(), u);
            L.round(sx - tw2 / 2 - 3 * u, sy - 14 * u, tw2 + 6 * u, 10 * u, 5 * u, 0x1a2030, 0x10141c, 160, std::max(1, u / 2), wp.col, 150);
            L.text(sx - tw2 / 2, sy - 12 * u - u / 2, u, t.c_str(), wp.col);
          }
        }
        // the villager book (J): a window with two pages. Villagers: your errands and everyone you've met down the
        // left, the one chosen in full on the right (what you know of them, their family, what you've done together,
        // where they are now). Life goals: the goals down the left, the chosen one's milestones on the right.
        if (bookOpen && crowd && game) {
          using namespace uicol;
          const VillageCtx vc = villageCtx();
          const std::vector<BookRow> rows = bookRows();
          // the game's lines are in capitals: in sentence case here, villagers', villages' and places' names kept
          auto nice = [&](std::string t) { return uiSentence(std::move(t), properNames(), true); };
          auto fit = [&](std::string t, int maxW, int sc = 0, int st = 0) {
            sc = sc ? sc : u;
            if (UiList::textWidth(t.c_str(), sc, st) <= maxW) return t;
            while (t.size() > 1 && UiList::textWidth((t + "...").c_str(), sc, st) > maxW) t.pop_back();
            while (!t.empty() && t.back() == ' ') t.pop_back();
            return t + "...";
          };
          auto levelCol = [](int lv) { return lv >= 3 ? 0xffd040u : lv == 2 ? 0x8ce070u : lv == 1 ? 0x60b0e0u : 0x8d96a6u; };
          auto hearts = [&](int x, int y, int lv, int sc) {  // three hearts, as many filled as the friendship level
            std::string on(size_t(std::clamp(lv, 0, 3)), '\x01'), off(size_t(3 - std::clamp(lv, 0, 3)), '\x08');
            const int w = on.empty() ? 0 : L.text(x, y, sc, on.c_str(), levelCol(lv), 0, false);
            return w + (off.empty() ? 0 : L.text(x + w, y, sc, off.c_str(), kDim, 0, false));
          };
          auto heartsW = [&](int sc) { return UiList::textWidth("\x01\x01\x01", sc); };
          auto favRgb = [&](int i) { const Dye &d = kDyes[village.favDye(vc, i)]; return packRGB(V3{d.rgb[0], d.rgb[1], d.rgb[2]}); };
          auto badge = [&](int x, int y, int d, int i) {  // a round badge with their initial, in their favorite color once you know it
            const bool known = size_t(i) < village.mem.size() && (village.mem[size_t(i)].tasteKnown & 16);
            const uint32_t c = village.passed(i) ? 0x5a6070 : known ? favRgb(i) : 0x4a5670;
            auto lift = [](uint32_t v, int k) { uint32_t o = 0; for (int s = 0; s < 24; s += 8) o |= uint32_t(std::min(255, int((v >> s) & 255) + k)) << s; return o; };
            L.round(x, y, d, d, d / 2, lift(c, 40), c, 255, std::max(1, u / 2), 0x000000, 110);
            if (const int slot = studio ? studio->slotOf(i, portraitKey(i)) : -1; slot >= 0) {  // their portrait, inside a ring of the color
              studio->touch(slot);
              const int b = std::max(1, d / 12);
              L.image(x + b, y + b, d - 2 * b, d - 2 * b, (d - 2 * b) / 2, slot, village.passed(i) ? 150 : 255);
              return;
            }
            const char in[2] = {crowd->name(i)[0], 0};
            const int s2 = std::clamp(d / 9, 1, 6);  // (the letter's size for the badge's)
            const UiFace &fc = uiFont().f(1, s2);
            L.text(x + (d - UiList::textWidth(in, s2, 1)) / 2, y + d / 2 - fc.base + int(fc.em * 0.714f) / 2, s2, in, 0xffffff, 1);
          };
          // the window: a title and the page tabs, the body, the keys along the bottom
          const int ww = std::min(W - 16 * u, 400 * u), wh = std::min(H - 16 * u, 290 * u), wx = W / 2 - ww / 2, wy = H / 2 - wh / 2;
          L.panel(wx, wy, ww, wh, 238);
          boxes.push_back({wx, wy, wx + ww, wy + wh});
          const int headH = 16 * u, footH = 14 * u;
          {
            int x = wx + 7 * u;
            x += L.bold(x, wy + 4 * u, u + 1, "Villager book", kGold) + 10 * u;
            const char *tabs[3] = {"Villagers", "Life goals", "Reputation"};
            for (int t = 0; t < 3; ++t) {
              const int tw2 = UiList::textWidth(tabs[t], u, 1) + 8 * u;
              if (t == bookPage) L.round(x, wy + 3 * u, tw2, 10 * u, 5 * u, 0x4f8ff0, 0x2f63c0, 235, std::max(1, u / 2), 0x9fc4ff, 200);
              else L.round(x, wy + 3 * u, tw2, 10 * u, 5 * u, 0x2a3242, 0x222836, 200);
              L.bold(x + 4 * u, wy + 4 * u + u / 2, u, tabs[t], t == bookPage ? 0xffffff : kMuted);
              x += tw2 + 3 * u;
            }
            L.rule(wx + 4 * u, wy + headH, ww - 8 * u);
          }
          {  // the keys
            using Hint = std::pair<const char *, std::string>;
            static const char *kSortName[] = {"By friendship", "Who needs you", "Not seen lately", "By name"};
            const std::vector<Hint> hs = bookPage == 2 ? std::vector<Hint>{{"A", "Life goals"}, {"J", "Close"}}
                                       : bookPage == 1 ? std::vector<Hint>{{"W S", "Choose"}, {"E", "Pursue"}, {"A", "Villagers"}, {"D", "Reputation"}, {"J", "Close"}}
                                                        : std::vector<Hint>{{"W S", "Choose"}, {"E", "Follow"}, {"Q", std::string("Sort: ") + kSortName[bookSort & 3]}, {"D", "Life goals"}, {"J", "Close"}};
            const int fy = wy + wh - footH + 3 * u;
            L.rule(wx + 4 * u, wy + wh - footH, ww - 8 * u);
            int x = wx + 7 * u;
            for (const Hint &h : hs) x += L.hint(x, fy + u, h.first, h.second.c_str(), 0xd0d6e0) + 7 * u;
          }
          const int bodyY = wy + headH + 4 * u, bodyH = wh - headH - footH - 7 * u;
          const int listW = std::max(90 * u, std::min(118 * u, ww * 3 / 10)), listX = wx + 5 * u;
          const int paneX = listX + listW + 7 * u, paneW = wx + ww - 7 * u - paneX;
          L.rect(paneX - 4 * u, bodyY, std::max(1, u / 2), bodyH, kRule, 200);
          const int rh = 11 * u;
          // a section on the right: a heading, then label-and-value lines (wrapped), hearts or a color swatch after some
          struct It { std::string label, text; uint32_t col = kText; int hearts = -1; int64_t swatch = -1; bool bullet = false; };
          struct Sec { std::string title; std::vector<It> items; };
          auto labelW = [&](const Sec &s) { int w = 0; for (const It &t : s.items) if (!t.label.empty()) w = std::max(w, UiList::textWidth(t.label.c_str(), u)); return w ? w + 4 * u : 0; };
          auto itemLines = [&](const It &t, int colW, int lw) {
            const int extra = (t.hearts >= 0 ? heartsW(u) + 3 * u : 0) + (t.swatch >= 0 ? 9 * u : 0) + (t.bullet ? UiList::textWidth(UI_BULLET, u) + 3 * u : 0);
            return wrapPx(t.text, std::max(20 * u, colW - lw - extra), u);
          };
          const int lineH = 10 * u;
          auto secH = [&](const Sec &s, int colW) {
            int h = 11 * u;
            const int lw = labelW(s);
            for (const It &t : s.items) h += int(std::max<size_t>(1, itemLines(t, colW, lw).size())) * lineH;
            return h + 4 * u;
          };
          auto drawSec = [&](const Sec &s, int x, int y, int colW, int maxY) {
            if (y + 11 * u + lineH > maxY) return y;
            L.bold(x, y, u, s.title.c_str(), kMuted);
            L.rule(x + UiList::textWidth(s.title.c_str(), u, 1) + 3 * u, y + 4 * u, colW - UiList::textWidth(s.title.c_str(), u, 1) - 3 * u);
            y += 11 * u;
            const int lw = labelW(s);
            for (const It &t : s.items) {
              const std::vector<std::string> ls = itemLines(t, colW, lw);
              if (y + lineH > maxY) { L.text(x + lw, y - 2 * u, u, "...", kDim); return maxY; }
              if (!t.label.empty()) L.text(x, y, u, t.label.c_str(), kMuted);
              int tx = x + lw;
              if (t.bullet) { L.text(tx, y, u, UI_BULLET, kDim, 0, false); tx += UiList::textWidth(UI_BULLET, u) + 3 * u; }
              if (t.swatch >= 0) { L.round(tx, y + u / 2, 6 * u, 6 * u, 2 * u, uint32_t(t.swatch), uint32_t(t.swatch), 255, 1, 0x000000, 120); tx += 9 * u; }
              int lastW = 0;
              for (size_t k = 0; k < ls.size() && y + lineH <= maxY; ++k) { lastW = L.text(tx, y, u, ls[k].c_str(), t.col); if (k + 1 < ls.size()) y += lineH; }
              if (t.hearts >= 0) hearts(tx + lastW + 3 * u, y, t.hearts, u);
              y += lineH;
            }
            return y + 4 * u;
          };
          // lays sections out in one or two columns, each into the shorter column; what doesn't fit is cut short
          auto drawSecs = [&](const std::vector<Sec> &secs, int x, int y, int w, int maxY) {
            const int two = w >= 220 * u ? 2 : 1, colW = (w - (two - 1) * 8 * u) / two;
            int cy[2] = {y, y};
            for (const Sec &s : secs) {
              if (s.items.empty()) continue;
              const int c = two == 2 && cy[1] < cy[0] ? 1 : 0;
              cy[c] = drawSec(s, x + c * (colW + 8 * u), cy[c], colW, maxY);
              (void)secH;
            }
          };

          if (bookPage == 2) {  // ---- reputation: what each village says of you, and what you did lately
            int y = bodyY;
            L.bold(listX, y, u, "WHAT THEY SAY OF YOU", kCyan); y += 11 * u;
            for (int g = 0; g < crowd->groups() && y + 3 * lineH < bodyY + bodyH; ++g) {
              const std::string gn = titleCase(crowd->group(g).name);
              if (gn.empty()) continue;
              L.bold(listX, y, u, gn.c_str(), kGold); y += lineH + u;
              std::vector<std::pair<float, int>> ks;
              for (int k = 0; k < kRepKinds; ++k) if (village.repLevel(g, k) >= 1) ks.push_back({village.forceRep == k ? 100.f : village.rep[size_t(g)][size_t(k)], k});
              std::sort(ks.begin(), ks.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
              if (ks.empty()) { L.text(listX + 4 * u, y, u, "Hardly anyone knows you here yet", kDim); y += lineH; }
              for (const auto &kv : ks) {
                const int lv = village.repLevel(g, kv.second);
                const bool bad = repBad(kv.second);
                std::string t = nice(village.repWord(kv.second, lv, vc.youWoman));
                if (lv == 3) t += " - famous for it";
                for (const std::string &l : wrapPx(t, listW - 4 * u, u)) { L.text(listX + 4 * u, y, u, l.c_str(), bad ? kBad : lv >= 2 ? kGood : kText); y += lineH; }
              }
              y += 3 * u;
            }
            int py = bodyY;
            L.bold(paneX, py, u, "LATELY", kCyan); py += 11 * u;
            if (village.deeds.empty()) { L.text(paneX, py, u, "Nothing much talked about yet", kDim); py += lineH; }
            for (int k = int(village.deeds.size()) - 1; k >= 0 && py + lineH < bodyY + bodyH - 10 * lineH; --k) {
              const Deed &dd = village.deeds[size_t(k)];
              const std::string where = dd.group >= 0 && dd.group < crowd->groups() ? titleCase(crowd->group(dd.group).name) : std::string();
              const std::string t = "Day " + std::to_string(dd.day + 1) + " - " + village.deedTitle(vc, k) + (where.empty() ? "" : " (" + where + ")");
              const bool bad = dd.kind == kDeedHeart || dd.kind == kDeedPrank;
              for (const std::string &l : wrapPx(t, paneW, u)) { L.text(paneX, py, u, l.c_str(), bad ? kBad : kText); py += lineH; }
            }
            py += 6 * u;
            for (const std::string &l : wrapPx("What you do gets talked about: helping, gifts and lending a hand make you kind or a hard worker; flirting, "
                                               "breaking hearts, pranks and rows make a name of another sort; spells, hunting and driving off wolves too. "
                                               "Word reaches the other villages in a few days, and fades in time. Strangers meet you with it, and it sways "
                                               "first impressions and who'll walk out with you.", paneW, u)) { L.text(paneX, py, u, l.c_str(), kMuted); py += lineH; }
          } else if (bookPage == 1) {  // ---- life goals
            const int n = kGoalKinds;
            const int first = std::clamp(goalSel - bodyH / rh / 2, 0, std::max(0, n - bodyH / rh));
            for (int gl = first, y = bodyY; gl < n && y + rh <= bodyY + bodyH; ++gl, y += rh) {
              const int st = village.goalSteps[gl];
              if (gl == goalSel) L.round(listX - 2 * u, y - u, listW + 2 * u, rh, 2 * u, 0x355a80, kSelect, 230, std::max(1, u / 2), 0x5a8ac0, 200);
              const bool on = village.lifeGoal == gl;
              L.text(listX + 2 * u, y + u, u, on ? UI_STAR : " ", kGold, 0, false);
              L.text(listX + 8 * u, y + u, u, fit(kGoalName[gl], listW - 30 * u).c_str(), on ? kGold : st >= kGoalSteps ? kGood : kText, on ? 1 : 0);
              for (int k = 0; k < kGoalSteps; ++k)  // a dot per milestone
                L.round(listX + listW - 6 * u - (kGoalSteps - 1 - k) * 6 * u, y + 3 * u, 4 * u, 4 * u, 2 * u, k < st ? kGood : 0x3a4252, k < st ? 0x5ca040 : 0x2e3440);
            }
            const int st = village.goalSteps[goalSel];
            int y = bodyY;
            L.bold(paneX, y, u + 1, kGoalName[goalSel], kGold);
            y += 13 * u;
            for (const std::string &l : wrapPx(nice(kGoalAbout[goalSel]), paneW, u)) { L.text(paneX, y, u, l.c_str(), kMuted); y += lineH; }
            y += 4 * u;
            for (int k = 0; k < kGoalSteps; ++k) {
              const GoalStep &stp = kGoals[goalSel][k];
              const bool done = k < st, next = k == st;
              const uint32_t c = done ? kGood : next ? kGold : kDim;
              L.round(paneX, y - u, 9 * u, 9 * u, 9 * u / 2, done ? 0x5ca040 : next ? 0x8a6a20 : 0x2e3440, done ? 0x3c7a2a : next ? 0x6a5018 : 0x262a34);
              L.text(paneX + 2 * u, y, u, done ? UI_CHECK : std::to_string(k + 1).c_str(), done || next ? 0xffffff : kMuted, 1, false);
              std::string t = nice(next ? village.goalNext(vc, goalSel) : std::string(stp.what));
              for (const std::string &l : wrapPx(t, paneW - 14 * u, u)) { L.text(paneX + 14 * u, y, u, l.c_str(), c, next ? 1 : 0); y += lineH; }
              if (stp.reward >= 0) { L.text(paneX + 14 * u, y, u, (std::string("Reward: ") + std::to_string(stp.rewardN) + " " + kErrandItems[stp.reward][1]).c_str(), kMuted); y += lineH; }
              y += 3 * u;
            }
            y += 2 * u;
            L.text(paneX, y, u, village.lifeGoal == goalSel ? "You're pursuing this one: the top line shows its next step." : st >= kGoalSteps ? "Done! Pursue it again to keep it on the top line." : "Press E to pursue this one.",
                   village.lifeGoal == goalSel ? kGold : kText);
          } else {  // ---- villagers
            int y = bodyY;
            // what's in reach: the empty house, the bridge (a line each, along the top of the list)
            std::vector<std::pair<std::string, uint32_t>> notes;
            if (homeIdx >= 0 && !village.homeOwned())
              notes.push_back({village.friendlyCount() >= kHomeFriends ? std::string("Talk to a friendly villager: the empty house is yours now")
                                : "Friendly with " + std::to_string(village.friendlyCount()) + " of " + std::to_string(kHomeFriends) + " - then the empty house is yours", 0xffe0a0});
            if (bridge.on && village.projStage >= 0)
              notes.push_back({"The bridge: " + (!village.projBuilding() ? std::string("finished")
                                                 : nice(kProj[village.projStage].name) + (village.projReady() ? ", " + std::to_string(int(village.projWork * 10.f)) + "/10 built"
                                                                                                             : ", wants " + village.projWants())), 0xffe0a0});
            if (mill.on && village.millStage >= 0)
              notes.push_back({"The mill: " + (village.millDone() ? std::string("grinding the village's flour")
                                               : nice(kMill[village.millStage].name) + (village.millReady() ? ", standing by morning" : ", wants " + village.millWants())), 0xffe0a0});
            if (plotIdx >= 0 && village.plotStage >= 0 && village.plotFor < 0)
              notes.push_back({"The new house: " + (village.plotDone() ? std::string("finished - waiting for someone to move in")
                                                    : nice(kPlotStageName[village.plotStage]) + (village.plotReady() ? ", up by morning" : ", wants " + village.plotWants())), 0xffe0a0});
            for (const auto &nt : notes) {
              for (const std::string &l : wrapPx(nt.first, listW, u)) { L.text(listX, y, u, l.c_str(), nt.second); y += lineH; }
              y += u;
            }
            if (!notes.empty()) { L.rule(listX, y, listW); y += 3 * u; }
            // the list: errands, then villagers (scrolled to keep the chosen one in sight)
            struct Ent { int row; std::string head; };
            std::vector<Ent> ents;
            size_t k0 = 0;
            for (; k0 < rows.size() && rows[k0].kind == 0; ++k0) {}
            ents.push_back({-1, "ERRANDS  " + std::to_string(village.errandCount()) + " OF " + std::to_string(kErrandMax)});
            if (k0 == 0) ents.push_back({-2, ""});
            for (size_t k = 0; k < k0; ++k) ents.push_back({int(k), ""});
            ents.push_back({-1, "VILLAGERS  " + std::to_string(rows.size() - k0) + " OF " + std::to_string(crowd->count())});
            for (size_t k = k0; k < rows.size(); ++k) ents.push_back({int(k), ""});
            const int vis = std::max(1, (bodyY + bodyH - y) / rh);
            int selAt = 0;
            for (size_t e = 0; e < ents.size(); ++e) if (ents[e].row == bookSel) selAt = int(e);
            const int top = std::clamp(selAt - vis / 2, 0, std::max(0, int(ents.size()) - vis));
            if (top > 0) L.text(listX + listW - 6 * u, y - 4 * u, u, UI_UP, kDim, 0, false);
            for (int e = top; e < int(ents.size()) && e < top + vis; ++e, y += rh) {
              const Ent &en = ents[size_t(e)];
              if (en.row == -1) { L.bold(listX, y + 2 * u, u, en.head.c_str(), en.head[0] == 'E' ? 0xff9cf0 : kCyan); continue; }
              if (en.row == -2) { L.text(listX + 2 * u, y + u, u, "None - ask someone what they need", kDim); continue; }
              const BookRow &r = rows[size_t(en.row)];
              const bool sel = en.row == bookSel;
              if (sel) L.round(listX - 2 * u, y - u, listW + 2 * u, rh, 2 * u, 0x355a80, kSelect, 230, std::max(1, u / 2), 0x5a8ac0, 200);
              if (r.kind == 0) {
                const Errand &er = r.idx == 0 ? village.errand : village.queued[size_t(r.idx - 1)];
                std::string t = village.errandLine(vc, er);
                if (t.rfind("ERRAND: ", 0) == 0) t = t.substr(8);
                const bool on = r.idx == 0 && trackNpc < 0;
                L.text(listX + 2 * u, y + u, u, on ? UI_ARROW : UI_BULLET, on ? 0xff9cf0 : kDim, 0, false);
                L.text(listX + 9 * u, y + u, u, fit(nice(t), listW - 11 * u).c_str(), on ? 0xffc8f8 : 0xd8b0d8);
                continue;
              }
              const int i = r.idx, lv = village.level(i);
              const NpcMemory &m = village.mem[size_t(i)];
              badge(listX, y, 8 * u, i);
              // status marks at the right: upset, wants a hand, your sweetheart, followed
              std::string marks; uint32_t mc = kText;
              if (village.upset(i)) { marks = "!"; mc = kBad; }
              else if (size_t(i) < village.needs.size() && village.needs[size_t(i)].kind != kNeedNone && !village.givesErrand(i)) { marks = UI_STAR; mc = kGold; }
              else if (village.sweet == i) { marks = UI_HEART; mc = kPink; }
              else if (trackNpc == i) { marks = UI_ARROW; mc = kCyan; }
              const int hw = heartsW(u), right = listX + listW - 2 * u;
              if (!village.passed(i)) hearts(right - hw, y + u, lv, u);
              else L.text(right - UiList::textWidth("remembered", u), y + u, u, "remembered", kDim);
              const int mw = marks.empty() ? 0 : UiList::textWidth(marks.c_str(), u, 1) + 3 * u;
              if (!marks.empty()) L.bold(right - hw - mw, y + u, u, marks.c_str(), mc);
              L.text(listX + 11 * u, y + u, u, fit(crowd->name(i), right - hw - mw - listX - 13 * u, u, sel ? 1 : 0).c_str(),
                     trackNpc == i ? kCyan : village.passed(i) ? kMuted : kText, sel ? 1 : 0);
              (void)m;
            }
            if (top + vis < int(ents.size())) L.text(listX + listW - 6 * u, bodyY + bodyH - 3 * u, u, UI_DOWN, kDim, 0, false);

            // ---- the chosen one, on the right
            const int px = paneX, pw = paneW, maxY = bodyY + bodyH;
            if (size_t(bookSel) < rows.size() && rows[size_t(bookSel)].kind == 1) {
              const int i = rows[size_t(bookSel)].idx, lv = village.level(i);
              const NpcMemory &m = village.mem[size_t(i)];
              const NpcBody &nb = crowd->body(i);
              const int g0 = crowd->groupOf(i);
              const std::string home = size_t(g0) < vc.villages.size() && !vc.villages[size_t(g0)].empty() ? vc.villages[size_t(g0)] : std::string("the village");
              const int jb = village.job(i), rj = size_t(i) < village.retiredJob.size() ? village.retiredJob[size_t(i)] : kJobNone;
              const int age = int(village.ageOf(vc, i));
              const bool selfKnown = m.tasteKnown & 8;
              // header: badge, name, who they are; tags at the right
              const int bd = 22 * u;
              badge(px, bodyY, bd, i);
              const int hx = px + bd + 6 * u;
              L.bold(hx, bodyY + u, u + 1, crowd->name(i), 0xffffff);
              std::string who = jb != kJobNone ? nice(kJobName[jb]) : i == village.miller ? std::string("Miller") : i == village.tinker && village.shopOpen() ? std::string("Tinker") : rj != kJobNone ? "Retired " + std::string(kJobName[rj]) : village.young(vc, i) ? std::string("Too young to work") : std::string("Keeps a quiet life");
              who += std::string("  " UI_BULLET "  ") + home;
              if (selfKnown) who += std::string("  " UI_BULLET "  ") + std::to_string(age);
              L.text(hx, bodyY + 13 * u, u, fit(who, pw - bd - 6 * u).c_str(), kMuted);
              {
                std::vector<std::pair<std::string, uint32_t>> tags;
                if (village.passed(i)) tags.push_back({"REMEMBERED", kMuted});
                if (village.upset(i)) tags.push_back({"UPSET", kBad});
                if (size_t(i) < village.mem.size() && village.mem[size_t(i)].rival && !village.noDrama) tags.push_back({village.mem[size_t(i)].rival == 2 ? "RIVAL IN LOVE" : "RIVAL", kBad});
                if (village.sweet == i) tags.push_back({village.sweetStage == kMarried ? "PARTNER" : village.sweetStage == kEngaged ? "ENGAGED" : "SWEETHEART", kPink});
                if (trackNpc == i) tags.push_back({"FOLLOWING", kCyan});
                int tx = px + pw;
                for (const auto &tg : tags) {
                  const int gw = UiList::textWidth(tg.first.c_str(), u, 1) + 6 * u;
                  tx -= gw;
                  L.pill(tx, bodyY + u, gw, 9 * u, tg.second, 55);
                  L.bold(tx + 3 * u, bodyY + 2 * u, u, tg.first.c_str(), tg.second);
                  tx -= 3 * u;
                }
              }
              int y2 = bodyY + bd + 5 * u;
              if (village.passed(i)) {
                L.text(px, y2, u, (std::string("Passed on at ") + std::to_string(village.passedAge[size_t(i)]) + ", on day " + std::to_string(village.passedDay[size_t(i)] + 1) + ".").c_str(), kText);
                y2 += lineH;
                L.text(px, y2, u, "Remembered with a stone by the green.", kMuted);
                y2 += lineH;
                if (i == village.sweetLostWho && village.sweetLost >= 0 && village.sweetDay >= 0) {  // (yours)
                  const int d = std::max(0, village.sweetLost - village.sweetDay), y = d / kYearDays;
                  const std::string tog = y >= 1 ? std::to_string(y) + (y == 1 ? " year" : " years") : std::to_string(d) + (d == 1 ? " day" : " days");
                  L.text(px, y2, u, ("Your late partner. You were married " + tog + (village.mourning(vc) ? " - you're in mourning" : "") + ".").c_str(), kPink);
                  y2 += lineH;
                }
                y2 += 4 * u;
              } else {
                // the bond: their level, a bar to the next, how far to go
                const int next = lv == 0 ? 20 : lv == 1 ? 50 : lv == 2 ? 80 : -1;
                const std::string lvName = nice(lv ? kFriendLevel[lv] : "STRANGER");
                const int lw2 = L.bold(px, y2, u, lvName.c_str(), levelCol(lv));
                const int bx2 = px + std::max(lw2, UiList::textWidth("Close friend", u, 1)) + 6 * u, bw2 = std::clamp(pw - (bx2 - px) - 80 * u, 24 * u, 90 * u);
                L.round(bx2, y2 + u, bw2, 5 * u, 5 * u / 2, 0x2a303c, 0x343c4a);
                const uint32_t lc = levelCol(lv);
                L.round(bx2, y2 + u, std::max(5 * u, bw2 * m.friendship / 100), 5 * u, 5 * u / 2, lc, lc);
                for (int t : {20, 50, 80}) L.rect(bx2 + bw2 * t / 100, y2, std::max(1, u / 2), 7 * u, 0x10141c, 200);
                L.text(bx2 + bw2 + 4 * u, y2, u, fit(std::to_string(m.friendship) + (next > 0 ? "  " UI_BULLET "  " + std::to_string(next - m.friendship) + " more to " + nice(kFriendLevel[lv + 1]) : std::string("  " UI_BULLET "  the closest there is")),
                                                     px + pw - (bx2 + bw2 + 4 * u)).c_str(), kMuted);
                y2 += lineH + 6 * u;
              }
              std::vector<Sec> secs;
              const char *q = "?";
              if (!village.passed(i)) {
                Sec ab{"ABOUT", {}};
                ab.items.push_back(selfKnown ? It{"Age", std::to_string(age)} : It{"Age", q, kDim});
                ab.items.push_back(selfKnown ? It{"Nature", nice(kNatureWords[std::clamp(vc.traitOf(i) % 10, 0, 9)])} : It{"Nature", q, kDim});
                if (m.likeKnown) {
                  ab.items.push_back({"Likes", nice(std::string("a ") + kErrandItems[Village::likes(vc, i)][0])});
                  ab.items.push_back({"Dislikes", nice(std::string("a ") + kErrandItems[Village::dislikes(vc, i)][0])});
                } else ab.items.push_back({"Likes", q, kDim});
                ab.items.push_back((m.tasteKnown & 1) ? It{"Loves", nice(kLoveWords[village.loveAct(vc, i)])} : It{"Loves", q, kDim});
                ab.items.push_back((m.tasteKnown & 2) ? It{"Can't abide", nice(kHateWords[village.hateAct(vc, i)])} : It{"Can't abide", q, kDim});
                if (const int bk = village.childOf(i); bk >= 0 && childAgeAt(village.children[size_t(bk)], day, hour) < 18.f) {  // a child: a year older each season, a birthday every 7 days
                  const Child &kc = village.children[size_t(bk)];
                  const int into = ((day - kc.born) % kSeasonDays + kSeasonDays) % kSeasonDays, left = into == 0 && day > kc.born ? 0 : kSeasonDays - into;
                  const std::string na = std::to_string(int(childAgeAt(kc, day + left, 12.f) + 0.01f));
                  ab.items.push_back({"Birthday", left == 0 ? "today - " + na + "!" : left == 1 ? "tomorrow, turning " + na : "in " + std::to_string(left) + " days, turning " + na});
                } else if (vc.spiritOf(i) < 0 && (lv >= 1 || m.bdayWished >= 0)) {  // their birthday (once friendly)
                  const int bd = village.birthdayOf(vc, i);
                  ab.items.push_back({"Birthday", nice(Village::dayName(bd)) + (village.birthdayToday(vc, i) ? " - today!" : "")});
                }
                if (m.tasteKnown & 4) ab.items.push_back({"In love", nice(kHeartName[Village::heartOf(vc, i)])});
                if (m.tasteKnown & 64) ab.items.push_back({"Jealousy", "Not the jealous sort"});
                if (m.tasteKnown & 32) ab.items.push_back({"Company", nice(kCompanyName[Village::companyOf(vc, i)])});
                if (m.tasteKnown & 16) { It c{"Color", nice(kDyes[village.favDye(vc, i)].name)}; c.swatch = favRgb(i); ab.items.push_back(c); }
                else ab.items.push_back({"Color", q, kDim});
                // how to find out more
                std::string how = !selfKnown ? "Ask about themselves" : "";
                if (!m.likeKnown) how += (how.empty() ? "" : "; ") + std::string(lv ? "ask what they like" : "once friendly, ask what they like");
                if (!(m.tasteKnown & 3) && how.size() < 40) how += (how.empty() ? "Spend" : "; spend") + std::string(" time together");
                if (!how.empty()) { how[0] = char(std::toupper((unsigned char)how[0])); ab.items.push_back({"", how + ".", kDim}); }
                secs.push_back(ab);
              }
              {  // family: those you've met by name (and your friendship with each), absent ones once they've told you
                Sec fa{"FAMILY", {}};
                const std::string sur = families.surnameOf(i);
                const std::vector<Village::KinFact> ff = village.familyFacts(vc, i);
                int unmet = 0;
                for (size_t k = 0; k < ff.size(); ++k) {
                  const Village::KinFact &f = ff[k];
                  if (f.who >= 0 && village.mem[size_t(f.who)].talks > 0) {
                    It t{nice(kKinWord[f.kind]), crowd->name(f.who)};
                    t.hearts = village.passed(f.who) ? -1 : village.level(f.who);
                    if (village.passed(f.who)) t.text += " (passed on)";
                    fa.items.push_back(t);
                  } else if (f.who < 0 && int(k) < m.kinTold) {
                    const Absent &abs = families.gone[size_t(i)][size_t(f.gone)];
                    fa.items.push_back({nice(kKinWord[abs.kin]), abs.name + (abs.where == kGoneLate ? std::string(", late") : std::string(", in the city")), kMuted});
                  } else if (f.who >= 0) ++unmet;
                }
                if (unmet) fa.items.push_back({"", std::to_string(unmet) + (unmet == 1 ? " relative" : " relatives") + " you've not met", kDim});
                if (fa.items.empty() && !sur.empty()) fa.items.push_back({"", "No one else on the island", kDim});
                if (!sur.empty()) fa.title = "THE " + upperS(sur) + " FAMILY";
                int st = 0;
                const int p = village.partnerOf(vc, i, &st);
                bool wed = false;
                for (const Village::Couple &e : village.couples) wed = wed || ((e.a == i || e.b == i) && e.stage == kMarried);
                if (p >= 0 && st != kMarried) {
                  int wd = -1;
                  for (const Village::Couple &e : village.couples) if ((e.a == i || e.b == i) && e.stage == kEngaged) wd = e.wedDay;
                  fa.items.push_back({"", st == kEngaged ? "Engaged to " + std::string(crowd->name(p)) + (wd == day ? " - the wedding is today at 3" : wd == day + 1 ? " - the wedding is tomorrow" : std::string())
                                                         : "Courting " + std::string(crowd->name(p)), kPink});
                } else if (p >= 0 && wed) fa.items.push_back({"", "Newly married to " + std::string(crowd->name(p)), kPink});
                const Village::Match &mt = village.match;
                if (mt.a == i && mt.stage >= 1 && mt.stage <= 4) fa.items.push_back({"", "Sweet on " + std::string(crowd->name(mt.b)) + " - you're helping", kPink});
                if (const int tk = village.triangleOf(i); tk >= 0 && village.mem[size_t(i)].talks) {  // a love triangle
                  const Village::Triangle &t = village.triangles[size_t(tk)];
                  fa.items.push_back({"", t.r == i ? "Sweet on " + std::string(crowd->name(t.a)) + ", who's courting " + crowd->name(t.b)
                                          : t.a == i ? std::string(crowd->name(t.r)) + " is sweet on them too"
                                                     : std::string(crowd->name(t.r)) + " is sweet on " + crowd->name(t.a) + " - a love triangle", kBad});
                }
                if ((i == village.youA || i == village.youB) && village.sweet < 0) fa.items.push_back({"", "Sweet on you - and so is " + std::string(crowd->name(i == village.youA ? village.youB : village.youA)), kPink});
                if (village.mem[size_t(i)].heartDay >= 0 && day - village.mem[size_t(i)].heartDay <= 3) fa.items.push_back({"", "Heartbroken", kBad});
                secs.push_back(fa);
              }
              {  // their letters to you: the latest, in full
                const Village::Letter *lt = nullptr;
                int n = 0;
                for (const Village::Letter &e : village.letters) if (e.from == i) { lt = &e; ++n; }
                if (lt) {
                  Sec le{n > 1 ? "LETTERS (" + std::to_string(n) + ")" : std::string("A LETTER"), {}};
                  le.items.push_back({"", "The latest, " + (day - lt->day == 0 ? std::string("today") : day - lt->day == 1 ? std::string("yesterday") : std::to_string(day - lt->day) + " days ago") + ":", kMuted});
                  le.items.push_back({"", lt->text, kPink});  // (the book wraps it)
                  secs.push_back(le);
                }
              }
              if (!village.passed(i)) {  // how they get on with the others
                Sec fr{"FRIENDS", {}};
                const std::vector<int> fs = village.friendsOf(vc, i), rv = village.rivalsOf(vc, i);
                auto names = [&](const std::vector<int> &v) { std::string t; for (size_t k = 0; k < v.size() && k < 4; ++k) t += (k ? ", " : "") + std::string(crowd->name(v[k])); return t; };
                fr.items.push_back(fs.empty() ? It{"", "None to speak of", kDim} : It{"Close to", names(fs)});
                const int qw = village.quarrelWith(i);
                if (qw >= 0) fr.items.push_back({"", "Had words with " + std::string(crowd->name(qw)) + (lv ? " - you could help them make peace" : ""), kBad});
                else if (!rv.empty()) fr.items.push_back({"At odds", names(rv)});
                secs.push_back(fr);
              }
              {  // what you've done together, what you've said
                Sec tg{"YOU TWO", {}};
                if (village.sweet == i)
                  tg.items.push_back({"", village.sweetStage == kCourting ? "Your sweetheart" + std::string(village.romanceCan(vc, i) == 0 ? " - you could propose" : "")
                                         : village.sweetStage == kEngaged ? std::string("Engaged to you - the wedding is ") + (village.sweetWed == day ? "today at 3" : village.sweetWed == day + 1 ? "tomorrow at 3" : "in " + std::to_string(village.sweetWed - day) + " days")
                                         : std::string("Your partner - ") + (village.marriedYears(day) ? "married " + std::to_string(village.marriedYears(day)) + (village.marriedYears(day) == 1 ? " year" : " years") : "married on day " + std::to_string(village.sweetDay + 1)) +
                                               (village.annivYears(day) ? (village.annivDone == day ? ", anniversary marked" : ", anniversary today!") : village.annivYears(day + 1) ? ", anniversary tomorrow" : ""), kPink});
                if (village.bestFriend == i) tg.items.push_back({"", "Your best friend", kBlue});
                if (village.sweet == i && village.ailDay >= 0)
                  tg.items.push_back({"", village.ailCare == 0 ? std::string("Poorly - LOOK AFTER THEM") :
                                          "Poorly - you've looked after them " + std::to_string(village.ailCare) + (village.ailCare == 1 ? " day" : " days") +
                                          (village.ailCaredDay == day ? ", today too" : " - not yet today"), kBad});
                if (village.sweet == i) {
                  const std::vector<int> hb = village.habitsOf(vc);
                  std::string ways;
                  for (int k : hb) ways += (ways.empty() ? "" : "; ") + std::string(Village::habitName(k));
                  if (!ways.empty()) tg.items.push_back({"Your ways", nice(ways), kPink});
                }
                if (village.sweet == i && village.loveSaid >= 0)
                  tg.items.push_back({"", std::string(village.loveSaidBy == 2 ? "They said I love you first" : "You've said I love you") + " - they call you \"" + Village::petName(vc, i) + "\"" +
                                          (village.honeymoon(day) ? " - on honeymoon" : ""), kPink});
                if (village.housemate == i) tg.items.push_back({"", "Shares your home - waters the garden, cooks every other day", kBlue});
                for (int jb = 1; jb < kJobKinds; ++jb)
                  if (village.mentor[jb] == i) {
                    static const char *kSk[4] = {"no lessons yet", "you're their apprentice", "you're skilled now", "you're a master now"};
                    const int sk = village.tradeSkill(jb), nx = sk < 3 ? kLessonsFor[sk + 1] - village.lessons[jb] : 0;
                    tg.items.push_back({"", "Teaching you their trade: " + std::to_string(village.lessons[jb]) + (village.lessons[jb] == 1 ? " lesson, " : " lessons, ") + kSk[sk] +
                                                (nx > 0 ? " (" + std::to_string(nx) + " more to go)" : std::string()), kBlue});
                  }
                for (int gk : village.godchildren)
                  if (gk >= 0 && size_t(gk) < village.children.size() && village.parentOf(village.children[size_t(gk)], i))
                    tg.items.push_back({"", "You're godparent to their " + std::string(village.children[size_t(gk)].woman ? "daughter " : "son ") + village.children[size_t(gk)].name, kBlue});
                if (village.dinnerWho == i && village.dinnerDay == day) {
                  static const char *kDk[4] = {"Supper at theirs", "Their birthday party", "Their dance", "Dinner at theirs, with friends"};
                  tg.items.push_back({"", std::string(kDk[std::clamp(village.dinnerKind, 0, 3)]) + " tonight, from 7 - go to their door", kBlue});
                }
                if (size_t(i) < village.mem.size() && village.partyDay >= day && village.mem[size_t(i)].partyFor == village.partyDay)
                  tg.items.push_back({"", "Coming to your party " + std::string(village.partyDay == day ? "tonight" : "tomorrow") + ", from 6", kBlue});
                for (const SharedMem *e : village.memories(i, 3)) { It t{"", nice(village.memoryTitle(vc, i, *e, true))}; t.bullet = true; tg.items.push_back(t); }
                if (!m.told.empty()) {
                  const ChatNote &n = m.told.back();
                  static const char *kHow[kTones] = {"You told them", "You were kind", "You were rude", "You flirted", "", "", ""};
                  tg.items.push_back({"", std::string(kHow[n.tone][0] ? kHow[n.tone] : "You said") + ": \"" + n.text + "\"", n.tone == kToneRude ? kBad : kBlue});
                }
                if (m.jokeK >= 0 && m.jokeK < kJokes) tg.items.push_back({"", std::string(m.jokeN >= kJokeRunning ? "A running joke: " : "An inside joke: ") + kJokeName[m.jokeK], kBlue});
                if (const std::string kn = village.knownOfYou(i); !kn.empty()) tg.items.push_back({"Knows", kn});
                for (const Secret &sc : village.secrets)
                  if (sc.who == i) {
                    const std::string st = sc.state == 0 ? " - you've kept it" : sc.state == 3 ? " - kept, and they're grateful" : sc.state == 1 || sc.state == 2 ?
                                           " - you let it slip to " + std::string(sc.told >= 0 && sc.told < crowd->count() ? crowd->name(sc.told) : "someone") : sc.state == 4 ? " - they mean to own up" : " - they owned up";
                    tg.items.push_back({"Secret", nice(village.secretShort(vc, sc)) + st, sc.state == 1 || sc.state == 2 ? kBad : kBlue});
                  }
                if (const int ow = village.owed(i); ow > 0) tg.items.push_back({"Owes you", std::to_string(ow) + (ow == 1 ? " favour" : " favours") + " - CALL IN A FAVOUR", kBlue});
                if (const std::string im = village.impressNote(i); !im.empty()) tg.items.push_back({"First met", im, village.mem[size_t(i)].impress < 0 ? kBad : kBlue});
                if (m.chemKnown && vc.spiritOf(i) < 0) { const int ch = village.chemOf(vc, i); tg.items.push_back({"Chemistry", Village::chemName(ch), ch > 0 ? kPink : ch < 0 ? kBad : kDim}); }
                if (const int ck = village.yourChildK(i); ck >= 0) {  // your child: their nature, what you've taught them
                  const Child &kc = village.children[size_t(ck)];
                  tg.items.push_back({"", std::string(kc.woman ? "Your daughter" : "Your son") + (village.mischief(vc, ck) >= 0 ? " - up to mischief today" : ""), kPink});
                  if (kc.firsts & kFirstAdopted) tg.items.push_back({"", "Adopted - came over the water to you", kPink});
                  std::string sk;
                  for (int q = 0; q < kKidSkills; ++q)
                    if (kc.skill[q] > 0) { std::string nmq = kKidSkillName[q]; for (char &ch : nmq) ch = char(std::tolower((unsigned char)ch)); sk += (sk.empty() ? "" : ", ") + nmq + " " + std::to_string(kc.skill[q]) + "/10"; }
                  if (const int q = village.calling(vc, ck); q >= 0) tg.items.push_back({"Wants to be", std::string(Village::callingName(q, kc.woman)) + (Village::skillJob(q) != kJobNone && kc.skill[q] >= 5 ? " - first in line for the work" : "")});
                  if (kc.crush >= 0 && kc.crush < crowd->count() && kc.crushState != kCrushNone && kc.crushState != kCrushOver) {
                    const std::string cn = crowd->name(kc.crush);
                    tg.items.push_back({"", kc.crushState == kCrushTogether ? "Sweethearts with " + cn : kc.crushState == kCrushBroken ? "Heartbroken over " + cn : kc.crushAsked >= 0 || kc.crushState != kCrushOn ? "Sweet on " + cn : std::string("Seems sweet on someone - they haven't said who"), kPink});
                  }
                  if (village.teenMoody(vc, ck)) tg.items.push_back({"", "In one of their moods today", kDim});
                  tg.items.push_back({"Learning", sk.empty() ? (childAgeAt(kc, day, hour) < 4.f ? std::string("too little for lessons yet (from 4)") : std::string("nothing yet - TEACH THEM")) : sk});
                }
                if (m.tasteKnown & 256) { std::string pr = kTopicName[village.prideOf(vc, i)]; for (char &ch : pr) ch = char(std::tolower((unsigned char)ch)); tg.items.push_back({"Proud of", pr}); }
                if (tg.items.empty()) tg.items.push_back({"", lv ? "Nothing much yet - do something together" : "You've only just met", kDim});
                secs.push_back(tg);
              }
              if (!village.passed(i)) {  // right now
                Sec nw{"NOW", {}};
                const std::string where = village.ailing(i) ? "Unwell, keeping close to home" : crowd->atWork(i) ? "At work" : crowd->atHome(i, hour) ? "At home, at the table"
                                        : nb.hidden ? "Indoors" : "Out and about";
                const int dist = int(std::hypot(nb.pos.x - g.pos.x, nb.pos.z - g.pos.z) + 0.5f);
                nw.items.push_back({"Where", where + ", " + std::to_string(dist) + " m away"});
                std::string today = m.lastTalkDay == day ? "Talked" : "Not yet talked";
                if (m.giftDay == day) today += ", gift given";
                if (m.lentDay == day) today += ", helped at work";
                nw.items.push_back({"Today", today, m.lastTalkDay == day ? kText : kMuted});
                if (village.upset(i)) {
                  const int why = m.upsetWhy;
                  std::string r = why == kWhyDeclined ? "you turned them down once too often" : why == kWhyGift ? "that present" : why == kWhyForgot ? "you forgot your anniversary"
                                : why == kWhyRude ? "what you said to them" : why == kWhyJealous ? "they saw you with someone else" : why == kWhySecret ? "you told their secret"
                                : std::string("you know they can't abide ") + kHateWords[std::clamp(why, 0, kSocKinds - 1)];
                  nw.items.push_back({"Upset", "Over " + r + ". Talk to them and say sorry.", kBad});
                }
                if (size_t(i) < village.needs.size() && village.needs[size_t(i)].kind != kNeedNone && !village.givesErrand(i))
                  nw.items.push_back({"", UI_STAR " Wants a hand with something - ask what they need", kGold});
                else if (crowd->atWork(i) && jb != kJobNone && m.lentDay != day) nw.items.push_back({"", "At work: you can lend a hand", kHint});
                const int sk = village.storyNow(vc, i);
                if (sk >= 0) {
                  const int base = sk >= kStoryFirsts ? kStoryChapters : 0, done = std::min(std::max(m.story - base, 0), kStoryChapters);
                  nw.items.push_back({"Story", nice(kStoryTitle[sk]) + " - " + (done >= kStoryChapters ? std::string("done") : std::to_string(done) + " of " + std::to_string(kStoryChapters) + " done") +
                                                   (lv < 1 + (base > 0) ? std::string(" (once you're ") + nice(kFriendLevel[1 + (base > 0)]) + ")" : std::string())});
                }
                secs.push_back(nw);
              }
              drawSecs(secs, px, y2, pw, maxY);
            } else if (size_t(bookSel) < rows.size()) {  // an errand
              const BookRow &r = rows[size_t(bookSel)];
              const Errand &er = r.idx == 0 ? village.errand : village.queued[size_t(r.idx - 1)];
              std::string t = village.errandLine(vc, er);
              if (t.rfind("ERRAND: ", 0) == 0) t = t.substr(8);
              int y3 = bodyY;
              L.bold(px, y3, u + 1, "Errand", 0xff9cf0);
              y3 += 14 * u;
              for (const std::string &l : wrapPx(nice(t), pw, u)) { L.text(px, y3, u, l.c_str(), kText); y3 += lineH; }
              y3 += 4 * u;
              L.text(px, y3, u, r.idx == 0 ? (trackNpc < 0 ? "You're on this one: the compass points the way." : "Press E to follow this one again.") : "Press E to follow this one instead.", kMuted);
            } else {
              L.text(px, bodyY, u, "No one yet - talk to a villager, and they'll be here.", kMuted);
            }
          }
        }
        // the bag, bottom right: number keys give a slot to whoever you're talking to
        if (game && village.bagSlot(0) >= 0 && !bookOpen && !designOpen && scopeT <= 0.f && (!settings.minimalHud || talkNpc >= 0 || giftMode)) {  // (not at the telescope's eyepiece; a minimal HUD: only to give)
          const char *head = crowd && (giftMode || (talkNpc < 0 && nearNpc >= 0 && petOpen < 0 && !naming)) ? "GIVE" : "BAG";
          struct Slot { std::string key, what; };
          std::vector<Slot> sl;
          if (village.bagSlot(bagPage * 9) < 0) bagPage = 0;
          const bool paged = village.bagSlot(9) >= 0;
          auto width = [&]() { int w = UiList::textWidth(head, u, 1) + 4 * u; for (const Slot &e : sl) w += UiList::hintWidth(u, e.key.c_str(), e.what.c_str()) + 4 * u; return w + 2 * u; };
          for (int pass = 0; pass < 2; ++pass) {  // (too wide for the screen: fewer kinds, then without the counts)
            sl.clear();
            for (int k = 0; k < 9; ++k) {
              const int it = village.bagSlot(bagPage * 9 + k);
              if (it < 0) break;
              std::string w = kErrandItems[it][1];
              if (!w.empty()) w[0] = char(std::toupper((unsigned char)w[0]));
              if (pass == 0 && village.bag[size_t(it)] > 1) w += " x" + std::to_string(village.bag[size_t(it)]);
              sl.push_back({std::to_string(k + 1), w});
            }
            if (paged) sl.push_back({"0", giftMode ? "More" : std::to_string(bagPage + 1) + "/" + std::to_string([&] { int n = 0; while (village.bagSlot(n) >= 0) ++n; return (n + 8) / 9; }())});  // (pages: 0 turns them while giving)
            const size_t keep = (pass == 0 ? 5u : 1u) + (paged ? 1u : 0u);  // (with counts: drop trailing kinds down to 5)
            while (width() > W - 24 && sl.size() > keep) sl.erase(sl.end() - (paged ? 2 : 1));
            if (width() <= W - 24) break;
          }
          int bw = width();
          const int bh = 12 * u;
          const bool beside = W - 12 - bw > 12 + tw + 6 * u + 4 * u;  // room right of the controls?
          const int bx = beside ? W - 12 - bw : 12, byy = beside ? H - 12 - bh : by - bh - 2 * u;
          if (!beside) bottomTop = byy;
          L.panel(bx, byy, bw, bh, 190, 0x2a2820, 0x16140f);
          int x = bx + 3 * u;
          x += L.bold(x, byy + 3 * u, u, head, 0xffd98a) + 4 * u;
          for (const Slot &e : sl) x += L.hint(x, byy + 3 * u, e.key.c_str(), e.what.c_str(), 0xffe8c0) + 4 * u;
        }
        // talking: what they said in a box low in the middle; otherwise a prompt when someone's in reach
        const bool carrying = homeIdx >= 0 && village.homeOwned() && village.carried() >= 0;
        if (crowd && !bookOpen && scopeT <= 0.f && (talkNpc >= 0 || nearNpc >= 0 || (nearWood >= 0 && chopSpot < 0) || nearSite || nearMill || nearMillDoor || nearShopGive || nearForge || nearPump || nearFire || nearFurn >= 0 || nearBed >= 0 || fishCan || fishState != kFishOff || carrying || nearPiece >= 0 || sitPiece >= 0 || seatFirst || emoteMode || together.act >= 0 || nearPet >= 0 || petOpen >= 0 || naming || charmOpen || spellOpen || nearSpirit)) {
          std::vector<std::string> lines;
          std::vector<uint32_t> cols;  // per line (else col)
          size_t talkHead = 0;         // talking: the line with their name (drawn larger, with talkTag: how they seem)
          std::string talkTag;
          uint32_t col = 0xffffff;
          if (naming && (namingPet >= 0 || namingKid >= 0)) {  // typing a pet's name (or your baby's)
            lines.push_back("NAME YOUR " + std::string(namingKid >= 0 ? (nameQueue.empty() ? "BABY" : village.children[size_t(namingKid)].woman ? "BABY GIRL" : "BABY BOY") : pets.pets[namingPet].word()) + ":  " + (nameBuf.empty() ? std::string("...") : nameBuf) + (namingKid >= 0 && !nameQueue.empty() ? "  (" + std::to_string(nameQueue.size()) + " MORE TO NAME)" : std::string())); cols.push_back(0xffd040);
            lines.push_back("TYPE IT, THEN ENTER    BACKSPACE  RUB OUT"); cols.push_back(0xc8ffe0);
          } else if (petOpen >= 0 && talkNpc < 0) {  // what you can do with a pet (the stray, or yours)
            const Pet &p = pets.pets[petOpen];
            const int food = PetPack::foodFor(p.kind, village.bag);
            std::string fw = food >= 0 ? kErrandItems[food][1] : "";
            for (char &ch : fw) ch = char(std::toupper((unsigned char)ch));
            if (petLooks) {
              lines.push_back(p.title() + ": LOOKS - PRESS A NUMBER    E  BACK"); cols.push_back(0xffd040);
              lines.push_back(std::string("1  COAT: ") + kPetCoatName[p.coat]); cols.push_back(0xc8ffe0);
              lines.push_back(std::string("2  MARKINGS: ") + kPetMarkName[p.marks]); cols.push_back(0xc8ffe0);
              if (p.kind == kPetDog) { lines.push_back(p.ears ? "3  EARS: FLOPPY" : "3  EARS: PRICKED"); cols.push_back(0xc8ffe0); }
            } else if (!p.yours()) {
              lines.push_back(p.title() + " - FED ON " + std::to_string(p.trust) + " OF " + std::to_string(kPetTrust) + " DAYS    E  CLOSE"); cols.push_back(0xffd040);
              lines.push_back(p.trust ? "1  PET IT" : "1  PET IT - IT ISN'T SURE OF YOU"); cols.push_back(p.trust ? 0xc8ffe0 : 0x8a8a8a);
              lines.push_back(p.fedDay == day ? "2  FEED IT - IT'S EATEN TODAY" : food >= 0 ? "2  FEED IT: " + fw : "2  FEED IT - NOTHING IN YOUR BAG FOR IT");
              cols.push_back(p.fedDay != day && food >= 0 ? 0xc8ffe0 : 0x8a8a8a);
            } else {
              lines.push_back(p.title() + " - YOUR " + p.word() + " - " + p.moodWord() + "    E  CLOSE"); cols.push_back(0xffd040);
              lines.push_back(p.pettedDay == day ? "1  PET - PETTED TODAY" : "1  PET"); cols.push_back(0xc8ffe0);
              lines.push_back(p.fedDay == day ? "2  FEED - FED TODAY" : food >= 0 ? "2  FEED: " + fw : "2  FEED - NOTHING IN YOUR BAG FOR IT");
              cols.push_back(p.fedDay != day && food >= 0 ? 0xc8ffe0 : 0x8a8a8a);
              lines.push_back(std::string(p.kind == kPetDog ? "3  PLAY FETCH" : "3  PLAY WITH A GRASS STALK") + (p.playDay == day ? " - PLAYED TODAY" : ""));
              cols.push_back(p.sulking() ? 0x8a8a8a : 0xc8ffe0);
              lines.push_back(p.mode == kPetFollow ? "4  STAY HERE" : "4  COME ALONG"); cols.push_back(0xc8ffe0);
              if (p.mode != kPetHome) { lines.push_back("5  GO HOME"); cols.push_back(petWorld.home ? 0xc8ffe0 : 0x8a8a8a); }
              lines.push_back("6  LOOKS    7  NAME"); cols.push_back(0xc8ffe0);
            }
          } else if (talkNpc < 0 && emoteMode) {  // Z: what to do (the villagers about will see)
            lines.push_back("EMOTE - PRESS A NUMBER    Z  CLOSE"); cols.push_back(0xffd040);
            if (emotePage) {
              lines.push_back("1  BLOW A KISS    2  BECKON OVER    3  NOD"); cols.push_back(0xc8ffe0);
              lines.push_back("4  SHAKE A FIST    5  SING    9  BACK"); cols.push_back(0xc8ffe0);
            } else {
              lines.push_back("1  WAVE      2  CHEER     3  DANCE     4  CLAP"); cols.push_back(0xc8ffe0);
              lines.push_back("5  LAUGH     6  BOW       7  SHRUG     8  THINK    9  MORE"); cols.push_back(0xc8ffe0);
            }
            if (waveT > 0.f && waveWho >= 0) { lines.push_back(caps(std::string(crowd->name(waveWho))) + " WAVED AT YOU - ANSWER WITH A WAVE, BOW, NOD OR KISS"); cols.push_back(0xffd8a0); }
          } else if (talkNpc < 0 && together.act >= 0) {  // a game of catch, a picnic, a song: how long, and how to stop
            std::string h = (together.spirit >= 0 ? std::string(kSpiritActDoing[together.spirit]) : together.act == kSocCatch ? std::string(village.gear & kGearRacket ? "PLAYING TENNIS WITH " : "PLAYING CATCH WITH ") : together.act == kSocPicnic ? std::string("A PICNIC WITH ") : together.act == kSocCuddle ? std::string("CUDDLING WITH ") : together.act == kSocSlow ? std::string("SLOW DANCING WITH ") :
                            together.act == kSocGame ? std::string("A BOARD GAME WITH ") : together.act == kSocSpar ? std::string("SPARRING WITH ") : together.act == kSocStories ? std::string(together.orig == kSocRead ? "READING A STORY TO " : "TELLING STORIES WITH ") :
                            together.act == kSocCook ? std::string("COOKING WITH ") : std::string("SINGING WITH ")) +
                            crowd->name(together.who) + (together.extra[0] >= 0 ? " AND FRIENDS" : "") + "    WALK OFF TO STOP";
            for (char &ch : h) ch = char(std::toupper((unsigned char)ch));
            lines.push_back(h); col = 0xffe0a0;
          } else if (talkNpc < 0 && carrying && (carryIn || nearNpc < 0)) {  // furniture in your arms: where it goes
            const std::string w = pieceWord(village.pieces[size_t(village.carried())].kind);
            if (carryOk) lines.push_back("E  PUT THE " + w + " DOWN");
            else if (pieceYard(village.pieces[size_t(village.carried())].kind))
              lines.push_back(carryWhy == 1 ? (carryIn ? "TAKE THE " + w + " OUT INTO YOUR YARD" : "TOO FAR FROM YOUR HOUSE FOR THE " + w) : "NO ROOM FOR THE " + w + " HERE");
            else lines.push_back(carryIn ? "NO ROOM FOR THE " + w + " HERE" : "CARRYING THE " + w + " - TAKE IT INSIDE");
            col = carryOk ? 0xc8ffe0 : 0xffb080;
          } else if (talkNpc < 0 && mealOpen) {  // at the table with your guest: a dish to share (the ones in the bag in green)
            std::string h = "SHARE A MEAL WITH " + std::string(crowd->name(guestWho)) + " - PRESS A NUMBER";
            for (char &ch : h) ch = char(std::toupper((unsigned char)ch));
            lines.push_back(h); cols.push_back(0xffd040);
            const std::vector<int> ml = mealList();
            for (size_t q = 0; q < ml.size(); ++q) {
              const int r = ml[q], n = village.bag[size_t(dishItem(r))];
              lines.push_back(std::to_string(q + 1) + "  " + kErrandItems[dishItem(r)][0] + (n ? "  - HAVE " + std::to_string(n) : "  - COOK IT AT THE STOVE"));
              for (char &ch : lines.back()) ch = char(std::toupper((unsigned char)ch));
              cols.push_back(n ? 0xc8ffe0 : 0x8a8a8a);
            }
            lines.push_back("E  TALK    W  STAND UP"); cols.push_back(0xc8ffe0);
          } else if (talkNpc < 0 && sitPiece >= 0 && (nearNpc < 0 || (mealDish >= 0 && !mealDone))) {
            if (mealDish >= 0 && !mealDone) { lines.push_back("EATING TOGETHER..."); cols.push_back(0xffe0a0); }
            lines.push_back(nearNpc >= 0 ? "E  TALK    W  STAND UP" : "E  STAND UP"); cols.push_back(0xc8ffe0);
          } else if (talkNpc < 0 && seatFirst) {
            lines.push_back("E  SIT DOWN    Q  PICK UP THE " + pieceWord(village.pieces[size_t(nearSeat)].kind)); col = 0xc8ffe0;
          } else if (talkNpc < 0 && nearNpc < 0 && nearPiece >= 0) {
            const int k = village.pieces[size_t(nearPiece)].kind;
            if (pieceInvention(k)) {
              static const char *kUse[kPieceKinds - kPieceInvent0] = {"E  PLAY THE MUSIC BOX", "E  LOOK THROUGH THE TELESCOPE", "E  SET THE CLOCK",
                                                                      "E  READ THE WEATHERVANE", "E  LOOK AT THE CART",
                                                                      "E  GAZE INTO THE CRYSTAL BALL", "E  ASK THE MIRROR"};
              std::string u = kUse[k - kPieceInvent0];
              if (k == kPieceClock) u += " (WAKES YOU AT " + std::to_string(village.wakeHour) + ")";
              lines.push_back(u + "    Q  PICK IT UP");
            }
            else lines.push_back((k == kPieceChair || k == kPieceBench ? "Q  PICK UP THE " : "E  PICK UP THE ") + pieceWord(k));
            col = 0xc8ffe0;
          } else if (talkNpc < 0 && cookOpen && brewPage) {  // brews and charms: the ones the bag can make in green
            const std::vector<int> bl = brewList();
            const int pages = int((bl.size() + 7) / 8), pg = std::min(brewPg, std::max(pages - 1, 0));
            lines.push_back(pages > 1 ? "BREW - PRESS A NUMBER    PAGE " + std::to_string(pg + 1) + " OF " + std::to_string(pages) : std::string("BREW - PRESS A NUMBER"));
            cols.push_back(0xd0a0ff);
            for (int q = pg * 8; q < std::min(int(bl.size()), pg * 8 + 8); ++q) {
              const int r = bl[size_t(q)], key = q - pg * 8 + 1;
              if (!village.brewKnown(r)) {  // (a spirit's own, once you've met it in its shape; the next you'll work out)
                const int t = kBrewTeacher[r];
                lines.push_back(std::to_string(key) + "  ???  - " + (t >= 0 ? std::string(kSpiritPerson[t]) + " MAY TEACH YOU ONE DAY"
                                                                            : "YOU'LL WORK IT OUT AFTER " + std::to_string(kBrewAfter[r]) + " BREWS (" + std::to_string(village.brewed) + " SO FAR)"));
                for (char &ch : lines.back()) ch = char(std::toupper((unsigned char)ch));
                cols.push_back(0x8a8a8a);
                continue;
              }
              lines.push_back(std::to_string(key) + "  " + kErrandItems[potionItem(r)][0] + "  - " + Village::brewText(r));
              for (char &ch : lines.back()) ch = char(std::toupper((unsigned char)ch));
              cols.push_back(village.canBrew(r) ? 0xe0c8ff : 0x8a8a8a);
            }
            lines.push_back(pages > 1 ? "9  MORE    0  BACK TO COOKING" : "0  BACK TO COOKING"); cols.push_back(0xd8d8d8);
          } else if (talkNpc < 0 && nearSpirit && !charmOpen && !spellOpen && !cookOpen &&
                     (spiritK != kSpiritHearth || village.spiritNight[kSpiritHearth] != nightOf(day, hour))) {  // a spirit, within reach (the hearth's: until you've been tonight, then the stove cooks)
            static const char *kNew[kSpirits] = {"E  APPROACH THE LIGHT", "E  APPROACH THE SHIMMER", "E  LOOK INTO THE FIRE", "E  APPROACH THE LIGHT", "E  APPROACH THE WHIRLING LIGHT", "E  APPROACH THE SILVER LIGHT"};
            static const char *kKnown[kSpirits] = {"E  SPEAK WITH THE FOREST SPIRIT", "E  SPEAK WITH THE LAKE SPIRIT", "E  SPEAK WITH THE HEARTH SPIRIT",
                                                   "E  SPEAK WITH THE MOUNTAIN SPIRIT", "E  SPEAK WITH THE WIND SPIRIT", "E  SPEAK WITH THE MOON SPIRIT"};
            static const unsigned kCol[kSpirits] = {0xc8ffb0, 0xb0d8ff, 0xffc890, 0xffe0a8, 0xc8f4ff, 0xd0d0ff};
            lines.push_back(village.spiritTrust[spiritK] == 0 ? kNew[spiritK] : kKnown[spiritK]); cols.push_back(kCol[spiritK]);
          } else if (talkNpc < 0 && spellOpen && enchPage) {  // enchanting: what each binds into what, and the charm it takes
            village.refill(day);
            const int pages = (kEnchKinds + 7) / 8, pg = std::min(enchPg, pages - 1);
            lines.push_back((village.freeMagic ? std::string("ENCHANT - A CHARM    POWER UNLIMITED") : "ENCHANT - " + std::to_string(kEnchantPower) + " POWER AND A CHARM    POWER " + std::to_string(village.power)) + (pages > 1 ? "    PAGE " + std::to_string(pg + 1) + " OF " + std::to_string(pages) : std::string()));
            cols.push_back(0xd0a0ff);
            for (int k = pg * 8; k < std::min(int(kEnchKinds), pg * 8 + 8); ++k) {
              const bool done = village.isEnchanted(k), owns = enchOwns(k);
              lines.push_back(std::to_string(k - pg * 8 + 1) + "  " + kEnchName[k] + "  - " + (done ? std::string("enchanted: ") + kEnchWhat[k]
                                                                                        : std::string(kEnchWhat[k]) + "  (" + kErrandItems[potionItem(kEnchCharm[k])][0] + ")" + (owns ? "" : " - you have none")));
              for (char &ch : lines.back()) ch = char(std::toupper((unsigned char)ch));
              cols.push_back(done ? 0xa0e0ff : owns && village.canEnchant(k, true, day) == 0 ? 0xe0c8ff : 0x8a8a8a);
            }
            lines.push_back(pages > 1 ? "9  MORE    0  BACK TO SPELLS" : "0  BACK TO SPELLS"); cols.push_back(0xd8d8d8);
          } else if (talkNpc < 0 && spellOpen && spellAim >= 0) {  // a spell on someone: on whom (the one you face first)
            lines.push_back(caps(std::string(kSpellName[spellAim]) + " - ON WHOM?")); cols.push_back(0xd0a0ff);
            const V3 me = gameHost->pos;
            for (size_t q = 0; q < aimList.size(); ++q) {
              const int i = aimList[q];
              V3 d = crowd->body(i).pos - me; d.y = 0.f;
              lines.push_back(std::to_string(q + 1) + "  " + caps(std::string(crowd->name(i))) + "  - " + std::to_string(int(len(d) + 0.5f)) + " M " + caps(compassWord(d.x, d.z)) +
                              (q == 0 && len(d) > 0.f && std::acos(std::clamp(dot(d, V3{std::sin(cam.yaw), 0.f, std::cos(cam.yaw)}) / len(d), -1.f, 1.f)) < 0.5f ? ", IN FRONT OF YOU" : ""));
              cols.push_back(0xe0c8ff);
            }
            lines.push_back("M  CLOSE"); cols.push_back(0xd8d8d8);
          } else if (talkNpc < 0 && spellOpen) {  // your spells: what each does, its cost, the power you have
            village.refill(day);
            const int pages = (kSpells + 7) / 8, pg = std::min(spellPg, pages - 1);
            lines.push_back((village.freeMagic ? std::string("SPELLS - POWER UNLIMITED") : "SPELLS - POWER " + std::to_string(village.power) + " OF " + std::to_string(village.powerMax())) + (pages > 1 ? "    PAGE " + std::to_string(pg + 1) + " OF " + std::to_string(pages) : std::string()));
            cols.push_back(0xd0a0ff);
            if (spellOn >= 0 && crowd && spellOn < crowd->count()) { lines.push_back(caps(std::string("ON ") + crowd->name(spellOn) + " - CHARM, PRANK, BODY SWAP, COME HITHER")); cols.push_back(0xffd040); }
            for (int k = pg * 8; k < std::min(int(kSpells), pg * 8 + 8); ++k) {
              const bool known = village.spellKnown(k);
              lines.push_back(std::to_string(k - pg * 8 + 1) + "  " + (known ? std::string(k == kSpellSky ? (weather >= 2 ? "call the sun" : "call the rain") : kSpellName[k]) + "  - " + kSpellWhat[k] +
                                                                    "  (" + std::to_string(village.spellCost(k)) + ")"
                                                              : kSpellCasts[k] >= 0 ? std::string("not yet learned - after ") + std::to_string(kSpellCasts[k]) + " spells cast (" + std::to_string(village.casts) + " so far)"
                                                              : kSpellLearn[k] < 0 ? std::string("not yet learned - a spirit may teach it")
                                                              : std::string("not yet learned - after ") + std::to_string(kSpellLearn[k]) + " brews"));
              for (char &ch : lines.back()) ch = char(std::toupper((unsigned char)ch));
              cols.push_back(known && (village.freeMagic || village.power >= village.spellCost(k)) ? 0xe0c8ff : 0x8a8a8a);
            }
            if (lightT > 0.f) { lines.push_back("YOUR LIGHT IS SHINING"); cols.push_back(0xa0e0ff); }
            if (floatT > 0.f) { lines.push_back("YOU'RE LIGHT AS THISTLEDOWN"); cols.push_back(0xa0e0ff); }
            if (creatures.calm > 0.f) { lines.push_back("THE ANIMALS ARE CALM BY YOU"); cols.push_back(0xa0e0ff); }
            if (creatures.stalking(gameHost->pos.x, gameHost->pos.z) > 0) { lines.push_back("WOLVES ARE CIRCLING YOU"); cols.push_back(0xffa080); }
            lines.push_back(std::string(pages > 1 ? "9  MORE SPELLS    " : "") + (village.enchantKnown() ? "0  ENCHANT    " : "") + "M  CLOSE"); cols.push_back(0xd8d8d8);
          } else if (talkNpc < 0 && charmOpen) {  // your charms: what each does, and how many
            const std::vector<int> cl = charmList();
            const int pages = int((cl.size() + 7) / 8), pg = std::min(charmPg, std::max(pages - 1, 0));
            lines.push_back(pages > 1 ? "CHARMS - PRESS A NUMBER    PAGE " + std::to_string(pg + 1) + " OF " + std::to_string(pages) : std::string("CHARMS - PRESS A NUMBER"));
            cols.push_back(0xd0a0ff);
            for (int q = pg * 8; q < std::min(int(cl.size()), pg * 8 + 8); ++q) {
              const int k = cl[size_t(q)], n = village.have(potionItem(k));
              lines.push_back(std::to_string(q - pg * 8 + 1) + "  " + std::to_string(n) + " " + kErrandItems[potionItem(k)][0] + "  - " + kCharmWhat[k]);
              for (char &ch : lines.back()) ch = char(std::toupper((unsigned char)ch));
              const bool gift = k == kPotFriend || k == kPotTruth || k == kPotMend || k == kPotLove;
              cols.push_back(n > 0 && !gift ? 0xe0c8ff : 0x8a8a8a);
            }
            if (pages > 1) { lines.push_back("9  MORE CHARMS"); cols.push_back(0xd8d8d8); }
            if (village.glowing(day, hour)) { lines.push_back("YOU ARE GLOWING"); cols.push_back(0xa0e0ff); }
            if (village.anglerOn(day)) { lines.push_back("THE ANGLER'S CHARM IS ON YOUR LINE"); cols.push_back(0xa0e0ff); }
            if (village.wildDay == day) { lines.push_back("THE WILDWOOD DRAUGHT: ALL YOU PICK COMES IN TWOS"); cols.push_back(0xa0e0ff); }
            if (village.laughDay == day) { lines.push_back("THE LAUGHING CHARM: YOUR JOKES WILL LAND TODAY"); cols.push_back(0xa0e0ff); }
            if (village.fleetDay == day) { lines.push_back("THE FLEETFOOT TONIC: YOU RUN LIKE THE WIND TODAY"); cols.push_back(0xa0e0ff); }
            if (village.featherDay == day) { lines.push_back("FEATHERLEAF: YOU LEAP HIGH AND FLOAT DOWN TODAY"); cols.push_back(0xa0e0ff); }
            if (village.luckDay == day) { lines.push_back("THE FOUR-LEAF TONIC: EVERY GIFT IS JUST THE THING TODAY"); cols.push_back(0xa0e0ff); }
            lines.push_back("C  CLOSE"); cols.push_back(0xd8d8d8);
          } else if (talkNpc < 0 && cookOpen) {  // the recipes: the ones the bag can make in green
            const std::vector<int> cl = cookList();
            const int pages = int((cl.size() + 7) / 8), pg = std::min(cookPg, std::max(pages - 1, 0));
            lines.push_back(pages > 1 ? "COOK - PRESS A NUMBER    PAGE " + std::to_string(pg + 1) + " OF " + std::to_string(pages) : std::string("COOK - PRESS A NUMBER"));
            cols.push_back(0xffd040);
            for (int q = pg * 8; q < std::min(int(cl.size()), pg * 8 + 8); ++q) {
              const int r = cl[size_t(q)];
              lines.push_back(std::to_string(q - pg * 8 + 1) + "  " + kErrandItems[dishItem(r)][0] + "  - " + Village::recipeText(r));
              for (char &ch : lines.back()) ch = char(std::toupper((unsigned char)ch));
              cols.push_back(village.canCook(r) ? 0xc8ffe0 : 0x8a8a8a);
            }
            if (pages > 1) { lines.push_back("9  MORE RECIPES"); cols.push_back(0xd8d8d8); }
            lines.push_back("0  BREW CHARMS AND POTIONS"); cols.push_back(0xd0a0ff);
          } else if (talkNpc < 0 && shelfOpen) {  // the shelf: each thing you can make, on show or not
            lines.push_back("ON SHOW - PRESS A NUMBER"); cols.push_back(0xffd040);
            for (int r = 0; r < kCraftCount; ++r) {
              const bool on = village.onShow[r], have = village.bag[size_t(kItemCraft + r)] > 0;
              lines.push_back(std::to_string(r + 1) + "  " + kErrandItems[kItemCraft + r][0] + "  - " +
                              (on ? (r == 0 ? "ON YOUR DOOR" : "ON THE SHELF") : have ? "IN YOUR BAG" : "NONE YET"));
              for (char &ch : lines.back()) ch = char(std::toupper((unsigned char)ch));
              cols.push_back(on ? 0xffe0a0 : have ? 0xc8ffe0 : 0x8a8a8a);
            }
          } else if (talkNpc < 0 && craftOpen) {  // the workbench: what it makes, the ones the bag has the makings of in green
            lines.push_back(craftTinker ? "WORKBENCH: INVENTIONS - PRESS A NUMBER" : craftYard ? "WORKBENCH: FOR THE YARD - PRESS A NUMBER" : "WORKBENCH - PRESS A NUMBER"); cols.push_back(0xffd040);
            for (int k = kPieceInvent0; k < kPieceKinds && craftTinker; ++k) {  // the tinker's inventions (one each), the ones not yet taught as ???
              const bool known = village.inventKnown(k);
              lines.push_back(std::to_string(k - kPieceInvent0 + 1) + "  " + (known ? std::string(kPieceName[k]) + "  - " + Village::pieceText(k) + (village.pieceCount(k) ? "  (made)" : "")
                                                                             : pieceMagic(k) ? "???  - once you can enchant (after " + std::to_string(kEnchantAfter) + " brews)"
                                                                                             : std::string("???  - the tinker may teach you")));
              for (char &ch : lines.back()) ch = char(std::toupper((unsigned char)ch));
              cols.push_back(known && village.canMakePiece(k) && !village.pieceCount(k) ? 0xc8ffe0 : 0x8a8a8a);
            }
            for (int r = 0; r < kCraftCount && !craftYard && !craftTinker; ++r) {
              lines.push_back(std::to_string(r + 1) + "  " + kErrandItems[kItemCraft + r][0] + "  - " + Village::craftText(r));
              for (char &ch : lines.back()) ch = char(std::toupper((unsigned char)ch));
              cols.push_back(village.canCraft(r) ? 0xc8ffe0 : 0x8a8a8a);
            }
            for (int k = craftYard ? kPieceYard0 : 0; k < (craftYard ? kPieceYardEnd : kPieceYard0) && !craftTinker; ++k) {  // furniture (how many you have of the most there's room for)
              lines.push_back(std::to_string(craftYard ? k - kPieceYard0 + 1 : kCraftCount + k + 1) + "  " + kPieceName[k] + "  - " + Village::pieceText(k) +
                              "  - HAVE " + std::to_string(village.pieceCount(k)) + "/" + std::to_string(kPieceMax[k]));
              for (char &ch : lines.back()) ch = char(std::toupper((unsigned char)ch));
              cols.push_back(village.canMakePiece(k) && village.pieceCount(k) < kPieceMax[k] ? 0xc8ffe0 : 0x8a8a8a);
            }
            lines.push_back(craftTinker || (craftYard && !(village.tinkerTold & 1) && !village.enchantKnown()) ? "0  BACK TO THINGS FOR THE HOUSE" : craftYard ? "0  INVENTIONS" : "0  THINGS FOR THE YARD"); cols.push_back(0xd8d8d8);
            lines.push_back("H  DESIGN YOUR HOME"); cols.push_back(0xd8d8d8);
            if (village.wornMask()) {  // worn-out tools (the challenge option): mend them here
              std::string l = "M  MEND YOUR " + village.wornWords() + (village.creative ? std::string(" (FREE)") : " (" + std::to_string(kMendWood * __builtin_popcount(unsigned(village.wornMask()))) + " FIREWOOD)");
              for (char &ch : l) ch = char(std::toupper((unsigned char)ch));
              lines.push_back(l); cols.push_back(0xffc080);
            }
          } else if (talkNpc < 0 && chestOpen) {  // the chest: what's in it, and the keys
            lines.push_back("CHEST - 1-9 PUT IN, SHIFT+1-9 TAKE OUT"); cols.push_back(0xffd040);
            int nk = 0;
            for (int k = 0; k < kItemKinds; ++k) {
              const int it = village.chestSlot(k);
              if (it < 0) break;
              std::string l = (k < 9 ? std::to_string(k + 1) + "  " : "   ") + std::to_string(village.chest[size_t(it)]) + " " + kErrandItems[it][1];
              for (char &ch : l) ch = char(std::toupper((unsigned char)ch));
              lines.push_back(l); cols.push_back(k < 9 ? 0xc8ffe0 : 0x8a8a8a); ++nk;
            }
            if (!nk) { lines.push_back("EMPTY"); cols.push_back(0x8a8a8a); }
          } else if (talkNpc < 0 && nearNpc < 0 && nearBed >= 0) {  // the garden: what E does here
            const GardenBed &g = village.garden[size_t(nearBed)];
            const char *crop = kGrownPlural[(g.crop >= 0 ? g.crop : std::max(gardenCrop(day), kItemCarrots)) - kItemCarrots];
            std::string l = g.ripe() ? std::string("E  HARVEST THE ") + crop
                          : g.crop >= 0 ? (g.watered == day || rain > 0.5f ? std::string("THE ") + crop + " ARE WATERED FOR TODAY" : std::string("E  WATER THE ") + crop)
                          : gardenCrop(day) >= 0 ? std::string("E  PLANT ") + crop : std::string("NOTHING GROWS IN WINTER");
            for (char &ch : l) ch = char(std::toupper((unsigned char)ch));
            lines.push_back(l); col = 0xc8ffe0;
          } else if (talkNpc < 0 && nearNpc < 0 && nearPump) {  // the village pump
            int need = 0;
            for (const GardenBed &g : village.garden) need += g.crop >= 0 && !g.ripe() && g.watered != day;
            if (village.pumpWaterDay == day) { lines.push_back("THE PUMP - YOUR GARDEN'S WATERED TODAY"); col = 0x8a8a8a; }
            else if (need > 0) { lines.push_back("E  FILL BUCKETS - WATER YOUR GARDEN"); col = 0xc8ffe0; }
            else { lines.push_back("E  DRINK FROM THE PUMP"); col = 0xc8ffe0; }
          } else if (talkNpc < 0 && nearNpc < 0 && nearForge) {  // the forge
            const int k = village.nextIron();
            if (k < 0) { lines.push_back(village.iron ? std::string("THE FORGE - ALL YOUR TOOLS ARE IRON") : std::string("THE FORGE - NO OLD TOOL TO MAKE NEW")); col = 0x8a8a8a; }
            else {
              const bool can = village.have(kItemOre) >= kIronCost[k][0] && village.have(kItemFirewood) >= kIronCost[k][1];
              lines.push_back((can ? "E  FORGE AN " : "AN ") + upperS(kIronName[k]) + (can ? " - " : " WANTS ") + upperS(Village::ironCostText(k)));
              col = can ? 0xc8ffe0 : 0x8a8a8a;
            }
          } else if (talkNpc < 0 && nearNpc < 0 && nearShopGive) {  // the workshop: the lamps or the forge want things brought
            const int what = village.lampsAsked() ? 0 : village.forgeAsked() ? 1 : 2;
            static const char *kWhat[3] = {"THE LAMP POSTS", "THE FORGE", "THE PUMP"};
            const bool ready = what == 0 ? village.lampsReady() : what == 1 ? village.forgeReady() : village.pumpReady();
            const std::string wants = what == 0 ? village.lampsWants() : what == 1 ? village.forgeWants() : village.pumpWants();
            if (ready) lines.push_back(std::string(kWhat[what]) + " WILL STAND BY MORNING");
            else lines.push_back(std::string("E  ") + kWhat[what] + (what == 0 ? " WANT " : " WANTS ") + upperS(wants));
            col = 0xc8ffe0;
          } else if (talkNpc < 0 && nearNpc < 0 && nearMillDoor) {  // the finished mill's door
            lines.push_back(village.flourDay == day ? std::string("THE MILL - YOU'VE HAD TODAY'S FLOUR") : std::string("E  TAKE TODAY'S FLOUR FROM THE MILL"));
            col = village.flourDay == day ? 0x8a8a8a : 0xc8ffe0;
          } else if (talkNpc < 0 && nearNpc < 0 && nearPlot) {  // the plot's board
            lines.push_back(village.plotStage < 0 ? std::string("E  A PLOT FOR A NEW HOUSE - DESIGN IT")
                            : village.plotReady() ? "THE NEW HOUSE - " + upperS(kPlotStageName[village.plotStage]) + " WILL BE UP BY MORNING"
                                                  : "E  THE NEW HOUSE - " + upperS(kPlotStageName[village.plotStage]) + (village.plotStage == 2 ? " WANTS " : " WANT ") + upperS(village.plotWants()));
            col = 0xc8ffe0;
          } else if (talkNpc < 0 && nearNpc < 0 && nearMill) {  // the mill's site
            lines.push_back(village.millReady() ? "THE MILL - " + upperS(kMill[village.millStage].name) + " WILL STAND BY MORNING"
                                                : "E  THE MILL - " + upperS(kMill[village.millStage].name) + " WANTS " + upperS(village.millWants()));
            col = 0xc8ffe0;
          } else if (talkNpc < 0 && nearNpc < 0 && nearSite) {  // the bridge's building site
            lines.push_back(village.projReady() ? "E  LEND A HAND WITH " + upperS(kProj[village.projStage].name)
                                                : "E  THE BRIDGE SITE - WANTS " + upperS(village.projWants()));
            col = 0xc8ffe0;
          } else if (talkNpc < 0 && nearNpc < 0 && nearWood >= 0 && chopSpot < 0) {  // deadwood (or an outcrop) in reach
            const int wk = forage.spots[size_t(nearWood)].kind;
            if (isMined(wk)) {
              lines.push_back(!village.pick ? (wk == kItemOre ? "IRON ORE IN THE ROCK - YOU'D NEED A PICK" : "GOOD STONE - YOU'D NEED A PICK")
                              : village.bag[size_t(wk)] >= village.bagMax() ? std::string("NO ROOM FOR MORE ") + upperS(kErrandItems[wk][1])
                              : wk == kItemOre ? "E  DIG OUT THE IRON ORE" : "E  BREAK OFF SOME STONE");
              col = village.pick ? 0xc8ffe0 : 0x8a8a8a;
            } else {
              lines.push_back(!village.axe ? "DEADWOOD - YOU'D NEED AN AXE TO SPLIT IT" : village.bag[size_t(kItemFirewood)] >= village.bagMax() ? "NO ROOM FOR MORE FIREWOOD" : "E  SPLIT THE DEADWOOD");
              col = village.axe ? 0xc8ffe0 : 0x8a8a8a;
            }
          } else if (talkNpc < 0 && nearNpc < 0 && (fishCan || fishState != kFishOff)) {  // fishing: what E does now
            lines.push_back(fishState == kFishBite ? "A BITE!  E  PULL" : fishState != kFishOff ? "WAITING FOR A BITE...  E  REEL IN"
                            : village.bag[size_t(kItemFish)] >= village.bagMax() ? "NO ROOM IN THE BAG FOR MORE FISH" : fishSpotIce ? "E  FISH THROUGH THE ICE" : "E  FISH");
            col = fishState == kFishBite ? 0xffd040 : 0xc8ffe0;
          } else if (talkNpc < 0 && nearNpc < 0 && nearPet < 0) {
            lines.push_back(nearFurn == kFurnBed ? "E  SLEEP" : nearFurn == kFurnChest ? "E  OPEN THE CHEST" : nearFurn == kFurnStove ? "E  COOK AT THE STOVE"
                            : nearFurn == kFurnBench ? "E  WORK AT THE BENCH" : nearFurn == kFurnShelf ? "E  YOUR SHELF"
                            : nearFurn == kFurnWardrobe ? "E  YOUR WARDROBE" : "E  COOK AT THE FIRE");
            col = 0xc8ffe0;
          } else if (talkNpc >= 0) {
            const int maxW = std::max(160 * u, std::min(330 * u, int(W * 0.6f)));
            const int mk = size_t(talkNpc) < moods.size() ? moods[size_t(talkNpc)] : kMoodContent;  // (and how they seem)
            auto wrapIn = [&](const std::string &text, size_t) { for (const std::string &l : wrapPx(text, maxW, u)) lines.push_back(l); };
            size_t nameAt = 0;  // (the name's line: your typed words can come first)
            if (talkInfo.sp.typed && talkInfo.name == crowd->name(talkNpc) && !typing) {  // what you said, above their answer
              wrapIn("You: " + talkInfo.sp.said, 0);
              cols.resize(lines.size(), 0x9ab8ff);
              nameAt = lines.size();
            }
            talkHead = nameAt;
            talkTag = village.upset(talkNpc) ? std::string("UPSET WITH YOU") : mk != kMoodContent ? std::string(kMoodName[mk]) : std::string();
            lines.push_back(std::string(crowd->name(talkNpc)));
            if (nameAt > 0) cols.push_back(0xffd040);
            wrapIn(talkText, 0);
            if (typing) {  // your own words, as you type them
              lines.push_back(""); cols.resize(lines.size(), 0xffffff);
              cols[nameAt] = 0xffd040;
              const std::string t = typeBuf + (frameCounter / 20u % 2u ? "_" : " ");
              wrapIn("Say: " + t, 0);
              cols.resize(lines.size(), 0xffffff);
              lines.push_back("ENTER  Say it    ESC  Back"); cols.push_back(0xffd040);
            } else if (!talkReq && proposing) {  // their suggestion: yes or no (their life: what you can say)
              lines.push_back(""); cols.resize(lines.size(), 0xffffff);
              cols[nameAt] = 0xffd040;
              if (isLifeAsk(proposeAct)) {
                const std::vector<std::string> o = village.lifeAskOpts(proposeAct, villageCtx(), proposeWho);
                for (size_t q = 0; q < o.size(); ++q) { lines.push_back(std::to_string(q + 1) + "  " + o[q]); cols.push_back(0xc8ffe0); }
              } else {
                lines.push_back("1  YES!"); cols.push_back(0xc8ffe0);
                lines.push_back("2  NO, THANKS"); cols.push_back(0xc8ffe0);
              }
            } else if (!talkReq && dateMenu) {  // where to go: 1-4 (grey: not now, and why)
              lines.push_back(""); cols.resize(lines.size(), 0xffffff);
              cols[nameAt] = 0xffd040;
              const VillageCtx sc = villageCtx();
              lines.push_back(village.dateRomantic(sc, talkNpc) ? "A DATE - WHERE TO?  E: BACK" : "AN OUTING - WHERE TO?  E: BACK"); cols.push_back(0xffd040);
              for (int k = 0; k < kDatePlaces; ++k) {
                const int why = village.dateCan(sc, talkNpc, k);
                lines.push_back(std::to_string(k + 1) + "  " + kDateName[k] + (why ? std::string(" - ") + Village::dateWhyNot(why) : std::string()));
                cols.push_back(why ? 0x8a8a8a : 0xc8ffe0);
              }
            } else if (!talkReq && dateWho == talkNpc && dateStage == 2) {  // a moment: what you do
              lines.push_back(""); cols.resize(lines.size(), 0xffffff);
              cols[nameAt] = 0xffd040;
              lines.push_back(std::string(kDateName[datePlace]) + "  " + std::to_string(dateK + 1) + "/3  E: LEAVE"); cols.push_back(0xffd040);
              for (int k = 0; k < 3; ++k) { lines.push_back(std::to_string(k + 1) + "  " + caps(kDateMoments[datePlace][dateK].opt[k])); cols.push_back(0xc8ffe0); }
            } else if (!talkReq && countAct >= 0) {  // a clone: how many
              lines.push_back(""); cols.resize(lines.size(), 0xffffff);
              cols[nameAt] = 0xffd040;
              const int who = countPick >= 0 && size_t(countPick) < village.samples.size() ? village.samples[size_t(countPick)].who : -1;
              lines.push_back("HOW MANY CLONES OF " + caps(who >= 0 && who < crowd->count() ? crowd->name(who) : "THEM") + "?  E: BACK"); cols.push_back(0xffd040);
              static const char *kHow[kCloneMax] = {"ONE", "TWO (TWINS)", "THREE", "FOUR"};
              for (int k = 0; k < kCloneMax; ++k) {
                const int n = k + 1;
                char cost[120];
                if (countAct == kSocCloneAdult) snprintf(cost, sizeof cost, "%d IRON ORE, %d %s, ALL YOUR POWER", 3 * n, n, n > 1 ? "PEARLS" : "PEARL");
                else if (countAct == kSocCloneCarry) snprintf(cost, sizeof cost, "%d HERBS, CARRIED TOGETHER", 2 * n);
                else snprintf(cost, sizeof cost, "%d IRON ORE, %d HERBS", 2 * n, 2 * n);
                lines.push_back(std::to_string(n) + "  " + kHow[k] + " - " + (village.creative ? std::string("FREE (CREATIVE)") : std::string(cost)));
                cols.push_back(0xc8ffe0);
              }
            } else if (!talkReq && labMenu) {  // the lab's baby care: the choices
              lines.push_back(""); cols.resize(lines.size(), 0xffffff);
              cols[nameAt] = 0xffd040;
              const VillageCtx sc = villageCtx();
              const std::vector<int> opts = village.labCareOpts(sc);
              const bool start = village.labCareOf(sc) < 0, shaping = !start && village.labPage == 1 && opts.size() == 4;
              lines.push_back(start ? "THE LAB'S HELP HAVING A BABY - PRESS TO CHOOSE  E: BACK" : shaping ? "SHAPING THE BABY - PRESS TO CHANGE  E: BACK" : "THE LAB'S BABY CARE - PRESS TO CHANGE  E: DONE"); cols.push_back(0xffd040);
              for (size_t k = 0; k < opts.size(); ++k) { lines.push_back(std::to_string(k + 1) + "  " + village.labCareRow(sc, opts[k])); cols.push_back(0xc8ffe0); }
            } else if (!talkReq && topicAct >= 0) {  // a compliment or a tease: on what
              lines.push_back(""); cols.resize(lines.size(), 0xffffff);
              cols[nameAt] = 0xffd040;
              lines.push_back(std::string(socClone(topicAct) ? (topicAct == kSocCloneAdult ? "WHOSE HAIR? (GROWN OVERNIGHT: 3 IRON ORE, A PEARL, ALL YOUR POWER)" : topicAct == kSocCloneCarry ? "WHOSE HAIR? (CARRIED, BORN IN 6 DAYS: 2 HERBS)" : "WHOSE HAIR? (A BABY IN 3 DAYS: 2 IRON ORE, 2 HERBS)") : topicAct == kSocSpeech ? "SAY WHAT TO EVERYONE?" : topicAct == kSocTeach ? "TEACH THEM WHAT?" : topicAct == kSocTease ? "TEASE THEM ABOUT WHAT?" : "COMPLIMENT WHAT?") + "  E: BACK"); cols.push_back(0xffd040);
              const bool known = village.mem.size() > size_t(talkNpc) && (village.mem[size_t(talkNpc)].tasteKnown & 256);
              const int pr = village.prideOf(villageCtx(), talkNpc);
              for (int k = 0; k < (socClone(topicAct) ? std::min(8, int(village.samples.size())) : kTopics); ++k) {
                if (socClone(topicAct)) {
                  const Sample &sm = village.samples[size_t(k)];
                  lines.push_back(std::to_string(k + 1) + "  " + caps(sm.who >= 0 && sm.who < crowd->count() ? crowd->name(sm.who) : "?") + (sm.secret ? " - TAKEN WITHOUT ASKING" : ""));
                }
                else if (topicAct == kSocSpeech) lines.push_back(std::to_string(k + 1) + "  " + kSpeechName[k]);
                else if (topicAct == kSocTeach) {
                  const int ck = village.yourChildK(talkNpc);
                  const int lv = ck >= 0 ? village.children[size_t(ck)].skill[k] : 0;
                  lines.push_back(std::to_string(k + 1) + "  " + kKidSkillName[k] + (lv ? "  (" + std::to_string(lv) + "/10)" : "") + (k == kKidMagic && !village.magicAwake() ? " - YOU KNOW NONE" : ""));
                }
                else lines.push_back(std::to_string(k + 1) + "  " + kTopicName[k] + (known && k == pr ? " - THEIR PRIDE AND JOY" : ""));
                cols.push_back(0xc8ffe0);
              }
            } else if (!talkReq && socialMode) {  // what to do together, 1-8 on this page, 9 the other page (grey: not now)
              lines.push_back(""); cols.resize(lines.size(), 0xffffff);
              cols[nameAt] = 0xffd040;
              lines.push_back("DO WHAT?  E: BACK"); cols.push_back(0xffd040);
              const VillageCtx sc = villageCtx();
              const std::vector<int> sh = shownActs(talkNpc, socialPage);
              for (size_t q = 0; q < sh.size(); ++q) {
                const int k = sh[q];
                lines.push_back(std::to_string(q + 1) + "  " + village.socName(sc, talkNpc, k));
                cols.push_back(village.socialCan(sc, talkNpc, k) ? 0x8a8a8a : 0xc8ffe0);
              }
              lines.push_back(socialPage >= socLast(talkNpc) ? "9  BACK..." : "9  MORE..."); cols.push_back(0xc8ffe0);
            } else if (!talkReq && askMode) {  // what to ask them about, 1-5
              lines.push_back(""); cols.resize(lines.size(), 0xffffff);
              cols[nameAt] = 0xffd040;
              lines.push_back("ASK ABOUT WHAT?  E: BACK"); cols.push_back(0xffd040);
              for (int k = 0; k < kAskKinds; ++k) { lines.push_back(std::to_string(k + 1) + "  " + kAskName[k]); cols.push_back(0xc8ffe0); }
              lines.push_back(std::to_string(kAskKinds + 1) + "  SAY SOMETHING..."); cols.push_back(llm && llm->ready() ? 0xc8ffe0 : 0x8a8a8a);
            } else if (!talkReq && (giftMode || swapK >= 0)) {  // what to give (or swap): the bag, 1-9
              lines.push_back(""); cols.resize(lines.size(), 0xffffff);
              cols[nameAt] = 0xffd040;
              std::string head = "GIVE WHAT?  E: BACK";
              if (swapK >= 0) {
                const int good = stallGood(village.job(talkNpc), seasonOf(day), swapK);
                head = std::string("SWAP WHAT FOR ") + (good >= 0 ? kErrandItems[good][1] : "") + "?  E: BACK";
                for (char &ch : head) ch = char(std::toupper((unsigned char)ch));
              }
              lines.push_back(head); cols.push_back(0xffd040);
              if (village.bagSlot(bagPage * 9) < 0) bagPage = 0;
              for (int k = 0; k < 9; ++k) {
                const int it = village.bagSlot(bagPage * 9 + k);
                if (it < 0) break;
                std::string l = std::to_string(k + 1) + "  " + kErrandItems[it][0];
                if (village.bag[size_t(it)] > 1) l += " X" + std::to_string(village.bag[size_t(it)]);
                for (char &ch : l) ch = char(std::toupper((unsigned char)ch));
                lines.push_back(l); cols.push_back(0xc8ffe0);
              }
              if (village.bagSlot(9) >= 0) { lines.push_back("0  MORE..."); cols.push_back(0xc8ffe0); }  // (the bag's next page)
            } else if (partyPick && !talkReq && !talkBye) {  // your party: what kind?
              lines.push_back(""); cols.resize(lines.size(), 0xffffff);
              cols[nameAt] = 0xffd040;
              lines.push_back(village.partyEvening(villageCtx()) == day ? "WHAT KIND OF PARTY, TONIGHT AT SIX?" : "WHAT KIND OF PARTY, TOMORROW AT SIX?"); cols.push_back(0xffd040);
              static const char *kWhy[kPartyKinds] = {"THE FOOD MATTERS MOST, SO COOK SOMETHING", "MUSIC MATTERS MOST, SO PLAY OR WIND THE MUSIC BOX",
                                                      "YOUR GUESTS BRING PRESENTS", "FOR YOU AND YOUR PARTNER"};
              int n = 0;
              for (int k = 0; k < kPartyKinds; ++k)
                if (village.partyKindOk(villageCtx(), k)) { lines.push_back(std::to_string(++n) + "  " + village.partyKindLabel(k, village.partyEvening(villageCtx())) + ": " + kWhy[k]); cols.push_back(0xc8ffe0); }
              lines.push_back("E  NEVER MIND"); cols.push_back(0xc8ffe0);
            } else if (!talkReq && !talkBye) {  // the choices
              lines.push_back(""); cols.resize(lines.size(), 0xffffff);
              cols[nameAt] = 0xffd040;
              const bool canGive = village.bagSlot(0) >= 0;
              const char *ch[] = {"1  WHAT DID YOU NEED?", "2  ANY NEWS?", "3  WHAT DO YOU LIKE?", "4  GIVE A GIFT...", "5  GOODBYE"};
              for (int k = 0; k < 5; ++k) { lines.push_back(ch[k]); cols.push_back(k == 3 && !canGive ? 0x8a8a8a : 0xc8ffe0); }
              if (crowd->atStall(talkNpc)) {  // at the market: what they sell, and how many are left
                for (int k = 0; k < 2; ++k) {
                  const int good = stallGood(village.job(talkNpc), seasonOf(day), k);
                  if (good < 0) continue;
                  const int left = village.stallLeft(day, talkNpc, k);
                  std::string l = std::to_string(6 + k) + "  SWAP FOR " + kErrandItems[good][1] + (left > 0 ? " - " + std::to_string(left) + " LEFT" : std::string(" - ALL GONE"));
                  for (char &ch : l) ch = char(std::toupper((unsigned char)ch));
                  lines.push_back(l); cols.push_back(left > 0 && canGive ? 0xc8ffe0 : 0x8a8a8a);
                }
              } else if (crowd->atWork(talkNpc) && village.job(talkNpc) != kJobNone && lendWho != talkNpc) {  // at work: lend a hand
                const bool lent = size_t(talkNpc) < village.mem.size() && village.mem[size_t(talkNpc)].lentDay == day;
                lines.push_back("6  LEND A HAND"); cols.push_back(lent ? 0x8a8a8a : 0xc8ffe0);
              } else if (village.level(talkNpc) >= 3) {  // a close friend: a walk together
                lines.push_back(walkWho == talkNpc ? "6  YOU CAN HEAD HOME NOW" : "6  COME FOR A WALK?"); cols.push_back(0xc8ffe0);
              }
              if (village.upset(talkNpc) && !crowd->atStall(talkNpc)) { lines.push_back("7  SAY SORRY"); cols.push_back(0xffb080); }
              lines.push_back("8  DO SOMETHING...    9  ASK ABOUT..."); cols.push_back(0xc8ffe0);
              if (village.canInvite(villageCtx(), talkNpc)) {  // your party: tonight (or tomorrow, asked late)
                const bool asked = village.mem[size_t(talkNpc)].partyFor == village.partyEvening(villageCtx());
                const std::string pk = village.partyPlanned(villageCtx()) ? " - " + village.partyKindLabel(village.partyKind, village.partyDay) : std::string();
                lines.push_back(asked ? "0  YOUR PARTY - THEY'RE COMING" : (village.partyEvening(villageCtx()) == day ? "0  COME TO MY PARTY TONIGHT?" : "0  COME TO MY PARTY TOMORROW?") + pk);
                cols.push_back(asked ? 0x8a8a8a : 0xc8ffe0);
              }
            }
          } else if (talkNpc < 0 && nearNpc < 0 && nearPet >= 0) {  // a pet in front of you
            const Pet &p = pets.pets[nearPet];
            lines.push_back("E  " + p.title() + (p.yours() ? std::string(" - ") + p.moodWord() : std::string(""))); col = 0xc8ffe0;
          } else {
            std::string p = village.mem.size() > size_t(nearNpc) && village.mem[size_t(nearNpc)].talks ? std::string("E  TALK TO ") + crowd->name(nearNpc) : "E  TALK";
            if (p.size() > 7 && village.job(nearNpc) != kJobNone) p += std::string(" THE ") + kJobTitle[village.job(nearNpc)];
            else if (p.size() > 7 && nearNpc == village.tinker) p += " THE TINKER";
            if (p.size() > 7 && crowd->groupOf(nearNpc) > 0 && !crowd->group(crowd->groupOf(nearNpc)).name.empty())  // another village's
              p += " OF " + [](std::string s) { for (char &ch : s) ch = char(std::toupper((unsigned char)ch)); return s; }(crowd->group(crowd->groupOf(nearNpc)).name);
            if (village.sweet == nearNpc) p += village.sweetStage == kMarried ? "  - YOUR PARTNER" : village.sweetStage == kEngaged ? "  - YOUR FIANCE" : "  - YOUR SWEETHEART";
            else if (village.level(nearNpc) > 0) p += std::string("  - ") + kFriendLevel[village.level(nearNpc)];  // (no brackets in the font)
            lines.push_back(p);
            col = 0xc8ffe0;
          }
          // a line "K  what" (K a key: a digit, a letter, ESC, ENTER...) is drawn as a keycap and its words
          auto keyOf = [](const std::string &l, std::string &key, std::string &rest) {
            const size_t sp = l.find("  ");
            if (sp == std::string::npos || sp == 0 || sp > 9) return false;
            key = l.substr(0, sp);
            for (char ch : key) if (!(std::isupper((unsigned char)ch) || std::isdigit((unsigned char)ch) || ch == ' ')) return false;
            rest = l.substr(sp + 2);
            while (!rest.empty() && rest[0] == ' ') rest.erase(0, 1);
            return true;
          };
          // "A  this    B  that": pairs, each a keycap and its words (the first may be words alone: key "")
          auto split = [&](const std::string &l) {
            std::vector<std::pair<std::string, std::string>> v;
            size_t at = 0;
            while (at < l.size()) {
              size_t e = l.find("    ", at);
              const std::string part = l.substr(at, e == std::string::npos ? std::string::npos : e - at);
              std::string k, r;
              if (!keyOf(part, k, r)) {
                if (at != 0) return std::vector<std::pair<std::string, std::string>>{};
                k.clear(); r = part;
              }
              v.push_back({k, r});
              if (e == std::string::npos) break;
              at = e + 4;
            }
            return v;
          };
          // a line ending "  E: BACK" (a menu's heading): the words, and a keycap with "Back" at the right
          std::vector<char> back(lines.size(), 0);
          for (size_t k = 0; k < lines.size(); ++k) {
            const size_t at = lines[k].rfind("  E: BACK");
            if (at != std::string::npos && at + 9 == lines[k].size()) { back[k] = 1; lines[k] = lines[k].substr(0, at); }
            const size_t lv = lines[k].rfind("  E: LEAVE");  // (or "Leave": a date)
            if (lv != std::string::npos && lv + 10 == lines[k].size()) { back[k] = 2; lines[k] = lines[k].substr(0, lv); }
          }
          auto backW = [&](size_t k) { return UiList::hintWidth(u, "E", back[k] == 2 ? "Leave" : "Back"); };
          // the lines in capitals in sentence case (the keys stay as they are; not while typing a name)
          for (size_t k = 0; k < lines.size() && !naming; ++k) {
            if (talkNpc >= 0 && k == talkHead) continue;
            const auto pr = split(lines[k]);
            if (pr.empty()) { lines[k] = sent(lines[k]); continue; }
            std::string j;
            for (size_t q = 0; q < pr.size(); ++q) j += (q ? "    " : "") + (pr[q].first.empty() ? std::string() : pr[q].first + "  ") + sent(pr[q].second);
            lines[k] = j;
          }
          // their portrait, if taken (portrait.hpp): a disc at the box's top left, rising above it, the name beside it
          const int talkSlot = talkNpc >= 0 && studio ? studio->slotOf(talkNpc, portraitKey(talkNpc)) : -1;
          const int faceD = 24 * u, faceW = talkSlot >= 0 ? faceD + 4 * u : 0;
          auto lineW = [&](const std::string &l, size_t k) {
            if (talkNpc >= 0 && k == talkHead) return faceW + UiList::textWidth(l.c_str(), u + 1, 1) + (talkTag.empty() ? 0 : UiList::textWidth(talkTag.c_str(), u, 1) + 8 * u);
            const auto pr = split(l);
            if (pr.empty()) return UiList::textWidth(l.c_str(), u);
            int w = 0;
            for (size_t q = 0; q < pr.size(); ++q)
              w += (pr[q].first.empty() ? UiList::textWidth(pr[q].second.c_str(), u) : UiList::hintWidth(u, pr[q].first.c_str(), pr[q].second.c_str())) + (q + 1 < pr.size() ? 6 * u : 0);
            return w;
          };
          int tw = 0;
          for (size_t k = 0; k < lines.size(); ++k) tw = std::max(tw, lineW(lines[k], k) + (back[k] ? backW(k) + 8 * u : 0));
          const bool petBox = talkNpc < 0 && (petOpen >= 0 || naming);  // (up on the left: the pet's on the ground near you, low on the screen)
          const int lh = 11 * u, headH = talkNpc >= 0 ? 4 * u : 0, bh = int(lines.size()) * lh + 5 * u + headH,
                    bx = petBox ? std::max(4 * u, W / 4 - tw / 2 - 6 * u) : W / 2 - tw / 2 - 6 * u,
                    by = std::max(petBox ? std::min(112 * u, bottomTop - 2 * u - bh)  // (below the top lines and messages)
                                         : std::min(int(H * 0.72f), bottomTop - 2 * u - bh),  // above the controls and bag
                                  2 * u);  // (a tall box on a small screen: never off the top, over the controls instead; the portrait shrinks to fit)
          L.panel(bx, by, tw + 12 * u, bh, 215);
          boxes.push_back({bx, by, bx + tw + 12 * u, by + bh});
          int y = by + 3 * u;
          for (size_t k = 0; k < lines.size(); ++k) {
            const uint32_t c = k < cols.size() ? cols[k] : talkNpc >= 0 && k == talkHead ? 0xffd040 : col;
            std::string key, rest;
            if (talkNpc >= 0 && k == talkHead) {  // their name, larger, with how they seem in a tag beside it; a rule under it
              if (talkSlot >= 0) {  // (in a ring: their favorite color once you know it)
                studio->touch(talkSlot);
                const bool known = size_t(talkNpc) < village.mem.size() && (village.mem[size_t(talkNpc)].tasteKnown & 16);
                const Dye &dy = kDyes[village.favDye(villageCtx(), talkNpc)];
                const uint32_t rc = known ? packRGB(V3{dy.rgb[0], dy.rgb[1], dy.rgb[2]}) : 0x8a96b0;
                const int fd = std::clamp(y + 8 * u, 11 * u, faceD);  // (smaller, near the top of the screen: it stays on it)
                const int fx = bx + 5 * u + (faceD - fd) / 2, fy = y + 9 * u - fd;
                L.shadow(fx, fy, fd, fd, fd / 2, 3 * u, 120);
                L.round(fx, fy, fd, fd, fd / 2, rc, rc, 255);
                const int b = std::max(1, u);
                L.image(fx + b, fy + b, fd - 2 * b, fd - 2 * b, (fd - 2 * b) / 2, talkSlot);
                boxes.push_back({fx, fy, fx + fd, fy + fd});  // (messages keep clear of it)
              }
              const int hx = bx + 6 * u + faceW;
              const int nw = L.bold(hx, y - u / 2, u + 1, lines[k].c_str(), uicol::kGold);
              if (!talkTag.empty()) {
                const int gw = UiList::textWidth(talkTag.c_str(), u, 1);
                const uint32_t tc = village.upset(talkNpc) ? uicol::kBad : uicol::kBlue;
                L.pill(hx + nw + 4 * u, y, gw + 4 * u, 9 * u, tc, 60);
                L.bold(hx + nw + 6 * u, y + u, u, talkTag.c_str(), tc);
              }
              y += lh + u;
              L.rule(bx + 6 * u, y - 2 * u, tw);
              y += headH - u;
              continue;
            }
            const auto pr = split(lines[k]);
            if (!pr.empty()) {
              int x = bx + 6 * u;
              for (const auto &p2 : pr) x += (p2.first.empty() ? L.text(x, y, u, p2.second.c_str(), c) : L.hint(x, y + u / 2, p2.first.c_str(), p2.second.c_str(), c)) + 6 * u;
            } else if (!lines[k].empty()) L.text(bx + 6 * u, y, u, lines[k].c_str(), c);
            if (back[k]) L.hint(bx + 6 * u + tw - backW(k), y + u / 2, "E", back[k] == 2 ? "Leave" : "Back", uicol::kMuted);
            y += lh;
          }
        }
        if ((lendWho >= 0 || chopSpot >= 0) && crowd && !bookOpen) {  // lending a hand, splitting deadwood: how far along, above the talk box
          std::string h = chopSpot == kSiteSpot ? std::string("WORKING ON THE BRIDGE    W  STOP")
                        : chopSpot >= 0 ? std::string(!isMined(forage.spots[size_t(chopSpot)].kind) ? "SPLITTING DEADWOOD" : forage.spots[size_t(chopSpot)].kind == kItemOre ? "DIGGING OUT IRON ORE" : "BREAKING STONE") + "    W  STOP" : std::string("HELPING ") + crowd->name(lendWho) + "    W  STOP";
          for (char &ch : h) ch = char(std::toupper((unsigned char)ch));
          const int tw = std::max(UiList::textWidth(h.c_str(), u, 1), 90 * u), bw = tw + 12 * u, bh = 21 * u;
          const int bx = W / 2 - bw / 2, by = std::max(4 * u, int(H * 0.72f) - 60 * u - bh);
          L.panel(bx, by, bw, bh, 210);
          L.bold(bx + 6 * u, by + 3 * u, u, h.c_str(), uicol::kGold);
          const float fr = std::fmin(chopSpot >= 0 ? chopT / kChopTime : lendT / kLendTime, 1.f);
          L.round(bx + 6 * u, by + 13 * u, tw, 4 * u, 2 * u, 0x2a303c, 0x343c4a);
          L.round(bx + 6 * u, by + 13 * u, std::max(4 * u, int(float(tw) * fr)), 4 * u, 2 * u, 0xa8f088, 0x6cc050);
        }
        if (nightT >= 1.5f) {  // the night together: black, a line, then the morning
          const float a = nightT < 3.f ? (nightT - 1.5f) / 1.5f : nightT < 5.f ? 1.f : std::max(0.f, 1.f - (nightT - 5.f) / 1.5f);
          L.rect(0, 0, W, H, 0x000000, int(255.f * a));
          if (nightT > 2.2f && nightT < 5.f) { const char *t = "..."; L.bold(W / 2 - UiList::textWidth(t, u, 1) / 2, H / 2 - 5 * u, u, t, 0xc8c0d8); }
        }
        if (toastT > 0.f && !toast.empty()) {
          std::string ts = sent(toast), ts2;
          if (UiList::textWidth(ts.c_str(), u, 1) > W * 4 / 5 || ts.size() > size_t(UiText::kMaxChars - 4)) {  // too wide or long: two lines, split at the space nearest the middle
            size_t best = std::string::npos;
            for (size_t k = 0; k < ts.size(); ++k)
              if (ts[k] == ' ' && (best == std::string::npos || std::abs(int(k) - int(ts.size() / 2)) < std::abs(int(best) - int(ts.size() / 2)))) best = k;
            if (best != std::string::npos) { ts2 = ts.substr(best + 1); ts.resize(best); }
          }
          const int tw2 = std::max(UiList::textWidth(ts.c_str(), u, 1), ts2.empty() ? 0 : UiList::textWidth(ts2.c_str(), u, 1)), cx = toastX,
                    th = (ts2.empty() ? 14 : 24) * u;
          // under the compass if that's clear of open boxes, else just above or below the first box it would cover
          auto clear = [&](int y) {
            if (y < 0 || y + th > H) return false;
            for (const auto &b : boxes) if (cx + tw2 / 2 + 6 * u > b[0] && cx - tw2 / 2 - 6 * u < b[2] && y + th > b[1] && y < b[3]) return false;
            return true;
          };
          int ly = toastY;
          if (!clear(ly))
            for (const auto &b : boxes) {
              if (clear(b[1] - th)) { ly = b[1] - th; break; }
              if (clear(b[3])) { ly = b[3]; break; }
            }
          L.panel(cx - tw2 / 2 - 6 * u, ly + u, tw2 + 12 * u, th - 2 * u, 225, 0x2c3a52, 0x1a2234);
          L.rect(cx - tw2 / 2 - 6 * u + 2 * u, ly + u + 2 * u, std::max(2, u), th - 6 * u, uicol::kGold);  // (an accent at its left)
          L.bold(cx - tw2 / 2, ly + 3 * u, u, ts.c_str(), 0xffffff);
          if (!ts2.empty()) L.bold(cx - tw2 / 2, ly + 13 * u, u, ts2.c_str(), 0xffffff);
        }
        if (designOpen) {  // the home designer: its rows on the left, what building it costs below them
          using namespace uicol;
          // (rows closer in a small window; still too many: a window of them that follows the one chosen)
          std::vector<int> rows;  // (the plot's: a cottage's rows only)
          for (int r = 0; r < kDesignRows; ++r) if (designRowOk(r)) rows.push_back(r);
          const int nRows = int(rows.size()), selK = int(std::find(rows.begin(), rows.end(), designSel) - rows.begin());
          const int rh = std::clamp((H - 77 * u) / nRows, 8 * u, 12 * u), nVis = std::min(nRows, std::max(4, (H - 77 * u) / rh));
          const int first = std::clamp(selK - nVis / 2, 0, nRows - nVis);
          const int costW = UiList::textWidth("Costs 9 firewood, 9 stone (you have 99, 99)", u);
          const int pw = std::max(168 * u, costW + 22 * u), ph = 50 * u + nVis * rh, x = 10 * u, y0 = std::max(4 * u, (H - ph - 19 * u) / 2);
          L.shadow(x, y0 + 2 * u, pw, ph, 4 * u, 10 * u, 140);
          L.panel(x, y0, pw, ph, 235);
          L.bold(x + 8 * u, y0 + 7 * u, u, designPlot ? "Design the new house" : "Design your home", kGold);
          int y = y0 + 22 * u;
          if (first > 0) L.text(x + pw - 22 * u, y0 + 7 * u, u, "^", kMuted);  // (more above, more below)
          if (first + nVis < nRows) L.text(x + pw - 14 * u, y0 + 7 * u, u, "v", kMuted);
          for (int rk = first; rk < first + nVis; ++rk, y += rh) {
            const int r = rows[size_t(rk)];
            if (nVis == nRows && ui.hover(x + 4 * u, y, pw - 8 * u, rh)) designSel = r;  // (a scrolling list: keys only)
            const bool sel = r == designSel;
            if (sel) { L.round(x + 4 * u, y, pw - 8 * u, rh, 2 * u, 0x34567a, 0x24405e, 235, std::max(1, u / 2), 0x7aa8d8, 200); L.rect(x + 6 * u, y + 3 * u, std::max(2, u), rh - 6 * u, kGold); }
            const bool changed = houseDesignValue(designEdit, r) != houseDesignValue(designOrig, r);
            L.text(x + 11 * u, y + (rh - 7 * u) / 2, u, houseDesignLabel(r), sel ? 0xffffff : kText);
            const std::string v = sel ? "< " + houseDesignValue(designEdit, r) + " >" : houseDesignValue(designEdit, r);
            L.text(x + pw - 9 * u - UiList::textWidth(v.c_str(), u), y + (rh - 7 * u) / 2, u, v.c_str(), changed ? 0xffe0a0 : sel ? 0xc8d4e4 : kMuted);
          }
          y += 6 * u;
          char t[128];
          snprintf(t, sizeof t, "Floor %.0f square meters", designEdit.w * designEdit.d * (designEdit.upper ? 2.f : 1.f) + (designEdit.wing ? designEdit.wingW * designEdit.wingD : 0.f));
          L.text(x + 10 * u, y, u, t, kMuted); y += 11 * u;
          const Recipe c = designCost(designOrig, designEdit);
          if (designPlot) {  // (paid as it goes up: what it'll take in all)
            const float a = designEdit.w * designEdit.d;
            snprintf(t, sizeof t, "Takes %d stone, %d firewood in all", plotTotal(a, kItemStone), plotTotal(a, kItemFirewood));
            L.text(x + 10 * u, y, u, t, 0xc8d4e4);
          } else {
          if (designEdit == designOrig) snprintf(t, sizeof t, "As it stands");
          else if (!c.n[0] && !c.n[1]) snprintf(t, sizeof t, "Colors only: free");
          else snprintf(t, sizeof t, "Costs %d firewood, %d stone (you have %d, %d)", c.n[0], c.n[1], village.have(kItemFirewood), village.have(kItemStone));
          L.text(x + 10 * u, y, u, t, designEdit == designOrig ? kMuted : village.canMake(c) ? 0x8fd18f : 0xe0a070);
          }
          const int fy = y0 + ph + 8 * u;
          int fx = x, fw = 0;
          const std::pair<const char *, const char *> hs[5] = {{"W S", "Choose"}, {"A D", "Change"}, {"Q E", "Turn"}, {"ENTER", designPlot ? "Stake out" : "Build"}, {"ESC", "Cancel"}};
          for (auto &h : hs) fw += UiList::hintWidth(u, h.first, h.second) + 6 * u;
          L.panel(fx, fy - 3 * u, fw + 2 * u, 14 * u, 200); fx += 4 * u;
          for (auto &h : hs) fx += L.hint(fx, fy, h.first, h.second, 0xc8d0dc) + 6 * u;
        }
        if (!thirdPerson && !designOpen) {  // crosshair
          int cx = W / 2, cy = H / 2;
          L.rect(cx - 9, cy - 1, 6, 2, 0xffffff); L.rect(cx + 3, cy - 1, 6, 2, 0xffffff);
          L.rect(cx - 1, cy - 9, 2, 6, 0xffffff); L.rect(cx - 1, cy + 3, 2, 6, 0xffffff);
        }
      }
      if (menu != kMenuNone) drawMenu(L, ui);
      lastUi.x0 = L.x0; lastUi.y0 = L.y0; lastUi.x1 = L.x1; lastUi.y1 = L.y1;
      renderEv[0] = uiRenderer.draw(dev[cur], W, H);
      if (profile) {  // the UI pass's GPU time (read 4 frames later: no wait)
        static sycl::event ring[4]; static bool full[4] = {}; static double usum = 0; static int un = 0, rects = 0, texts = 0, got = 0;
        const int r = un & 3;
        if (full[r]) { usum += (ring[r].get_profiling_info<info::event_profiling::command_end>() - ring[r].get_profiling_info<info::event_profiling::command_start>()) * 1e-6; ++got; }
        ring[r] = renderEv[0]; full[r] = true; rects += L.nRects; texts += L.nTexts;
        if (++un % 120 == 0 && got) { printf("  UI pass %.3f ms (%d rects, %d texts)\n", usum / got, rects / 120, texts / 120); usum = 0; rects = texts = got = 0; }
      }
    }
    if (showGraph) {  // last kGraphN frames' wall time; lines at 60 and 30 fps
      UiList &L = graphRenderer.begin(uiUnit);
      const int u = uiUnit, bw = u, gh = 40 * u, gw = kGraphN * bw;
      const float msMax = 50.f, pxPerMs = gh / msMax;
      float avg = 0, mx = 0;
      for (float m : frameMs) { avg += m; mx = std::max(mx, m); }
      avg /= kGraphN;
      char t[64];
      snprintf(t, sizeof t, "%.1f MS  %.0f FPS  MAX %.1f", avg, avg > 0 ? 1000.f / avg : 0.f, mx);
      const int boxW = std::max(gw, UiList::textWidth(t, u) + 4 * u), bx = W - 12 - boxW;
      const int gx = bx + boxW - gw, gy = 12 + 10 * u;  // bars right-aligned under the text
      L.panel(bx, 12, boxW, gh + 10 * u, 180);
      L.text(bx + 2 * u, 12 + 2 * u, u, t);
      for (int k = 0; k < kGraphN; ++k) {
        float m = frameMs[(frameMsAt + k) % kGraphN];  // oldest first
        int h = std::min(int(m * pxPerMs + 0.5f), gh);
        uint32_t c = m <= 16.7f ? 0x50e070 : m <= 33.4f ? 0xf0c040 : 0xff5040;
        L.rect(gx + k * bw, gy + gh - h, bw, h, c, 220);
      }
      for (float line : {16.7f, 33.3f}) L.rect(gx, gy + gh - int(line * pxPerMs), gw, 1, 0xffffff, 110);
      renderEv[0] = graphRenderer.draw(dev[cur], W, H);
    }
    mouse.pressed = false;
    if (!mouse.down) uiActive = -1;
    renderPrev[cur] = renderEv[0];
    hostOf[cur] = display->acquireFree();
    // Copy on a separate queue (PVC copy engine) so it overlaps the next frame's
    // rendering instead of serializing behind it on the compute queue.
    done[cur] = copyQ.memcpy(host[hostOf[cur]], dev[cur], sizeof(uint32_t) * W * H, renderEv[0]);
    ++accumFrames;

    // present the previous frame while this one renders
    int prev = cur ^ 1;
    if (!first) {
      done[prev].wait();
      if (profile) {
        static double kSum = 0, cSum = 0, wSum = 0, pSum = 0; static int n = 0;
        static auto wLast = std::chrono::steady_clock::now();
        auto ns = [](event &e) { return (e.get_profiling_info<info::event_profiling::command_end>() -
                                         e.get_profiling_info<info::event_profiling::command_start>()) * 1e-6; };
        kSum += (renderPrev[prev].get_profiling_info<info::event_profiling::command_end>() -
                 renderStart[prev].get_profiling_info<info::event_profiling::command_start>()) * 1e-6; cSum += ns(done[prev]);
        auto p0 = std::chrono::steady_clock::now();
        display->publish(hostOf[prev]);
        if (!vk) XSync(dpy, False);
        auto p1 = std::chrono::steady_clock::now();
        pSum += std::chrono::duration<double, std::milli>(p1 - p0).count();
        wSum += std::chrono::duration<double, std::milli>(p1 - wLast).count(); wLast = p1;
        if (++n == 120) {
          printf("per frame: render kernel %.2f ms | copy to host %.2f ms | present (CPU) %.2f ms | wall %.2f ms | GPU busy %.0f%%\n",
                 kSum / n, cSum / n, pSum / n, wSum / n, 100.0 * (kSum + cSum) / wSum);
          wf->printStageTimes(120);
          printf("  host per frame: game step + readback %.2f ms | NPC tick %.2f ms\n", hostWaitGame / n, hostWaitNpc / n);
          hostWaitGame = hostWaitNpc = 0.0;
          if (post && postOn && autoExpo) printf("  auto exposure: scene log-average %.3f, factor %.2f\n", post->lastLogAvg(), post->lastFactor());
#ifdef PVC_STEPSTATS
          {
            q.wait();
            unsigned long long *sb = stepBuf;
            const char *nm[3] = {"primary", "bounce", "shadow"};
            unsigned long long tot = 0; for (int k = 6; k < 24; ++k) tot += sb[k];
            printf("  steps by nearest material (%% of all; -1 = none):");
            for (int k = 6; k < 24; ++k) if (sb[k] * 200 > tot) printf(" %d:%.0f", k - 7, 100.0 * sb[k] / std::max(tot, 1ull));
            printf("\n  march steps per ray:");
            for (int k = 0; k < 3; ++k) printf(" %s %.1f (%.2f M rays/frame) |", nm[k], sb[2 * k + 1] ? double(sb[2 * k]) / sb[2 * k + 1] : 0.0, sb[2 * k + 1] / 120e6);
            printf("\n");
            std::fill(sb, sb + 24, 0ull);
          }
#endif
          if (vk) {
            printf("  vulkan CPU per frame: wait-buffer %.2f | acquire %.2f | record+submit %.2f | queuePresent %.2f ms\n",
                   vk->tWait / n, vk->tAcquire / n, vk->tSubmit / n, vk->tPresent / n);
            vk->tWait = vk->tAcquire = vk->tSubmit = vk->tPresent = 0;
          }
          fflush(stdout);
          kSum = cSum = wSum = pSum = 0; n = 0;
        }
      } else {
        display->publish(hostOf[prev]);
      }
      // PVC_DUMP=file.ppm PVC_DUMP_AFTER=seconds (or PVC_DUMP_FRAMES=n): save the presented frame and exit
      static const char *dumpPath = getenv("PVC_DUMP");
      static float dumpAfter = getenv("PVC_DUMP_AFTER") ? atof(getenv("PVC_DUMP_AFTER")) : 3.f;
      static int shownFrames = 0;
      ++shownFrames;
      if (dumpPath && (dumpFrames > 0 ? shownFrames >= dumpFrames : std::chrono::duration<float>(now - t0).count() > dumpAfter)) {
        if (FILE *f = fopen(dumpPath, "wb")) {
          fprintf(f, "P6\n%d %d\n255\n", W, H);
          for (int i = 0; i < W * H; ++i) {
            uint32_t p = host[hostOf[prev]][i];
            unsigned char rgb[3] = {(unsigned char)(p >> 16), (unsigned char)(p >> 8), (unsigned char)p};
            fwrite(rgb, 1, 3, f);
          }
          fclose(f);
        }
        running = false;
      }
    }
    first = false;
    cur = prev;

    ++frames;
    float el = std::chrono::duration<float>(now - tFps).count();
    if (el > 1.f) {
      float fps = frames / el;
      char title[320];
      long shownNow = display->shown.load();
      float dispFps = (shownNow - lastShown) / el; lastShown = shownNow;
      if (pathTrace)
        snprintf(title, sizeof title, "PVC [PATH TRACE %s] %dx%d  render %.1f fps  display %.0f fps  spp=%d  accum=%u%s  %.0f Mpaths/s",
                 meshBackendName(), W, H, fps, dispFps, spp, accumFrames, animPaused ? "  (anim paused)" : "",
                 fps * W * H * spp / 1e6f);
      else
        snprintf(title, sizeof title, "PVC [RAYMARCH] %dx%d  render %.1f fps  display %.0f fps", W, H, fps, dispFps);
      XStoreName(dpy, win, title);
      frames = 0; tFps = now;
    }
  }

  if (saveOn && saveGame()) printf("Game: saved %s\n", savePath.c_str());
  q.wait();
  copyQ.wait();
  display.reset();  // join the display thread before tearing down Vulkan
  vk.reset();  // stop the display GPU reading host buffers before freeing them
  if (vkDpy) XCloseDisplay(vkDpy);
  for (int i = 0; i < 2; ++i) free(dev[i], q);
  for (int i = 0; i < NH; ++i) {
    img[i]->data = nullptr; XDestroyImage(img[i]);
    sycl::ext::oneapi::experimental::release_from_device_copy(host[i], q);
    std::free(host[i]);
  }
  free(accum, q);
  if (devNodes) { free(devNodes, q); free(devTris, q); free(devPos, q); }  // materials: owned by World
  XCloseDisplay(dpy);
}
