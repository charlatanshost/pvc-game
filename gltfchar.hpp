// Rigged glTF characters (.glb / .gltf): a model made and rigged elsewhere (Blender, by hand or
// with an AI model driving it; a free model from the web) drawn as the player's body.
//
// Loaded on the host: the node tree, the skins (joints, inverse bind matrices, JOINTS_0 and
// WEIGHTS_0), meshes parented to bones (rigid parts), materials and textures, and the animation
// clips. Each frame the clips are sampled (idle, walk, run, sit, jump: picked by how you move,
// cross-faded) into bone matrices; the GPU skins and refits the body as it does a MakeHuman one
// (human.hpp HumanGPU::pose), so it's traced in the same character pass.
//
// A side file next to the model (Knight.glb: Knight.txt) can hide nodes (props held in a hand),
// name the clips and set the height; see docs/GUIDE.md (Your own character).
#pragma once
#include "human.hpp"
#include <cgltf.h>
#include <stb_image.h>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

// a 3x4 transform (rows; p' = R p + t), as HBoneM
struct GAff { V3 r0{1, 0, 0}, r1{0, 1, 0}, r2{0, 0, 1}, t{0, 0, 0}; };
inline GAff gMul(const GAff &a, const GAff &b) {
  auto row = [&](V3 r) { return b.r0 * r.x + b.r1 * r.y + b.r2 * r.z; };
  GAff o; o.r0 = row(a.r0); o.r1 = row(a.r1); o.r2 = row(a.r2);
  o.t = V3{dot(a.r0, b.t), dot(a.r1, b.t), dot(a.r2, b.t)} + a.t;
  return o;
}
inline GAff gFromCols(const float *m) {  // a column-major 4x4 (glTF)
  GAff o; o.r0 = {m[0], m[4], m[8]}; o.r1 = {m[1], m[5], m[9]}; o.r2 = {m[2], m[6], m[10]}; o.t = {m[12], m[13], m[14]};
  return o;
}
struct GTrs { V3 t{0, 0, 0}; float q[4] = {0, 0, 0, 1}; V3 s{1, 1, 1}; };
inline GAff gFromTrs(const GTrs &k) {
  const float x = k.q[0], y = k.q[1], z = k.q[2], w = k.q[3];
  const V3 a{1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)};
  const V3 b{2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)};
  const V3 c{2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)};
  GAff o;
  o.r0 = {a.x * k.s.x, a.y * k.s.y, a.z * k.s.z}; o.r1 = {b.x * k.s.x, b.y * k.s.y, b.z * k.s.z}; o.r2 = {c.x * k.s.x, c.y * k.s.y, c.z * k.s.z};
  o.t = k.t;
  return o;
}
inline void gNlerp(const float *a, const float *b, float f, float *o) {  // (the short way round)
  const float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3], sb = d < 0.f ? -1.f : 1.f;
  float l = 0.f;
  for (int i = 0; i < 4; ++i) { o[i] = a[i] * (1.f - f) + b[i] * sb * f; l += o[i] * o[i]; }
  l = l > 1e-20f ? 1.f / std::sqrt(l) : 0.f;
  for (int i = 0; i < 4; ++i) o[i] *= l;
}

// What the body does: the clip for each
enum GAct { kGIdle, kGWalk, kGRun, kGSit, kGJump, kGActs };
static const char *const kGActName[kGActs] = {"idle", "walk", "run", "sit", "jump"};

struct GltfChar {
  struct Node { std::string name; int parent = -1; GTrs rest; bool hidden = false; };
  struct Chan { int node, path; int interp; std::vector<float> times, vals; };  // path 0 translation, 1 rotation, 2 scale; interp 0 linear, 1 step, 2 cubic
  struct Clip { std::string name; float len = 0.f; std::vector<Chan> ch; };
  std::vector<Node> nodes; std::vector<int> order;  // parents before children
  std::vector<Clip> clips;
  std::vector<char> lockXZ;  // nodes whose walk forward is taken out (the top of the skeleton: the game moves you)
  // bones: [0, nodes) each node's own (rigid parts), then one per skin joint (node, inverse bind)
  std::vector<int> boneNode; std::vector<GAff> boneIbm;
  HumanMesh mesh;            // at rest, in character space (posed by restMats)
  float scale = 1.f; V3 off{0, 0, 0};  // character space = scale * model + off (feet at 0, centred)
  int clipOf[kGActs] = {-1, -1, -1, -1, -1};
  float height = 0.f;        // the side file's height (m), 0: the player's
  float walkSpeed = 3.f, runSpeed = 8.f;  // m/s the walk and run clips are played at their own pace (faster or slower to match; the game walks at 5, runs at 12)
  float turn = 0.f;          // radians about up, if the model doesn't face +z
  std::string path, error;
  // playing: the clip now, the one fading out
  int cur = -1, prev = -1; float curT = 0.f, prevT = 0.f, fade = 1.f;

  size_t bones() const { return boneNode.size(); }

  // Local transforms for a clip at time t (rest where it has no channel)
  void sample(int ci, float t, std::vector<GTrs> &L) const {
    if (ci < 0) return;
    const Clip &c = clips[size_t(ci)];
    for (const Chan &h : c.ch) {
      const int n = h.path == 1 ? 4 : 3, stride = h.interp == 2 ? 3 * n : n, at = h.interp == 2 ? n : 0;
      const size_t k = h.times.size();
      if (!k) continue;
      float v[4];
      auto key = [&](size_t i, float *o) { for (int j = 0; j < n; ++j) o[j] = h.vals[i * size_t(stride) + size_t(at + j)]; };
      if (t <= h.times[0] || k == 1) key(0, v);
      else if (t >= h.times[k - 1]) key(k - 1, v);
      else {
        const size_t i = size_t(std::upper_bound(h.times.begin(), h.times.end(), t) - h.times.begin()) - 1;
        float a[4], b[4]; key(i, a); key(i + 1, b);
        const float f = h.interp == 1 ? 0.f : (t - h.times[i]) / std::fmax(h.times[i + 1] - h.times[i], 1e-6f);
        if (h.path == 1) gNlerp(a, b, f, v); else for (int j = 0; j < n; ++j) v[j] = a[j] + (b[j] - a[j]) * f;
      }
      GTrs &o = L[size_t(h.node)];
      if (h.path == 0) {
        o.t = {v[0], v[1], v[2]};
        if (lockXZ[size_t(h.node)] && c.len > 0.f) {  // the clip's travel taken out (its sway kept)
          float a[3], b[3]; key(0, a); key(k - 1, b);
          const float f = (std::fmin(std::fmax(t, h.times[0]), h.times[k - 1]) - h.times[0]) / std::fmax(h.times[k - 1] - h.times[0], 1e-6f);
          o.t.x -= (b[0] - a[0]) * f; o.t.z -= (b[2] - a[2]) * f;
        }
      } else if (h.path == 1) { for (int j = 0; j < 4; ++j) o.q[j] = v[j]; }
      else o.s = {v[0], v[1], v[2]};
    }
  }
  // Bone matrices from local transforms
  std::vector<HBoneM> mats(const std::vector<GTrs> &L) const {
    std::vector<GAff> W(nodes.size());
    for (int i : order) {
      const Node &n = nodes[size_t(i)];
      const GAff loc = gFromTrs(L[size_t(i)]);
      W[size_t(i)] = n.parent >= 0 ? gMul(W[size_t(n.parent)], loc) : loc;
    }
    GAff C; C.r0 = {scale, 0, 0}; C.r1 = {0, scale, 0}; C.r2 = {0, 0, scale}; C.t = off;
    if (turn != 0.f) { const float c = std::cos(turn), s = std::sin(turn); C.r0 = {c * scale, 0, s * scale}; C.r2 = {-s * scale, 0, c * scale}; }
    std::vector<HBoneM> M(boneNode.size());
    for (size_t b = 0; b < M.size(); ++b) {
      const GAff a = gMul(C, b < nodes.size() ? W[size_t(boneNode[b])] : gMul(W[size_t(boneNode[b])], boneIbm[b]));
      M[b] = {a.r0, a.r1, a.r2, a.t};
    }
    return M;
  }
  std::vector<GTrs> restLocal() const { std::vector<GTrs> L(nodes.size()); for (size_t i = 0; i < nodes.size(); ++i) L[i] = nodes[i].rest; return L; }
  std::vector<HBoneM> clipMats(int ci, float t) const { std::vector<GTrs> L = restLocal(); sample(ci, t, L); return mats(L); }

  // The bones for this frame: the clip for what the body's doing, cross-faded from the last
  // vel: speed (m/s), air: 0..1 off the ground, sit: 0..1 seated
  std::vector<HBoneM> animate(float dt, float vel, float air, float sit) {
    int want = kGIdle;
    if (sit > 0.5f && clipOf[kGSit] >= 0) want = kGSit;
    else if (air > 0.5f && clipOf[kGJump] >= 0) want = kGJump;
    else if (vel > 0.5f * (walkSpeed + runSpeed) && clipOf[kGRun] >= 0) want = kGRun;
    else if (vel > 0.15f && clipOf[kGWalk] >= 0) want = kGWalk;
    const int ci = clipOf[want] >= 0 ? clipOf[want] : clipOf[kGIdle];
    if (ci != cur) { prev = cur; prevT = curT; cur = ci; curT = 0.f; fade = prev >= 0 ? 0.f : 1.f; }
    float rate = 1.f;
    if (want == kGWalk) rate = std::fmin(std::fmax(vel / walkSpeed, 0.5f), 2.f);
    if (want == kGRun) rate = std::fmin(std::fmax(vel / runSpeed, 0.6f), 1.8f);
    auto adv = [&](int c, float &t, float r) {
      if (c < 0) return;
      const float len = clips[size_t(c)].len;
      t += dt * r;
      if (len > 0.f) t = (c == clipOf[kGJump] && want == kGJump) ? std::fmin(t, len) : std::fmod(t, len);  // (a jump holds its last frame)
    };
    adv(cur, curT, rate); adv(prev, prevT, 1.f);
    fade = std::fmin(fade + dt / 0.2f, 1.f);
    std::vector<GTrs> A = restLocal();
    sample(cur, curT, A);
    if (fade < 1.f && prev >= 0) {
      std::vector<GTrs> B = restLocal();
      sample(prev, prevT, B);
      const float f = fade * fade * (3.f - 2.f * fade);
      for (size_t i = 0; i < A.size(); ++i) {
        GTrs &a = A[i]; const GTrs &b = B[i];
        a.t = b.t + (a.t - b.t) * f; a.s = b.s + (a.s - b.s) * f;
        float q[4]; gNlerp(b.q, a.q, f, q); for (int j = 0; j < 4; ++j) a.q[j] = q[j];
      }
    }
    return mats(A);
  }
  // The posed vertices' bounds
  void posedBounds(const std::vector<HBoneM> &M, V3 &lo, V3 &hi) const {
    lo = {1e9f, 1e9f, 1e9f}; hi = {-1e9f, -1e9f, -1e9f};
    for (const HumanSkinVert &s : mesh.sv) { V3 p, n; humanSkinVert(M.data(), s, p, n); lo = vmin(lo, p); hi = vmax(hi, p); }
  }
  // Size and place it: standing (the idle clip's first frame, else the rest pose) feet at 0, centred,
  // targetH tall (unless the side file says); the triangles remade standing, the bounds over what its clips do
  void fit(float targetH) {
    scale = 1.f; off = {0, 0, 0};
    V3 lo, hi;
    posedBounds(clipMats(clipOf[kGIdle], 0.f), lo, hi);
    scale = (height > 0.f ? height : targetH) / std::fmax(hi.y - lo.y, 1e-4f);
    off = V3{-(lo.x + hi.x) * 0.5f, -lo.y, -(lo.z + hi.z) * 0.5f} * scale;
    const std::vector<HBoneM> M = clipMats(clipOf[kGIdle], 0.f);
    std::vector<V3> pp(mesh.sv.size()), pn(mesh.sv.size());
    for (size_t i = 0; i < pp.size(); ++i) { humanSkinVert(M.data(), mesh.sv[i], pp[i], pn[i]); const float l = dot(pn[i], pn[i]); pn[i] = l > 1e-20f ? pn[i] * (1.f / std::sqrt(l)) : V3{0, 1, 0}; }
    for (size_t k = 0; k < mesh.tris.size(); ++k) {
      Tri &t = mesh.tris[k]; const auto &i3 = mesh.tv[k];
      t.v0 = pp[i3[0]]; t.v1 = pp[i3[1]]; t.v2 = pp[i3[2]]; t.n0 = pn[i3[0]]; t.n1 = pn[i3[1]]; t.n2 = pn[i3[2]];
    }
    mesh.lo = {1e9f, 1e9f, 1e9f}; mesh.hi = {-1e9f, -1e9f, -1e9f};
    for (int a = 0; a < kGActs; ++a) {
      if (clipOf[a] < 0 && a) continue;
      const float L = clipOf[a] >= 0 ? clips[size_t(clipOf[a])].len : 0.f;
      for (int k = 0; k < 6; ++k) { V3 l2, h2; posedBounds(clipMats(clipOf[a], L * float(k) / 6.f), l2, h2); mesh.lo = vmin(mesh.lo, l2); mesh.hi = vmax(mesh.hi, h2); }
    }
  }
  int findClip(const std::string &name) const {
    for (size_t i = 0; i < clips.size(); ++i) if (!strcasecmp(clips[i].name.c_str(), name.c_str())) return int(i);
    return -1;
  }
};

// The clip a name suggests: the exact word, else the shortest name holding it (none with a word that
// means something else: "WalkJump" isn't a walk)
inline int gltfGuessClip(const GltfChar &g, int act) {
  static const char *const kWords[kGActs][4] = {{"idle", "stand", nullptr, nullptr}, {"walk", nullptr, nullptr, nullptr},
                                                {"run", "sprint", nullptr, nullptr}, {"sit", nullptr, nullptr, nullptr}, {"jump", "fall", nullptr, nullptr}};
  static const char *const kNot[] = {"back", "left", "right", "strafe", "turn", "attack", "hit", "death", "die", "start", "land", "down", "carry", "crouch", "sneak"};
  auto lower = [](std::string s) { for (char &c : s) c = char(std::tolower((unsigned char)c)); return s; };
  for (int pass = 0; pass < 2; ++pass) {
    int best = -1; size_t bestLen = 1u << 30;
    for (size_t i = 0; i < g.clips.size(); ++i) {
      const std::string n = lower(g.clips[i].name);
      bool has = false;
      for (int w = 0; w < 4 && kWords[act][w]; ++w) has = has || (pass == 0 ? n == kWords[act][w] : n.find(kWords[act][w]) != std::string::npos);
      if (!has) continue;
      bool bad = false;
      for (int a = 0; a < kGActs; ++a) if (a != act) for (int w = 0; w < 4 && kWords[a][w]; ++w) bad = bad || (n.find(kWords[a][w]) != std::string::npos && !(act == kGSit && a == kGIdle) && !(act == kGJump && a == kGIdle));
      if (act == kGIdle && (n.find("unarmed") != std::string::npos || n.find("sit") != std::string::npos)) bad = true;  // (a plain idle first)
      for (const char *x : kNot) bad = bad || n.find(x) != std::string::npos;
      if (bad && pass == 1) continue;
      if (n.size() < bestLen) { best = int(i); bestLen = n.size(); }
    }
    if (best >= 0) return best;
  }
  if (act == kGIdle) {  // no idle: any clip but the obvious others, else none (the rest pose)
    for (size_t i = 0; i < g.clips.size(); ++i) { std::string n = lower(g.clips[i].name); if (n.find("pose") != std::string::npos || n.find("idle") != std::string::npos) return int(i); }
  }
  return -1;
}

// Load a character. ms: the materials and textures every body shares (this one's appended).
// targetH: the height to scale to (m), unless the side file sets one.
inline bool loadGltfChar(const std::string &path, MaterialSet &ms, float targetH, GltfChar &g) {
  g = GltfChar{}; g.path = path;
  cgltf_options opt{}; cgltf_data *data = nullptr;
  if (cgltf_parse_file(&opt, path.c_str(), &data) != cgltf_result_success) { g.error = "can't read " + path; return false; }
  if (cgltf_load_buffers(&opt, data, path.c_str()) != cgltf_result_success) { g.error = "can't load the buffers of " + path; cgltf_free(data); return false; }
  const size_t nN = data->nodes_count;
  g.nodes.resize(nN);
  for (size_t i = 0; i < nN; ++i) {
    const cgltf_node &n = data->nodes[i]; GltfChar::Node &o = g.nodes[i];
    o.name = n.name ? n.name : "";
    o.parent = n.parent ? int(n.parent - data->nodes) : -1;
    if (n.has_matrix) {  // (a matrix node: split into its parts, so a clip can still move it)
      const GAff mt = gFromCols(n.matrix);
      const V3 c0{mt.r0.x, mt.r1.x, mt.r2.x}, c1{mt.r0.y, mt.r1.y, mt.r2.y}, c2{mt.r0.z, mt.r1.z, mt.r2.z};
      const float sx = len(c0), sy = len(c1), sz = len(c2);
      o.rest.t = mt.t; o.rest.s = {sx, sy, sz};
      const float m00 = c0.x / sx, m11 = c1.y / sy, m22 = c2.z / sz, m21 = c1.z / sy, m12 = c2.y / sz, m02 = c2.x / sz, m20 = c0.z / sx, m10 = c0.y / sx, m01 = c1.x / sy;
      const float tr = m00 + m11 + m22; float q[4];
      if (tr > 0.f) { const float s = std::sqrt(tr + 1.f) * 2.f; q[3] = 0.25f * s; q[0] = (m21 - m12) / s; q[1] = (m02 - m20) / s; q[2] = (m10 - m01) / s; }
      else if (m00 > m11 && m00 > m22) { const float s = std::sqrt(1.f + m00 - m11 - m22) * 2.f; q[3] = (m21 - m12) / s; q[0] = 0.25f * s; q[1] = (m01 + m10) / s; q[2] = (m02 + m20) / s; }
      else if (m11 > m22) { const float s = std::sqrt(1.f + m11 - m00 - m22) * 2.f; q[3] = (m02 - m20) / s; q[0] = (m01 + m10) / s; q[1] = 0.25f * s; q[2] = (m12 + m21) / s; }
      else { const float s = std::sqrt(1.f + m22 - m00 - m11) * 2.f; q[3] = (m10 - m01) / s; q[0] = (m02 + m20) / s; q[1] = (m12 + m21) / s; q[2] = 0.25f * s; }
      for (int j = 0; j < 4; ++j) o.rest.q[j] = q[j];
    } else {
      if (n.has_translation) o.rest.t = {n.translation[0], n.translation[1], n.translation[2]};
      if (n.has_rotation) for (int j = 0; j < 4; ++j) o.rest.q[j] = n.rotation[j];
      if (n.has_scale) o.rest.s = {n.scale[0], n.scale[1], n.scale[2]};
    }
  }
  {  // parents before children
    std::vector<char> done(nN, 0);
    std::function<void(int)> visit = [&](int i) {
      if (done[size_t(i)]) return;
      if (g.nodes[size_t(i)].parent >= 0) visit(g.nodes[size_t(i)].parent);
      done[size_t(i)] = 1; g.order.push_back(i);
    };
    for (size_t i = 0; i < nN; ++i) visit(int(i));
  }
  // the side file: hide, clip, height, walkspeed, runspeed, turn
  std::string side = path.substr(0, path.find_last_of('.')) + ".txt";
  std::vector<std::pair<int, std::string>> named;
  if (FILE *f = fopen(side.c_str(), "r")) {
    char line[512];
    while (fgets(line, sizeof line, f)) {
      std::string s = line; while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
      if (s.empty() || s[0] == '#') continue;
      const size_t sp = s.find(' '); const std::string k = s.substr(0, sp), v = sp == std::string::npos ? "" : s.substr(sp + 1);
      if (k == "hide") { for (auto &n : g.nodes) if (n.name == v) n.hidden = true; }
      else if (k == "show") { for (auto &n : g.nodes) if (n.name == v) n.hidden = false; }
      else if (k == "height") g.height = float(atof(v.c_str()));
      else if (k == "walkspeed") g.walkSpeed = std::fmax(float(atof(v.c_str())), 0.1f);
      else if (k == "runspeed") g.runSpeed = std::fmax(float(atof(v.c_str())), 0.2f);
      else if (k == "turn") g.turn = float(atof(v.c_str())) * 0.0174533f;
      else if (k == "clip") {
        const size_t s2 = v.find(' ');
        for (int a = 0; a < kGActs; ++a) if (v.substr(0, s2) == kGActName[a] && s2 != std::string::npos) named.push_back({a, v.substr(s2 + 1)});
      }
    }
    fclose(f);
  }
  // clips
  for (size_t ai = 0; ai < data->animations_count; ++ai) {
    const cgltf_animation &an = data->animations[ai];
    GltfChar::Clip c; c.name = an.name ? an.name : ("clip " + std::to_string(ai));
    for (size_t k = 0; k < an.channels_count; ++k) {
      const cgltf_animation_channel &ch = an.channels[k];
      if (!ch.target_node || !ch.sampler) continue;
      int path = ch.target_path == cgltf_animation_path_type_translation ? 0 : ch.target_path == cgltf_animation_path_type_rotation ? 1 :
                 ch.target_path == cgltf_animation_path_type_scale ? 2 : -1;
      if (path < 0) continue;  // (morph weights: later)
      GltfChar::Chan h; h.node = int(ch.target_node - data->nodes); h.path = path;
      h.interp = ch.sampler->interpolation == cgltf_interpolation_type_step ? 1 : ch.sampler->interpolation == cgltf_interpolation_type_cubic_spline ? 2 : 0;
      const cgltf_accessor *in = ch.sampler->input, *out = ch.sampler->output;
      h.times.resize(in->count);
      for (size_t i = 0; i < in->count; ++i) cgltf_accessor_read_float(in, i, &h.times[i], 1);
      const int n = path == 1 ? 4 : 3;
      h.vals.resize(out->count * size_t(n));
      for (size_t i = 0; i < out->count; ++i) cgltf_accessor_read_float(out, i, &h.vals[i * size_t(n)], cgltf_size(n));
      if (!h.times.empty()) c.len = std::fmax(c.len, h.times.back());
      c.ch.push_back(std::move(h));
    }
    g.clips.push_back(std::move(c));
  }
  {  // the clips' travel taken out at the top of what they move (nothing above it animated)
    std::vector<char> anim(nN, 0);
    for (const auto &c : g.clips) for (const auto &h : c.ch) anim[size_t(h.node)] = 1;
    g.lockXZ.assign(nN, 0);
    for (size_t i = 0; i < nN; ++i) {
      if (!anim[i]) continue;
      bool above = false;
      for (int p = g.nodes[i].parent; p >= 0; p = g.nodes[size_t(p)].parent) above = above || anim[size_t(p)];
      g.lockXZ[i] = !above;
    }
  }
  for (int a = 0; a < kGActs; ++a) g.clipOf[a] = gltfGuessClip(g, a);
  for (auto &[a, name] : named) { const int c = g.findClip(name); if (c >= 0) g.clipOf[a] = c; else fprintf(stderr, "%s: no clip \"%s\"\n", side.c_str(), name.c_str()); }
  // bones: every node's own, then each skin's joints
  for (size_t i = 0; i < nN; ++i) { g.boneNode.push_back(int(i)); g.boneIbm.push_back(GAff{}); }
  std::vector<uint32_t> skinBone0(data->skins_count, 0);
  for (size_t si = 0; si < data->skins_count; ++si) {
    const cgltf_skin &sk = data->skins[si];
    skinBone0[si] = uint32_t(g.boneNode.size());
    for (size_t j = 0; j < sk.joints_count; ++j) {
      GAff ibm;
      if (sk.inverse_bind_matrices) { float m[16]; cgltf_accessor_read_float(sk.inverse_bind_matrices, j, m, 16); ibm = gFromCols(m); }
      g.boneNode.push_back(int(sk.joints[j] - data->nodes)); g.boneIbm.push_back(ibm);
    }
  }
  if (g.boneNode.size() > 65535) { g.error = "too many bones"; cgltf_free(data); return false; }
  // images and materials (appended to the shared set)
  std::vector<int> imageTex(data->images_count, -1);
  const std::string dir = path.substr(0, path.find_last_of("/\\") + 1);
  for (size_t i = 0; i < data->images_count; ++i) {
    const cgltf_image &im = data->images[i]; int w = 0, h = 0, c = 0; unsigned char *px = nullptr;
    if (im.buffer_view) px = stbi_load_from_memory((const uint8_t *)im.buffer_view->buffer->data + im.buffer_view->offset, int(im.buffer_view->size), &w, &h, &c, 4);
    else if (im.uri && strncmp(im.uri, "data:", 5) != 0) { std::string u = im.uri; cgltf_decode_uri(u.data()); u.resize(strlen(u.c_str())); px = stbi_load((dir + u).c_str(), &w, &h, &c, 4); }
    if (px) { imageTex[i] = ms.addTexture(w, h, px); stbi_image_free(px); }
  }
  auto texOf = [&](const cgltf_texture_view &tv) { return tv.texture && tv.texture->image ? imageTex[size_t(tv.texture->image - data->images)] : -1; };
  const int mat0 = int(ms.mats.size());
  for (size_t i = 0; i < data->materials_count; ++i) {
    const cgltf_material &gm = data->materials[i]; Material m; m.roughness = 0.6f;
    if (gm.has_pbr_metallic_roughness) {
      const auto &p = gm.pbr_metallic_roughness;
      m.baseColor = {p.base_color_factor[0], p.base_color_factor[1], p.base_color_factor[2]}; m.alpha = p.base_color_factor[3];
      m.metallic = p.metallic_factor; m.roughness = p.roughness_factor;
      m.baseTex = texOf(p.base_color_texture); m.mrTex = texOf(p.metallic_roughness_texture);
    }
    const float es = gm.has_emissive_strength ? gm.emissive_strength.emissive_strength : 1.f;
    m.emissive = V3{gm.emissive_factor[0], gm.emissive_factor[1], gm.emissive_factor[2]} * es; m.emTex = texOf(gm.emissive_texture);
    m.normTex = texOf(gm.normal_texture);
    if (gm.alpha_mode == cgltf_alpha_mode_mask) m.alphaCutoff = gm.alpha_cutoff; else if (gm.alpha_mode == cgltf_alpha_mode_blend) m.alphaCutoff = 0.5f;
    ms.mats.push_back(m);
  }
  const int matPlain = int(ms.mats.size());
  { Material m; m.baseColor = {0.8f, 0.8f, 0.8f}; m.roughness = 0.6f; ms.mats.push_back(m); }
  // geometry: every shown mesh node, its vertices at rest in the model's own space and their bones
  std::vector<std::array<uint32_t, 3>> tv; std::vector<int> tmat; std::vector<float> tuv;
  std::vector<HumanSkinVert> sv;
  for (size_t ni = 0; ni < nN; ++ni) {
    const cgltf_node &node = data->nodes[ni];
    if (!node.mesh) continue;
    bool hid = false;
    for (int p = int(ni); p >= 0; p = g.nodes[size_t(p)].parent) hid = hid || g.nodes[size_t(p)].hidden;
    if (hid) continue;
    const cgltf_skin *sk = node.skin;
    for (size_t pi = 0; pi < node.mesh->primitives_count; ++pi) {
      const cgltf_primitive &pr = node.mesh->primitives[pi];
      if (pr.type != cgltf_primitive_type_triangles) continue;
      const cgltf_accessor *aP = nullptr, *aN = nullptr, *aT = nullptr, *aJ = nullptr, *aW = nullptr;
      for (size_t a = 0; a < pr.attributes_count; ++a) {
        const auto &at = pr.attributes[a];
        if (at.type == cgltf_attribute_type_position) aP = at.data;
        else if (at.type == cgltf_attribute_type_normal) aN = at.data;
        else if (at.type == cgltf_attribute_type_texcoord && at.index == 0) aT = at.data;
        else if (at.type == cgltf_attribute_type_joints && at.index == 0) aJ = at.data;
        else if (at.type == cgltf_attribute_type_weights && at.index == 0) aW = at.data;
      }
      if (!aP) continue;
      const bool skinned = sk && aJ && aW;
      const uint32_t base = uint32_t(sv.size());
      const size_t nv = aP->count;
      std::vector<float> uv(2 * nv, 0.f);
      for (size_t v = 0; v < nv; ++v) {
        HumanSkinVert s{}; float f[4];
        cgltf_accessor_read_float(aP, v, f, 3); s.p = {f[0], f[1], f[2]};
        if (aN) { cgltf_accessor_read_float(aN, v, f, 3); s.n = {f[0], f[1], f[2]}; }
        if (aT) cgltf_accessor_read_float(aT, v, &uv[2 * v], 2);
        uint32_t id[4] = {uint32_t(ni), 0, 0, 0}; float w[4] = {1, 0, 0, 0};
        if (skinned) {
          cgltf_uint j[4] = {0, 0, 0, 0}; cgltf_accessor_read_uint(aJ, v, j, 4); cgltf_accessor_read_float(aW, v, w, 4);
          const uint32_t b0 = skinBone0[size_t(sk - data->skins)];
          float ws = 0.f;
          for (int k = 0; k < 4; ++k) { id[k] = j[k] < sk->joints_count ? b0 + uint32_t(j[k]) : b0; w[k] = std::fmax(w[k], 0.f); ws += w[k]; }
          if (ws <= 0.f) { w[0] = 1.f; ws = 1.f; }
          for (float &x : w) x /= ws;
        }
        s.b01 = id[0] | (id[1] << 16); s.b23 = id[2] | (id[3] << 16);
        for (int k = 0; k < 4; ++k) s.w[k] = w[k];
        sv.push_back(s);
      }
      const size_t ni2 = pr.indices ? pr.indices->count : nv;
      const int mat = pr.material ? mat0 + int(pr.material - data->materials) : matPlain;
      for (size_t k = 0; k + 2 < ni2; k += 3) {
        uint32_t i3[3];
        for (int c = 0; c < 3; ++c) i3[c] = pr.indices ? uint32_t(cgltf_accessor_read_index(pr.indices, k + size_t(c))) : uint32_t(k + size_t(c));
        tv.push_back({base + i3[0], base + i3[1], base + i3[2]}); tmat.push_back(mat);
        for (int c = 0; c < 3; ++c) { tuv.push_back(uv[2 * i3[c]]); tuv.push_back(uv[2 * i3[c] + 1]); }
      }
      if (!aN) {  // (no normals: from the faces)
        for (size_t k = tv.size() - ni2 / 3; k < tv.size(); ++k) {
          const V3 a = sv[tv[k][0]].p, b = sv[tv[k][1]].p, c = sv[tv[k][2]].p, fn = cross(b - a, c - a);
          for (int c2 = 0; c2 < 3; ++c2) sv[tv[k][size_t(c2)]].n = sv[tv[k][size_t(c2)]].n + fn;
        }
      }
    }
  }
  cgltf_free(data);
  for (HumanSkinVert &s : sv) { const float l = dot(s.n, s.n); s.n = l > 1e-20f ? s.n * (1.f / std::sqrt(l)) : V3{0, 1, 0}; }
  if (tv.empty()) { g.error = "no triangles (every mesh hidden?)"; return false; }
  HumanMesh &m = g.mesh;
  m.sv = std::move(sv); m.tv = std::move(tv);
  m.tris.resize(m.tv.size());
  for (size_t k = 0; k < m.tris.size(); ++k) { for (int c = 0; c < 6; ++c) m.tris[k].uv[c] = tuv[6 * k + size_t(c)]; m.tris[k].mat = tmat[k]; }
  g.fit(targetH);
  return true;
}
