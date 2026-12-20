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
  const Material *mats; const TexInfo *texs; const uint32_t *texels;  // (a MaterialView's)
  V3 lo, hi;          // local bounds (character space: feet at 0, facing +z)
  int on, _p;
};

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
    const float w = std::fmin(std::fabs(v), 1.f);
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
inline HumanBones humanBones(const HumanPack &hp, const std::vector<V3> &v, const HumanPose &pose) {
  const size_t nb = hp.bones.size();
  HumanBones B; B.R.resize(nb); B.head.resize(nb); B.headP.resize(nb);
  for (size_t b = 0; b < nb; ++b) {
    B.head[b] = humanJoint(hp, v, hp.bones[b].head);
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
  // a texture: as is, or its brightness only (gray: tinted by the material's color), at most maxSide
  int texture(const std::string &path, bool gray, int maxSide = 2048, bool eyeWhites = false);
};

// Triangles in character space and the bounds
struct HumanMesh { std::vector<Tri> tris; V3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f}; };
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
struct HumanGPU {
  sycl::queue &q;
  BVHNode *nodes = nullptr; TriPos *pos = nullptr; Tri *tris = nullptr; size_t capT = 0, capN = 0;
  Material *mats = nullptr; TexInfo *texs = nullptr; uint32_t *texels = nullptr; size_t nMats = 0, nTexs = 0, nTexels = 0;
  explicit HumanGPU(sycl::queue &q_) : q(q_) {}
  ~HumanGPU() { for (void *p : {(void *)nodes, (void *)pos, (void *)tris, (void *)mats, (void *)texs, (void *)texels}) if (p) sycl::free(p, q); }
  void uploadMaterials(const MaterialSet &s) {  // the texels only when they grew; the materials every time
    if (s.texels.size() != nTexels) {
      if (texels) sycl::free(texels, q);
      nTexels = s.texels.size(); texels = sycl::malloc_device<uint32_t>(std::max<size_t>(nTexels, 1), q);
      if (nTexels) q.memcpy(texels, s.texels.data(), 4 * nTexels);
    }
    if (s.texs.size() != nTexs) {
      if (texs) sycl::free(texs, q);
      nTexs = s.texs.size(); texs = sycl::malloc_device<TexInfo>(std::max<size_t>(nTexs, 1), q);
      if (nTexs) q.memcpy(texs, s.texs.data(), sizeof(TexInfo) * nTexs);
    }
    if (s.mats.size() > nMats) { if (mats) sycl::free(mats, q); nMats = s.mats.size(); mats = sycl::malloc_device<Material>(nMats, q); }
    q.memcpy(mats, s.mats.data(), sizeof(Material) * s.mats.size()).wait();
  }
  HumanView upload(const HumanMesh &hm, const MaterialSet &ms) {
    uploadMaterials(ms);
    MeshHost mh; mh.tris = hm.tris;
    buildBVH(mh);
    std::vector<TriPos> tp(mh.tris.size());
    for (size_t i = 0; i < mh.tris.size(); ++i) {
      const Tri &t = mh.tris[i];
      tp[i] = {t.v0, ms.mats[t.mat].alphaTested() ? 1.f : 0.f, t.v1 - t.v0, 0.f, t.v2 - t.v0, 0.f};
    }
    if (mh.tris.size() > capT) {
      if (pos) sycl::free(pos, q);
      if (tris) sycl::free(tris, q);
      capT = mh.tris.size(); pos = sycl::malloc_device<TriPos>(capT, q); tris = sycl::malloc_device<Tri>(capT, q);
    }
    if (mh.nodes.size() > capN) {
      if (nodes) sycl::free(nodes, q);
      capN = mh.nodes.size(); nodes = sycl::malloc_device<BVHNode>(capN, q);
    }
    q.memcpy(nodes, mh.nodes.data(), sizeof(BVHNode) * mh.nodes.size());
    q.memcpy(pos, tp.data(), sizeof(TriPos) * tp.size());
    q.memcpy(tris, mh.tris.data(), sizeof(Tri) * mh.tris.size()).wait();
    HumanView v{};
    v.nodes = nodes; v.pos = pos; v.tris = tris; v.lo = hm.lo; v.hi = hm.hi;
    v.mats = mats; v.texs = texs; v.texels = texels; v.on = 1;
    return v;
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
  const int id = set.addTexture(w, h, img.data());
  texByKey[key] = id;
  return id;
}

// ---- a whole person ----------------------------------------------------------------------
// What to wear and how to look (asset names under the system pack; colors linear)
struct HumanLook {
  HumanShape shape;
  float height = 1.75f;
  std::string skin = "young_caucasian_male"; V3 skinTint{1, 1, 1};
  std::string eyes = "brown";
  std::string hair; V3 hairColor{0.1f, 0.07f, 0.05f};
  std::string brows = "eyebrow001", lashes = "eyelashes01";
  struct Wear { std::string dir; V3 top, bottom; bool tint; };  // clothes/<dir>; tint: the texture's brightness x top (legs: bottom)
  std::vector<Wear> clothes;
};

struct HumanAssets {
  std::string root;  // .../makehuman_assets/system/
  HumanPack pack;
  HumanMaterials mats;
  std::unordered_map<std::string, std::unique_ptr<HumanProxy>> proxies;
  bool ok = false;
  bool load(const std::string &packPath, const std::string &assetRoot) {
    root = assetRoot; ok = pack.load(packPath); return ok;
  }
  const HumanProxy *proxy(const std::string &rel) {  // e.g. "hair/short02/short02.mhclo"
    auto it = proxies.find(rel);
    if (it != proxies.end()) return it->second.get();
    auto p = std::make_unique<HumanProxy>();
    if (!p->load(root + rel)) { fprintf(stderr, "human: no %s\n", (root + rel).c_str()); proxies[rel] = nullptr; return nullptr; }
    return (proxies[rel] = std::move(p)).get();
  }
  int material(int baseTex, V3 color, float rough, int normTex = -1, bool cutout = false) {
    Material m; m.baseColor = color; m.roughness = rough; m.metallic = 0.f; m.baseTex = baseTex; m.normTex = normTex;
    if (cutout) m.alphaCutoff = 0.5f;
    mats.set.mats.push_back(m);
    return int(mats.set.mats.size()) - 1;
  }

  // Morph, pose (standing), fit everything worn, and make the triangles (character space, metres)
  HumanMesh build(const HumanLook &L) {
    mats.set.mats.resize(1);  // (the textures stay cached)
    const std::vector<V3> v = humanMorph(pack, L.shape);
    const HumanBones B = humanBones(pack, v, humanStandPose(pack, v));
    std::vector<V3> vp = humanSkin(pack, v, B);
    float top = 0.f;
    for (const auto &f : pack.faces) if (f.part == kHumanSkin) for (int c = 0; c < 4 && f.v[c] >= 0; ++c) top = std::max(top, vp[f.v[c]].y);
    const float scale = L.height / std::max(top, 0.5f);
    for (V3 &p : vp) p = p * scale;
    HumanMesh m;
    std::vector<char> hidden(v.size(), 0);
    std::vector<float> legBone(pack.bones.size(), 0.f);  // what trousers are: legs, and half the hips
    for (size_t b = 0; b < pack.bones.size(); ++b) {
      const std::string &n = pack.bones[b].name;
      legBone[b] = (n.find("leg") != std::string::npos || n.find("foot") != std::string::npos || n.find("toe") != std::string::npos) ? 1.f
                   : n.find("pelvis") != std::string::npos ? 0.6f : 0.f;
    }
    // mat2 >= 0: vertices weighted to the legs take mat2
    auto wear = [&](const std::string &rel, int mat, bool hides, int mat2 = -1) {
      const HumanProxy *px = proxy(rel);
      if (!px) return;
      std::vector<V3> pos; std::vector<HumanInfl> infl;
      px->fit(pack, v, pos, infl);
      std::vector<int> vmat;
      if (mat2 >= 0) {  // each connected piece (the shirt, the trousers) as a whole, by its mean leg weight
        std::vector<int> par(pos.size());
        for (size_t i = 0; i < par.size(); ++i) par[i] = int(i);
        auto find = [&](int a) { while (par[a] != a) a = par[a] = par[par[a]]; return a; };
        for (const auto &f : px->faces) for (int c = 1; c < 4 && f.v[c] >= 0; ++c) par[find(f.v[c])] = find(f.v[0]);
        std::unordered_map<int, std::pair<float, int>> legs;
        for (size_t i = 0; i < pos.size(); ++i) {
          float lw = 0.f; for (auto [b, w] : infl[i]) lw += legBone[b] * w;
          auto &e = legs[find(int(i))]; e.first += lw; ++e.second;
        }
        vmat.resize(pos.size());
        for (size_t i = 0; i < pos.size(); ++i) { const auto &e = legs[find(int(i))]; vmat[i] = e.first > 0.5f * float(e.second) ? mat2 : mat; }
      }
      for (size_t i = 0; i < pos.size(); ++i) pos[i] = humanSkinPoint(B, infl[i], pos[i]) * scale;
      std::vector<std::array<int, 8>> faces;
      for (const auto &f : px->faces) faces.push_back({f.v[0], f.v[1], f.v[2], f.v[3], f.t[0], f.t[1], f.t[2], f.t[3]});
      humanAddTris(m, pos, px->uv, faces, mat, nullptr, mat2 >= 0 ? &vmat : nullptr);
      if (hides) for (int d : px->deleteVerts) if (d >= 0 && size_t(d) < hidden.size()) hidden[d] = 1;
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
      const std::string rel = "clothes/" + c.dir + "/" + c.dir + ".mhclo";
      const HumanProxy *px = proxy(rel);
      if (!px) continue;
      const int nt = proxyTex(rel, true, false);
      if (c.tint) {
        const int tx = proxyTex(rel, false, true);
        wear(rel, material(tx, c.top * 2.f, 0.8f, nt, px->cutout), true, material(tx, c.bottom * 2.f, 0.8f, nt, px->cutout));
      } else wear(rel, material(proxyTex(rel, false, false), V3{1, 1, 1}, 0.8f, nt, px->cutout), true);
    }
    if (!L.hair.empty()) {
      const std::string rel = "hair/" + L.hair + "/" + L.hair + ".mhclo";
      wear(rel, material(proxyTex(rel, false, true), L.hairColor * 2.f, 0.45f, proxyTex(rel, true, false), true), false);
    }
    if (!L.brows.empty()) {
      const std::string rel = "eyebrows/" + L.brows + "/" + L.brows + ".mhclo";
      wear(rel, material(proxyTex(rel, false, true), L.hairColor * 1.6f, 0.6f, -1, true), false);
    }
    if (!L.lashes.empty()) {
      const std::string rel = "eyelashes/" + L.lashes + "/" + L.lashes + ".mhclo";
      wear(rel, material(proxyTex(rel, false, false), V3{0.4f, 0.35f, 0.3f}, 0.6f, -1, true), false);
    }
    // (the eyes: the clear cornea shell is alpha 0 in the texture, so a cutout shows the iris)
    if (getenv("PVC_HUMAN_EYEDBG")) {  // test: the eyes' texture coords as colors (red: u, green: v down the image)
      static int uvTex = -1;
      if (uvTex < 0) { std::vector<uint8_t> g(256 * 256 * 4); for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) { uint8_t *q = &g[(y * 256 + x) * 4]; q[0] = uint8_t(x); q[1] = uint8_t(y); q[2] = 0; q[3] = x > 200 && y > 200 ? 0 : 255; } uvTex = mats.set.addTexture(256, 256, g.data()); }
      wear("eyes/high-poly/high-poly.mhclo", material(uvTex, V3{1, 1, 1}, 0.5f, -1, true), false);
    } else
    wear("eyes/high-poly/high-poly.mhclo", material(mats.texture(root + "eyes/materials/" + L.eyes + "_eye.png", false, 2048, true), V3{1.15f, 1.15f, 1.15f}, 0.05f, -1, true), false);
    wear("teeth/teeth_base/teeth_base.mhclo", material(proxyTex("teeth/teeth_base/teeth_base.mhclo", false, false), V3{1, 1, 1}, 0.3f), false);
    wear("tongue/tongue01/tongue01.mhclo", material(proxyTex("tongue/tongue01/tongue01.mhclo", false, false), V3{1, 1, 1}, 0.4f), false);
    // the body: its skin texture, without what the clothes hide
    {
      const int skinMat = material(tex("skins/" + L.skin + "/" + skinDiffuse(L.skin), false), L.skinTint, 0.5f);
      std::vector<std::array<int, 8>> faces;
      for (const auto &f : pack.faces) if (f.part == kHumanSkin) faces.push_back({f.v[0], f.v[1], f.v[2], f.v[3], f.t[0], f.t[1], f.t[2], f.t[3]});
      humanAddTris(m, vp, pack.uv, faces, skinMat, &hidden);
    }
    return m;
  }
  std::string skinDiffuse(const std::string &skin) {  // the .mhmat's diffuseTexture
    FILE *f = fopen((root + "skins/" + skin + "/" + skin + ".mhmat").c_str(), "r");
    std::string out;
    if (!f) return out;
    char line[1024], k[64], v[512];
    while (fgets(line, sizeof line, f)) if (sscanf(line, "%63s %511s", k, v) == 2 && !strcmp(k, "diffuseTexture")) out = v;
    fclose(f);
    return out;
  }
};
