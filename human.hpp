// MakeHuman bodies (CC0 assets, packed by tools/makehuman_pack.py; none of MakeHuman's code).
//
// Host side: load the pack, blend the shape targets for a character (the macro blends:
// sex, age, muscle, weight, proportions, height, breasts, heritage; then detail targets),
// pose the skeleton (linear blend skinning), and build a BVH of the triangles. The device
// traces it in the character pass (wavefront.hpp npcHit) through HumanView.
//
// Prototype stage: the player only, rebuilt on the host when their look or pose changes.
#pragma once
#include "mesh.hpp"
#include <strings.h>
#include <memory>
#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

// Faces of the base mesh (the pack's part per face)
enum HumanPart { kHumanSkin, kHumanEyeL, kHumanEyeR, kHumanTeeth, kHumanTongue };

// Device view (inside WorldState, a device_global: no default initializers)
struct HumanView {
  const BVHNode *nodes; const TriPos *pos; const Tri *tris;
  const TriPos *prev;  // last frame's triangles (keepPrev before each pose): where a hit point was, limbs and all
  const Material *mats; const TexInfo *texs; const uint32_t *texels;  // (a MaterialView's)
  V3 lo, hi;          // local bounds (character space: feet at 0, facing +z)
  int skinMat, _p2;  // the body's material: seen from behind (in the open mouth) it's the dark of the mouth
  int on, props;  // props: the SDF figure still draws what's in hand (tools, the lantern: wood, metal, straw, leaf)
  int who, _p3;   // whose body: 0 the player, 1 + k the k-th villager drawn (characterRef: where, which way)
};
constexpr int kHumanSlots = 29;  // MakeHuman bodies drawn at once: the player's and every villager drawn (kMaxNpcs)

struct HumanPack {
  struct Face { int v[4], t[4]; uint8_t part; };
  struct Comp { int nvals; std::vector<float> steps; };
  struct Entry { int target; std::vector<std::pair<uint8_t, uint8_t>> vals; };
  struct Target { std::string name; std::vector<uint32_t> idx; std::vector<V3> d; };
  struct Bone { std::string name; int parent, head, tail; };
  std::vector<V3> pos;
  std::vector<float> uv;
  std::vector<Face> faces;
  std::vector<Comp> comps;
  std::vector<Entry> entries;
  std::vector<Target> targets;
  std::unordered_map<std::string, int> byName;
  std::vector<std::vector<uint32_t>> joints;
  std::vector<Bone> bones;
  std::unordered_map<std::string, int> boneByName;
  std::vector<std::array<std::pair<uint16_t, float>, 4>> infl;
  bool ok = false;

  bool load(const std::string &path) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    auto rd = [&](void *p, size_t n) { return fread(p, 1, n, f) == n; };
    auto u32 = [&]() { uint32_t v = 0; rd(&v, 4); return v; };
    auto str = [&]() { uint16_t n = 0; rd(&n, 2); std::string s(n, ' '); rd(s.data(), n); return s; };
    char magic[4]; rd(magic, 4);
    if (memcmp(magic, "PVCH", 4) || u32() != 1) { fclose(f); return false; }
    pos.resize(u32()); rd(pos.data(), pos.size() * sizeof(V3));
    uv.resize(2 * u32()); rd(uv.data(), uv.size() * 4);
    faces.resize(u32());
    for (auto &fc : faces) { rd(fc.v, 16); rd(fc.t, 16); rd(&fc.part, 1); }
    comps.resize(u32());
    for (auto &c : comps) { c.nvals = int(u32()); c.steps.resize(u32()); rd(c.steps.data(), c.steps.size() * 4); }
    entries.resize(u32());
    for (auto &e : entries) {
      e.target = int(u32()); uint8_t n = 0; rd(&n, 1); e.vals.resize(n);
      for (auto &v : e.vals) { rd(&v.first, 1); rd(&v.second, 1); }
    }
    targets.resize(u32());
    for (size_t k = 0; k < targets.size(); ++k) {
      auto &t = targets[k]; t.name = str(); byName[t.name] = int(k);
      uint32_t n = u32(); t.idx.resize(n); t.d.resize(n);
      for (uint32_t i = 0; i < n; ++i) { rd(&t.idx[i], 4); rd(&t.d[i], 12); }
    }
    joints.resize(u32());
    for (auto &j : joints) { str(); j.resize(u32()); rd(j.data(), j.size() * 4); }
    bones.resize(u32());
    for (size_t k = 0; k < bones.size(); ++k) {
      auto &b = bones[k]; b.name = str();
      int32_t p; rd(&p, 4); b.parent = p; b.head = int(u32()); b.tail = int(u32());
      boneByName[b.name] = int(k);
    }
    infl.resize(pos.size());
    for (auto &a : infl) for (auto &e : a) { rd(&e.first, 2); rd(&e.second, 4); }
    ok = !ferror(f) && !feof(f);
    fclose(f);
    return ok;
  }
  int target(const char *name) const { auto it = byName.find(name); return it == byName.end() ? -1 : it->second; }
};

// The macro blend inputs (MakeHuman's own 0..1 scales)
enum HumanComp { kHcPhenotype, kHcGender, kHcAge, kHcMuscle, kHcWeight, kHcProportion, kHcHeight, kHcCup, kHcFirm, kHcN };
struct HumanShape {
  float macro[kHcN] = {0, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};  // (phenotype: unused, see heritage)
  float heritage[3] = {1.f / 3, 1.f / 3, 1.f / 3};                           // african, asian, caucasian
  std::vector<std::pair<int, float>> detail;                                // (target, weight)
  std::vector<std::pair<std::string, float>> named;                         // (target path, weight), resolved on morphing
  // a two-way slider: v > 0 weights the target pos, v < 0 the target neg; "l-"/"r-" pairs both sides
  void add(const std::string &pos, const std::string &neg, float v) {
    if (std::fabs(v) < 1e-3f) return;
    const std::string &n = v > 0.f ? pos : neg;
    const float w = std::fmin(std::fabs(v), 1.5f);  // (past 1: the target carried on, as the wider sliders reach)
    const size_t k = n.find("/l-");
    if (k == std::string::npos) { named.push_back({n, w}); return; }
    named.push_back({n, w});
    std::string r = n; r[k + 1] = 'r'; named.push_back({r, w});
  }
};

// MakeHuman age (0 baby .. 0.1875 at 11 .. 0.5 at 25 .. 1 at 90) from years
inline float humanAgeValue(float years) {
  if (years < 11.f) return std::fmax(years - 1.f, 0.f) / 10.f * 0.1875f;
  if (years < 25.f) return 0.1875f + (years - 11.f) / 14.f * 0.3125f;
  return std::fmin(0.5f + (years - 25.f) / 65.f * 0.5f, 1.f);
}

// Blend the targets: base + sum of weight * offset
inline std::vector<V3> humanMorph(const HumanPack &hp, const HumanShape &s) {
  // each component's weight per value: piecewise linear between its steps
  std::vector<std::vector<float>> cw(hp.comps.size());
  for (size_t c = 0; c < hp.comps.size(); ++c) {
    const auto &cp = hp.comps[c];
    cw[c].assign(cp.nvals, 0.f);
    if (c == kHcPhenotype) { for (int k = 0; k < cp.nvals && k < 3; ++k) cw[c][k] = s.heritage[k]; continue; }
    const float x = std::fmin(std::fmax(s.macro[c], cp.steps.front()), cp.steps.back());
    for (size_t k = 0; k + 1 < cp.steps.size(); ++k)
      if (x <= cp.steps[k + 1] || k + 2 == cp.steps.size()) {
        const float t = (x - cp.steps[k]) / (cp.steps[k + 1] - cp.steps[k]);
        cw[c][k] = 1.f - t; cw[c][k + 1] = t;
        break;
      }
  }
  std::vector<float> tw(hp.targets.size(), 0.f);
  for (const auto &e : hp.entries) {
    float w = 1.f;
    for (auto [c, v] : e.vals) w *= cw[c][v];
    tw[e.target] += w;
  }
  for (auto [t, w] : s.detail) if (t >= 0) tw[t] += w;
  for (const auto &[n, w] : s.named) { const int t = hp.target(n.c_str()); if (t >= 0) tw[t] += w; else fprintf(stderr, "human: no target %s\n", n.c_str()); }
  std::vector<V3> v = hp.pos;
  for (size_t t = 0; t < tw.size(); ++t) {
    const float w = tw[t];
    if (std::fabs(w) < 1e-4f) continue;
    const auto &tg = hp.targets[t];
    for (size_t i = 0; i < tg.idx.size(); ++i) v[tg.idx[i]] = v[tg.idx[i]] + tg.d[i] * w;
  }
  return v;
}

// 3x3 rotation (rows)
struct HMat3 {
  V3 r0{1, 0, 0}, r1{0, 1, 0}, r2{0, 0, 1};
  V3 operator*(V3 v) const { return {dot(r0, v), dot(r1, v), dot(r2, v)}; }
  HMat3 operator*(const HMat3 &b) const {
    V3 c0{b.r0.x, b.r1.x, b.r2.x}, c1{b.r0.y, b.r1.y, b.r2.y}, c2{b.r0.z, b.r1.z, b.r2.z};
    HMat3 m; m.r0 = {dot(r0, c0), dot(r0, c1), dot(r0, c2)}; m.r1 = {dot(r1, c0), dot(r1, c1), dot(r1, c2)};
    m.r2 = {dot(r2, c0), dot(r2, c1), dot(r2, c2)}; return m;
  }
};
inline HMat3 hTranspose(const HMat3 &m) {
  HMat3 t; t.r0 = {m.r0.x, m.r1.x, m.r2.x}; t.r1 = {m.r0.y, m.r1.y, m.r2.y}; t.r2 = {m.r0.z, m.r1.z, m.r2.z}; return t;
}
inline HMat3 hAxisAngle(V3 a, float ang) {
  a = norm(a); const float c = std::cos(ang), s = std::sin(ang), t = 1.f - c;
  HMat3 m;
  m.r0 = {t * a.x * a.x + c, t * a.x * a.y - s * a.z, t * a.x * a.z + s * a.y};
  m.r1 = {t * a.x * a.y + s * a.z, t * a.y * a.y + c, t * a.y * a.z - s * a.x};
  m.r2 = {t * a.x * a.z - s * a.y, t * a.y * a.z + s * a.x, t * a.z * a.z + c};
  return m;
}
inline HMat3 hFromTo(V3 a, V3 b) {  // the rotation taking direction a to b
  a = norm(a); b = norm(b);
  V3 ax = cross(a, b); const float s = std::sqrt(dot(ax, ax)), c = dot(a, b);
  if (s < 1e-6f) return HMat3{};
  return hAxisAngle(ax, std::atan2(s, c));
}

// A pose: a rotation per bone, in the rest pose's world axes, about the bone's head
struct HumanPose { std::vector<HMat3> rot; };

inline V3 humanJoint(const HumanPack &hp, const std::vector<V3> &v, int j) {
  V3 s{0, 0, 0};
  for (uint32_t i : hp.joints[j]) s = s + v[i];
  return s * (1.f / float(std::max<size_t>(hp.joints[j].size(), 1)));
}

// Standing: the arms brought down from MakeHuman's A pose to the sides
inline HumanPose humanStandPose(const HumanPack &hp, const std::vector<V3> &v) {
  HumanPose p; p.rot.assign(hp.bones.size(), HMat3{});
  // the legs: MakeHuman's rest pose splays each about 6 degrees outward (ankles 36 cm apart); walking turns the
  // legs from this standing pose, so the splay carried into every step. Thigh nearly straight down, ankle under knee.
  for (int side = -1; side <= 1; side += 2) {
    const char *sfx = side > 0 ? ".L" : ".R";
    auto ul = hp.boneByName.find(std::string("upperleg01") + sfx), ll = hp.boneByName.find(std::string("lowerleg01") + sfx), ft = hp.boneByName.find(std::string("foot") + sfx);
    if (ul == hp.boneByName.end() || ll == hp.boneByName.end() || ft == hp.boneByName.end()) continue;
    const V3 h = humanJoint(hp, v, hp.bones[ul->second].head), k = humanJoint(hp, v, hp.bones[ll->second].head), a = humanJoint(hp, v, hp.bones[ft->second].head);
    const V3 th = k - h, sh = a - k;
    p.rot[ul->second] = hFromTo(th, V3{0.03f * float(side) * std::fabs(th.y), th.y, th.z});
    p.rot[ll->second] = hFromTo(sh, hTranspose(p.rot[ul->second]) * V3{0.01f * float(side) * std::fabs(sh.y), sh.y, sh.z});
  }
  for (int side = -1; side <= 1; side += 2) {
    const char *sfx = side > 0 ? ".L" : ".R";
    auto it = hp.boneByName.find(std::string("upperarm01") + sfx), lo = hp.boneByName.find(std::string("lowerarm01") + sfx);
    if (it == hp.boneByName.end() || lo == hp.boneByName.end()) continue;
    const V3 sh = humanJoint(hp, v, hp.bones[it->second].head), el = humanJoint(hp, v, hp.bones[lo->second].head);
    p.rot[it->second] = hFromTo(el - sh, V3{0.16f * float(side), -1.f, 0.02f});
    // the forearm (bent forward in the rest pose) nearly straight, the hand by the thigh
    auto wr = hp.boneByName.find(std::string("wrist") + sfx);
    if (wr != hp.boneByName.end()) {
      const V3 wj = humanJoint(hp, v, hp.bones[wr->second].head);
      p.rot[lo->second] = hFromTo(wj - el, hTranspose(p.rot[it->second]) * V3{0.06f * float(side), -1.f, 0.14f});
    }
  }
  return p;
}

// Skinning: each bone's rigid transform from its parent's (bones: parents first), applied per
// vertex as the weighted blend of up to four bones
using HumanInfl = std::array<std::pair<uint16_t, float>, 4>;
struct HumanBones { std::vector<HMat3> R; std::vector<V3> head, headP; };
inline HumanBones humanBones(const HumanPack &hp, const std::vector<V3> &v, const HumanPose &pose, const std::vector<V3> *heads = nullptr) {
  const size_t nb = hp.bones.size();
  HumanBones B; B.R.resize(nb); B.head.resize(nb); B.headP.resize(nb);
  for (size_t b = 0; b < nb; ++b) {
    B.head[b] = heads ? (*heads)[b] : humanJoint(hp, v, hp.bones[b].head);
    const int pa = hp.bones[b].parent;
    const HMat3 loc = b < pose.rot.size() ? pose.rot[b] : HMat3{};
    if (pa < 0) { B.R[b] = loc; B.headP[b] = B.head[b]; }
    else { B.R[b] = B.R[pa] * loc; B.headP[b] = B.headP[pa] + B.R[pa] * (B.head[b] - B.head[pa]); }
  }
  return B;
}
inline V3 humanSkinPoint(const HumanBones &B, const HumanInfl &in, V3 p) {
  V3 s{0, 0, 0}; float wsum = 0.f;
  for (auto [b, w] : in) {
    if (w <= 0.f) continue;
    s = s + (B.headP[b] + B.R[b] * (p - B.head[b])) * w; wsum += w;
  }
  return wsum > 0.f ? s * (1.f / wsum) : p;
}
inline std::vector<V3> humanSkin(const HumanPack &hp, const std::vector<V3> &v, const HumanBones &B) {
  std::vector<V3> out(v.size());
  for (size_t i = 0; i < v.size(); ++i) out[i] = humanSkinPoint(B, hp.infl[i], v[i]);
  return out;
}

// ---- proxies: clothes, hair, eyebrows, eyelashes, eyes, teeth (MakeHuman .mhclo + .obj + .mhmat)
// Each proxy vertex is a weighted sum of three body vertices plus an offset, scaled by the body's
// own measure between two reference vertices per axis (MakeHuman's units: decimetres).
struct HumanProxy {
  std::string dir, name;
  struct Ref { int r[3]; float w[3]; V3 off; };
  std::vector<Ref> refs;                  // one per proxy vertex
  int sx[2] = {-1, -1}, sy[2] = {-1, -1}, sz[2] = {-1, -1}; float sxr = 1, syr = 1, szr = 1;
  std::vector<float> uv;                  // the proxy obj's texture coords
  struct Face { int v[4], t[4]; };
  std::vector<Face> faces;
  std::vector<int> deleteVerts;           // body vertices it hides
  std::string diffuse, normal;            // texture files (in dir)
  bool cutout = false;                    // see-through parts (hair, brows, lashes)
  V3 color{1, 1, 1};                      // the material's diffuseColor (what an item with no texture is colored)
  bool ok = false;

  bool load(const std::string &mhclo) {
    FILE *f = fopen(mhclo.c_str(), "r");
    if (!f) return false;
    dir = mhclo.substr(0, mhclo.find_last_of('/') + 1);
    char line[4096]; std::string obj, mat; int mode = 0;  // 1: verts, 2: delete_verts
    while (fgets(line, sizeof line, f)) {
      if (line[0] == '#') continue;
      char key[64] = {0};
      if (sscanf(line, "%63s", key) != 1) continue;
      const bool num = (key[0] >= '0' && key[0] <= '9') || key[0] == '-';
      if (!strcmp(key, "obj_file")) { char v[512]; if (sscanf(line, "%*s %511s", v) == 1) obj = v; }
      else if (!strcmp(key, "material")) { char v[512]; if (sscanf(line, "%*s %511s", v) == 1) mat = v; }
      else if (!strcmp(key, "name")) { char v[256]; if (sscanf(line, "%*s %255s", v) == 1) name = v; }
      else if (!strcmp(key, "x_scale")) sscanf(line, "%*s %d %d %f", &sx[0], &sx[1], &sxr);
      else if (!strcmp(key, "y_scale")) sscanf(line, "%*s %d %d %f", &sy[0], &sy[1], &syr);
      else if (!strcmp(key, "z_scale")) sscanf(line, "%*s %d %d %f", &sz[0], &sz[1], &szr);
      else if (!strcmp(key, "verts")) mode = 1;
      else if (!strcmp(key, "delete_verts")) mode = 2;
      else if (num && mode == 1) {
        Ref r{}; float a[9]; const int n = sscanf(line, "%f %f %f %f %f %f %f %f %f", &a[0], &a[1], &a[2], &a[3], &a[4], &a[5], &a[6], &a[7], &a[8]);
        if (n >= 9) { for (int k = 0; k < 3; ++k) { r.r[k] = int(a[k]); r.w[k] = a[3 + k]; } r.off = {a[6], a[7], a[8]}; }
        else { r.r[0] = r.r[1] = r.r[2] = int(a[0]); r.w[0] = 1.f; r.w[1] = r.w[2] = 0.f; r.off = {0, 0, 0}; }
        refs.push_back(r);
      } else if (num && mode == 2) {  // "a b - c d": single vertices and ranges
        std::vector<std::string> tok; for (char *t = strtok(line, " \t\r\n"); t; t = strtok(nullptr, " \t\r\n")) tok.push_back(t);
        for (size_t k = 0; k < tok.size(); ++k) {
          if (tok[k] == "-") continue;
          const int a = atoi(tok[k].c_str());
          if (k + 2 < tok.size() && tok[k + 1] == "-") { const int b = atoi(tok[k + 2].c_str()); for (int x = a; x <= b; ++x) deleteVerts.push_back(x); k += 2; }
          else deleteVerts.push_back(a);
        }
      }
    }
    fclose(f);
    if (obj.empty() || refs.empty()) return false;
    // the obj: texture coords and faces (its positions are the fitted ones)
    FILE *o = fopen((dir + obj).c_str(), "r");
    if (!o) return false;
    while (fgets(line, sizeof line, o)) {
      if (line[0] == 'v' && line[1] == 't') { float u, v; if (sscanf(line + 2, "%f %f", &u, &v) == 2) { uv.push_back(u); uv.push_back(v); } }
      else if (line[0] == 'f' && line[1] == ' ') {
        Face fc{{-1, -1, -1, -1}, {-1, -1, -1, -1}}; int k = 0;
        for (char *t = strtok(line + 2, " \t\r\n"); t && k < 4; t = strtok(nullptr, " \t\r\n"), ++k) {
          fc.v[k] = atoi(t) - 1; const char *sl = strchr(t, '/'); fc.t[k] = sl && sl[1] && sl[1] != '/' ? atoi(sl + 1) - 1 : -1;
        }
        if (k >= 3) faces.push_back(fc);
      }
    }
    fclose(o);
    // the material: textures, see-through
    if (!mat.empty()) {
      if (FILE *m = fopen((dir + mat).c_str(), "r")) {
        while (fgets(line, sizeof line, m)) {
          char k[64], v[512];
          if (sscanf(line, "%63s %511s", k, v) != 2) continue;
          if (!strcmp(k, "diffuseTexture")) diffuse = v;
          else if (!strcmp(k, "normalmapTexture")) normal = v;
          else if (!strcmp(k, "transparent")) cutout = !strcasecmp(v, "true");
          else if (!strcmp(k, "diffuseColor")) sscanf(line, "%*s %f %f %f", &color.x, &color.y, &color.z);
        }
        fclose(m);
      }
    }
    ok = true;
    return true;
  }
  // Fitted to a body (rest pose, metres): positions, and skin weights from the reference vertices
  void fit(const HumanPack &hp, const std::vector<V3> &v, std::vector<V3> &pos, std::vector<HumanInfl> &infl) const {
    auto sc = [&](const int r[2], float ref, int axis) {
      if (r[0] < 0 || ref <= 0.f) return 0.1f;
      const V3 d = v[r[0]] - v[r[1]];
      return std::fabs(axis == 0 ? d.x : axis == 1 ? d.y : d.z) / ref;  // metres per MakeHuman unit
    };
    const V3 s{sc(sx, sxr, 0), sc(sy, syr, 1), sc(sz, szr, 2)};
    pos.resize(refs.size()); infl.resize(refs.size());
    for (size_t i = 0; i < refs.size(); ++i) {
      const Ref &r = refs[i];
      V3 p = v[r.r[0]] * r.w[0] + v[r.r[1]] * r.w[1] + v[r.r[2]] * r.w[2];
      pos[i] = p + V3{r.off.x * s.x, r.off.y * s.y, r.off.z * s.z};
      float acc[512]; uint16_t ids[512]; int n = 0;  // (bones gathered from the three)
      for (int k = 0; k < 3; ++k) {
        if (r.w[k] == 0.f) continue;
        for (auto [b, w] : hp.infl[r.r[k]]) {
          if (w <= 0.f) continue;
          int j = 0; while (j < n && ids[j] != b) ++j;
          if (j == n && n < 512) { ids[n] = b; acc[n++] = 0.f; }
          if (j < n) acc[j] += w * r.w[k];
        }
      }
      HumanInfl hi{}; for (auto &e : hi) e = {0, 0.f};
      for (int t = 0; t < 4; ++t) {
        int best = -1; for (int j = 0; j < n; ++j) if (acc[j] > 0.f && (best < 0 || acc[j] > acc[best])) best = j;
        if (best < 0) break;
        hi[t] = {ids[best], acc[best]}; acc[best] = -1.f;
      }
      infl[i] = hi;
    }
  }
};

// Materials of the bodies: textures loaded once per file (stb_image), on the device as one set
struct HumanMaterials {
  MaterialSet set;
  std::unordered_map<std::string, int> texByKey;
  std::vector<V3> texMean;  // each texture's mean color over its opaque texels (linear; a skin's: what its tint divides)
  // a texture: as is, or its brightness only (gray: tinted by the material's color), at most maxSide
  int texture(const std::string &path, bool gray, int maxSide = 2048, bool eyeWhites = false);
};

// Triangles in character space and the bounds
// The SDF figure's pose as joints (character space, after bowing; character.hpp buildCharacter fills it):
// what a MakeHuman body follows (HumanAssets::poseMats). [0] the x < 0 side, [1] x > 0
struct CharRig {
  V3 hip[2], knee[2], ankle[2], toe[2], sh[2], el[2], wr[2], hand[2];
  V3 across[2];  // the hand's knuckle line (its roll about the forearm)
  float hipY = 0.f, hipY0 = 0.f, bow = 0.f, nod = 0.f;  // the hips' height, and standing still; the bow and nod (radians, forward +)
  float curl[2] = {0.f, 0.f};                             // the fingers curled (radians at the knuckle: gripping)
  float face[8] = {};  // the expression (kFaceRig*): smile, mouth open, eyes wide, brows up, brows knit, blink; the gaze (radians: right, up)
};
enum { kFaceRigSmile, kFaceRigOpen, kFaceRigEyes, kFaceRigBrowUp, kFaceRigKnit, kFaceRigBlink, kFaceRigGazeX, kFaceRigGazeY };
// The face units used (the CC0 "faceunits01" pack: ARKit-style shapes for this base mesh)
static const char *const kHumanUnits[] = {"mouthSmileLeft", "mouthSmileRight", "cheekSquintLeft", "cheekSquintRight", "mouthFrownLeft", "mouthFrownRight",
                                          "jawOpen", "eyeWideLeft", "eyeWideRight", "eyeSquintLeft", "eyeSquintRight", "browInnerUp",
                                          "browOuterUpLeft", "browOuterUpRight", "browDownLeft", "browDownRight", "eyeBlinkLeft", "eyeBlinkRight"};
constexpr int kHumanUnitN = int(sizeof(kHumanUnits) / sizeof(kHumanUnits[0]));
inline std::vector<float> humanUnitWeights(const CharRig &r) {
  auto c = [](float x) { return std::fmin(std::fmax(x, 0.f), 1.f); };
  const float *f = r.face, sm = f[kFaceRigSmile], ey = f[kFaceRigEyes], bu = f[kFaceRigBrowUp], kn = f[kFaceRigKnit];
  const float w[kHumanUnitN] = {c(0.8f * sm), c(0.8f * sm), c(0.5f * sm), c(0.5f * sm), c(-0.8f * sm), c(-0.8f * sm),
                                c(1.6f * f[kFaceRigOpen]), c(1.5f * ey), c(1.5f * ey), c(-1.5f * ey), c(-1.5f * ey), c(1.5f * bu - kn),
                                c(1.2f * bu), c(1.2f * bu), c(-1.5f * bu + kn), c(-1.5f * bu + kn), c(f[kFaceRigBlink]), c(f[kFaceRigBlink])};
  return std::vector<float>(w, w + kHumanUnitN);
}

// Skinning on the GPU: each vertex at rest (morphed, scaled, MakeHuman's A pose) with its rest normal and
// up to four bones; each bone a 3x4 transform from rest to the pose (p' = R p + t)
struct HumanSkinVert { V3 p; float _a; V3 n; float _b; uint32_t b01, b23; float w[4]; };
struct HBoneM { V3 r0, r1, r2, t; };
static inline void humanSkinVert(const HBoneM *M, const HumanSkinVert &s, V3 &p, V3 &n) {
  p = {0, 0, 0}; n = {0, 0, 0};
  const uint32_t ids[4] = {s.b01 & 0xffffu, s.b01 >> 16, s.b23 & 0xffffu, s.b23 >> 16};
  for (int k = 0; k < 4; ++k) {
    const float w = s.w[k];
    if (w <= 0.f) continue;
    const HBoneM &m = M[ids[k]];
    p = p + (V3{dot(m.r0, s.p), dot(m.r1, s.p), dot(m.r2, s.p)} + m.t) * w;
    n = n + V3{dot(m.r0, s.n), dot(m.r1, s.n), dot(m.r2, s.n)} * w;
  }
}
inline std::vector<HBoneM> humanBoneMats(const HumanBones &B, float scale, V3 off) {
  std::vector<HBoneM> M(B.R.size());
  for (size_t b = 0; b < M.size(); ++b) {
    const HMat3 &R = B.R[b];
    M[b] = {R.r0, R.r1, R.r2, (B.headP[b] - R * B.head[b]) * scale + off};
  }
  return M;
}

struct HumanMesh {
  std::vector<Tri> tris; V3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
  std::vector<HumanSkinVert> sv;                  // every vertex, at rest
  std::vector<std::array<uint32_t, 3>> tv;        // each triangle's three (parallel to tris)
  int skinMat = -1;                               // the body's material
  std::vector<uint32_t> faceVerts;                // the vertices the face units move, and how ([unit][faceVerts], scaled)
  std::vector<V3> faceD;
};
// Add a skinned piece: P the rest positions (scaled), infl their bones; the triangles posed by M
inline void humanAddSkinned(HumanMesh &m, const std::vector<V3> &P, const std::vector<HumanInfl> &infl, const std::vector<HBoneM> &M,
                            const std::vector<float> &uv, const std::vector<std::array<int, 8>> &faces, int mat,
                            const std::vector<char> *skip = nullptr, const std::vector<int> *fmat = nullptr) {  // fmat: a material per face
  std::vector<V3> n(P.size(), V3{0, 0, 0});
  auto hidden = [&](const std::array<int, 8> &f) { if (!skip) return false; for (int c = 0; c < 4 && f[c] >= 0; ++c) if ((*skip)[f[c]]) return true; return false; };
  for (const auto &f : faces) {
    if (hidden(f)) continue;
    const int k = f[3] >= 0 ? 4 : 3;
    for (int a = 1; a + 1 < k; ++a) {
      const V3 fn = cross(P[f[a]] - P[f[0]], P[f[a + 1]] - P[f[0]]);
      for (int c : {0, a, a + 1}) n[f[c]] = n[f[c]] + fn;
    }
  }
  const uint32_t base = uint32_t(m.sv.size());
  std::vector<V3> pp(P.size()), pn(P.size());
  for (size_t i = 0; i < P.size(); ++i) {
    HumanSkinVert s{};
    s.p = P[i];
    const float l = dot(n[i], n[i]);
    s.n = l > 1e-20f ? n[i] * (1.f / std::sqrt(l)) : V3{0, 1, 0};
    float ws = 0.f; uint32_t id[4] = {0, 0, 0, 0};
    for (int k = 0; k < 4; ++k) { id[k] = infl[i][k].first; s.w[k] = std::fmax(infl[i][k].second, 0.f); ws += s.w[k]; }
    if (ws <= 0.f) s.w[0] = 1.f; else for (float &w : s.w) w /= ws;
    s.b01 = id[0] | (id[1] << 16); s.b23 = id[2] | (id[3] << 16);
    m.sv.push_back(s);
    humanSkinVert(M.data(), s, pp[i], pn[i]);
    const float ln = dot(pn[i], pn[i]);
    pn[i] = ln > 1e-20f ? pn[i] * (1.f / std::sqrt(ln)) : V3{0, 1, 0};
  }
  for (size_t fi = 0; fi < faces.size(); ++fi) {
    const auto &f = faces[fi];
    if (hidden(f)) continue;
    const int k = f[3] >= 0 ? 4 : 3;
    for (int a = 1; a + 1 < k; ++a) {
      const int id[3] = {f[0], f[a], f[a + 1]}, it[3] = {f[4], f[4 + a], f[5 + a]};
      Tri t;
      t.v0 = pp[id[0]]; t.v1 = pp[id[1]]; t.v2 = pp[id[2]];
      t.n0 = pn[id[0]]; t.n1 = pn[id[1]]; t.n2 = pn[id[2]];
      for (int c = 0; c < 3; ++c) if (it[c] >= 0 && size_t(2 * it[c] + 1) < uv.size()) { t.uv[2 * c] = uv[2 * it[c]]; t.uv[2 * c + 1] = 1.f - uv[2 * it[c] + 1]; }
      t.mat = fmat ? (*fmat)[fi] : mat;
      m.tris.push_back(t);
      m.tv.push_back({base + uint32_t(id[0]), base + uint32_t(id[1]), base + uint32_t(id[2])});
      for (V3 q : {t.v0, t.v1, t.v2}) {
        m.lo = {std::fmin(m.lo.x, q.x), std::fmin(m.lo.y, q.y), std::fmin(m.lo.z, q.z)};
        m.hi = {std::fmax(m.hi.x, q.x), std::fmax(m.hi.y, q.y), std::fmax(m.hi.z, q.z)};
      }
    }
  }
}

inline void humanAddTris(HumanMesh &m, const std::vector<V3> &P, const std::vector<float> &uv,
                         const std::vector<std::array<int, 8>> &faces, int mat, const std::vector<char> *skip = nullptr,
                         const std::vector<int> *vmat = nullptr) {  // vmat: a material per vertex (a face takes its first corner's)
  std::vector<V3> n(P.size(), V3{0, 0, 0});
  for (const auto &f : faces) {
    if (skip) { bool hid = false; for (int c = 0; c < 4 && f[c] >= 0; ++c) hid = hid || (*skip)[f[c]]; if (hid) continue; }
    const int k = f[3] >= 0 ? 4 : 3;
    for (int a = 1; a + 1 < k; ++a) {
      const V3 fn = cross(P[f[a]] - P[f[0]], P[f[a + 1]] - P[f[0]]);
      for (int c : {0, a, a + 1}) n[f[c]] = n[f[c]] + fn;
    }
  }
  for (const auto &f : faces) {
    if (skip) { bool hid = false; for (int c = 0; c < 4 && f[c] >= 0; ++c) hid = hid || (*skip)[f[c]]; if (hid) continue; }
    const int k = f[3] >= 0 ? 4 : 3;
    for (int a = 1; a + 1 < k; ++a) {
      const int id[3] = {f[0], f[a], f[a + 1]}, it[3] = {f[4], f[4 + a], f[5 + a]};
      Tri t;
      t.v0 = P[id[0]]; t.v1 = P[id[1]]; t.v2 = P[id[2]];
      auto nn = [&](int i) { const float l = dot(n[i], n[i]); return l > 1e-20f ? n[i] * (1.f / std::sqrt(l)) : V3{0, 1, 0}; };
      t.n0 = nn(id[0]); t.n1 = nn(id[1]); t.n2 = nn(id[2]);
      for (int c = 0; c < 3; ++c) if (it[c] >= 0 && size_t(2 * it[c] + 1) < uv.size()) { t.uv[2 * c] = uv[2 * it[c]]; t.uv[2 * c + 1] = 1.f - uv[2 * it[c] + 1]; }
      t.mat = vmat ? (*vmat)[f[0]] : mat;
      m.tris.push_back(t);
      for (V3 p : {t.v0, t.v1, t.v2}) {
        m.lo = {std::fmin(m.lo.x, p.x), std::fmin(m.lo.y, p.y), std::fmin(m.lo.z, p.z)};
        m.hi = {std::fmax(m.hi.x, p.x), std::fmax(m.hi.y, p.y), std::fmax(m.hi.z, p.z)};
      }
    }
  }
}

// The player's body on the GPU: rebuilt (host BVH, upload) when the look changes
// Uploads go through pinned host memory: a copy from ordinary (pageable) memory makes the CPU wait
// for the GPU, and a new body would stall the frame. One arena, reused once its last copy is done.
struct HumanStage {
  sycl::queue &q;
  uint8_t *buf = nullptr; size_t cap = 0, used = 0; sycl::event last; bool any = false;
  explicit HumanStage(sycl::queue &q_) : q(q_) {}
  ~HumanStage() { if (buf) sycl::free(buf, q); }
  void begin(size_t bytes) {
    if (any) last.wait();  // (the previous upload's copies: frames ago, done)
    if (bytes > cap) { if (buf) sycl::free(buf, q); cap = bytes + bytes / 4; buf = sycl::malloc_host<uint8_t>(cap, q); }
    used = 0;
  }
  void copy(void *dst, const void *src, size_t bytes) {
    if (!bytes) return;
    std::memcpy(buf + used, src, bytes);
    last = q.memcpy(dst, buf + used, bytes); any = true;
    used += (bytes + 63) & ~size_t(63);
  }
  static size_t room(size_t bytes) { return (bytes + 63) & ~size_t(63); }
};

// The materials and textures every body shares (one copy on the GPU; the textures only appended:
// only new ones sent, the buffer grown with room to spare)
struct HumanShared {
  sycl::queue &q;
  Material *mats = nullptr; TexInfo *texs = nullptr; uint32_t *texels = nullptr; size_t nMats = 0, nTexs = 0, nTexels = 0, capTexs = 0, capTexels = 0;
  HumanStage stage;
  explicit HumanShared(sycl::queue &q_) : q(q_), stage(q_) {}
  ~HumanShared() { for (void *p : {(void *)mats, (void *)texs, (void *)texels}) if (p) sycl::free(p, q); }
  // bytes it will stage (call before stage.begin)
  size_t bytes(const MaterialSet &s, bool texStaged = false) const {
    return HumanStage::room(texStaged || s.texels.size() > capTexels ? 0 : 4 * (s.texels.size() - std::min(nTexels, s.texels.size()))) +
           HumanStage::room(sizeof(TexInfo) * s.texs.size()) + HumanStage::room(sizeof(Material) * s.mats.size());
  }
  // texSrc: the texels [tex0, s.texels.size()) already in pinned memory (staged by a worker), or none
  void upload(const MaterialSet &s, const uint32_t *texSrc = nullptr, size_t tex0 = 0) {
    if (s.texels.size() > capTexels) {  // (grown past its room: a new buffer, everything sent; rare)
      q.wait();
      if (texels) sycl::free(texels, q);
      capTexels = std::max<size_t>(s.texels.size() * 3 / 2, size_t(256) << 20); texels = sycl::malloc_device<uint32_t>(capTexels, q);
      q.memcpy(texels, s.texels.data(), 4 * s.texels.size()).wait();
      nTexels = s.texels.size();
    } else if (s.texels.size() > nTexels) {
      if (texSrc && nTexels >= tex0) q.memcpy(texels + nTexels, texSrc + (nTexels - tex0), 4 * (s.texels.size() - nTexels));
      else stage.copy(texels + nTexels, s.texels.data() + nTexels, 4 * (s.texels.size() - nTexels));
      nTexels = s.texels.size();
    }
    if (s.texs.size() > capTexs) { q.wait(); if (texs) sycl::free(texs, q); capTexs = s.texs.size() + 256; texs = sycl::malloc_device<TexInfo>(capTexs, q); }
    stage.copy(texs, s.texs.data(), sizeof(TexInfo) * s.texs.size()); nTexs = s.texs.size();
    if (s.mats.size() > nMats) { q.wait(); if (mats) sycl::free(mats, q); nMats = s.mats.size() + 256; mats = sycl::malloc_device<Material>(nMats, q); }
    stage.copy(mats, s.mats.data(), sizeof(Material) * s.mats.size());
  }
  void into(HumanView &v) const { v.mats = mats; v.texs = texs; v.texels = texels; }
};

struct HumanGPU {
  sycl::queue &q;
  BVHNode *nodes = nullptr; TriPos *pos = nullptr, *prev = nullptr; Tri *tris = nullptr; size_t capT = 0, capN = 0;
  // skinning: the rest vertices, their posed positions and normals, each triangle's three, the bones;
  // the refit: each node's parent, the leaves, a counter per node
  HumanSkinVert *sv = nullptr; V3 *pp = nullptr, *pn = nullptr; uint32_t *tv = nullptr; HBoneM *bones = nullptr;
  int32_t *parent = nullptr; uint32_t *leaves = nullptr, *visits = nullptr;
  size_t nV = 0, nT = 0, nN = 0, nLeaves = 0, capV = 0, capL = 0, capB = 0;
  HBoneM *stageB = nullptr; uint32_t stageK = 0;
  uint32_t *faceV = nullptr; V3 *faceD = nullptr, *off = nullptr; float *unitW = nullptr, *stageW = nullptr; size_t nF = 0;  // pinned host copies of the bones, a ring of 8 (a copy from pageable memory waits for the GPU)
  explicit HumanGPU(sycl::queue &q_) : q(q_) {}
  ~HumanGPU() {
    for (void *p : {(void *)nodes, (void *)pos, (void *)prev, (void *)tris, (void *)sv, (void *)pp, (void *)pn, (void *)tv,
                    (void *)bones, (void *)parent, (void *)leaves, (void *)visits, (void *)stageB, (void *)faceV, (void *)faceD, (void *)off,
                    (void *)unitW, (void *)stageW}) if (p) sycl::free(p, q);
  }
  // Last frame's triangles kept (call once a frame the body is drawn, before posing it): the
  // denoiser and upscaler follow each hit point to where it was (humanHit's prevOut)
  void keepPrev() { if (nT && prev) q.memcpy(prev, pos, sizeof(TriPos) * nT); }
  // Pose the body: skin every vertex, remake the triangles, refit the BVH (its shape stays the build's)
  void pose(const std::vector<HBoneM> &M, const std::vector<float> &W) {
    if (!nV || M.empty()) return;
    if (M.size() > capB) {
      q.wait();
      if (bones) sycl::free(bones, q);
      if (stageB) sycl::free(stageB, q);
      capB = M.size(); bones = sycl::malloc_device<HBoneM>(capB, q); stageB = sycl::malloc_host<HBoneM>(8 * capB, q);
    }
    HBoneM *st = stageB + capB * (stageK++ & 7u);  // (8 frames back: long done)
    std::memcpy(st, M.data(), sizeof(HBoneM) * M.size());
    q.memcpy(bones, st, sizeof(HBoneM) * M.size());
    q.memset(visits, 0, sizeof(uint32_t) * nN);
    if (nF && W.size() == size_t(kHumanUnitN)) {  // the expression: each face vertex moved by the units' blend
      float *sw = stageW + kHumanUnitN * ((stageK - 1u) & 7u);
      std::memcpy(sw, W.data(), sizeof(float) * kHumanUnitN);
      q.memcpy(unitW, sw, sizeof(float) * kHumanUnitN);
      const uint32_t *FV = faceV; const V3 *FD = faceD; const float *UW = unitW; V3 *O = off; const size_t F = nF;
      q.parallel_for(sycl::range<1>(F), [=](sycl::id<1> f) {
        V3 d{0, 0, 0};
        for (int u = 0; u < kHumanUnitN; ++u) { const float w = UW[u]; if (w > 0.f) d = d + FD[u * F + f] * w; }
        O[FV[f]] = d;
      });
    }
    const HumanSkinVert *S = sv; const HBoneM *Bm = bones; V3 *P = pp, *N = pn; const V3 *O = off;
    q.parallel_for(sycl::range<1>(nV), [=](sycl::id<1> i) {
      HumanSkinVert s = S[i]; s.p = s.p + O[i];
      V3 p, n; humanSkinVert(Bm, s, p, n);
      const float l = dot(n, n);
      P[i] = p; N[i] = l > 1e-20f ? n * sycl::rsqrt(l) : V3{0, 1, 0};
    });
    const uint32_t *T = tv; TriPos *TP = pos; Tri *TR = tris;
    q.parallel_for(sycl::range<1>(nT), [=](sycl::id<1> k) {
      const uint32_t a = T[3 * k], b = T[3 * k + 1], c = T[3 * k + 2];
      const V3 v0 = P[a], v1 = P[b], v2 = P[c];
      TriPos &tp = TP[k]; tp.v0 = v0; tp.e1 = v1 - v0; tp.e2 = v2 - v0;
      Tri &t = TR[k]; t.v0 = v0; t.v1 = v1; t.v2 = v2; t.n0 = N[a]; t.n1 = N[b]; t.n2 = N[c];
    });
    BVHNode *Nd = nodes; const int32_t *Pa = parent; const uint32_t *Lf = leaves; uint32_t *Vi = visits;
    q.parallel_for(sycl::range<1>(nLeaves), [=](sycl::id<1> l) {
      uint32_t node = Lf[l];
      {
        const BVHNode n = Nd[node];
        V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        for (uint32_t i = 0; i < n.count; ++i) {
          const TriPos &tp = TP[n.leftFirst + i];
          for (V3 q3 : {tp.v0, tp.v0 + tp.e1, tp.v0 + tp.e2}) { lo = vmin(lo, q3); hi = vmax(hi, q3); }
        }
        Nd[node].bmin = lo; Nd[node].bmax = hi;
      }
      // up the tree: the second child to finish fits its parent
      while (true) {
        const int32_t p = Pa[node];
        if (p < 0) break;
        sycl::atomic_ref<uint32_t, sycl::memory_order::acq_rel, sycl::memory_scope::device, sycl::access::address_space::global_space> cnt(Vi[p]);
        if (cnt.fetch_add(1u) == 0u) break;
        const uint32_t c = Nd[p].leftFirst;
        Nd[p].bmin = vmin(Nd[c].bmin, Nd[c + 1].bmin); Nd[p].bmax = vmax(Nd[c].bmax, Nd[c + 1].bmax);
        node = uint32_t(p);
      }
    });
  }
  // The CPU half of an upload (a worker thread can do it): the BVH, the triangles in its order, the
  // skinning's tables
  struct Prepared {
    MeshHost mh; std::vector<TriPos> tp; std::vector<uint32_t> tvl, lv; std::vector<int32_t> par;
    std::vector<HumanSkinVert> sv; std::vector<uint32_t> faceVerts; std::vector<V3> faceD; V3 lo, hi; int skinMat = -1;
    // staged (stagePinned, on the worker): every array and the new texels [tex0, tex1) in pinned memory, at these offsets
    const uint8_t *blob = nullptr; size_t off[10] = {}; size_t tex0 = 0, tex1 = 0;
    const void *src(int k) const;
    size_t bytes(int k) const;
  };
  // Copy everything to be sent into pinned memory (*buf, grown as needed): the main thread then only queues copies
  static void stagePinned(Prepared &P, const MaterialSet &ms, size_t tex0, sycl::queue &q, uint8_t *&buf, size_t &cap) {
    P.tex0 = tex0; P.tex1 = ms.texels.size();
    size_t total = 0, at[10];
    for (int k = 0; k < 10; ++k) { at[k] = total; total += HumanStage::room(P.bytes(k)); }
    if (total > cap) { if (buf) sycl::free(buf, q); cap = total + total / 4; buf = sycl::malloc_host<uint8_t>(cap, q); }
    for (int k = 0; k < 10; ++k) { P.off[k] = at[k]; if (P.bytes(k)) std::memcpy(buf + at[k], k == 9 ? (const void *)(ms.texels.data() + tex0) : P.src(k), P.bytes(k)); }
    P.blob = buf;
  }
  static Prepared prepare(const HumanMesh &hm, const MaterialSet &ms) {
    Prepared P; MeshHost &mh = P.mh; mh.tris = hm.tris;
    std::vector<uint32_t> order;
    buildBVH(mh, order);
    P.tp.resize(mh.tris.size());
    for (size_t i = 0; i < mh.tris.size(); ++i) {
      const Tri &t = mh.tris[i];
      P.tp[i] = {t.v0, ms.mats[t.mat].alphaTested() ? 1.f : 0.f, t.v1 - t.v0, 0.f, t.v2 - t.v0, 0.f};
    }
    const size_t nT = mh.tris.size(), nN = mh.nodes.size();
    P.tvl.resize(3 * nT);
    for (size_t k = 0; k < nT; ++k) for (int c = 0; c < 3; ++c) P.tvl[3 * k + c] = hm.tv[order[k]][c];
    P.par.assign(nN, -1);
    for (size_t i = 0; i < nN; ++i) {
      const BVHNode &n = mh.nodes[i];
      if (n.count > 0) P.lv.push_back(uint32_t(i));
      else { P.par[n.leftFirst] = int32_t(i); P.par[n.leftFirst + 1] = int32_t(i); }
    }
    P.sv = hm.sv; P.faceVerts = hm.faceVerts; P.faceD = hm.faceD; P.lo = hm.lo; P.hi = hm.hi; P.skinMat = hm.skinMat;
    return P;
  }
  HumanView upload(const HumanMesh &hm, const MaterialSet &ms, HumanShared &sh) { return upload(prepare(hm, ms), ms, sh); }
  // (the caller makes sure nothing in flight still reads this body's buffers: a body replaced)
  HumanView upload(const Prepared &P, const MaterialSet &ms, HumanShared &sh) {
    const MeshHost &mh = P.mh; const std::vector<TriPos> &tp = P.tp;
    nV = P.sv.size(); nT = mh.tris.size(); nN = mh.nodes.size(); nLeaves = P.lv.size(); nF = P.faceVerts.size();
    using S = HumanStage;
    const bool pinned = P.blob != nullptr;
    sh.stage.begin(pinned ? sh.bytes(ms, true) : sh.bytes(ms) + S::room(sizeof(BVHNode) * nN) + S::room(sizeof(TriPos) * nT) + S::room(sizeof(Tri) * nT) +
                   S::room(sizeof(HumanSkinVert) * nV) + S::room(4 * nF) + S::room(sizeof(V3) * P.faceD.size()) +
                   S::room(4 * P.tvl.size()) + S::room(4 * nN) + S::room(4 * nLeaves));
    if (pinned) sh.upload(ms, (const uint32_t *)(P.blob + P.off[9]), P.tex0); else sh.upload(ms);
    if (nT > capT) {
      for (void *p : {(void *)pos, (void *)prev, (void *)tris}) if (p) sycl::free(p, q);
      capT = nT; pos = sycl::malloc_device<TriPos>(capT, q); prev = sycl::malloc_device<TriPos>(capT, q); tris = sycl::malloc_device<Tri>(capT, q);
    }
    if (nN > capN) { if (nodes) sycl::free(nodes, q); capN = nN; nodes = sycl::malloc_device<BVHNode>(capN, q); }
    if (nV > capV) {
      for (void *p : {(void *)sv, (void *)pp, (void *)pn, (void *)off}) if (p) sycl::free(p, q);
      capV = nV; sv = sycl::malloc_device<HumanSkinVert>(capV, q); pp = sycl::malloc_device<V3>(capV, q); pn = sycl::malloc_device<V3>(capV, q);
      off = sycl::malloc_device<V3>(capV, q);
    }
    if (nN > capL) {
      for (void *p : {(void *)parent, (void *)leaves, (void *)visits}) if (p) sycl::free(p, q);
      capL = nN; parent = sycl::malloc_device<int32_t>(capL, q); leaves = sycl::malloc_device<uint32_t>(capL, q); visits = sycl::malloc_device<uint32_t>(capL, q);
    }
    for (void *p : {(void *)tv, (void *)faceV, (void *)faceD}) if (p) sycl::free(p, q);
    tv = sycl::malloc_device<uint32_t>(std::max<size_t>(P.tvl.size(), 1), q);
    faceV = nF ? sycl::malloc_device<uint32_t>(nF, q) : nullptr; faceD = nF ? sycl::malloc_device<V3>(P.faceD.size(), q) : nullptr;
    if (!unitW) { unitW = sycl::malloc_device<float>(kHumanUnitN, q); stageW = sycl::malloc_host<float>(8 * kHumanUnitN, q); }
    void *dst[9] = {nodes, pos, tris, sv, faceV, faceD, tv, parent, leaves};
    for (int k = 0; k < 9; ++k) {
      if (!P.bytes(k)) continue;
      if (pinned) q.memcpy(dst[k], P.blob + P.off[k], P.bytes(k));
      else sh.stage.copy(dst[k], P.src(k), P.bytes(k));
    }
    q.memset(off, 0, sizeof(V3) * nV);  // (the expression's offsets: none till posed)
    q.memcpy(prev, pos, sizeof(TriPos) * nT);
    HumanView v{};
    v.nodes = nodes; v.pos = pos; v.prev = prev; v.tris = tris; v.lo = P.lo; v.hi = P.hi;
    sh.into(v); v.on = 1; v.skinMat = P.skinMat;
    return v;
  }
};

inline const void *HumanGPU::Prepared::src(int k) const {
  switch (k) {
    case 0: return mh.nodes.data(); case 1: return tp.data(); case 2: return mh.tris.data(); case 3: return sv.data();
    case 4: return faceVerts.data(); case 5: return faceD.data(); case 6: return tvl.data(); case 7: return par.data(); default: return lv.data();
  }
}
inline size_t HumanGPU::Prepared::bytes(int k) const {
  switch (k) {
    case 0: return sizeof(BVHNode) * mh.nodes.size(); case 1: return sizeof(TriPos) * tp.size(); case 2: return sizeof(Tri) * mh.tris.size();
    case 3: return sizeof(HumanSkinVert) * sv.size(); case 4: return 4 * faceVerts.size(); case 5: return sizeof(V3) * faceD.size();
    case 6: return 4 * tvl.size(); case 7: return 4 * par.size(); case 8: return 4 * lv.size(); default: return 4 * (tex1 - tex0);
  }
}

// Several bodies posed at once: one copy (every body's bones, expression and buffers) and four
// launches over all of them, not five small submissions a body (those cost ~0.25 ms of GPU
// time a body, mostly gaps between tiny kernels). A work-item finds its body by its range.
struct HumanPoser {
  struct Job {
    const HumanSkinVert *sv; V3 *pp, *pn, *off; const uint32_t *tv; TriPos *pos; Tri *tris;
    BVHNode *nodes; const int32_t *parent; const uint32_t *leaves; uint32_t *visits; const uint32_t *faceV; const V3 *faceD;
    uint32_t nV, nT, nN, nF, nLeaves, bone0;
    uint32_t s0, s1, s2, s3;  // where the body starts in each launch: faces and node counters, vertices, triangles, leaves
  };
  static constexpr int kMax = kHumanSlots, kBones = 256;  // (bones a body: the default skeleton's 163)
  struct Upload { Job jobs[kMax]; float w[kMax][kHumanUnitN]; int n, _p[3]; HBoneM bones[kMax * kBones]; };  // (n before the bones: the copy stops after the last body's)
  sycl::queue &q;
  Upload *dev = nullptr, *stage = nullptr; uint32_t ring = 0;
  explicit HumanPoser(sycl::queue &q_) : q(q_) {
    dev = sycl::malloc_device<Upload>(1, q); stage = sycl::malloc_host<Upload>(8, q);
  }
  ~HumanPoser() { if (dev) sycl::free(dev, q); if (stage) sycl::free(stage, q); }
  void pose(HumanGPU *const *g, const std::vector<HBoneM> *M, const std::vector<float> *W, int n) {
    Upload &u = stage[ring++ & 7u];  // (8 frames back: long done)
    uint32_t s[4] = {0, 0, 0, 0}; int m = 0;
    for (int b = 0; b < n && m < kMax; ++b) {
      const HumanGPU &h = *g[b];
      if (!h.nV || M[b].empty() || M[b].size() > size_t(kBones)) continue;
      Job &j = u.jobs[m];
      j = Job{h.sv, h.pp, h.pn, h.off, h.tv, h.pos, h.tris, h.nodes, h.parent, h.leaves, h.visits, h.faceV, h.faceD,
              uint32_t(h.nV), uint32_t(h.nT), uint32_t(h.nN), uint32_t(W[b].size() == size_t(kHumanUnitN) ? h.nF : 0), uint32_t(h.nLeaves),
              uint32_t(m * kBones), s[0], s[1], s[2], s[3]};
      std::memcpy(u.bones + m * kBones, M[b].data(), sizeof(HBoneM) * M[b].size());
      for (int k = 0; k < kHumanUnitN; ++k) u.w[m][k] = j.nF ? W[b][size_t(k)] : 0.f;
      s[0] += std::max(j.nF, j.nN); s[1] += j.nV; s[2] += j.nT; s[3] += j.nLeaves;
      ++m;
    }
    if (!m) return;
    u.n = m;
    q.memcpy(dev, &u, offsetof(Upload, bones) + sizeof(HBoneM) * size_t(m) * kBones);
    const Upload *U = dev;
    auto find = [](const Upload *U, uint32_t i, int which) {  // the body whose range holds i
      int b = 0;
      for (int k = 1; k < U->n; ++k) { const Job &j = U->jobs[k]; if ((which == 0 ? j.s0 : which == 1 ? j.s1 : which == 2 ? j.s2 : j.s3) <= i) b = k; }
      return b;
    };
    // the expression (each face vertex moved by the units' blend); the refit's counters cleared
    q.parallel_for(sycl::range<1>(s[0]), [=](sycl::id<1> id) {
      const uint32_t i = uint32_t(id[0]); const int b = find(U, i, 0); const Job &j = U->jobs[b]; const uint32_t f = i - j.s0;
      if (f < j.nN) j.visits[f] = 0u;
      if (f < j.nF) {
        V3 d{0, 0, 0};
        for (int k = 0; k < kHumanUnitN; ++k) { const float w = U->w[b][k]; if (w > 0.f) d = d + j.faceD[k * j.nF + f] * w; }
        j.off[j.faceV[f]] = d;
      }
    });
    q.parallel_for(sycl::range<1>(s[1]), [=](sycl::id<1> id) {
      const uint32_t i = uint32_t(id[0]); const int b = find(U, i, 1); const Job &j = U->jobs[b]; const uint32_t v = i - j.s1;
      HumanSkinVert sv = j.sv[v]; sv.p = sv.p + j.off[v];
      V3 p, nn; humanSkinVert(U->bones + j.bone0, sv, p, nn);
      const float l = dot(nn, nn);
      j.pp[v] = p; j.pn[v] = l > 1e-20f ? nn * sycl::rsqrt(l) : V3{0, 1, 0};
    });
    q.parallel_for(sycl::range<1>(s[2]), [=](sycl::id<1> id) {
      const uint32_t i = uint32_t(id[0]); const Job &j = U->jobs[find(U, i, 2)]; const uint32_t k = i - j.s2;
      const uint32_t a = j.tv[3 * k], b = j.tv[3 * k + 1], c = j.tv[3 * k + 2];
      const V3 v0 = j.pp[a], v1 = j.pp[b], v2 = j.pp[c];
      TriPos &tp = j.pos[k]; tp.v0 = v0; tp.e1 = v1 - v0; tp.e2 = v2 - v0;
      Tri &t = j.tris[k]; t.v0 = v0; t.v1 = v1; t.v2 = v2; t.n0 = j.pn[a]; t.n1 = j.pn[b]; t.n2 = j.pn[c];
    });
    q.parallel_for(sycl::range<1>(s[3]), [=](sycl::id<1> id) {
      const uint32_t i = uint32_t(id[0]); const Job &j = U->jobs[find(U, i, 3)];
      BVHNode *Nd = j.nodes; const TriPos *TP = j.pos;
      uint32_t node = j.leaves[i - j.s3];
      {
        const BVHNode nd = Nd[node];
        V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        for (uint32_t t = 0; t < nd.count; ++t) {
          const TriPos &tp = TP[nd.leftFirst + t];
          for (V3 q3 : {tp.v0, tp.v0 + tp.e1, tp.v0 + tp.e2}) { lo = vmin(lo, q3); hi = vmax(hi, q3); }
        }
        Nd[node].bmin = lo; Nd[node].bmax = hi;
      }
      while (true) {  // up the tree: the second child to finish fits its parent
        const int32_t p = j.parent[node];
        if (p < 0) break;
        sycl::atomic_ref<uint32_t, sycl::memory_order::acq_rel, sycl::memory_scope::device, sycl::access::address_space::global_space> cnt(j.visits[p]);
        if (cnt.fetch_add(1u) == 0u) break;
        const uint32_t c = Nd[p].leftFirst;
        Nd[p].bmin = vmin(Nd[c].bmin, Nd[c + 1].bmin); Nd[p].bmax = vmax(Nd[c].bmax, Nd[c + 1].bmax);
        node = uint32_t(p);
      }
    });
  }
};

// ---- textures --------------------------------------------------------------------------
#include <stb_image.h>
inline int HumanMaterials::texture(const std::string &path, bool gray, int maxSide, bool eyeWhites) {
  const std::string key = path + (gray ? "|g" : "") + (eyeWhites ? "|e" : "");
  if (auto it = texByKey.find(key); it != texByKey.end()) return it->second;
  int w = 0, h = 0, ch = 0;
  unsigned char *px = stbi_load(path.c_str(), &w, &h, &ch, 4);
  if (!px) { fprintf(stderr, "human: no texture %s\n", path.c_str()); texByKey[key] = -1; return -1; }
  std::vector<uint8_t> img(px, px + size_t(w) * h * 4);
  stbi_image_free(px);
  while (std::max(w, h) > maxSide) {  // halve (box filter)
    const int w2 = w / 2, h2 = h / 2;
    std::vector<uint8_t> o(size_t(w2) * h2 * 4);
    for (int y = 0; y < h2; ++y) for (int x = 0; x < w2; ++x) for (int c = 0; c < 4; ++c)
      o[(size_t(y) * w2 + x) * 4 + c] = uint8_t((img[((2 * y) * size_t(w) + 2 * x) * 4 + c] + img[((2 * y) * size_t(w) + 2 * x + 1) * 4 + c] +
                                                 img[((2 * y + 1) * size_t(w) + 2 * x) * 4 + c] + img[((2 * y + 1) * size_t(w) + 2 * x + 1) * 4 + c] + 2) / 4);
    img.swap(o); w = w2; h = h2;
  }
  if (gray) {  // brightness only, its (linear) mean over the opaque texels at 0.5: the material's color x 2 is the mean color
    auto lin = [](float c) { return c * c * std::sqrt(c); };  // (as srgbToLinear)
    double sum = 0; size_t n = 0;
    for (size_t i = 0; i < size_t(w) * h; ++i) {
      if (img[4 * i + 3] < 128) continue;
      sum += lin((0.3f * img[4 * i] + 0.59f * img[4 * i + 1] + 0.11f * img[4 * i + 2]) / 255.f); ++n;
    }
    const float mean = n ? float(sum / double(n)) : 0.25f, k = 0.5f / std::max(mean, 1e-3f);
    for (size_t i = 0; i < size_t(w) * h; ++i) {
      // (contrast halved about the mean: folds and seams stay, printed stripes and logos fade)
      const float L = std::clamp(0.5f + 0.5f * (lin((0.3f * img[4 * i] + 0.59f * img[4 * i + 1] + 0.11f * img[4 * i + 2]) / 255.f) * k - 0.5f), 0.f, 1.f);
      const uint8_t g = uint8_t(std::pow(L, 0.4f) * 255.f + 0.5f);
      img[4 * i] = img[4 * i + 1] = img[4 * i + 2] = g;
    }
  }
  if (eyeWhites)  // an eye texture's whites (bright, hardly colored) lifted: they're a mid grey (0.24 linear), real sclera nearer 0.6
    for (size_t i = 0; i < size_t(w) * h; ++i) {
      uint8_t *q = &img[4 * i];
      const int mx = std::max({q[0], q[1], q[2]}), mn = std::min({q[0], q[1], q[2]});
      const float white = std::clamp((mx - 90) / 50.f, 0.f, 1.f) * std::clamp(1.f - (mx - mn) / 40.f, 0.f, 1.f);
      for (int c = 0; c < 3; ++c) q[c] = uint8_t(std::min(255.f, q[c] * (1.f + 0.42f * white)));
    }
  {  // its mean color (linear, as the renderer reads it), over the opaque texels
    auto lin = [](float c) { return c * c * std::sqrt(c); };
    double m[3] = {0, 0, 0}; size_t n = 0;
    for (size_t i = 0; i < size_t(w) * h; i += 7) {
      if (img[4 * i + 3] < 128) continue;
      for (int c = 0; c < 3; ++c) m[c] += lin(img[4 * i + c] / 255.f);
      ++n;
    }
    const int id = set.addTexture(w, h, img.data());
    texMean.resize(set.texs.size(), V3{0.5f, 0.5f, 0.5f});
    if (n) texMean[size_t(id)] = V3{float(m[0] / n), float(m[1] / n), float(m[2] / n)};
    texByKey[key] = id;
    return id;
  }
}

// ---- a whole person ----------------------------------------------------------------------
// What to wear and how to look (asset names under the system pack; colors linear)
struct HumanLook {
  HumanShape shape;
  float height = 1.75f;
  std::string skin = "young_caucasian_male"; V3 skinTint{1, 1, 1};
  V3 skinColor{-1, -1, -1};  // (if set: the skin's mean color wanted, linear: the tint is it over the texture's own mean)
  std::string eyes = "brown";
  std::string hair; V3 hairColor{0.1f, 0.07f, 0.05f};
  std::string brows = "eyebrow001", lashes = "eyelashes01";
  float browDense = 1.f;  // the brows: 0 none, 1 as the hair's color, up to 1.8 darker and thicker
  float freckles = 0.f, blush = 0.f; int mole = 0;  // painted on the skin (paintedSkin): character.hpp's skin detail
  float glow = 0.f;  // skin, hair and brows give light: their color x this (wavefront.hpp: carried as a negative metallic)
  // what's worn: clothes/<dir>/<dir>.mhclo in the system assets, or (dir with a '/') <dir>.mhclo under the assets' root;
  // tint: the texture's brightness x top (pieces on the legs: bottom); flat: the color alone (a printed pattern
  // that would show through); part: 0 all of it, 1 only its top (a shirt from a whole outfit), 2 only its bottom
  struct Wear { std::string dir; V3 top, bottom; bool tint; int part = 0; bool flat = false; bool over = false; bool rigid = false; };  // over: worn over the others (a top); rigid: moves as one piece (attachRigid)
  std::vector<Wear> clothes;
  std::vector<std::pair<std::string, float>> targets;  // shape targets from the packs (<path>.target under the root) at a strength
};

// One body's own: its morphed rest shape (unscaled) and scale, its bones' heads, its standing pose
struct HumanBody { std::vector<V3> rest; float restScale = 1.f; std::vector<V3> restHeads; HumanBones stand; float floor = 0.f; };  // floor: raised (metres) to stand on its soles

struct HumanAssets {
  // A tail, horns, wings (rigid items): every vertex moves as the point where the item meets the body does (its
  // vertex nearest the skin), by the trunk's and head's bones only. Each vertex's own weights come from the
  // three body vertices nearest it, so a tail hanging behind the thighs went with whichever leg was nearer.
  // A skin texture with freckles, rosy cheeks and a beauty mark painted on (character.hpp's skin detail, as the
  // figures' shader paints them: scene.hpp). Places are found on the body in 3D, about the eyes (x across, y up, in
  // eye spacings), and painted through the mesh's texture coordinates. One copy for each skin and (rounded) detail
  // (every body shares the texture layout, so the first body's places serve the rest)
  int paintedSkin(int baseTex, const std::vector<V3> &v, float freckles, float blush, int mole) {
    if (baseTex < 0 || size_t(baseTex) >= mats.set.texs.size()) return baseTex;
    const int fq = int(std::lround(std::clamp(freckles, 0.f, 1.f) * 4.f)), bq = int(std::lround(std::clamp(blush, 0.f, 1.f) * 5.f));
    if (!fq && !bq && mole <= 0) return baseTex;
    char key[64]; snprintf(key, sizeof key, "paint %d %d %d %d", baseTex, fq, bq, mole);
    if (auto it = mats.texByKey.find(key); it != mats.texByKey.end()) return it->second;
    auto bi = [&](const char *n) { auto it = pack.boneByName.find(n); return it == pack.boneByName.end() ? -1 : it->second; };
    const int eL = bi("eye.L"), eR = bi("eye.R");
    if (eL < 0 || eR < 0) return baseTex;
    const V3 EL = humanJoint(pack, v, pack.bones[size_t(eL)].head), ER = humanJoint(pack, v, pack.bones[size_t(eR)].head);
    const V3 mid = (EL + ER) * 0.5f; const float s = len(EL - ER);
    if (s < 1e-4f) return baseTex;
    const V3 ax = norm(EL - ER), ay{0, 1, 0}, az = norm(cross(ax, ay));  // (az: out of the face, checked below)
    const TexInfo ti = mats.set.texs[size_t(baseTex)];
    const int W = ti.w, H = ti.h;
    std::vector<uint32_t> px(mats.set.texels.begin() + ti.offset, mats.set.texels.begin() + ti.offset + size_t(W) * H);
    const float fr = fq / 4.f, bl = bq / 5.f;
    auto hash = [](int x, int y, int z) { uint32_t h = uint32_t(x) * 73856093u ^ uint32_t(y) * 19349663u ^ uint32_t(z) * 83492791u; h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15; return (h & 0xffffu) / 65535.f; };
    auto noise = [&](V3 q) {  // value noise, cells of one unit
      const float fx = std::floor(q.x), fy = std::floor(q.y), fz = std::floor(q.z);
      const int x = int(fx), y = int(fy), z = int(fz);
      float tx = q.x - fx, ty = q.y - fy, tz = q.z - fz;
      tx = tx * tx * (3 - 2 * tx); ty = ty * ty * (3 - 2 * ty); tz = tz * tz * (3 - 2 * tz);
      auto L = [](float a, float b, float t) { return a + (b - a) * t; };
      return L(L(L(hash(x, y, z), hash(x + 1, y, z), tx), L(hash(x, y + 1, z), hash(x + 1, y + 1, z), tx), ty),
               L(L(hash(x, y, z + 1), hash(x + 1, y, z + 1), tx), L(hash(x, y + 1, z + 1), hash(x + 1, y + 1, z + 1), tx), ty), tz);
    };
    auto sstep = [](float a, float b, float x) { const float t = std::clamp((x - a) / (b - a), 0.f, 1.f); return t * t * (3 - 2 * t); };
    auto blob = [](float x, float y, float r) { return std::exp(-(x * x + y * y) / (2 * r * r)); };
    const float mx = mole == 1 ? 0.85f : mole == 2 ? 0.3f : -0.28f, my = mole == 1 ? -1.0f : mole == 2 ? -0.98f : -2.0f;
    // is az out of the face? (the nose: the skin's most forward point near the middle)
    float fwd = 0.f;
    for (const V3 &p : v) { const V3 d = p - mid; if (std::fabs(dot(d, ax)) < 0.3f * s && std::fabs(dot(d, ay) + 0.6f * s) < 0.4f * s) fwd += dot(d, az); }
    const V3 out = fwd >= 0.f ? az : az * -1.f;
    auto paint = [&](V3 p, uint32_t &t) {
      const V3 d = (p - mid) * (1.f / s);
      const float x = dot(d, ax), y = dot(d, ay), ax_ = std::fabs(x);
      float r = float(t & 255u), g = float((t >> 8) & 255u), b = float((t >> 16) & 255u);
      auto mixc = [&](float kr, float kg, float kb, float a) { r += (r * kr - r) * a; g += (g * kg - g) * a; b += (b * kb - b) * a; };
      if (bl > 0.f) mixc(1.f, 0.72f, 0.74f, 0.6f * bl * blob(ax_ - 0.78f, y + 0.8f, 0.34f));
      if (fr > 0.f) {
        const float zone = std::fmin(blob(ax_ - 0.65f, y + 0.6f, 0.45f) + 0.8f * blob(x, y + 0.45f, 0.25f), 1.f);
        if (zone > 0.02f) {
          const float sp = 0.75f * noise(p * (1.f / (0.03f * s))) + 0.25f * noise(p * (1.f / (0.012f * s)) + V3{7, 3, 1});
          const float spot = sstep(0.8f - 0.16f * fr * zone, 0.86f - 0.16f * fr * zone, sp) * zone;
          mixc(0.8f, 0.64f, 0.54f, (0.35f + 0.35f * fr) * spot);
        }
      }
      if (mole > 0) { const float dm = std::sqrt((x - mx) * (x - mx) + (y - my) * (y - my)); mixc(0.32f, 0.22f, 0.18f, 0.9f * sstep(0.065f, 0.04f, dm)); }
      auto q = [](float c) { return uint32_t(std::clamp(c + 0.5f, 0.f, 255.f)); };
      t = q(r) | q(g) << 8 | q(b) << 16 | (t & 0xff000000u);
    };
    for (const auto &f : pack.faces) {
      if (f.part != kHumanSkin) continue;
      const int k = f.v[3] >= 0 ? 4 : 3;
      bool near = false;
      for (int c = 0; c < k; ++c) { const V3 d = v[size_t(f.v[c])] - mid; if (len(d) < 3.f * s && dot(d, out) > -0.6f * s) near = true; }
      if (!near) continue;
      const V3 fn = cross(v[size_t(f.v[1])] - v[size_t(f.v[0])], v[size_t(f.v[2])] - v[size_t(f.v[0])]);
      if (dot(norm(fn), out) < 0.15f && dot(norm(fn), out) > -0.15f) continue;  // (faces seen edge on: the sides of the head)
      for (int a = 1; a + 1 < k; ++a) {
        const int c3[3] = {0, a, a + 1};
        V3 P[3]; float U[3], Vv[3]; bool ok = true;
        for (int i = 0; i < 3; ++i) {
          const int vi = f.v[c3[i]], tt = f.t[c3[i]];
          if (tt < 0 || size_t(2 * tt + 1) >= pack.uv.size()) { ok = false; break; }
          P[i] = v[size_t(vi)]; U[i] = pack.uv[2 * size_t(tt)] * W; Vv[i] = (1.f - pack.uv[2 * size_t(tt) + 1]) * H;
        }
        if (!ok) continue;
        const float den = (Vv[1] - Vv[2]) * (U[0] - U[2]) + (U[2] - U[1]) * (Vv[0] - Vv[2]);
        if (std::fabs(den) < 1e-8f) continue;
        const int x0 = std::max(0, int(std::floor(std::min({U[0], U[1], U[2]}))) - 1), x1 = std::min(W - 1, int(std::ceil(std::max({U[0], U[1], U[2]}))) + 1);
        const int y0 = std::max(0, int(std::floor(std::min({Vv[0], Vv[1], Vv[2]}))) - 1), y1 = std::min(H - 1, int(std::ceil(std::max({Vv[0], Vv[1], Vv[2]}))) + 1);
        for (int y = y0; y <= y1; ++y)
          for (int x = x0; x <= x1; ++x) {
            const float X = x + 0.5f, Y = y + 0.5f;
            const float w0 = ((Vv[1] - Vv[2]) * (X - U[2]) + (U[2] - U[1]) * (Y - Vv[2])) / den;
            const float w1 = ((Vv[2] - Vv[0]) * (X - U[2]) + (U[0] - U[2]) * (Y - Vv[2])) / den, w2 = 1.f - w0 - w1;
            const float e = -0.6f / std::sqrt(std::fabs(den));  // (a texel's width over the edges: no seams)
            if (w0 < e || w1 < e || w2 < e) continue;
            paint(P[0] * w0 + P[1] * w1 + P[2] * w2, px[size_t(y) * W + x]);
          }
      }
    }
    std::vector<uint8_t> rgba(size_t(W) * H * 4);
    for (size_t i = 0; i < px.size(); ++i) for (int c = 0; c < 4; ++c) rgba[4 * i + size_t(c)] = uint8_t(px[i] >> (8 * c));
    const int id = mats.set.addTexture(W, H, rgba.data());
    mats.texMean.resize(mats.set.texs.size(), V3{0.5f, 0.5f, 0.5f});
    mats.texMean[size_t(id)] = mats.texMean[size_t(baseTex)];  // (the tint matches the skin's own color, unpainted)
    mats.texByKey[key] = id;
    return id;
  }
  void attachRigid(const HumanProxy &px, std::vector<HumanInfl> &infl) const {
    if (infl.empty()) return;
    size_t a = 0;
    for (size_t i = 1; i < px.refs.size(); ++i) if (len(px.refs[i].off) < len(px.refs[a].off)) a = i;
    auto limb = [&](uint16_t b) {
      const std::string &n = pack.bones[b].name;
      for (const char *k : {"leg", "foot", "toe", "arm", "hand", "wrist", "finger", "metacarpal", "clavicle", "shoulder"})
        if (n.find(k) != std::string::npos) return true;
      return false;
    };
    HumanInfl h{}; for (auto &e : h) e = {0, 0.f};
    float tot = 0.f; int k = 0;
    for (auto [b, w] : infl[a]) if (w > 0.f && b < pack.bones.size() && !limb(b)) { h[size_t(k++)] = {b, w}; tot += w; }
    if (tot <= 0.f) {  // (only limbs there: the pelvis, else as it was)
      auto it = pack.boneByName.find("pelvis.L");
      if (it == pack.boneByName.end()) it = pack.boneByName.find("root");
      if (it == pack.boneByName.end()) return;
      h[0] = {uint16_t(it->second), 1.f}; tot = 1.f;
    }
    for (auto &e : h) e.second /= tot;
    for (auto &e : infl) e = h;
  }
  std::string root;  // .../makehuman_assets/system/
  HumanPack pack;
  HumanMaterials mats;
  std::unordered_map<std::string, std::unique_ptr<HumanProxy>> proxies;
  bool ok = false;
  bool load(const std::string &packPath, const std::string &assetRoot) {
    root = assetRoot; ok = pack.load(packPath); return ok;
  }

  // The bones for a pose of the SDF figure (rig), against its standing pose (rig0): each limb bone turned
  // as the figure's limb turned from standing, from this body's own standing pose; the spine bowed, the
  // head nodded, the body lowered with the hips (sitting)
  std::vector<HBoneM> poseMats(const HumanBody &body, const CharRig &rig, const CharRig &rig0) const {
    const auto &hp = pack; const std::vector<V3> &v = body.rest;
    const std::vector<V3> &restHeads = body.restHeads; const float restScale = body.restScale;
    const size_t nb = hp.bones.size();
    if (v.empty() || !nb) return {};
    const HumanBones &B0 = body.stand;  // standing (the arms down)
    auto J = [&](int b) { return restHeads[b]; };
    auto bone = [&](const std::string &n) { auto it = hp.boneByName.find(n); return it == hp.boneByName.end() ? -1 : it->second; };
    struct Aim { int b, end; V3 g0, g1; };
    std::vector<Aim> aims;
    for (int k = 0; k < 2; ++k) {
      const std::string sx = k ? ".L" : ".R";
      auto add = [&](const char *b, const char *e, V3 a0, V3 b0, V3 a1, V3 b1) {
        const int bi = bone(b + sx), ei = bone(e + sx);
        if (bi >= 0 && ei >= 0) aims.push_back({bi, ei, b0 - a0, b1 - a1});
      };
      add("upperarm01", "lowerarm01", rig0.sh[k], rig0.el[k], rig.sh[k], rig.el[k]);
      add("lowerarm01", "wrist", rig0.el[k], rig0.wr[k], rig.el[k], rig.wr[k]);
      add("wrist", "finger3-1", rig0.wr[k], rig0.hand[k], rig.wr[k], rig.hand[k]);
      add("upperleg01", "lowerleg01", rig0.hip[k], rig0.knee[k], rig.hip[k], rig.knee[k]);
      add("lowerleg01", "foot", rig0.knee[k], rig0.ankle[k], rig.knee[k], rig.ankle[k]);
      add("foot", "toe3-1", rig0.ankle[k], rig0.toe[k], rig.ankle[k], rig.toe[k]);
    }
    std::vector<int> aimOf(nb, -1);
    for (size_t a = 0; a < aims.size(); ++a) aimOf[aims[a].b] = int(a);
    std::vector<int> wristSide(nb, -1); int knuckle[2][2] = {{-1, -1}, {-1, -1}};  // (the hands: [0] right, as the aims)
    for (int k = 0; k < 2; ++k) {
      const std::string sx = k ? ".L" : ".R";
      const int w = bone("wrist" + sx); knuckle[k][0] = bone("finger2-1" + sx); knuckle[k][1] = bone("finger5-1" + sx);
      if (w >= 0 && knuckle[k][0] >= 0 && knuckle[k][1] >= 0) wristSide[w] = k;
    }
    auto rx = [](float a) { HMat3 m; const float c = std::cos(a), s = std::sin(a); m.r1 = {0, c, -s}; m.r2 = {0, s, c}; return m; };
    const int spine = bone("spine05"), head = bone("head"), eyeL = bone("eye.L"), eyeR = bone("eye.R");
    auto ry = [](float a) { HMat3 m; const float c = std::cos(a), s = std::sin(a); m.r0 = {c, 0, s}; m.r2 = {-s, 0, c}; return m; };
    const HMat3 gaze = ry(rig.face[kFaceRigGazeX]) * rx(-rig.face[kFaceRigGazeY]);
    // fingers: curled about the knuckles' line, as the figure's (more than its standing curl), the thumb less
    std::vector<HMat3> fingerLoc(nb); std::vector<char> isFinger(nb, 0);
    for (int k = 0; k < 2; ++k) {
      const std::string sx = k ? ".L" : ".R";
      const int f2 = bone("finger2-1" + sx), f5 = bone("finger5-1" + sx);
      if (f2 < 0 || f5 < 0) continue;
      const V3 across = norm(J(f5) - J(f2));
      const float c = std::fmax(rig.curl[k] - rig0.curl[k], 0.f);
      if (c < 0.01f) continue;
      for (int fi = 1; fi <= 5; ++fi)
        for (int seg = 1; seg <= 3; ++seg) {
          const int b = bone("finger" + std::to_string(fi) + "-" + std::to_string(seg) + sx);
          if (b < 0) continue;
          const float a = c * (fi == 1 ? 0.35f : seg == 1 ? 1.f : 1.2f) * (k ? -1.f : 1.f);  // (toward the palm)
          fingerLoc[b] = hAxisAngle(across, a); isFinger[b] = 1;
        }
    }
    std::vector<HMat3> G(nb);
    HumanPose P; P.rot.assign(nb, HMat3{});
    for (size_t b = 0; b < nb; ++b) {
      const int pa = hp.bones[b].parent;
      const HMat3 Gp = pa >= 0 ? G[pa] : HMat3{};
      HMat3 loc{};
      if (int(b) == spine) loc = rx(rig.bow);
      else if (int(b) == head) loc = rx(rig.nod);
      else if (isFinger[b]) loc = fingerLoc[b];
      else if (int(b) == eyeL || int(b) == eyeR) loc = gaze;
      G[b] = Gp * loc;
      if (aimOf[b] >= 0) {
        const Aim &a = aims[aimOf[b]];
        const V3 mh0 = B0.headP[a.end] - B0.headP[b];          // this body's limb, standing
        const V3 want = hFromTo(a.g0, a.g1) * mh0;             // turned as the figure's turned
        const V3 now = Gp * (J(a.end) - J(int(b)));             // where the parents leave it
        G[b] = hFromTo(now, want) * Gp;
        const int side = wristSide[b];
        if (side >= 0) {  // the hand: rolled about the forearm as the figure's (its knuckle line turned as the figure's turned)
          auto frame = [](V3 fd, V3 ac) { fd = norm(fd); ac = norm(ac - fd * dot(ac, fd)); const V3 c = cross(fd, ac); HMat3 m; m.r0 = {fd.x, ac.x, c.x}; m.r1 = {fd.y, ac.y, c.y}; m.r2 = {fd.z, ac.z, c.z}; return m; };
          const V3 f0 = rig0.hand[side] - rig0.wr[side], f1 = rig.hand[side] - rig.wr[side];
          if (dot(rig0.across[side], rig0.across[side]) > 0.5f && dot(rig.across[side], rig.across[side]) > 0.5f &&
              std::fabs(dot(norm(f0), rig0.across[side])) < 0.95f && std::fabs(dot(norm(f1), rig.across[side])) < 0.95f) {
            const HMat3 Rf = frame(f1, rig.across[side]) * hTranspose(frame(f0, rig0.across[side]));
            const V3 k0 = B0.headP[knuckle[side][1]] - B0.headP[knuckle[side][0]];  // this body's knuckle line, standing
            const V3 kw = Rf * k0, kn = G[b] * (J(knuckle[side][1]) - J(knuckle[side][0]));
            const V3 ax = norm(want);
            const V3 pw = kw - ax * dot(kw, ax), pn = kn - ax * dot(kn, ax);
            if (dot(pw, pw) > 1e-10f && dot(pn, pn) > 1e-10f) {
              const V3 nw = norm(pw), nn = norm(pn);
              const float ang = std::atan2(dot(cross(nn, nw), ax), dot(nn, nw));
              G[b] = hAxisAngle(ax, ang) * G[b];
            }
          }
        }
      }
      P.rot[b] = hTranspose(Gp) * G[b];
    }
    const HumanBones B = humanBones(hp, v, P, &restHeads);
    // lowered with the hips (sitting), in this body's proportions
    const int ul = bone("upperleg01.L");
    const float mhHip = ul >= 0 ? J(ul).y * restScale : 0.9f;
    const float dy = rig0.hipY0 > 0.1f ? (rig.hipY - rig0.hipY) * mhHip / rig0.hipY0 : 0.f;
    return humanBoneMats(B, restScale, V3{0, dy + body.floor, 0});
  }
  const HumanProxy *proxy(const std::string &rel) {  // e.g. "hair/short02/short02.mhclo"
    auto it = proxies.find(rel);
    if (it != proxies.end()) return it->second.get();
    auto p = std::make_unique<HumanProxy>();
    if (!p->load(root + rel)) { fprintf(stderr, "human: no %s\n", (root + rel).c_str()); proxies[rel] = nullptr; return nullptr; }
    return (proxies[rel] = std::move(p)).get();
  }
  // (shared by every body: the same one again is the same index, so rebuilding a body doesn't grow the list)
  std::unordered_map<std::string, int> matByKey;
  int material(int baseTex, V3 color, float rough, int normTex = -1, bool cutout = false, float glow = 0.f) {
    char key[176];
    snprintf(key, sizeof key, "%d %.3f %.3f %.3f %.2f %d %d %.3f", baseTex, color.x, color.y, color.z, rough, normTex, int(cutout), glow);
    if (auto it = matByKey.find(key); it != matByKey.end()) return it->second;
    Material m; m.baseColor = color; m.roughness = rough; m.metallic = 0.f; m.baseTex = baseTex; m.normTex = normTex;
    m.emissive = V3{glow, glow, glow};  // (a glow: gray, its strength; what's lit is the albedo's color, wavefront.hpp)
    if (cutout) m.alphaCutoff = 0.5f;
    mats.set.mats.push_back(m);
    return matByKey[key] = int(mats.set.mats.size()) - 1;
  }

  // Morph, pose (standing), fit everything worn, and make the triangles (character space, metres)
  HumanMesh build(const HumanLook &L, HumanBody &body) {
    std::vector<V3> &rest = body.rest; float &restScale = body.restScale; std::vector<V3> &restHeads = body.restHeads; HumanBones &stand = body.stand;
    if (mats.set.mats.empty()) mats.set.mats.resize(1);
    std::vector<V3> v = humanMorph(pack, L.shape);
    for (const auto &[path, w] : L.targets)  // (the packs' own targets: an animal's ears, a nose... in decimetres)
      for (auto [i, d] : target(path)) if (i >= 0 && size_t(i) < v.size()) v[size_t(i)] = v[size_t(i)] + d * (0.1f * w);
    const HumanBones B = humanBones(pack, v, humanStandPose(pack, v));
    std::vector<V3> vp = humanSkin(pack, v, B);
    float top = 0.f, bottom = 1e9f;
    for (const auto &f : pack.faces) if (f.part == kHumanSkin) for (int c = 0; c < 4 && f.v[c] >= 0; ++c) { top = std::max(top, vp[f.v[c]].y); bottom = std::min(bottom, vp[f.v[c]].y); }
    const float scale = L.height / std::max(top, 0.5f);
    // (short legs or small feet lift the soles off the pack's floor, which is where the default body's are: put them back)
    body.floor = -bottom * scale;
    if (getenv("PVC_HUMAN_FLOORDBG")) fprintf(stderr, "human: soles at %.4f m\n", bottom * scale);
    rest = v; restScale = scale; stand = B;
    restHeads.resize(pack.bones.size());
    for (size_t b = 0; b < restHeads.size(); ++b) restHeads[b] = humanJoint(pack, v, pack.bones[b].head);
    const std::vector<HBoneM> M = humanBoneMats(B, scale, V3{0, body.floor, 0});
    HumanMesh m;
    std::vector<char> hidden(v.size(), 0);
    std::vector<float> legBone(pack.bones.size(), 0.f);  // what trousers are: legs, and half the hips
    for (size_t b = 0; b < pack.bones.size(); ++b) {
      const std::string &n = pack.bones[b].name;
      legBone[b] = (n.find("leg") != std::string::npos || n.find("foot") != std::string::npos || n.find("toe") != std::string::npos) ? 1.f
                   : n.find("pelvis") != std::string::npos ? 0.6f : 0.f;
    }
    // mat2 >= 0: vertices weighted to the legs take mat2
    struct Piece { uint32_t base; const HumanProxy *px; };
    std::vector<Piece> pieces;  // (each proxy's first vertex: the face units move them with the body beneath)
    auto wearPx = [&](const HumanProxy *px, int mat, bool hides, int mat2 = -1, int part = 0, float over = 0.f, bool rigid = false, float thickY = 1.f) {
      if (!px) return;
      std::vector<V3> pos; std::vector<HumanInfl> infl;
      px->fit(pack, v, pos, infl);
      if (rigid) attachRigid(*px, infl);
      if (thickY != 1.f && !pos.empty()) {  // (brows: thicker or thinner, each side about its own middle height)
        float cy[2] = {0, 0}; int n[2] = {0, 0};
        for (const V3 &p : pos) { const int s = p.x > 0.f; cy[s] += p.y; ++n[s]; }
        for (int s = 0; s < 2; ++s) if (n[s]) cy[s] /= float(n[s]);
        for (V3 &p : pos) { const int s = p.x > 0.f; p.y = cy[s] + (p.y - cy[s]) * thickY; }
      }
      // each piece of the texture (the shirt, the trousers: cut apart in it even where the mesh joins), by its mean leg weight
      std::vector<char> onLegs;  // per face
      if (mat2 >= 0 || part) {
        size_t nt = 0;
        for (const auto &f : px->faces) for (int c = 0; c < 4; ++c) nt = std::max(nt, size_t(f.t[c] + 1));
        std::vector<int> par(nt);
        for (size_t i = 0; i < nt; ++i) par[i] = int(i);
        auto find = [&](int a) { while (par[a] != a) a = par[a] = par[par[a]]; return a; };
        for (const auto &f : px->faces) for (int c = 1; c < 4 && f.t[c] >= 0; ++c) if (f.t[0] >= 0) par[find(f.t[c])] = find(f.t[0]);
        std::unordered_map<int, std::pair<float, int>> legs;
        auto legW = [&](int i) { float lw = 0.f; for (auto [b, w] : infl[i]) lw += legBone[b] * w; return lw; };
        for (const auto &f : px->faces) {
          if (f.t[0] < 0) continue;
          auto &e = legs[find(f.t[0])];
          for (int c = 0; c < 4 && f.v[c] >= 0; ++c) { e.first += legW(f.v[c]); ++e.second; }
        }
        onLegs.assign(px->faces.size(), 0);
        for (size_t fi = 0; fi < px->faces.size(); ++fi) {
          const auto &f = px->faces[fi];
          if (f.t[0] < 0) continue;
          const auto &e = legs[find(f.t[0])];
          onLegs[fi] = e.first > (part == 2 ? 0.25f : 0.5f) * float(e.second);  // (taking the trousers from an outfit: their waistband too)
        }
      }
      for (V3 &p : pos) p = p * scale;
      if (over > 0.f) {  // worn over another piece (a shirt over trousers): stood off a little along its normals
        std::vector<V3> n(pos.size(), V3{0, 0, 0});
        for (const auto &f : px->faces) {
          const int k = f.v[3] >= 0 ? 4 : 3;
          for (int a = 1; a + 1 < k; ++a) {
            const V3 fn = cross(pos[f.v[a]] - pos[f.v[0]], pos[f.v[a + 1]] - pos[f.v[0]]);
            for (int c : {0, a, a + 1}) n[f.v[c]] = n[f.v[c]] + fn;
          }
        }
        for (size_t i = 0; i < pos.size(); ++i) { const float l = dot(n[i], n[i]); if (l > 1e-20f) pos[i] = pos[i] + n[i] * (over / std::sqrt(l)); }
      }
      std::vector<std::array<int, 8>> faces; std::vector<int> fmat;
      for (size_t fi = 0; fi < px->faces.size(); ++fi) {
        const auto &f = px->faces[fi];
        if (part && !onLegs.empty() && onLegs[fi] != (part == 2)) continue;  // (the other half of a whole outfit)
        faces.push_back({f.v[0], f.v[1], f.v[2], f.v[3], f.t[0], f.t[1], f.t[2], f.t[3]});
        fmat.push_back(mat2 >= 0 && onLegs[fi] ? mat2 : mat);
      }
      pieces.push_back({uint32_t(m.sv.size()), px});
      humanAddSkinned(m, pos, infl, M, px->uv, faces, mat, nullptr, mat2 >= 0 ? &fmat : nullptr);
      if (hides)
        for (int d : px->deleteVerts) {
          if (d < 0 || size_t(d) >= hidden.size()) continue;
          if (part) {  // half an outfit hides only its half of the body
            float lw = 0.f; for (auto [b, w] : pack.infl[d]) lw += legBone[b] * w;
            if (part == 2 ? lw < 0.75f : lw > 0.25f) continue;  // (the waist between stays: another piece may not cover it)
          }
          hidden[d] = 1;
        }
    };
    auto wear = [&](const std::string &rel, int mat, bool hides, int mat2 = -1, int part = 0, float over = 0.f, bool rigid = false) {
      wearPx(proxy(rel), mat, hides, mat2, part, over, rigid);
    };
    auto tex = [&](const std::string &rel, bool gray) { return rel.empty() ? -1 : mats.texture(root + rel, gray); };
    auto proxyTex = [&](const std::string &rel, bool normal, bool gray) {
      const HumanProxy *px = proxy(rel);
      if (!px) return -1;
      const std::string &f = normal ? px->normal : px->diffuse;
      if (f.empty()) return -1;
      if (gray && !normal) {  // a copy with the logo print painted out (tools/makehuman_clean.py), when there is one
        const std::string sys = "/system/", d = px->dir + f;
        const size_t k = d.find(sys);
        if (k != std::string::npos) {
          const std::string clean = d.substr(0, k) + "/clean/" + d.substr(k + sys.size());
          if (FILE *cf = fopen(clean.c_str(), "rb")) { fclose(cf); return mats.texture(clean, gray); }
        }
      }
      return mats.texture(px->dir + f, gray);
    };
    // clothes first (they hide the skin beneath)
    for (const auto &c : L.clothes) {
      const std::string rel = c.dir.find('/') != std::string::npos ? c.dir + ".mhclo" : "clothes/" + c.dir + "/" + c.dir + ".mhclo";
      const HumanProxy *px = proxy(rel);
      if (!px) continue;
      const int nt = proxyTex(rel, true, false);
      const float over = c.over ? 0.008f : 0.f;
      if (c.flat) wear(rel, material(-1, c.top * 0.85f, 0.8f, nt, false), true, material(-1, c.bottom * 0.85f, 0.8f, nt, false), c.part, over);
      else if (c.tint) {
        const int tx = proxyTex(rel, false, true);
        wear(rel, material(tx, c.top * 2.f, 0.8f, nt, px->cutout), true, material(tx, c.bottom * 2.f, 0.8f, nt, px->cutout), c.part, over);
      } else {  // as made (with no texture: its material's color)
        const int tx = proxyTex(rel, false, false);
        V3 col = px->color;
        if (tx < 0 && c.rigid && std::fmax(col.x, std::fmax(col.y, col.z)) - std::fmin(col.x, std::fmin(col.y, col.z)) < 0.05f)
          col = V3{0.62f, 0.55f, 0.44f};  // (horns made with no texture, their material only white or grey: horn)
        wear(rel, material(tx, tx < 0 ? mul(c.top, col) : c.top, tx < 0 && c.rigid ? 0.45f : 0.8f, nt, px->cutout), true, -1, c.part, over, c.rigid);
      }
    }
    if (!L.hair.empty()) {
      const std::string rel = L.hair.find('/') != std::string::npos ? L.hair + ".mhclo" : "hair/" + L.hair + "/" + L.hair + ".mhclo";
      wear(rel, material(proxyTex(rel, false, true), L.hairColor * 2.f, 0.45f, proxyTex(rel, true, false), true, L.glow), false);
    }
    if (!L.brows.empty() && L.browDense > 0.08f) {
      // sparse brows fade toward the skin's color, dense ones go darker than the hair, and thicker
      const std::string rel = L.brows.find('/') != std::string::npos ? L.brows + ".mhclo" : "eyebrows/" + L.brows + "/" + L.brows + ".mhclo";
      const float b = L.browDense;
      const V3 skin = L.skinColor.x >= 0.f ? L.skinColor : V3{0.45f, 0.32f, 0.25f}, hair = L.hairColor * 0.8f;
      const V3 col = b < 1.f ? skin + (hair - skin) * (0.25f + 0.75f * b) : hair * (1.f - 0.45f * (b - 1.f) / 0.8f);
      const float thick = std::clamp(0.7f + 0.3f * b, 0.6f, 1.25f);
      wearPx(proxy(rel), material(proxyTex(rel, false, true), col * 2.f, 0.6f, -1, true, L.glow), false, -1, 0, 0.f, false, thick);
    }
    if (!L.lashes.empty()) {
      const std::string rel = L.lashes.find('/') != std::string::npos ? L.lashes + ".mhclo" : "eyelashes/" + L.lashes + "/" + L.lashes + ".mhclo";
      wear(rel, material(proxyTex(rel, false, false), V3{0.4f, 0.35f, 0.3f}, 0.6f, -1, true), false);
    }
    // (the eyes: the clear cornea shell is alpha 0 in the texture, so a cutout shows the iris)
    if (getenv("PVC_HUMAN_EYEDBG")) {  // test: the eyes' texture coords as colors (red: u, green: v down the image)
      static int uvTex = -1;
      if (uvTex < 0) { std::vector<uint8_t> g(256 * 256 * 4); for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) { uint8_t *q = &g[(y * 256 + x) * 4]; q[0] = uint8_t(x); q[1] = uint8_t(y); q[2] = 0; q[3] = x > 200 && y > 200 ? 0 : 255; } uvTex = mats.set.addTexture(256, 256, g.data()); }
      wear("eyes/high-poly/high-poly.mhclo", material(uvTex, V3{1, 1, 1}, 0.5f, -1, true), false);
    } else
    wear("eyes/high-poly/high-poly.mhclo", material(mats.texture(root + "eyes/materials/" + L.eyes + "_eye.png", false, 2048, true), V3{1.15f, 1.15f, 1.15f}, 0.05f, -1, true), false);
    const bool mdbg2 = getenv("PVC_MOUTHDBG") && atoi(getenv("PVC_MOUTHDBG")) == 2;  // (test: teeth red, tongue blue)
    wear("teeth/teeth_base/teeth_base.mhclo", material(mdbg2 ? -1 : proxyTex("teeth/teeth_base/teeth_base.mhclo", false, false), mdbg2 ? V3{1, 0, 0} : V3{1, 1, 1}, 0.3f), false);
    // the inside of the mouth: a dark cup behind the teeth, open at the front (the body has no mouth inside: light
    // came through the head onto the teeth). Each of its vertices rides on the nearest tooth's (upper or lower: the
    // jaw opens it), so it moves with the jaw, the face units and the bones as the teeth do
    std::unique_ptr<HumanProxy> cup = mouthCup(v);
    wearPx(cup.get(), material(-1, getenv("PVC_MOUTHDBG") ? V3{0.f, 1.f, 0.f} : V3{0.16f, 0.045f, 0.04f}, 0.75f), false);
    std::unique_ptr<HumanProxy> tongue = onTeeth(proxy("tongue/tongue01/tongue01.mhclo"), v, true, 0.5f);  // (on the lower jaw, lying down)
    wearPx(tongue.get(), material(mdbg2 ? -1 : proxyTex("tongue/tongue01/tongue01.mhclo", false, false), mdbg2 ? V3{0, 0, 1} : V3{1, 1, 1}, 0.4f), false);
    // the body: its skin texture, without what the clothes hide
    {
      const int skinTex = paintedSkin(tex(skinTexture(L.skin), false), v, L.freckles, L.blush, L.mole);
      V3 tint = L.skinTint;
      if (L.skinColor.x >= 0.f && skinTex >= 0 && size_t(skinTex) < mats.texMean.size()) {
        // the brightness matched, the hue half way (skin textures are more saturated than the figures' colors:
        // matched fully, a fair skin goes grey; not at all, a brown one goes orange)
        const V3 mu = mats.texMean[size_t(skinTex)], c = L.skinColor;
        auto lum = [](V3 v) { return 0.3f * v.x + 0.59f * v.y + 0.11f * v.z; };
        const float Lr = lum(c) / std::fmax(lum(mu), 1e-4f);
        auto ch = [&](float want, float have) { return std::fmin(Lr * std::sqrt(want / std::fmax(have, 1e-4f) / Lr), 3.f); };
        tint = {ch(c.x, mu.x), ch(c.y, mu.y), ch(c.z, mu.z)};
      }
      const int skinMat = material(skinTex, tint, 0.5f, -1, false, L.glow);
      m.skinMat = skinMat;
      std::vector<std::array<int, 8>> faces;
      for (const auto &f : pack.faces) if (f.part == kHumanSkin) faces.push_back({f.v[0], f.v[1], f.v[2], f.v[3], f.t[0], f.t[1], f.t[2], f.t[3]});
      std::vector<V3> vr(v.size());
      for (size_t i = 0; i < v.size(); ++i) vr[i] = v[i] * scale;
      const uint32_t bodyBase = uint32_t(m.sv.size());
      humanAddSkinned(m, vr, pack.infl, M, pack.uv, faces, skinMat, &hidden);
      faceMorphs(m, bodyBase, v.size(), scale, [&](auto &&fn) { for (const Piece &pc : pieces) fn(pc.base, pc.px); });
    }
    return m;
  }
  // A copy of a piece riding on the teeth instead of the body: each vertex on its nearest tooth's (only the lower
  // teeth: lowerOnly), the same place at rest. The tongue's own refs are the head's: as the jaw opened, it stayed
  // up and filled the mouth, hiding the upper teeth
  std::unique_ptr<HumanProxy> onTeeth(const HumanProxy *src, const std::vector<V3> &v, bool lowerOnly, float flatten = 1.f) {
    const HumanProxy *teeth = proxy("teeth/teeth_base/teeth_base.mhclo");
    if (!teeth || !src) return nullptr;
    std::vector<V3> tp, sp; std::vector<HumanInfl> ti, si;
    teeth->fit(pack, v, tp, ti); src->fit(pack, v, sp, si);
    if (tp.empty() || sp.empty()) return nullptr;
    float cy = 0.f; for (const V3 &p : tp) cy += p.y; cy /= float(tp.size());
    if (flatten != 1.f) {  // (heights from its lowest point scaled: the tongue modelled up against the palate lies down)
      float y0 = sp[0].y; for (const V3 &p : sp) y0 = std::fmin(y0, p.y);
      for (V3 &p : sp) p.y = y0 + (p.y - y0) * flatten;
    }
    auto out = std::make_unique<HumanProxy>(*src);
    out->sx[0] = out->sy[0] = out->sz[0] = -1;  // (offsets in MakeHuman's units, unscaled)
    for (size_t i = 0; i < sp.size(); ++i) {
      int best = -1; float bd = 1e30f;
      for (size_t k = 0; k < tp.size(); ++k) {
        if (lowerOnly && tp[k].y >= cy) continue;
        const V3 d = tp[k] - sp[i]; const float dd = dot(d, d);
        if (dd < bd) { bd = dd; best = int(k); }
      }
      if (best < 0) continue;
      HumanProxy::Ref ref = teeth->refs[size_t(best)];
      const V3 base = v[ref.r[0]] * ref.w[0] + v[ref.r[1]] * ref.w[1] + v[ref.r[2]] * ref.w[2];
      ref.off = (sp[i] - base) * 10.f;
      out->refs[i] = ref;
    }
    return out;
  }
  // The mouth's cup (see build): an ellipsoid round the teeth, its front cap left open (the lips' opening), from
  // the teeth fitted to this body
  std::unique_ptr<HumanProxy> mouthCup(const std::vector<V3> &v) {
    const HumanProxy *teeth = proxy("teeth/teeth_base/teeth_base.mhclo");
    if (!teeth) return nullptr;
    std::vector<V3> tp; std::vector<HumanInfl> ti;
    teeth->fit(pack, v, tp, ti);
    if (tp.empty()) return nullptr;
    V3 lo = tp[0], hi = tp[0];
    for (const V3 &p : tp) { lo = vmin(lo, p); hi = vmax(hi, p); }
    const V3 c = (lo + hi) * 0.5f, ext = hi - lo;
    const V3 r{ext.x * 0.47f, ext.y * 0.4f, ext.z * 0.62f};
    const V3 o{c.x, c.y, c.z - 0.004f};
    auto cup = std::make_unique<HumanProxy>();
    cup->name = "mouth"; cup->ok = true;
    const int nu = 18, nv = 9;  // round the front-back axis; from the open rim (50 degrees off the front) to the back
    const float a0 = 0.87f;
    for (int j = 0; j <= nv; ++j)
      for (int i = 0; i < nu; ++i) {
        const float a = a0 + (3.14159265f - a0) * float(j) / float(nv), t = 6.2831853f * float(i) / float(nu);
        const V3 p = o + V3{r.x * std::sin(a) * std::cos(t), r.y * std::sin(a) * std::sin(t), r.z * std::cos(a)};
        int best = 0; float bd = 1e30f;  // (the nearest tooth on its own side: upper or lower)
        for (size_t k = 0; k < tp.size(); ++k) {
          if ((tp[k].y >= c.y) != (p.y >= c.y)) continue;
          const V3 d = tp[k] - p; const float dd = dot(d, d);
          if (dd < bd) { bd = dd; best = int(k); }
        }
        HumanProxy::Ref ref = teeth->refs[size_t(best)];
        const V3 base = v[ref.r[0]] * ref.w[0] + v[ref.r[1]] * ref.w[1] + v[ref.r[2]] * ref.w[2];
        ref.off = (p - base) * 10.f;  // (offsets in MakeHuman's units: no scale refs, decimetres)
        cup->refs.push_back(ref);
        cup->uv.push_back(0.f); cup->uv.push_back(0.f);
      }
    for (int j = 0; j < nv; ++j)
      for (int i = 0; i < nu; ++i) {
        const int a = j * nu + i, b = j * nu + (i + 1) % nu;
        cup->faces.push_back({{a, b, b + nu, a + nu}, {0, 0, 0, 0}});
      }
    return cup;
  }
  // A pack's shape target (loaded once): vertex moves, MakeHuman's units
  std::unordered_map<std::string, std::vector<std::pair<int, V3>>> targetCache;
  const std::vector<std::pair<int, V3>> &target(const std::string &path) {
    auto it = targetCache.find(path);
    if (it != targetCache.end()) return it->second;
    auto &t = targetCache[path];
    FILE *f = fopen((root + path + ".target").c_str(), "r");
    if (!f) { fprintf(stderr, "human: no target %s\n", path.c_str()); return t; }
    char line[256]; int i; float x, y, z;
    while (fgets(line, sizeof line, f)) if (line[0] != '#' && sscanf(line, "%d %f %f %f", &i, &x, &y, &z) == 4) t.push_back({i, V3{x, y, z}});
    fclose(f);
    return t;
  }
  // The face units (kHumanUnits) as moves of the mesh's vertices: the body's own, and each proxy vertex's
  // as the blend of its three body vertices' (MakeHuman's own units: decimetres)
  std::vector<std::vector<std::pair<int, V3>>> units;  // loaded once
  template <class EachPiece>
  void faceMorphs(HumanMesh &m, uint32_t bodyBase, size_t nBody, float scale, EachPiece eachPiece) {
    if (units.empty()) {
      units.resize(kHumanUnitN);
      for (int u = 0; u < kHumanUnitN; ++u) {
        const std::string path = root + "../packs/faceunits01/targets/faceunits/" + kHumanUnits[u] + ".target";
        FILE *f = fopen(path.c_str(), "r");
        if (!f) { fprintf(stderr, "human: no face unit %s (tools/get_makehuman.sh)\n", path.c_str()); continue; }
        char line[256]; int i; float x, y, z;
        while (fgets(line, sizeof line, f)) if (line[0] != '#' && sscanf(line, "%d %f %f %f", &i, &x, &y, &z) == 4) units[u].push_back({i, V3{x, y, z} * 0.1f});
        fclose(f);
      }
    }
    std::vector<std::vector<V3>> D(kHumanUnitN, std::vector<V3>(m.sv.size(), V3{0, 0, 0}));
    std::vector<char> used(m.sv.size(), 0);
    for (int u = 0; u < kHumanUnitN; ++u) {
      std::vector<V3> dB(nBody, V3{0, 0, 0});
      for (auto [i, d] : units[u]) if (i >= 0 && size_t(i) < nBody) dB[i] = d * scale;
      for (size_t i = 0; i < nBody; ++i) if (dot(dB[i], dB[i]) > 0.f) { D[u][bodyBase + i] = dB[i]; used[bodyBase + i] = 1; }
      eachPiece([&](uint32_t base, const HumanProxy *px) {
        for (size_t j = 0; j < px->refs.size(); ++j) {
          const auto &r = px->refs[j];
          V3 d{0, 0, 0};
          for (int k = 0; k < 3; ++k) if (r.r[k] >= 0 && size_t(r.r[k]) < nBody) d = d + dB[r.r[k]] * r.w[k];
          if (dot(d, d) > 1e-14f) { D[u][base + j] = d; used[base + j] = 1; }
        }
      });
    }
    m.faceVerts.clear(); m.faceD.clear();
    for (size_t i = 0; i < used.size(); ++i) if (used[i]) m.faceVerts.push_back(uint32_t(i));
    for (int u = 0; u < kHumanUnitN; ++u) for (uint32_t i : m.faceVerts) m.faceD.push_back(D[u][i]);
  }
  // A skin's texture, under the root: a system skin by name, or (with a '/') a pack's .mhmat by path; its
  // diffuseTexture is beside it (or, failing that, under the root)
  std::string skinTexture(const std::string &skin) {
    const bool path = skin.find('/') != std::string::npos;
    const std::string mhmat = path ? skin + ".mhmat" : "skins/" + skin + "/" + skin + ".mhmat";
    FILE *f = fopen((root + mhmat).c_str(), "r");
    std::string out;
    if (!f) return out;
    char line[1024], k[64], v[512];
    while (fgets(line, sizeof line, f)) if (sscanf(line, "%63s %511s", k, v) == 2 && !strcmp(k, "diffuseTexture")) out = v;
    fclose(f);
    if (out.empty()) return out;
    const std::string beside = mhmat.substr(0, mhmat.find_last_of('/') + 1) + out;
    if (FILE *t = fopen((root + beside).c_str(), "rb")) { fclose(t); return beside; }
    const std::string base = beside.substr(beside.find_last_of('/') + 1);  // (a path from the author's machine: its file name, beside)
    const std::string near = mhmat.substr(0, mhmat.find_last_of('/') + 1) + base;
    if (FILE *t = fopen((root + near).c_str(), "rb")) { fclose(t); return near; }
    return out;
  }
};
