// Scene files and multi-model worlds.
//
// A scene file lists models and where they go. Each distinct file is loaded
// once, centered, and (if it has solid triangles) baked into an SDF on the
// GPU. Then every entry is either
//   model  traced as real triangles (hardware RT / our BVH), merged into one
//          world mesh, and collided with through its baked SDF
//   prop   drawn as the baked SDF itself: cheap, solid, any number of copies
//
// Scene file lines (# starts a comment):
//   model|prop  <file>  <x> <y> <z>  [yaw degrees]  [size meters]
//   terrain     <seed>  [samples per side, default 4096]   (open world: see terrain.hpp)
//   lamp        <x> <y|ground> <z>  [height] [power] [r g b]
//               a light bulb; with "ground" it stands on a post, `height` (default 2.4 m)
//               above the ground. Lamps come on at dusk. Default color: warm white.
//   path        <x> <z>  <x> <z> ...   a dirt footpath through these points (open world)
//   poi         <x> <z>  <name ...>    a point of interest: shown on the compass, "discovered" nearby
//   npc         <x> <z>  [count] [radius]   people wandering around this spot (npc.hpp; default 6 within 10 m)
//   fire        <x> <z>   the village's cooking fire: a ring of stones with a pot, glowing at dusk (cook at it, main.cpp)
//   house       <x> <z>  [yaw degrees] [style]   a village house on the ground (house.hpp), door toward
//               yaw (0: +z); style seeds its size and colors. Its ground is leveled, villagers live in it.
//   home        <x> <z>  [yaw degrees] [style]   the same, but empty: the player's, once the villagers
//               give it to them (furnished then: a bed, a stove and a chest; main.cpp)
// x z: where the model's center goes; y: where its BOTTOM goes (floor is -1).
// y may be "ground": on the terrain at x z.
// size: its largest dimension (0 or omitted: keep the file's own units).
// yaw 0 keeps the file's orientation (glTF models face +Z, away from the start
// camera; 180 turns them towards it). <file> may be "knot" (procedural test mesh)
// or "knot:K" (K^2 times the triangles).
#pragma once
#include "staging.hpp"
#include "bake.hpp"
#include "gltf.hpp"
#include "house.hpp"
#include "scene.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

struct SceneEntry {
  bool traced = true;   // model (triangles) vs prop (baked SDF)
  std::string file;
  V3 pos{0, -1, 0};
  float yaw = 0.f, size = 0.f;
  bool yIsCenter = false;  // legacy placement: pos.y is the model's center
  bool onGround = false;   // y was "ground"
  bool terrain = false;    // a "terrain" line (seed in `seed`, samples in `res`)
  bool poi = false;        // a "poi" line: pos.x, pos.z and its name in `file`
  bool path = false;       // a "path" line: points in `points` (x, z)
  bool fire = false;       // a "fire" line: pos.x, pos.z
  bool bridge = false;     // a "bridge" line: its two ends (x, z) in `points`, then the ways from them to the path (the village project, errand.hpp kProj)
  int bridgeFrom = 0;      // (how many of those are the first end's: the rest are the second's)
  bool npc = false;        // an "npc" line: pos.x, pos.z, `count` people within `radius`, the village's name in `file`
  bool home = false;       // a "home" line: a house like "house", the player's (empty until it's given to them)
  bool house = false;      // a "house" line: a traced model "house:<style>" on the ground, floor at the ground
  bool vacant = false;     // ... "vacant" after the style: nobody lives in it at the start (grown children, newcomers: main.cpp)
  bool plot = false;       // a "plot" line: a plot for a new house you build (a house, vacant; main.cpp builds it in stages)
  int count = 6;
  std::vector<V3> points;
  bool lamp = false;       // a "lamp" line: pos = bulb (y = height above ground if onGround), color, radius, post
  V3 color{1.f, 0.62f, 0.3f}; float radius = 0.12f, power = 1.f;
  uint32_t seed = 1; int res = 4096;
};

inline std::vector<SceneEntry> parseSceneFile(const std::string &path) {
  std::vector<SceneEntry> out;
  std::ifstream f(path);
  if (!f) { fprintf(stderr, "scene: cannot open %s\n", path.c_str()); return out; }
  std::string line; int ln = 0;
  while (std::getline(f, line)) {
    ++ln;
    if (auto h = line.find('#'); h != std::string::npos) line.resize(h);
    std::istringstream ss(line);
    std::string kind; SceneEntry e;
    if (!(ss >> kind)) continue;
    if (kind == "terrain") {
      e.terrain = true;
      ss >> e.seed >> e.res;
      out.push_back(e);
      continue;
    }
    if (kind == "poi") {
      e.poi = true;
      if (!(ss >> e.pos.x >> e.pos.z)) { fprintf(stderr, "%s:%d: expected: poi x z name\n", path.c_str(), ln); continue; }
      std::string word;
      while (ss >> word) e.file += (e.file.empty() ? "" : " ") + word;
      for (char &c : e.file) c = char(toupper((unsigned char)c));
      if (e.file.empty()) e.file = "PLACE";
      out.push_back(e);
      continue;
    }
    if (kind == "bridge") {
      e.bridge = true;
      float x0, z0, x1, z1;
      if (!(ss >> x0 >> z0 >> x1 >> z1)) { fprintf(stderr, "%s:%d: expected: bridge x0 z0 x1 z1 [from x z ...] [to x z ...]\n", path.c_str(), ln); continue; }
      e.points = {V3{x0, 0.f, z0}, V3{x1, 0.f, z1}};
      // optional: "from x z ...", "to x z ...": the way from each end to the footpath once it's open (else
      // straight to the nearest path point), the last point on the path; into points after the ends
      std::string w; std::vector<V3> from, to, *into = nullptr; float x, z;
      while (ss >> w) {
        if (w == "from") into = &from; else if (w == "to") into = &to;
        else if (into && (std::istringstream(w) >> x) && (ss >> z)) into->push_back(V3{x, 0.f, z});
        else { fprintf(stderr, "%s:%d: bridge: expected from x z ... to x z ...\n", path.c_str(), ln); break; }
      }
      e.bridgeFrom = int(from.size());
      e.points.insert(e.points.end(), from.begin(), from.end());
      e.points.insert(e.points.end(), to.begin(), to.end());
      out.push_back(e);
      continue;
    }
    if (kind == "fire") {
      e.fire = true;
      if (!(ss >> e.pos.x >> e.pos.z)) { fprintf(stderr, "%s:%d: expected: fire x z\n", path.c_str(), ln); continue; }
      out.push_back(e);
      continue;
    }
    if (kind == "npc") {
      e.npc = true; e.radius = 10.f;
      if (!(ss >> e.pos.x >> e.pos.z)) { fprintf(stderr, "%s:%d: expected: npc x z [count] [radius] [village name]\n", path.c_str(), ln); continue; }
      ss >> e.count >> e.radius;
      std::string word;  // the village's name (as people say it)
      while (ss >> word) e.file += (e.file.empty() ? "" : " ") + word;
      out.push_back(e);
      continue;
    }
    if (kind == "house" || kind == "home" || kind == "plot") {
      e.house = true; e.traced = true; e.onGround = true; e.home = kind == "home"; e.plot = e.vacant = kind == "plot";
      if (!(ss >> e.pos.x >> e.pos.z)) { fprintf(stderr, "%s:%d: expected: %s x z [yaw] [style]\n", path.c_str(), ln, kind.c_str()); continue; }
      ss >> e.yaw >> e.seed;
      { std::string w; if (ss >> w) e.vacant = e.vacant || w == "vacant"; }
      e.file = "house:" + std::to_string(e.seed);
      out.push_back(e);
      continue;
    }
    if (kind == "path") {
      e.path = true;
      float x, z;
      while (ss >> x >> z) e.points.push_back(V3{x, 0.f, z});
      if (e.points.size() < 2) { fprintf(stderr, "%s:%d: expected: path x z x z ...\n", path.c_str(), ln); continue; }
      out.push_back(e);
      continue;
    }
    if (kind == "lamp") {
      // lamp <x> <y|ground> <z> [height] [power] [r g b]: a bulb on a post. With "ground",
      // the post stands on the terrain/floor and the bulb is `height` above it (default 2.4).
      e.lamp = true;
      std::string ys;
      if (!(ss >> e.pos.x >> ys >> e.pos.z)) { fprintf(stderr, "%s:%d: expected: lamp x y|ground z [height] [power] [r g b]\n", path.c_str(), ln); continue; }
      e.onGround = ys == "ground";
      e.pos.y = e.onGround ? 2.4f : std::stof(ys);
      float hgt; if (ss >> hgt) { if (e.onGround) e.pos.y = hgt; }
      ss >> e.power >> e.color.x >> e.color.y >> e.color.z;
      out.push_back(e);
      continue;
    }
    if (kind != "model" && kind != "prop") { fprintf(stderr, "%s:%d: expected 'model', 'prop', 'lamp', 'path', 'poi', 'npc', 'house', 'home', 'fire' or 'terrain'\n", path.c_str(), ln); continue; }
    e.traced = kind == "model";
    std::string ys;
    if (!(ss >> e.file >> e.pos.x >> ys >> e.pos.z)) { fprintf(stderr, "%s:%d: expected: %s <file> x y z [yaw] [size]\n", path.c_str(), ln, kind.c_str()); continue; }
    if (ys == "ground") e.onGround = true; else e.pos.y = std::stof(ys);
    ss >> e.yaw >> e.size;
    out.push_back(e);
  }
  return out;
}

// The pre-scene-file setup: one model (PVC_MODEL, default: the knot) hovering
// in front of the start, plus five baked copies on the floor.
inline std::vector<SceneEntry> legacyScene(const std::string &file) {
  bool gltf = file.size() > 4 && (file.rfind(".glb") == file.size() - 4 || file.rfind(".gltf") == file.size() - 5);
  float yaw = getenv("PVC_MODEL_YAW") ? atof(getenv("PVC_MODEL_YAW")) : (gltf ? 180.f : 0.f);
  float size = getenv("PVC_MODEL_SIZE") ? atof(getenv("PVC_MODEL_SIZE")) : 2.6f;
  std::vector<SceneEntry> v;
  SceneEntry hero; hero.file = file; hero.pos = {0, 1.6f, -3}; hero.yaw = yaw; hero.size = size; hero.yIsCenter = true;
  v.push_back(hero);
  const float place[][4] = {{-6, 0, 1.0f, 30}, {6, 0, 1.0f, -30}, {-6, 6, 0.7f, 90}, {6, 6, 0.7f, 200}, {0, 7, 1.6f, 0}};
  for (auto &p : place) {
    SceneEntry e; e.traced = false; e.file = file; e.pos = {p[0], -1.f, p[1]}; e.yaw = yaw + p[3]; e.size = size * p[2];
    v.push_back(e);
  }
  return v;
}

// A placed house: where its door is (for villagers) and its windows' material (lit at night).
struct HousePlaced {
  V3 center; float yaw;       // footprint center on the ground, facing (door side: (sin yaw, 0, cos yaw))
  V3 door, out;               // middle of the doorway on the ground; outward direction
  HouseInfo info;
  int glassMat;               // this house's own window material
  bool home = false;          // the player's ("home" line): nobody else lives in it
  bool vacant = false;        // empty at the start ("vacant"): for someone to move into
  bool plot = false;          // the plot for a new house (World::plotHouse)
};

class World {
 public:
  std::vector<HousePlaced> houses;  // in scene-file order
  MaterialSet materials;
  std::vector<Tri> tracedTris;  // all `model` entries, in world space
  WorldState state{};           // bakes + instances, ready for q.memcpy(gWorld, ...)
  MaterialView matView{};       // device copy of `materials`

  // ground(x, z): terrain height, for entries placed on the "ground"
  World(sycl::queue &q, const std::vector<SceneEntry> &entries, int bakeRes, std::function<float(float, float)> ground = nullptr)
      : q_(q), ground_(std::move(ground)), bakeRes_(bakeRes) {
    auto t0 = std::chrono::steady_clock::now();
    // 1. load each distinct file once (materials accumulate in one MaterialSet)
    for (const SceneEntry &e : entries) if (!e.terrain && !e.lamp && !e.path && !e.poi && !e.npc && !e.fire) loadModel(e.file);
    // every house gets its own copy of its windows' material: clear panes, so you see in (and out of your home)
    // and daylight comes in (a cutout that's never there; the collision bake uses the house's own material, so
    // they still stop you). At night a lantern inside lights the room (main.cpp).
    for (const SceneEntry &e : entries)
      if (e.house && models_.count(e.file) && models_[e.file].ok) {
        materials.mats.push_back(materials.mats[houseInfo_[e.file].glassMat]);
        Material &g = materials.mats.back();
        g.alpha = 0.f; g.alphaCutoff = 0.5f;
        houseGlass_.push_back(int(materials.mats.size()) - 1);
      }
    uploadMaterials();
    // 2. bake each distinct model that is used and has solid triangles
    if (bakeRes >= 8)
      for (auto &[name, m] : models_) if (m.ok) bake(name, m, bakeRes);
    // 3. place the entries
    for (const SceneEntry &e : entries) if (!e.terrain && !e.lamp && !e.path && !e.poi && !e.npc && !e.fire) place(e);
    // drawn instances first: scene() only loops over those
    std::stable_partition(state.props, state.props + state.nProps, [](const PropInstance &p) { return p.kind == kPropRender; });
    state.nRender = int(std::count_if(state.props, state.props + state.nProps, [](const PropInstance &p) { return p.kind == kPropRender; }));
    for (int k = 0; k < state.nProps; ++k) {  // (the partition moved them)
      if (state.props[k].bake == home_.bake && home_.bake >= 0) homeProp = k;
      if (state.props[k].bake == plot_.bake && plot_.bake >= 0) plotProp = k;
    }
    printf("World: %zu entries, %zu models, %d bakes, %zu traced triangles, %d SDF instances, in %.0f ms\n", entries.size(),
           models_.size(), nBakes_, tracedTris.size(), state.nProps,
           std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count());
  }
  // ---- your home, rebuilt from a design (the home designer, main.cpp); the plot's new house, as it goes up ----
  int homeHouse = -1;          // houses[homeHouse]: the home (-1: none)
  int homeProp = -1;           // state.props[homeProp]: its collision instance
  HouseDesign homeDesign{};    // what it's built from now
  int homeBakeSlot() const { return home_.bake; }
  int plotHouse = -1, plotProp = -1;  // the plot's house (-1: none) and its collision instance
  HouseDesign plotDesign{};           // what it's (being) built from
  int plotStage = kHouseBuilt;        // how far it's up (house.hpp kSiteStakes..kHouseBuilt)
  int plotBakeSlot() const { return plot_.bake; }
  // Rebuild the home from design g: its triangles in tracedTris, its materials' colors (uploaded), its collision
  // bake and instance, and houses[homeHouse]'s measures and door. The caller re-uploads state.bakes[homeBakeSlot()]
  // and state.props[homeProp] to the device and rebuilds the traced mesh. False: no home to rebuild.
  bool rebuildHome(const HouseDesign &g) {
    if (!rebuild(home_, plot_, homeProp, g, kHouseBuilt)) return false;
    homeDesign = g;
    return true;
  }
  // The same for the plot's house, built as far as stage (state.bakes[plotBakeSlot()], state.props[plotProp])
  bool rebuildPlot(const HouseDesign &g, int stage) {
    if (!rebuild(plot_, home_, plotProp, g, stage)) return false;
    plotDesign = g; plotStage = stage;
    return true;
  }

  ~World() {
    q_.wait();
    bakes_.clear();
    for (void *p : {(void *)mats_, (void *)texs_, (void *)texels_}) if (p) sycl::free(p, q_);
  }

 private:
  struct Model {
    bool ok = false;
    std::vector<Tri> local;  // centered on the model's bounds center, file units
    V3 half{0, 0, 0};        // half extent
    int bake = -1;
  };
  sycl::queue &q_;
  std::function<float(float, float)> ground_;
  std::map<std::string, Model> models_;
  std::vector<std::unique_ptr<BakedSDF>> bakes_;
  int nBakes_ = 0;
  std::map<std::string, HouseInfo> houseInfo_;
  std::map<std::string, HouseMats> houseMats_;
  int bakeRes_ = 0;
  // a house rebuilt at runtime: its house, its range in tracedTris, its bake slot (its own: no other house shares it), its materials
  struct Rebuildable { int house = -1, tri0 = -1, triN = 0, bake = -1; HouseMats mats{}; };
  Rebuildable home_, plot_;
  bool rebuild(Rebuildable &r, Rebuildable &other, int prop, const HouseDesign &g, int stage) {
    if (r.house < 0 || r.tri0 < 0) return false;
    HousePlaced &hp = houses[size_t(r.house)];
    std::vector<Tri> tris = buildHouse(g, r.mats, stage);
    houseRecolor(g, r.mats, materials);
    q_.memcpy(mats_, materials.mats.data(), sizeof(Material) * materials.mats.size()).wait();
    V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (auto &t : tris) for (V3 v : {t.v0, t.v1, t.v2}) { lo = vmin(lo, v); hi = vmax(hi, v); }
    const V3 c = (lo + hi) * 0.5f, half = (hi - lo) * 0.5f;
    for (auto &t : tris) { t.v0 = t.v0 - c; t.v1 = t.v1 - c; t.v2 = t.v2 - c; }
    const float cy = std::cos(hp.yaw), sy = std::sin(hp.yaw);
    const V3 center = hp.center + V3{cy * c.x + sy * c.z, c.y, -sy * c.x + cy * c.z};  // (hp.center: the floor's middle)
    // collision: a new bake in the same slot
    if (r.bake >= 0) {
      q_.wait();
      MeshHost mh; mh.tris = tris;
      buildBVH(mh);
      std::vector<TriPos> pos = makeTriPos(mh.tris, materials.mats);
      BVHNode *nodes = sycl::malloc_device<BVHNode>(mh.nodes.size(), q_);
      TriPos *dpos = sycl::malloc_device<TriPos>(pos.size(), q_);
      Tri *dtris = sycl::malloc_device<Tri>(mh.tris.size(), q_);
      q_.memcpy(nodes, mh.nodes.data(), sizeof(BVHNode) * mh.nodes.size());
      q_.memcpy(dpos, pos.data(), sizeof(TriPos) * pos.size());
      q_.memcpy(dtris, mh.tris.data(), sizeof(Tri) * mh.tris.size()).wait();
      bakes_[size_t(r.bake)] = std::make_unique<BakedSDF>(q_, MeshView{nodes, dpos, dtris, 1, matView}, half * -1.f, half, bakeRes_);
      for (void *p : {(void *)nodes, (void *)dpos, (void *)dtris}) sycl::free(p, q_);
      state.bakes[r.bake] = bakes_[size_t(r.bake)]->view();
    }
    if (prop >= 0) { PropInstance &pi = state.props[prop]; pi.pos = center; pi.radius = len(half); }
    // the traced triangles: its range replaced (in world space, its windows its own glass)
    std::vector<Tri> world;
    world.reserve(tris.size());
    for (Tri t : tris) {
      if (t.mat == r.mats.m[house_detail::kGlass]) t.mat = hp.glassMat;
      auto P = [&](V3 v) { return V3{center.x + cy * v.x + sy * v.z, center.y + v.y, center.z - sy * v.x + cy * v.z}; };
      auto N = [&](V3 n) { return V3{cy * n.x + sy * n.z, n.y, -sy * n.x + cy * n.z}; };
      t.v0 = P(t.v0); t.v1 = P(t.v1); t.v2 = P(t.v2); t.n0 = N(t.n0); t.n1 = N(t.n1); t.n2 = N(t.n2);
      world.push_back(t);
    }
    tracedTris.erase(tracedTris.begin() + r.tri0, tracedTris.begin() + r.tri0 + r.triN);
    tracedTris.insert(tracedTris.begin() + r.tri0, world.begin(), world.end());
    if (other.tri0 > r.tri0) other.tri0 += int(world.size()) - r.triN;  // (the other's range after this one moved)
    r.triN = int(world.size());
    // its measures and door
    const int glass = hp.glassMat;
    hp.info = g.info(); hp.info.glassMat = glass;
    const V3 dl{g.doorX, 0.f, g.d * 0.5f};
    hp.door = {hp.center.x + cy * dl.x + sy * dl.z, hp.center.y, hp.center.z - sy * dl.x + cy * dl.z};
    return true;
  }

  std::vector<int> houseGlass_;
  Material *mats_ = nullptr; TexInfo *texs_ = nullptr; uint32_t *texels_ = nullptr;

  void loadModel(const std::string &file) {
    if (models_.count(file)) return;
    Model &m = models_[file];
    auto tl = std::chrono::steady_clock::now();
    std::vector<Tri> tris;
    auto endsWith = [&](const char *x) { size_t n = strlen(x); return file.size() >= n && !strcasecmp(file.c_str() + file.size() - n, x); };
    if (file.rfind("house:", 0) == 0) {
      tris = makeHouse(uint32_t(atoi(file.c_str() + 6)), materials, houseInfo_[file], &houseMats_[file]);
    } else if (file == "knot" || file.rfind("knot:", 0) == 0) {
      int k = file.size() > 5 ? std::max(1, atoi(file.c_str() + 5)) : 1;
      tris = makeTorusKnot(1024 * k, 32 * k);
    } else if (endsWith(".glb") || endsWith(".gltf")) {
      loadGLTF(file, tris, materials);
    } else if (endsWith(".obj")) {
      loadOBJ(file, tris);
    } else {
      fprintf(stderr, "scene: %s: unknown model format (use .glb, .gltf, .obj or knot)\n", file.c_str());
    }
    if (tris.empty()) { fprintf(stderr, "scene: %s: no triangles, skipped\n", file.c_str()); return; }
    V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (auto &t : tris) for (V3 v : {t.v0, t.v1, t.v2}) { lo = vmin(lo, v); hi = vmax(hi, v); }
    V3 c = (lo + hi) * 0.5f;
    for (auto &t : tris) { t.v0 = t.v0 - c; t.v1 = t.v1 - c; t.v2 = t.v2 - c; }
    m.local = std::move(tris);
    m.half = (hi - lo) * 0.5f;
    m.ok = true;
    printf("  loaded %s: %zu triangles in %.0f ms\n", file.c_str(), m.local.size(),
           std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - tl).count());
  }

  void uploadMaterials() {
    mats_ = sycl::malloc_device<Material>(materials.mats.size(), q_);
    texs_ = sycl::malloc_device<TexInfo>(std::max<size_t>(materials.texs.size(), 1), q_);
    texels_ = sycl::malloc_device<uint32_t>(std::max<size_t>(materials.texels.size(), 1), q_);
    q_.memcpy(mats_, materials.mats.data(), sizeof(Material) * materials.mats.size());
    if (!materials.texs.empty()) {
      q_.memcpy(texs_, materials.texs.data(), sizeof(TexInfo) * materials.texs.size());
      q_.memcpy(texels_, materials.texels.data(), sizeof(uint32_t) * materials.texels.size());
    }
    q_.wait();
    matView = {mats_, texs_, texels_};
  }

  // Bake a model in its own (centered) space, through a temporary BVH of just its triangles.
  void bake(const std::string &name, Model &m, int res) {
    bool solid = false;
    for (auto &t : m.local) if (!materials.mats[t.mat].alphaTested()) { solid = true; break; }
    if (!solid) { printf("  %s: all alpha cutouts, not baked (no collision, no props)\n", name.c_str()); return; }
    if (nBakes_ >= kMaxBakes) { fprintf(stderr, "  %s: more than %d baked models, not baked\n", name.c_str(), kMaxBakes); return; }
    MeshHost mh; mh.tris = m.local;
    buildBVH(mh);
    std::vector<TriPos> pos = makeTriPos(mh.tris, materials.mats);
    BVHNode *nodes = sycl::malloc_device<BVHNode>(mh.nodes.size(), q_);
    TriPos *dpos = sycl::malloc_device<TriPos>(pos.size(), q_);
    Tri *dtris = sycl::malloc_device<Tri>(mh.tris.size(), q_);
    q_.memcpy(nodes, mh.nodes.data(), sizeof(BVHNode) * mh.nodes.size());
    q_.memcpy(dpos, pos.data(), sizeof(TriPos) * pos.size());
    q_.memcpy(dtris, mh.tris.data(), sizeof(Tri) * mh.tris.size()).wait();
    printf("  %s: ", name.c_str());
    bakes_.push_back(std::make_unique<BakedSDF>(q_, MeshView{nodes, dpos, dtris, 1, matView}, m.half * -1.f, m.half, res));
    for (void *p : {(void *)nodes, (void *)dpos, (void *)dtris}) sycl::free(p, q_);
    m.bake = nBakes_;
    state.bakes[nBakes_++] = bakes_.back()->view();
  }

  void place(const SceneEntry &e) {
    auto it = models_.find(e.file);
    if (it == models_.end() || !it->second.ok) return;
    const Model &m = it->second;
    float maxExt = 2.f * std::max(m.half.x, std::max(m.half.y, m.half.z));
    float scale = e.size > 0.f ? e.size / maxExt : 1.f;
    V3 center = e.pos;
    if (e.onGround) center.y = ground_ ? ground_(e.pos.x, e.pos.z) - 0.05f : -1.f;
    if (!e.yIsCenter) center.y += m.half.y * scale;  // bottom at pos.y
    if (e.house) center.y -= kHouseFound - 0.05f;     // the walls' footings go into the ground; floor = ground
    float a = e.yaw * 3.14159265f / 180.f, c = std::cos(a), s = std::sin(a);
    int glass = -1;
    if (e.house) {
      HousePlaced hp;
      hp.info = houseInfo_[e.file];
      hp.yaw = a;
      hp.center = {center.x, center.y - m.half.y * scale + kHouseFound, center.z};
      V3 dl{hp.info.doorX, 0.f, hp.info.d * 0.5f};
      hp.door = {center.x + c * dl.x + s * dl.z, hp.center.y, center.z - s * dl.x + c * dl.z};
      hp.out = {s, 0.f, c};
      hp.home = e.home; hp.vacant = e.vacant; hp.plot = e.plot;
      glass = hp.glassMat = houseGlass_[houses.size()];
      if (e.home && homeHouse < 0) {  // (the designer rebuilds it: where its triangles and bake are)
        homeHouse = int(houses.size());
        home_ = {homeHouse, int(tracedTris.size()), int(m.local.size()), m.bake, houseMats_[e.file]};
        homeDesign = houseDesign(uint32_t(e.seed));
      }
      if (e.plot && plotHouse < 0) {  // (likewise, as it's built)
        plotHouse = int(houses.size());
        plot_ = {plotHouse, int(tracedTris.size()), int(m.local.size()), m.bake, houseMats_[e.file]};
        plotDesign = houseDesign(uint32_t(e.seed));
      }
      houses.push_back(hp);
    }
    PropInstance inst{center, scale, c, s, len(m.half) * scale, m.bake, e.traced ? kPropCollide : kPropRender};
    if (m.bake >= 0) {
      if (state.nProps < kMaxProps) state.props[state.nProps++] = inst;
      else fprintf(stderr, "scene: more than %d SDF instances, %s skipped\n", kMaxProps, e.file.c_str());
    } else if (!e.traced) {
      fprintf(stderr, "scene: %s has no bake, so it can't be a prop\n", e.file.c_str());
    }
    if (!e.traced) return;
    // model space -> world: scale, rotate (inverse of propLocal), translate
    auto P = [&](V3 v) { v = v * scale; return V3{center.x + c * v.x + s * v.z, center.y + v.y, center.z - s * v.x + c * v.z}; };
    auto N = [&](V3 n) { return V3{c * n.x + s * n.z, n.y, -s * n.x + c * n.z}; };
    for (Tri t : m.local) {
      if (glass >= 0 && t.mat == houseInfo_[e.file].glassMat) t.mat = glass;
      t.v0 = P(t.v0); t.v1 = P(t.v1); t.v2 = P(t.v2);
      t.n0 = N(t.n0); t.n1 = N(t.n1); t.n2 = N(t.n2);
      tracedTris.push_back(t);
    }
  }
};

// Which scene to load: PVC_SCENE=file, else PVC_MODEL (single-model legacy
// setup; "none" = no models), else assets/scene.txt, else the knot.
inline std::vector<SceneEntry> chooseScene() {
  if (const char *s = getenv("PVC_SCENE")) { printf("Scene: %s\n", s); return parseSceneFile(s); }
  if (const char *m = getenv("PVC_MODEL")) {
    if (!strcmp(m, "none")) return {};
    printf("Scene: single model %s\n", m);
    return legacyScene(m);
  }
  if (getenv("PVC_KNOT_DETAIL")) return legacyScene(std::string("knot:") + getenv("PVC_KNOT_DETAIL"));
  if (std::ifstream("assets/scene.txt")) { printf("Scene: assets/scene.txt\n"); return parseSceneFile("assets/scene.txt"); }
  // PVC_KNOT_DETAIL=k: k^2 times the knot's triangles (benchmarks)
  std::string knot = getenv("PVC_KNOT_DETAIL") ? std::string("knot:") + getenv("PVC_KNOT_DETAIL") : "knot";
  return legacyScene(knot);
}
