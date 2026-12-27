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
#include <cstring>
#include <cstdlib>
#include <functional>
#include <map>
#include <array>
#include <algorithm>
#include <dirent.h>
#include <unordered_map>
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

// What the body does: the clip for each (found by name, or the side file's "clip ACTION NAME")
enum GAct { kGIdle, kGWalk, kGRun, kGSit, kGJump, kGSitGround, kGWave, kGCheer, kGDance, kGYes, kGNo, kGTalk, kGChop, kGInteract, kGPunch, kGActs };
static const char *const kGActName[kGActs] = {"idle", "walk", "run", "sit", "jump", "sitground", "wave", "cheer", "dance", "yes", "no", "talk", "chop", "interact", "punch"};

// What a body is doing this frame (from its CharacterAnim: gltfMoveOf, main.cpp)
struct GltfMove {
  float vel = 0.f, air = 0.f, sit = 0.f, seatH = 0.5f;  // speed (m/s), 0..1 off the ground, 0..1 seated, the seat's height (m)
  int act = -1;  // a gesture, work or talk mapped to a GAct (-1: none)
};

// One body playing a model: its size (scale and place, from its height) and its clips
struct GltfPlay {
  float scale = 1.f; V3 off{0, 0, 0};
  int cur = -1, prev = -1; float curT = 0.f, prevT = 0.f, fade = 1.f;
  double lastT = -1.0;  // (villagers: the time it was last posed, for its dt)
};

struct GltfChar {
  struct Node { std::string name; int parent = -1; GTrs rest; bool hidden = false, mesh = false; };
  struct Chan { int node, path; int interp; std::vector<float> times, vals; };  // path 0 translation, 1 rotation, 2 scale; interp 0 linear, 1 step, 2 cubic
  struct Clip { std::string name; float len = 0.f; std::vector<Chan> ch; };
  std::vector<Node> nodes; std::vector<int> order;  // parents before children
  std::vector<Clip> clips;
  std::vector<char> lockXZ;  // nodes whose walk forward is taken out (the top of the skeleton: the game moves you)
  // bones: only those the mesh uses (a node's own for rigid parts, a skin joint's with its inverse bind; joints
  // shared by several skins once), then the hands' own: what the GPU skins with
  std::vector<int> boneNode; std::vector<GAff> boneIbm;
  int handBone[2] = {-1, -1};  // the hands' bones (their nodes' own)
  // a humanoid's bones by role ("hips", "leftUpperArm", ...: VRM's names), from a VRM file or guessed from the names
  std::map<std::string, int> roles;
  int vrm = -1;              // a VRM avatar: 0 (0.x) or 1 (1.0); -1 not
  std::string vrmTitle, vrmLicense;
  int borrowed = 0;          // clips taken from the game's own (it had none: a humanoid moves as the Knight does)
  float armsDown = -1.f;     // degrees the upper arms are brought down in clips from another humanoid (the side file's; -1: 35 for the Knight's, else 0)
  HumanMesh mesh;            // standing, in character space, fitted to fitH (scale, off); a body fitH * k tall is it scaled by k
  float scale = 1.f; V3 off{0, 0, 0}, rlo{0, 0, 0}, rhi{0, 0, 0};  // character space = scale * model + off (feet at 0, centred); standing bounds at scale 1
  float fitH = 1.75f;
  int clipOf[kGActs];
  int hand[2] = {-1, -1};    // the nodes things are held at (side found by where they are)
  float height = 0.f;        // the side file's height (m), 0: the body's own
  float walkSpeed = 3.f, runSpeed = 8.f;  // m/s the walk and run clips are played at their own pace (faster or slower to match; the game walks at 5, runs at 12)
  float turn = 0.f;          // radians about up, if the model doesn't face +z
  std::string path, error;
  GltfPlay play;             // the player's (tests: the model's own)
  std::vector<std::string> morphs;  // the shape keys the face uses, and as which unit
  // Paints: the model's biggest materials (most triangles, up to 4), which the character screen can recolour
  struct Paint { int mat; std::string name; };
  std::vector<Paint> paints;
  std::unordered_map<int, int> tintSrc;   // a vertex-color copy -> the material it's of
  std::map<uint64_t, int> painted;        // (material, color) -> its recoloured copy (kept: picked again, the same)
  GltfChar() { for (int &c : clipOf) c = -1; }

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
        const float span = std::fmax(h.times[i + 1] - h.times[i], 1e-6f), f = h.interp == 1 ? 0.f : (t - h.times[i]) / span;
        if (h.interp == 2) {  // cubic spline: Hermite, the out-tangent of this key and the in-tangent of the next (each key: in, value, out)
          const float f2 = f * f, f3 = f2 * f, h00 = 2 * f3 - 3 * f2 + 1, h10 = f3 - 2 * f2 + f, h01 = -2 * f3 + 3 * f2, h11 = f3 - f2;
          float l = 0.f;
          for (int j = 0; j < n; ++j) {
            const float bo = h.vals[i * size_t(stride) + size_t(2 * n + j)], ai = h.vals[(i + 1) * size_t(stride) + size_t(j)];
            v[j] = h00 * a[j] + h10 * span * bo + h01 * b[j] + h11 * span * ai; l += v[j] * v[j];
          }
          if (h.path == 1) { l = l > 1e-20f ? 1.f / std::sqrt(l) : 0.f; for (int j = 0; j < 4; ++j) v[j] *= l; }
        } else if (h.path == 1) gNlerp(a, b, f, v); else for (int j = 0; j < n; ++j) v[j] = a[j] + (b[j] - a[j]) * f;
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
  // Bone matrices from local transforms, for a body of this size
  // Every node's world transform (in the model's space, unscaled)
  std::vector<GAff> worlds(const std::vector<GTrs> &L) const {
    std::vector<GAff> W(nodes.size());
    for (int i : order) {
      const Node &n = nodes[size_t(i)];
      const GAff loc = gFromTrs(L[size_t(i)]);
      W[size_t(i)] = n.parent >= 0 ? gMul(W[size_t(n.parent)], loc) : loc;
    }
    return W;
  }
  GAff place(float sc, V3 of) const {  // model space -> character space
    GAff C; C.r0 = {sc, 0, 0}; C.r1 = {0, sc, 0}; C.r2 = {0, 0, sc}; C.t = of;
    if (turn != 0.f) { const float c = std::cos(turn), s = std::sin(turn); C.r0 = {c * sc, 0, s * sc}; C.r2 = {-s * sc, 0, c * sc}; }
    return C;
  }
  std::vector<HBoneM> mats(const std::vector<GTrs> &L, float sc, V3 of) const {
    const std::vector<GAff> W = worlds(L);
    const GAff C = place(sc, of);
    std::vector<HBoneM> M(boneNode.size());
    for (size_t b = 0; b < M.size(); ++b) {
      const GAff a = gMul(C, gMul(W[size_t(boneNode[b])], boneIbm[b]));
      M[b] = {a.r0, a.r1, a.r2, a.t};
    }
    return M;
  }
  // Each node's place standing (character space at scale 1, the idle's first frame): finding hands
  std::vector<V3> standingNodes() const {
    std::vector<GTrs> L = restLocal(); sample(clipOf[kGIdle], 0.f, L);
    const std::vector<GAff> W = worlds(L); const GAff C = place(scale, off);
    std::vector<V3> P(W.size()); for (size_t i = 0; i < W.size(); ++i) P[i] = gMul(C, W[i]).t;
    return P;
  }
  std::vector<GTrs> restLocal() const { std::vector<GTrs> L(nodes.size()); for (size_t i = 0; i < nodes.size(); ++i) L[i] = nodes[i].rest; return L; }
  std::vector<HBoneM> clipMats(int ci, float t) const { std::vector<GTrs> L = restLocal(); sample(ci, t, L); return mats(L, scale, off); }
  // A body h tall (the side file's height wins): its scale and place
  GltfPlay sized(float h) const {
    GltfPlay p; const float k = (height > 0.f ? height : h) / (height > 0.f ? height : fitH);
    p.scale = scale * k; p.off = off * k; return p;
  }
  float sizeOf(const GltfPlay &p) const { return scale > 0.f ? p.scale / scale : 1.f; }  // (its bounds: the mesh's times this)

  // The clip for what the body's doing
  int pick(const GltfMove &m, int &want) const {
    want = kGIdle;
    if (m.sit > 0.5f) want = m.seatH < 0.2f && clipOf[kGSitGround] >= 0 ? kGSitGround : kGSit;
    else if (m.air > 0.5f) want = kGJump;
    else if (m.vel > 0.5f * (walkSpeed + runSpeed) && clipOf[kGRun] >= 0) want = kGRun;
    else if (m.vel > 0.15f) want = kGWalk;
    else if (m.act >= 0 && clipOf[m.act] >= 0) want = m.act;
    if (clipOf[want] < 0 && want == kGRun) want = kGWalk;
    return clipOf[want] >= 0 ? clipOf[want] : clipOf[kGIdle];
  }
  // The bones for this frame: the clip for what the body's doing, cross-faded from the last
  std::vector<HBoneM> animate(GltfPlay &p, float dt, const GltfMove &m) const {
    int want; const int ci = pick(m, want);
    if (ci != p.cur) { p.prev = p.cur; p.prevT = p.curT; p.cur = ci; p.curT = 0.f; p.fade = p.prev >= 0 ? 0.f : 1.f; }
    float rate = 1.f;
    if (want == kGWalk) rate = std::fmin(std::fmax(m.vel / walkSpeed, 0.5f), 2.f);
    if (want == kGRun) rate = std::fmin(std::fmax(m.vel / runSpeed, 0.6f), 1.8f);
    auto adv = [&](int c, float &t, float r, bool hold) {
      if (c < 0) return;
      const float len = clips[size_t(c)].len;
      t += dt * r;
      if (len > 0.f) t = hold ? std::fmin(t, len) : std::fmod(t, len);
    };
    adv(p.cur, p.curT, rate, want == kGJump);  // (a jump holds its last frame)
    adv(p.prev, p.prevT, 1.f, false);
    p.fade = std::fmin(p.fade + dt / 0.2f, 1.f);
    std::vector<GTrs> A = restLocal();
    sample(p.cur, p.curT, A);
    if (p.fade < 1.f && p.prev >= 0) {
      std::vector<GTrs> B = restLocal();
      sample(p.prev, p.prevT, B);
      const float f = p.fade * p.fade * (3.f - 2.f * p.fade);
      for (size_t i = 0; i < A.size(); ++i) {
        GTrs &a = A[i]; const GTrs &b = B[i];
        a.t = b.t + (a.t - b.t) * f; a.s = b.s + (a.s - b.s) * f;
        float q[4]; gNlerp(b.q, a.q, f, q); for (int j = 0; j < 4; ++j) a.q[j] = q[j];
      }
    }
    return mats(A, p.scale, p.off);
  }
  std::vector<HBoneM> animate(float dt, const GltfMove &m) { return animate(play, dt, m); }
  // Where its hands are (character space), from its bones: false if it has none
  bool hands(const std::vector<HBoneM> &M, V3 out[2]) const {
    if (handBone[0] < 0 || handBone[1] < 0 || size_t(std::max(handBone[0], handBone[1])) >= M.size()) return false;
    for (int k = 0; k < 2; ++k) out[k] = M[size_t(handBone[k])].t;
    return true;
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
    posedBounds(clipMats(clipOf[kGIdle], 0.f), rlo, rhi);
    fitH = height > 0.f ? height : targetH;
    scale = fitH / std::fmax(rhi.y - rlo.y, 1e-4f);
    off = V3{-(rlo.x + rhi.x) * 0.5f, -rlo.y, -(rlo.z + rhi.z) * 0.5f} * scale;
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
    const int c = play.cur, pv = play.prev; const float ct = play.curT, pt = play.prevT, fd = play.fade;
    play = sized(fitH); play.cur = c; play.prev = pv; play.curT = ct; play.prevT = pt; play.fade = fd;
  }
  // What it does with which clip ("idle Idle, walk Walking_A, ...; none for dance, talk")
  std::string report() const {
    std::string have, none;
    for (int a = 0; a < kGActs; ++a) {
      std::string &o = clipOf[a] >= 0 ? have : none;
      if (!o.empty()) o += ", ";
      o += kGActName[a];
      if (clipOf[a] >= 0) o += " " + clips[size_t(clipOf[a])].name;
    }
    std::string faces;
    for (const std::string &m : morphs) faces += (faces.empty() ? "" : ", ") + m;
    std::string pre;
    if (vrm >= 0) pre = "VRM " + std::string(vrm ? "1.0" : "0.x") + (vrmTitle.empty() ? "" : " \"" + vrmTitle + "\"") + (vrmLicense.empty() ? "" : ", licence " + vrmLicense) + "; ";
    if (borrowed) pre += "the Knight's clips (" + std::to_string(borrowed) + ", by role); ";
    return pre + (have.empty() ? std::string("no clips (its rest pose)") : have) + (none.empty() ? "" : "; none for " + none) + "; face: " + (faces.empty() ? "no shape keys it can use" : faces);
  }
  // Short, for a line on screen: "Clips for 10 of 15 actions; none for wave, dance, yes, no, talk"
  std::string summary() const {
    int n = 0; std::string none;
    for (int a = 0; a < kGActs; ++a) { if (clipOf[a] >= 0) ++n; else { if (!none.empty()) none += ", "; none += kGActName[a]; } }
    if (!n) return "No clips found: it stands in its rest pose";
    return "Clips for " + std::to_string(n) + " of " + std::to_string(int(kGActs)) + " actions" + (none.empty() ? "" : "; none for " + none);
  }
  int findClip(const std::string &name) const {
    for (size_t i = 0; i < clips.size(); ++i) if (!strcasecmp(clips[i].name.c_str(), name.c_str())) return int(i);
    return -1;
  }
};

// A clip's name as words: split at anything not a letter or digit and where lower case turns upper
// ("WalkJump", "Sit_Chair_Idle", "mixamorig|Walking"), all lower case
inline std::vector<std::string> gltfWords(const std::string &n) {
  std::vector<std::string> w; std::string cur;
  for (size_t i = 0; i < n.size(); ++i) {
    const unsigned char c = (unsigned char)n[i];
    if (!std::isalnum(c)) { if (!cur.empty()) w.push_back(cur); cur.clear(); continue; }
    if (std::isupper(c) && i > 0 && std::islower((unsigned char)n[i - 1]) && !cur.empty()) { w.push_back(cur); cur.clear(); }
    cur += char(std::tolower(c));
  }
  if (!cur.empty()) w.push_back(cur);
  return w;
}
// Does a word mean this? (a word starting with it, "walking"; a very short one exactly, "no")
inline bool gltfWordIs(const std::string &w, const char *key) {
  const size_t k = strlen(key);
  return k <= 2 ? w == key : w.compare(0, k, key) == 0;
}

// The clip a name suggests: the one whose words hold the action's word with the fewest other words,
// none naming another action, a direction or a part of a move (start, land): "WalkJump" isn't a walk,
// "Sit_Chair_Down" isn't sitting, "Running_Strafe_Left" isn't the run
inline int gltfGuessClip(const GltfChar &g, int act) {
  static const char *const kWords[kGActs][6] = {
      {"idle", "breath"}, {"walk"}, {"run", "jog", "sprint"}, {"sit", "seat"}, {"jump", "fall"},
      {"sit"}, {"wave", "waving", "greet", "hello"}, {"cheer", "clap", "celebrat", "victory", "thumbs"}, {"dance", "danc"},
      {"yes", "nod", "agree"}, {"no", "shake", "disagree"}, {"talk", "speak", "convers", "explain"},
      {"chop", "hammer", "slash"}, {"interact", "use", "pick", "gather", "pickup"}, {"punch", "box", "spar"}};
  static const char *const kNot[] = {"back", "backward", "backwards", "left", "right", "strafe", "turn", "start", "land", "down", "stand", "standup",
                                     "death", "die", "dead", "hit", "aim", "aiming", "reload", "lie", "crouch", "sneak", "carry", "pose", "t", "tpose"};
  auto has = [&](const std::vector<std::string> &ws, int a) {
    for (const auto &w : ws) for (int k = 0; k < 6 && kWords[a][k]; ++k) if (gltfWordIs(w, kWords[a][k])) return true;
    return false;
  };
  int best = -1, bestBad = 1 << 30; size_t bestN = 1u << 30, bestLen = 1u << 30;
  for (size_t i = 0; i < g.clips.size(); ++i) {
    const std::vector<std::string> ws = gltfWords(g.clips[i].name);
    if (!has(ws, act)) continue;
    const bool ground = std::any_of(ws.begin(), ws.end(), [](const std::string &w) { return w == "floor" || w == "ground"; });
    if (act == kGSitGround && !ground) continue;
    if (act == kGSit && ground) continue;
    int bad = 0;
    for (int a = 0; a < kGActs; ++a) {
      if (a == act || a == kGIdle || (act == kGSitGround && a == kGSit) || (act == kGSit && a == kGSitGround)) continue;
      if (has(ws, a)) bad += 2;
    }
    if (act == kGIdle && std::any_of(ws.begin(), ws.end(), [](const std::string &w) { return w == "unarmed" || w == "melee" || w == "ranged" || w == "2h" || w == "1h"; })) bad += 1;  // (a plain idle first)
    for (const auto &w : ws) for (const char *x : kNot) if (w == x) bad += 2;
    if (bad > bestBad) continue;
    if (bad < bestBad || ws.size() < bestN || (ws.size() == bestN && g.clips[i].name.size() < bestLen)) {
      best = int(i); bestBad = bad; bestN = ws.size(); bestLen = g.clips[i].name.size();
    }
  }
  if (best >= 0 && (bestBad == 0 || act <= kGJump)) return best;  // (an extra action only on a clean name)
  if (act == kGIdle && best < 0 && g.clips.size() == 1) return 0;  // (one clip, named for nothing: "mixamo.com")
  return act == kGIdle ? best : -1;
}

// The hands: nodes named for one (handslot, hand, palm, wrist; not a finger, IK or pole target), two on
// opposite sides standing, the best kind each side, the middle one of several (Palm1-3)
inline void gltfFindHands(GltfChar &g) {
  static const char *const kKind[] = {"handslot", "grip", "hand", "palm", "wrist"};
  static const char *const kNo[] = {"thumb", "index", "middle", "ring", "pinky", "little", "finger", "ik", "pole", "target", "offhand", "sword", "shield"};
  const std::vector<V3> M = g.standingNodes();
  std::vector<int> cand[2]; int bestKind[2] = {99, 99};
  for (size_t i = 0; i < g.nodes.size(); ++i) {
    if (g.nodes[i].mesh) continue;  // (a skinned mesh's node isn't where it's drawn)
    const std::vector<std::string> ws = gltfWords(g.nodes[i].name);
    std::string all; for (const auto &w : ws) all += w;
    bool no = false; for (const auto &w : ws) for (const char *x : kNo) no = no || gltfWordIs(w, x);
    if (no) continue;
    int kind = 99;
    for (int k = 0; k < 5 && kind == 99; ++k) if (all.find(kKind[k]) != std::string::npos) kind = k;
    if (kind == 99) continue;
    const float x = M[i].x;
    if (std::fabs(x) < 1e-4f) continue;
    const int side = x < 0.f ? 0 : 1;
    if (kind < bestKind[side]) { bestKind[side] = kind; cand[side].clear(); }
    if (kind == bestKind[side]) cand[side].push_back(int(i));
  }
  for (int s = 0; s < 2; ++s) {
    if (cand[s].empty()) return;
    V3 c{0, 0, 0}; for (int i : cand[s]) c = c + M[size_t(i)]; c = c * (1.f / float(cand[s].size()));
    int best = cand[s][0]; float bd = 1e30f;
    for (int i : cand[s]) { const float d = len(M[size_t(i)] - c); if (d < bd) { bd = d; best = i; } }
    g.hand[s] = best;
  }
}

// Load a character. ms: the materials and textures every body shares (this one's appended).
// targetH: the height to scale to (m), unless the side file sets one.
// A bone's name, for matching across files: after any "prefix:" or "prefix|" (mixamorig:Hips), letters and digits only, lower case
inline std::string gltfBoneKey(const std::string &name) {
  const size_t c = name.find_last_of(":|");
  std::string k;
  for (char ch : name.substr(c == std::string::npos ? 0 : c + 1)) if (std::isalnum((unsigned char)ch)) k += char(std::tolower((unsigned char)ch));
  return k;
}
// A shape key (morph target) as one of the face units the expressions drive (human.hpp kHumanUnits:
// ARKit-style): its own name if it is one (mouthSmileLeft, jawOpen, eyeBlinkRight), else a common name
// (Smile, Joy, A, Blink, Angry, Surprised, Sad, VRM's Fcl_ prefixes too). A key for both sides goes to the
// left unit only (the expressions move both alike: the two would double it). -1: none.
inline int gltfMorphUnit(const std::string &name) {
  std::string k = gltfBoneKey(name);
  for (const char *pre : {"fclall", "fcleye", "fclmth", "fclbrw", "blendshape1", "blendshape", "vrcv"})  // (VRoid's Fcl_ALL_Joy, VRChat visemes' vrc.v_aa)
    if (k.compare(0, strlen(pre), pre) == 0 && k.size() > strlen(pre)) { k = k.substr(strlen(pre)); break; }
  for (int u = 0; u < kHumanUnitN; ++u) if (k == gltfBoneKey(kHumanUnits[u])) return u;
  auto is = [&](std::initializer_list<const char *> ws) { for (const char *w : ws) if (k == w) return true; return false; };
  auto side = [&](int left) { const bool r = k.size() > 1 && (k.back() == 'r' || k.find("right") != std::string::npos); return left + (r ? 1 : 0); };
  if (is({"smile", "joy", "happy", "fun", "smileleft", "smilel", "smileright", "smiler"})) return side(0);
  if (is({"frown", "sad", "sorrow", "frownleft", "frownl", "frownright", "frownr"})) return side(4);
  if (is({"a", "aa", "ah", "mouthopen", "open", "jaw", "jawdown"})) return 6;
  if (is({"surprised", "surprise", "wide", "eyeswide", "eyewide", "shock"})) return 7;
  if (is({"angry", "anger", "mad", "browdown", "browsdown"})) return 14;
  if (is({"worried", "browup", "browsup", "browinnerup"})) return 11;
  if (is({"blink", "eyesclosed", "eyeclose", "close", "closed", "blinkleft", "blinkl", "blinkright", "blinkr"})) return k == "blinkright" || k == "blinkr" ? 17 : 16;
  return -1;
}

// A little JSON reader (the VRM extension's text, which cgltf leaves as it is)
struct GJson {
  enum Type { kNull, kNum, kStr, kArr, kObj, kBool } type = kNull;
  double num = 0; std::string str; std::vector<GJson> arr; std::vector<std::pair<std::string, GJson>> obj;
  const GJson &operator[](const char *k) const {
    static const GJson none;
    if (type == kObj) for (const auto &kv : obj) if (kv.first == k) return kv.second;
    return none;
  }
  const GJson &operator[](size_t i) const { static const GJson none; return type == kArr && i < arr.size() ? arr[i] : none; }
  size_t size() const { return type == kArr ? arr.size() : type == kObj ? obj.size() : 0; }
  bool has() const { return type != kNull; }
  int i(int d = -1) const { return type == kNum ? int(num) : d; }
  float f(float d = 0.f) const { return type == kNum ? float(num) : d; }
  static GJson parseAt(const char *&p, int depth) {
    GJson j;
    auto ws = [&]() { while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') ++p; };
    ws();
    if (depth > 64 || !*p) return j;
    if (*p == '{') {
      j.type = kObj; ++p; ws();
      while (*p && *p != '}') {
        GJson k = parseAt(p, depth + 1); ws();
        if (*p != ':') return j;
        ++p; j.obj.push_back({k.str, parseAt(p, depth + 1)}); ws();
        if (*p == ',') { ++p; ws(); } else if (*p != '}') return j;
      }
      if (*p) ++p;
    } else if (*p == '[') {
      j.type = kArr; ++p; ws();
      while (*p && *p != ']') {
        j.arr.push_back(parseAt(p, depth + 1)); ws();
        if (*p == ',') { ++p; ws(); } else if (*p != ']') return j;
      }
      if (*p) ++p;
    } else if (*p == '"') {
      j.type = kStr; ++p;
      while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
          ++p;
          if (*p == 'u') { int k = 0; while (k < 5 && *p) { ++p; ++k; } j.str += '?'; continue; }  // (a \uXXXX: not needed here)
          j.str += *p == 'n' ? '\n' : *p == 't' ? '\t' : *p; ++p;
        } else j.str += *p++;
      }
      if (*p) ++p;
    } else if (!strncmp(p, "true", 4)) { j.type = kBool; j.num = 1; p += 4; }
    else if (!strncmp(p, "false", 5)) { j.type = kBool; p += 5; }
    else if (!strncmp(p, "null", 4)) p += 4;
    else { char *e = nullptr; j.num = strtod(p, &e); if (e == p) { ++p; return j; } j.type = kNum; p = e; }
    return j;
  }
  static GJson parse(const char *text) { const char *p = text ? text : ""; return parseAt(p, 0); }
};

// A VRM avatar's extras (VRM 0.x's "VRM", 1.0's "VRMC_vrm"): its humanoid bones (role -> node), its expressions'
// shape keys (as face units: mesh, shape key, weight), which way it faces
struct GltfVrm {
  int version = -1;  // -1: not VRM; 0: 0.x (faces -z); 1: 1.0 (faces +z)
  std::map<std::string, int> bones;  // "hips", "leftUpperArm", ... -> node
  struct Bind { int mesh, index; float w; };
  std::vector<Bind> unit[kHumanUnitN];
  std::vector<std::string> faces;  // the expressions used, said ("joy (mouthSmileLeft)")
  std::string title, license;
};
inline int gltfVrmUnit(std::string n) {  // an expression's preset name -> the face unit it plays as
  for (char &c : n) c = char(std::tolower((unsigned char)c));
  if (n == "joy" || n == "happy") return 0;
  if (n == "sorrow" || n == "sad") return 4;
  if (n == "a" || n == "aa") return 6;
  if (n == "surprised") return 7;
  if (n == "angry") return 14;
  if (n == "blink_l" || n == "blinkleft") return 16;
  if (n == "blink_r" || n == "blinkright") return 17;
  if (n == "blink") return 100;  // (both eyes: used only without the one-eyed ones)
  return -1;
}
inline GltfVrm gltfReadVrm(const cgltf_data *data) {
  GltfVrm v;
  const char *v0 = nullptr, *v1 = nullptr;
  for (size_t i = 0; i < data->data_extensions_count; ++i) {
    const cgltf_extension &e = data->data_extensions[i];
    if (e.name && !strcmp(e.name, "VRM")) v0 = e.data;
    if (e.name && !strcmp(e.name, "VRMC_vrm")) v1 = e.data;
  }
  if (!v0 && !v1) return v;
  const GJson j = GJson::parse(v1 ? v1 : v0);
  std::vector<std::pair<std::string, std::vector<GltfVrm::Bind>>> ex;  // (each expression: its name, its keys)
  if (v1) {
    v.version = 1;
    const GJson &hb = j["humanoid"]["humanBones"];
    for (const auto &kv : hb.obj) if (kv.second["node"].i() >= 0 && size_t(kv.second["node"].i()) < data->nodes_count) v.bones[kv.first] = kv.second["node"].i();
    for (const auto &kv : j["expressions"]["preset"].obj) {
      std::vector<GltfVrm::Bind> b;
      for (const GJson &m : kv.second["morphTargetBinds"].arr) {
        const int nd = m["node"].i();
        if (nd < 0 || size_t(nd) >= data->nodes_count || !data->nodes[nd].mesh) continue;
        b.push_back({int(data->nodes[nd].mesh - data->meshes), m["index"].i(), m["weight"].f(1.f)});
      }
      ex.push_back({kv.first, b});
    }
    v.title = j["meta"]["name"].str; v.license = j["meta"]["licenseUrl"].str;
  } else {
    v.version = 0;
    for (const GJson &h : j["humanoid"]["humanBones"].arr)
      if (h["node"].i() >= 0 && size_t(h["node"].i()) < data->nodes_count) v.bones[h["bone"].str] = h["node"].i();
    for (const GJson &g : j["blendShapeMaster"]["blendShapeGroups"].arr) {
      std::vector<GltfVrm::Bind> b;
      for (const GJson &m : g["binds"].arr) b.push_back({m["mesh"].i(), m["index"].i(), m["weight"].f(100.f) / 100.f});
      std::string n = g["presetName"].str;
      if (n.empty() || n == "unknown") n = g["name"].str;  // (VRM 0.x has no "surprised" preset: a group named so)
      ex.push_back({n, b});
    }
    v.title = j["meta"]["title"].str; v.license = j["meta"]["licenseName"].str;
  }
  bool oneEyed = false;
  for (auto &e : ex) if ((gltfVrmUnit(e.first) == 16 || gltfVrmUnit(e.first) == 17) && !e.second.empty()) oneEyed = true;
  for (auto &e : ex) {
    int u = gltfVrmUnit(e.first);
    if (u == 100) { if (oneEyed) continue; u = 16; }
    if (u < 0 || e.second.empty()) continue;
    for (const auto &b : e.second) if (b.mesh >= 0 && b.index >= 0 && b.w > 0.f) v.unit[u].push_back(b);
    v.faces.push_back(e.first + " (" + kHumanUnits[u] + ")");
  }
  return v;
}

// The node tree: names, parents, rest transforms
inline void gltfReadNodes(const cgltf_data *data, std::vector<GltfChar::Node> &nodes) {
  const size_t nN = data->nodes_count;
  nodes.assign(nN, GltfChar::Node{});
  for (size_t i = 0; i < nN; ++i) {
    const cgltf_node &n = data->nodes[i]; GltfChar::Node &o = nodes[i];
    o.name = n.name ? n.name : ""; o.mesh = n.mesh != nullptr;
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
}
// The animation clips (their channels name this file's nodes)
inline void gltfReadClips(const cgltf_data *data, std::vector<GltfChar::Clip> &clips) {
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
      const int n = path == 1 ? 4 : 3;  // (cubic: in-tangent, value, out-tangent a key, each an element)
      const cgltf_accessor *in = ch.sampler->input, *out = ch.sampler->output;
      h.times.resize(in->count);
      for (size_t i = 0; i < in->count; ++i) cgltf_accessor_read_float(in, i, &h.times[i], 1);
      h.vals.resize(out->count * size_t(n));  // (cubic: out has 3 elements a key, read in order)
      for (size_t i = 0; i < out->count; ++i) cgltf_accessor_read_float(out, i, &h.vals[i * size_t(n)], cgltf_size(n));
      if (!h.times.empty()) c.len = std::fmax(c.len, h.times.back());
      c.ch.push_back(std::move(h));
    }
    clips.push_back(std::move(c));
  }
}

inline void gQuatMul(const float *a, const float *b, float *o) {  // a * b (x, y, z, w)
  o[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
  o[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
  o[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
  o[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
}


inline GAff gInv(const GAff &a) {  // (an affine's inverse)
  const V3 c0{a.r0.x, a.r1.x, a.r2.x}, c1{a.r0.y, a.r1.y, a.r2.y}, c2{a.r0.z, a.r1.z, a.r2.z};
  const V3 x = cross(c1, c2), y = cross(c2, c0), z = cross(c0, c1);
  const float det = dot(c0, x), id = std::fabs(det) > 1e-20f ? 1.f / det : 0.f;
  GAff o; o.r0 = x * id; o.r1 = y * id; o.r2 = z * id;
  o.t = V3{-dot(o.r0, a.t), -dot(o.r1, a.t), -dot(o.r2, a.t)};
  return o;
}
inline void gQuatConj(const float *a, float *o) { o[0] = -a[0]; o[1] = -a[1]; o[2] = -a[2]; o[3] = a[3]; }
inline V3 gQuatRot(const float *q, V3 v) { GTrs t; for (int i = 0; i < 4; ++i) t.q[i] = q[i]; const GAff m = gFromTrs(t); return V3{dot(m.r0, v), dot(m.r1, v), dot(m.r2, v)}; }

// A humanoid's bones by role, guessed from their names (Mixamo's LeftUpLeg, KayKit's upperleg.l, VRoid's
// J_Bip_L_UpperLeg, Rigify's DEF-thigh.L, ...): the role names VRM uses. The first of each (nearest the root).
inline std::map<std::string, int> gltfGuessRoles(const std::vector<GltfChar::Node> &nodes, const std::vector<int> &order) {
  static const char *const kNo[] = {"ik", "pole", "target", "control", "ctrl", "twist", "end", "roll", "helper", "nub", "offset", "slot", "grip",
                                    "socket", "attach", "weapon", "prop", "mch", "tweak", "fk", "sec", "adj", "jiggle"};
  static const char *const kNoise[] = {"j", "bip", "mixamorig", "def", "org", "b", "bone", "c", "armature", "rig", "valvebiped", "bip01", "bip001", "jnt", "joint"};
  std::map<std::string, int> r;
  std::map<std::string, int> wrist;  // (a wrist: the hand only if there's no hand)
  for (int i : order) {
    const GltfChar::Node &n = nodes[size_t(i)];
    if (n.mesh) continue;
    std::vector<std::string> ws = gltfWords(n.name);
    bool no = false;
    for (const auto &w : ws) for (const char *x : kNo) no = no || w == x;
    if (no) continue;
    int side = 0; std::string part;
    for (const auto &w : ws) {
      if (w == "l" || w == "left") { side = 1; continue; }
      if (w == "r" || w == "right") { side = 2; continue; }
      bool noise = false; for (const char *x : kNoise) noise = noise || w == x;
      if (!noise) part += w;
    }
    std::string role;
    if (!side) {
      if (part == "hips" || part == "pelvis" || part == "hip") role = "hips";
      else if (part == "spine" || part == "spine0" || part == "torso") role = "spine";
      else if (part == "chest" || part == "spine1") role = "chest";
      else if (part == "upperchest" || part == "spine2") role = "upperChest";
      else if (part == "neck" || part == "neck1") role = "neck";
      else if (part == "head") role = "head";
    } else {
      const char *sd = side == 1 ? "left" : "right";
      std::string p;
      if (part == "shoulder" || part == "clavicle") p = "Shoulder";
      else if (part == "upperarm" || part == "arm" || part == "uparm") p = "UpperArm";
      else if (part == "lowerarm" || part == "forearm" || part == "elbow") p = "LowerArm";
      else if (part == "hand") p = "Hand";
      else if (part == "wrist") { wrist.emplace(std::string(sd) + "Hand", i); continue; }
      else if (part == "upperleg" || part == "upleg" || part == "thigh") p = "UpperLeg";
      else if (part == "lowerleg" || part == "leg" || part == "calf" || part == "shin" || part == "knee") p = "LowerLeg";
      else if (part == "foot" || part == "ankle") p = "Foot";
      else if (part == "toe" || part == "toes" || part == "toebase" || part == "ball") p = "Toes";
      if (!p.empty()) role = sd + p;
    }
    if (!role.empty()) r.emplace(role, i);
  }
  for (auto &[k, i] : wrist) r.emplace(k, i);
  return r;
}
inline bool gltfIsHumanoid(const std::map<std::string, int> &r) {  // (enough to walk: hips, spine, head, the limbs)
  for (const char *k : {"hips", "head", "leftUpperArm", "rightUpperArm", "leftLowerArm", "rightLowerArm", "leftUpperLeg", "rightUpperLeg", "leftLowerLeg", "rightLowerLeg"})
    if (!r.count(k)) return false;
  return true;
}

inline int roleOfName(const GltfChar &g, int node) {  // 1 the left upper arm, 2 the right (with their lower arms), 0 neither
  auto is = [&](const char *r, const char *lo) { auto a = g.roles.find(r); return a != g.roles.end() && a->second == node && g.roles.count(lo); };
  return is("leftUpperArm", "leftLowerArm") ? 1 : is("rightUpperArm", "rightLowerArm") ? 2 : 0;
}
// Clips from another humanoid (a different skeleton: bones matched by role), each bone turned in the world as
// the other's turned from its rest (so their bones' own axes needn't agree), the hips moved as the other's
// moved, scaled by the two hips' heights. Sampled at 30 a second. srcTurn, g.turn: which way each faces.
inline int gltfAddHumanoidClips(GltfChar &g, const std::vector<GltfChar::Node> &an, const std::vector<GltfChar::Clip> &cl,
                                const std::map<std::string, int> &sr, float srcTurn, const std::string &stem, bool plainOne, float armsDown = 0.f) {
  const auto rl = g.roles.find("leftLowerArm"), rr = g.roles.find("rightLowerArm");
  GltfChar src; src.nodes = an; src.clips = cl; src.lockXZ.assign(an.size(), 0);
  {
    std::vector<char> done(an.size(), 0);
    std::function<void(int)> visit = [&](int i) { if (done[size_t(i)]) return; if (an[size_t(i)].parent >= 0) visit(an[size_t(i)].parent); done[size_t(i)] = 1; src.order.push_back(i); };
    for (size_t i = 0; i < an.size(); ++i) visit(int(i));
  }
  std::vector<std::pair<int, int>> pairs;  // (source node, model node)
  for (auto &[role, mi] : g.roles) { auto it = sr.find(role); if (it != sr.end()) pairs.push_back({it->second, mi}); }
  std::vector<int> roleOf(g.nodes.size(), -1);  // model node -> its source node
  for (auto &p : pairs) roleOf[size_t(p.second)] = p.first;
  auto worldQ = [](const std::vector<GltfChar::Node> &nd, const std::vector<int> &ord, const std::vector<GTrs> &L) {
    std::vector<std::array<float, 4>> W(nd.size());
    for (int i : ord) {
      const int pa = nd[size_t(i)].parent;
      if (pa >= 0) gQuatMul(W[size_t(pa)].data(), L[size_t(i)].q, W[size_t(i)].data());
      else for (int k = 0; k < 4; ++k) W[size_t(i)][size_t(k)] = L[size_t(i)].q[k];
    }
    return W;
  };
  const std::vector<GTrs> sRest = src.restLocal(), mRest = g.restLocal();
  const auto sRW = worldQ(an, src.order, sRest), mRW = worldQ(g.nodes, g.order, mRest);
  const std::vector<GAff> sRA = src.worlds(sRest), mRA = g.worlds(mRest);
  // facing: the source's turn undone, the model's put back (as quaternions about up)
  const float dt = srcTurn - g.turn; const float face[4] = {0, std::sin(dt * 0.5f), 0, std::cos(dt * 0.5f)}; float faceI[4]; gQuatConj(face, faceI);
  const auto hs = sr.find("hips"); const auto hm = g.roles.find("hips");
  float hipScale = 1.f;
  if (hs != sr.end() && hm != g.roles.end()) {
    auto low = [](const std::vector<GAff> &W) { float m = 1e9f; for (const GAff &a : W) m = std::fmin(m, a.t.y); return m; };
    const float a = sRA[size_t(hs->second)].t.y - low(sRA), b = mRA[size_t(hm->second)].t.y - low(mRA);
    hipScale = a > 1e-4f ? b / a : 1.f;
  }
  int added = 0;
  for (size_t ci = 0; ci < cl.size(); ++ci) {
    const GltfChar::Clip &c = cl[ci];
    GltfChar::Clip o; o.len = c.len; o.name = plainOne ? stem : c.name;
    const int frames = std::max(2, int(std::ceil(c.len * 30.f)) + 1);
    std::vector<GltfChar::Chan> ch(g.nodes.size());
    GltfChar::Chan hipT; hipT.path = 0; hipT.interp = 0;
    for (int f = 0; f < frames; ++f) {
      const float t = c.len * float(f) / float(frames - 1);
      std::vector<GTrs> L = sRest; src.sample(int(ci), t, L);
      const auto sW = worldQ(an, src.order, L);
      std::vector<std::array<float, 4>> mW(g.nodes.size());
      for (int i : g.order) {
        const int pa = g.nodes[size_t(i)].parent; float pw[4] = {0, 0, 0, 1};
        if (pa >= 0) for (int k = 0; k < 4; ++k) pw[k] = mW[size_t(pa)][size_t(k)];
        float loc[4]; for (int k = 0; k < 4; ++k) loc[k] = mRest[size_t(i)].q[k];
        const int sn = roleOf[size_t(i)];
        if (sn >= 0) {  // world = (facing * the source's turn from rest * facing undone) * this rest's world; local = parent's undone * world
          float sInv[4], d[4], d2[4], d3[4], w[4], pInv[4];
          gQuatConj(sRW[size_t(sn)].data(), sInv); gQuatMul(sW[size_t(sn)].data(), sInv, d);
          gQuatMul(face, d, d2); gQuatMul(d2, faceI, d3);
          const bool arm = armsDown > 0.f && (roleOfName(g, i) == 1 || roleOfName(g, i) == 2);
          if (arm) {  // the upper arm brought down (towards hanging), not past it: a stocky source's arms held out
            const int lo = roleOfName(g, i) == 1 ? rl->second : rr->second;
            const V3 dir = gQuatRot(d3, mRA[size_t(lo)].t - mRA[size_t(i)].t);
            const float l = len(dir);
            if (l > 1e-6f) {
              const V3 a = dir * (1.f / l), down{0, -1, 0};
              const float ang = std::fmin(armsDown, std::acos(std::fmin(std::fmax(dot(a, down), -1.f), 1.f)));
              V3 ax = cross(a, down); const float al = len(ax);
              if (al > 1e-5f && ang > 0.f) {
                ax = ax * (1.f / al);
                const float rq[4] = {ax.x * std::sin(ang * 0.5f), ax.y * std::sin(ang * 0.5f), ax.z * std::sin(ang * 0.5f), std::cos(ang * 0.5f)};
                float t3[4]; gQuatMul(rq, d3, t3); for (int k = 0; k < 4; ++k) d3[k] = t3[k];
              }
            }
          }
          gQuatMul(d3, mRW[size_t(i)].data(), w);
          gQuatConj(pw, pInv); gQuatMul(pInv, w, loc);
          GltfChar::Chan &h = ch[size_t(i)];
          h.node = i; h.path = 1; h.interp = 0; h.times.push_back(t);
          if (!h.vals.empty()) {  // (the short way from the last key)
            const float *pq = &h.vals[h.vals.size() - 4];
            if (pq[0] * loc[0] + pq[1] * loc[1] + pq[2] * loc[2] + pq[3] * loc[3] < 0.f) for (float &x : loc) x = -x;
          }
          for (int k = 0; k < 4; ++k) h.vals.push_back(loc[k]);
        }
        gQuatMul(pw, loc, mW[size_t(i)].data());
      }
      if (hs != sr.end() && hm != g.roles.end()) {  // the hips: moved from rest as the source's (turned to face as the model does)
        const std::vector<GAff> sA = src.worlds(L);
        const V3 dv = gQuatRot(face, sA[size_t(hs->second)].t - sRA[size_t(hs->second)].t) * hipScale;
        const V3 want = mRA[size_t(hm->second)].t + dv;
        const int pa = g.nodes[size_t(hm->second)].parent;
        const V3 lt = pa >= 0 ? gMul(gInv(mRA[size_t(pa)]), GAff{V3{1, 0, 0}, V3{0, 1, 0}, V3{0, 0, 1}, want}).t : want;
        hipT.node = hm->second; hipT.times.push_back(t); hipT.vals.insert(hipT.vals.end(), {lt.x, lt.y, lt.z});
      }
    }
    for (auto &h : ch) if (!h.times.empty()) o.ch.push_back(std::move(h));
    if (!hipT.times.empty()) o.ch.push_back(std::move(hipT));
    if (o.ch.empty()) continue;
    g.clips.push_back(std::move(o)); ++added;
  }
  return added;
}

// Clips from another file (an animation library, one Mixamo download a file) for this model, matched by
// bone name. Each bone turns from its own rest as the other's turns from its rest (its rotation keys times
// the other's rest undone, then this one's rest); a bone moved (the hips' bob, a sit) moves as far from its
// rest as the other's did, scaled by the two bones' lengths, so a still bone keeps this model's proportions. A clip named for
// nothing ("mixamo.com", "Take 001", "Armature|...") takes the file's name. path: a file, or a folder of them.
// Returns the clips added.
inline int gltfAddAnims(GltfChar &g, const std::string &path, const std::string &from) {
  std::vector<std::string> files;
  if (DIR *d = opendir(path.c_str())) {
    while (dirent *e = readdir(d)) {
      const std::string n = e->d_name; const size_t dot = n.find_last_of('.');
      if (n[0] == '.' || dot == std::string::npos) continue;
      std::string ext = n.substr(dot); for (char &c : ext) c = char(std::tolower((unsigned char)c));
      if (ext == ".glb" || ext == ".gltf" || ext == ".vrm") files.push_back(path + "/" + n);
    }
    closedir(d);
    std::sort(files.begin(), files.end());
  } else files.push_back(path);
  std::unordered_map<std::string, int> byKey;
  for (size_t i = 0; i < g.nodes.size(); ++i) if (!g.nodes[i].mesh) byKey.emplace(gltfBoneKey(g.nodes[i].name), int(i));
  int added = 0;
  for (const std::string &f : files) {
    cgltf_options opt{}; cgltf_data *data = nullptr;
    if (cgltf_parse_file(&opt, f.c_str(), &data) != cgltf_result_success || cgltf_load_buffers(&opt, data, f.c_str()) != cgltf_result_success) {
      fprintf(stderr, "%s: can't read the animations in %s\n", from.c_str(), f.c_str()); if (data) cgltf_free(data); continue;
    }
    std::vector<GltfChar::Node> an; std::vector<GltfChar::Clip> cl;
    gltfReadNodes(data, an); gltfReadClips(data, cl);
    cgltf_free(data);
    const size_t a = f.find_last_of('/') + 1, b = f.find_last_of('.');
    const std::string stem = f.substr(a, b == std::string::npos || b < a ? std::string::npos : b - a);
    std::vector<int> to(an.size(), -1);
    for (size_t i = 0; i < an.size(); ++i) { auto it = byKey.find(gltfBoneKey(an[i].name)); if (it != byKey.end()) to[i] = it->second; }
    {  // half the bones it moves must be the model's, or it's another kind of skeleton (a robot's Hips and Head aren't enough)
      std::vector<char> moved(an.size(), 0); int n = 0, hit = 0;
      for (const auto &c : cl) for (const auto &h : c.ch) moved[size_t(h.node)] = 1;
      for (size_t i = 0; i < an.size(); ++i) if (moved[i]) { ++n; hit += to[i] >= 0; }
      if (!n || 2 * hit < n) {
        const std::map<std::string, int> sr = gltfGuessRoles(an, [&] { std::vector<int> o; std::vector<char> d(an.size(), 0);
          std::function<void(int)> v = [&](int i) { if (d[size_t(i)]) return; if (an[size_t(i)].parent >= 0) v(an[size_t(i)].parent); d[size_t(i)] = 1; o.push_back(i); };
          for (size_t i = 0; i < an.size(); ++i) v(int(i)); return o; }());
        if (gltfIsHumanoid(g.roles) && gltfIsHumanoid(sr)) {  // another humanoid's skeleton: by role
          const bool knight = stem == "Knight";
          const float down = (g.armsDown >= 0.f ? g.armsDown : knight ? 35.f : 0.f) * 0.0174533f;
          const int k = gltfAddHumanoidClips(g, an, cl, sr, 0.f, stem, cl.size() == 1, down);
          added += k;
          continue;
        }
        fprintf(stderr, "%s: %s moves %d bones, %d of them the model's: not used\n", from.c_str(), f.c_str(), n, hit);
        continue;
      }
    }
    for (GltfChar::Clip &c : cl) {
      GltfChar::Clip o; o.len = c.len;
      std::string ln = c.name; for (char &ch : ln) ch = char(std::tolower((unsigned char)ch));
      const bool plain = cl.size() == 1 || ln.empty() || ln.find("mixamo") != std::string::npos || ln.compare(0, 4, "take") == 0 ||
                         ln.find("armature") != std::string::npos || ln.compare(0, 5, "clip ") == 0;
      o.name = plain ? stem : c.name;
      for (GltfChar::Chan h : c.ch) {
        const int m = to[size_t(h.node)];
        if (m < 0 || h.path == 2) continue;
        const GTrs &ar = an[size_t(h.node)].rest, &mr = g.nodes[size_t(m)].rest;
        const int n = h.path == 1 ? 4 : 3, per = h.interp == 2 ? 3 * n : n;
        const size_t keys = h.vals.size() / size_t(per);
        if (h.path == 1) {  // this rest * the other's rest undone * the key (tangents too: it's linear)
          const float inv[4] = {-ar.q[0], -ar.q[1], -ar.q[2], ar.q[3]}; float d[4]; gQuatMul(mr.q, inv, d);
          for (size_t k = 0; k < keys * size_t(per / 4); ++k) { float r[4]; gQuatMul(d, &h.vals[4 * k], r); for (int j = 0; j < 4; ++j) h.vals[4 * k + size_t(j)] = r[j]; }
        } else {  // this rest + the movement from the other's rest, scaled by the two bones' lengths (a bone kept still keeps this one's)
          const float la = len(ar.t), lm = len(mr.t), sc = la > 1e-6f ? lm / la : 1.f;
          for (size_t k = 0; k < keys; ++k)
            for (int part = 0; part < per / 3; ++part) {
              float *v = &h.vals[k * size_t(per) + size_t(3 * part)];
              const bool value = h.interp != 2 || part == 1;  // (tangents: only scaled)
              const V3 x{v[0], v[1], v[2]}, y = value ? mr.t + (x - ar.t) * sc : x * sc;
              v[0] = y.x; v[1] = y.y; v[2] = y.z;
            }
        }
        h.node = m; o.ch.push_back(std::move(h));
      }
      if (o.ch.empty()) continue;
      g.clips.push_back(std::move(o)); ++added;
    }
  }
  return added;
}

inline bool loadGltfChar(const std::string &path, MaterialSet &ms, float targetH, GltfChar &g) {
  g = GltfChar{}; g.path = path;
  cgltf_options opt{}; cgltf_data *data = nullptr;
  if (cgltf_parse_file(&opt, path.c_str(), &data) != cgltf_result_success) { g.error = "can't read " + path; return false; }
  if (cgltf_load_buffers(&opt, data, path.c_str()) != cgltf_result_success) { g.error = "can't load the buffers of " + path; cgltf_free(data); return false; }
  const size_t nN = data->nodes_count;
  gltfReadNodes(data, g.nodes);
  {  // parents before children
    std::vector<char> done(nN, 0);
    std::function<void(int)> visit = [&](int i) {
      if (done[size_t(i)]) return;
      if (g.nodes[size_t(i)].parent >= 0) visit(g.nodes[size_t(i)].parent);
      done[size_t(i)] = 1; g.order.push_back(i);
    };
    for (size_t i = 0; i < nN; ++i) visit(int(i));
  }
  const GltfVrm vrm = gltfReadVrm(data);  // a VRM avatar: its bones by role, its expressions; 0.x faces -z
  g.vrm = vrm.version; g.vrmTitle = vrm.title; g.vrmLicense = vrm.license;
  for (const std::string &f : vrm.faces) g.morphs.push_back(f);
  if (vrm.version == 0) g.turn = 3.14159265f;
  g.roles = vrm.bones.empty() ? gltfGuessRoles(g.nodes, g.order) : vrm.bones;
  // the side file: hide, clip, height, walkspeed, runspeed, turn
  std::string side = path.substr(0, path.find_last_of('.')) + ".txt";
  std::vector<std::pair<int, std::string>> named; std::string handNames; std::vector<std::string> animPaths;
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
      else if (k == "hands") handNames = v;
      else if (k == "armsdown") g.armsDown = std::fmax(float(atof(v.c_str())), 0.f);
      else if (k == "anims") animPaths.push_back(v.empty() || v[0] == '/' ? v : path.substr(0, path.find_last_of("/\\") + 1) + v);
      else if (k == "clip") {
        const size_t s2 = v.find(' ');
        for (int a = 0; a < kGActs; ++a) if (v.substr(0, s2) == kGActName[a] && s2 != std::string::npos) named.push_back({a, v.substr(s2 + 1)});
      }
    }
    fclose(f);
  }
  // clips: its own, then any animation files' the side file names (retargeted by bone name)
  gltfReadClips(data, g.clips);
  for (const std::string &a : animPaths) gltfAddAnims(g, a, side);
  if (g.clips.empty() && gltfIsHumanoid(g.roles)) {  // a humanoid with no clips (VRM avatars have none): the Knight's, by role
    for (const char *lib : {"assets/characters/Knight.glb", "../assets/characters/Knight.glb"}) {
      if (FILE *t = fopen(lib, "rb")) { fclose(t); g.borrowed = gltfAddAnims(g, lib, side); break; }
    }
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
  // bones, all of them for now: every node's own, then the skins' joints (one each, though several skins share it:
  // VRoid's three skins have the same 155); only those the mesh uses are kept, below
  std::vector<int> allNode; std::vector<GAff> allIbm;
  for (size_t i = 0; i < nN; ++i) { allNode.push_back(int(i)); allIbm.push_back(GAff{}); }
  std::vector<std::vector<uint32_t>> skinBone(data->skins_count);
  {
    std::map<std::pair<int, std::string>, uint32_t> seen;
    for (size_t si = 0; si < data->skins_count; ++si) {
      const cgltf_skin &sk = data->skins[si];
      for (size_t j = 0; j < sk.joints_count; ++j) {
        GAff ibm;
        if (sk.inverse_bind_matrices) { float m[16]; cgltf_accessor_read_float(sk.inverse_bind_matrices, j, m, 16); ibm = gFromCols(m); }
        const int nd = int(sk.joints[j] - data->nodes);
        const std::pair<int, std::string> key{nd, std::string((const char *)&ibm, sizeof ibm)};
        auto it = seen.find(key);
        if (it == seen.end()) { it = seen.emplace(key, uint32_t(allNode.size())).first; allNode.push_back(nd); allIbm.push_back(ibm); }
        skinBone[si].push_back(it->second);
      }
    }
  }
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
  std::vector<std::string> matNames;  // (for the paints: kept, the file's data goes before they're picked)
  for (size_t i = 0; i < data->materials_count; ++i) {
    const cgltf_material &gm = data->materials[i]; Material m; m.roughness = 0.6f;
    matNames.push_back(gm.name ? gm.name : "");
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
  std::vector<std::array<uint32_t, 4>> vb;  // each vertex's bones (of all of them, till only the used are kept)
  std::unordered_map<int, int> tinted;  // (material, color) -> its tinted copy
  std::vector<std::unordered_map<uint32_t, V3>> morph(kHumanUnitN);  // each face unit's moves (vertex -> delta, the model's units)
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
      const cgltf_accessor *aP = nullptr, *aN = nullptr, *aT = nullptr, *aJ = nullptr, *aW = nullptr, *aC = nullptr;
      for (size_t a = 0; a < pr.attributes_count; ++a) {
        const auto &at = pr.attributes[a];
        if (at.type == cgltf_attribute_type_position) aP = at.data;
        else if (at.type == cgltf_attribute_type_normal) aN = at.data;
        else if (at.type == cgltf_attribute_type_texcoord && at.index == 0) aT = at.data;
        else if (at.type == cgltf_attribute_type_joints && at.index == 0) aJ = at.data;
        else if (at.type == cgltf_attribute_type_weights && at.index == 0) aW = at.data;
        else if (at.type == cgltf_attribute_type_color && at.index == 0) aC = at.data;
      }
      if (!aP) continue;
      const bool skinned = sk && aJ && aW;
      const uint32_t base = uint32_t(sv.size());
      const size_t nv = aP->count;
      std::vector<float> uv(2 * nv, 0.f);
      std::vector<V3> col;  // vertex colors (COLOR_0), if any: a triangle's average tints its material
      if (aC) {
        col.resize(nv);
        const int nc = int(cgltf_num_components(aC->type));
        for (size_t v = 0; v < nv; ++v) { float f[4] = {1, 1, 1, 1}; cgltf_accessor_read_float(aC, v, f, cgltf_size(nc)); col[v] = {f[0], f[1], f[2]}; }
      }
      for (size_t v = 0; v < nv; ++v) {
        HumanSkinVert s{}; float f[4];
        cgltf_accessor_read_float(aP, v, f, 3); s.p = {f[0], f[1], f[2]};
        if (aN) { cgltf_accessor_read_float(aN, v, f, 3); s.n = {f[0], f[1], f[2]}; }
        if (aT) cgltf_accessor_read_float(aT, v, &uv[2 * v], 2);
        uint32_t id[4] = {uint32_t(ni), 0, 0, 0}; float w[4] = {1, 0, 0, 0};
        if (skinned) {
          cgltf_uint j[4] = {0, 0, 0, 0}; cgltf_accessor_read_uint(aJ, v, j, 4); cgltf_accessor_read_float(aW, v, w, 4);
          const std::vector<uint32_t> &sb = skinBone[size_t(sk - data->skins)];
          float ws = 0.f;
          for (int k = 0; k < 4; ++k) { id[k] = j[k] < sk->joints_count ? sb[j[k]] : sb.empty() ? uint32_t(ni) : sb[0]; w[k] = std::fmax(w[k], 0.f); ws += w[k]; }
          if (ws <= 0.f) { w[0] = 1.f; ws = 1.f; }
          for (float &x : w) x /= ws;
        }
        for (int k = 0; k < 4; ++k) if (w[k] <= 0.f) id[k] = id[0];  // (no weight: no bone of its own)
        s.b01 = id[0]; s.b23 = id[2]; vb.push_back({id[0], id[1], id[2], id[3]});
        for (int k = 0; k < 4; ++k) s.w[k] = w[k];
        sv.push_back(s);
      }
      for (size_t t = 0; t < pr.targets_count; ++t) {  // shape keys the face units can use (gltfMorphUnit)
        std::vector<std::pair<int, float>> to;  // (unit, weight): a VRM's expressions name their keys; else the key's own name
        if (vrm.version >= 0) {
          const int mi = int(node.mesh - data->meshes);
          for (int u = 0; u < kHumanUnitN; ++u) for (const auto &bd : vrm.unit[u]) if (bd.mesh == mi && bd.index == int(t)) to.push_back({u, bd.w});
        } else {
          const char *tn = t < node.mesh->target_names_count ? node.mesh->target_names[t] : nullptr;
          const int u = tn ? gltfMorphUnit(tn) : -1;
          if (u < 0) continue;
          const std::string label = std::string(tn) + " (" + kHumanUnits[u] + ")";
          if (std::find(g.morphs.begin(), g.morphs.end(), label) == g.morphs.end()) g.morphs.push_back(label);  // (once, though each piece of the mesh has it)
          to.push_back({u, 1.f});
        }
        for (size_t a = 0; a < pr.targets[t].attributes_count && !to.empty(); ++a) {
          const cgltf_attribute &at = pr.targets[t].attributes[a];
          if (at.type != cgltf_attribute_type_position) continue;
          std::vector<float> dv(at.data->count * 3, 0.f);  // (unpacked: sparse targets too, as VRM exporters write them)
          cgltf_accessor_unpack_floats(at.data, dv.data(), dv.size());
          for (size_t v = 0; v < nv && v < at.data->count; ++v) {
            const float *f = &dv[3 * v];
            if (f[0] != 0.f || f[1] != 0.f || f[2] != 0.f)
              for (auto &[u, w] : to) { V3 &d = morph[size_t(u)][base + uint32_t(v)]; d = d + V3{f[0], f[1], f[2]} * w; }
          }
        }
      }
      const size_t ni2 = pr.indices ? pr.indices->count : nv;
      const int mat = pr.material ? mat0 + int(pr.material - data->materials) : matPlain;
      for (size_t k = 0; k + 2 < ni2; k += 3) {
        uint32_t i3[3];
        for (int c = 0; c < 3; ++c) i3[c] = pr.indices ? uint32_t(cgltf_accessor_read_index(pr.indices, k + size_t(c))) : uint32_t(k + size_t(c));
        int tm = mat;
        if (!col.empty()) {  // (a material for each color, to 1/32: the base's own color times it)
          const V3 c = (col[i3[0]] + col[i3[1]] + col[i3[2]]) * (1.f / 3.f);
          const int qr = int(std::lround(std::fmin(std::fmax(c.x, 0.f), 1.f) * 31.f)), qg = int(std::lround(std::fmin(std::fmax(c.y, 0.f), 1.f) * 31.f)),
                    qb = int(std::lround(std::fmin(std::fmax(c.z, 0.f), 1.f) * 31.f));
          if (qr != 31 || qg != 31 || qb != 31) {
            const int key = (mat << 15) | (qr << 10) | (qg << 5) | qb;
            auto it = tinted.find(key);
            if (it == tinted.end()) {
              Material m = ms.mats[size_t(mat)];
              m.baseColor = {m.baseColor.x * float(qr) / 31.f, m.baseColor.y * float(qg) / 31.f, m.baseColor.z * float(qb) / 31.f};
              ms.mats.push_back(m); it = tinted.emplace(key, int(ms.mats.size()) - 1).first;
              g.tintSrc[it->second] = mat;
            }
            tm = it->second;
          }
        }
        tv.push_back({base + i3[0], base + i3[1], base + i3[2]}); tmat.push_back(tm);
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
  {  // the face units: every vertex any moves, then each unit's moves of those ([unit][vertex], as human.hpp's)
    std::vector<char> on(sv.size(), 0);
    for (const auto &mu : morph) for (const auto &[v, d] : mu) on[v] = 1;
    for (uint32_t v = 0; v < uint32_t(sv.size()); ++v) if (on[v]) m.faceVerts.push_back(v);
    for (int u = 0; u < kHumanUnitN; ++u)
      for (uint32_t v : m.faceVerts) { auto it = morph[size_t(u)].find(v); m.faceD.push_back(it == morph[size_t(u)].end() ? V3{0, 0, 0} : it->second); }
  }
  {  // the bones the mesh uses, in the order first used; the vertices' bones renumbered
    std::vector<int> slot(allNode.size(), -1);
    for (const auto &b4 : vb) for (uint32_t b : b4) if (slot[b] < 0) { slot[b] = int(g.boneNode.size()); g.boneNode.push_back(allNode[b]); g.boneIbm.push_back(allIbm[b]); }
    if (g.boneNode.size() > 65534) { g.error = "too many bones"; return false; }
    for (size_t v = 0; v < sv.size(); ++v) {
      sv[v].b01 = uint32_t(slot[vb[v][0]]) | (uint32_t(slot[vb[v][1]]) << 16);
      sv[v].b23 = uint32_t(slot[vb[v][2]]) | (uint32_t(slot[vb[v][3]]) << 16);
    }
  }
  m.sv = std::move(sv); m.tv = std::move(tv);
  m.tris.resize(m.tv.size());
  for (size_t k = 0; k < m.tris.size(); ++k) { for (int c = 0; c < 6; ++c) m.tris[k].uv[c] = tuv[6 * k + size_t(c)]; m.tris[k].mat = tmat[k]; }
  {  // the paints: materials by how much of the body they cover
    std::unordered_map<int, size_t> n;
    for (const Tri &t : m.tris) { auto it = g.tintSrc.find(t.mat); ++n[it != g.tintSrc.end() ? it->second : t.mat]; }
    std::vector<std::pair<size_t, int>> by;
    for (auto &[mt, c] : n) if (c * 50 >= m.tris.size()) by.push_back({c, mt});  // (2% or more of it)
    std::sort(by.begin(), by.end(), [](auto &x, auto &y) { return x.first != y.first ? x.first > y.first : x.second < y.second; });
    for (size_t k = 0; k < by.size() && k < 4; ++k) {
      const int mt = by[k].second, gi = mt - mat0;
      std::string nm = gi >= 0 && size_t(gi) < matNames.size() ? matNames[size_t(gi)] : "";
      {  // tidied: VRoid's F00_000_Hair_00_HAIR is "Hair" (codes and repeats left out)
        std::string t;
        std::vector<std::string> seen;
        for (const std::string &w : gltfWords(nm)) {
          size_t dg = 0; for (char c : w) dg += std::isdigit((unsigned char)c) != 0;
          if (dg && (dg == w.size() || w.size() <= 3)) continue;
          if (std::find(seen.begin(), seen.end(), w) != seen.end()) continue;
          seen.push_back(w);
          if (!t.empty()) t += ' ';
          t += char(std::toupper((unsigned char)w[0])); t += w.substr(1);
        }
        if (!t.empty()) nm = t;
      }
      if (nm.empty()) nm = "Colour " + std::to_string(k + 1);
      g.paints.push_back({mt, nm});
    }
  }
  g.fit(targetH);
  if (!handNames.empty()) {  // "hands A B": these two (sides found by where they stand)
    const size_t sp = handNames.find(' ');
    int a = -1, b = -1;
    for (size_t i = 0; i < g.nodes.size(); ++i) {
      if (g.nodes[i].name == handNames.substr(0, sp)) a = int(i);
      if (sp != std::string::npos && g.nodes[i].name == handNames.substr(sp + 1)) b = int(i);
    }
    if (a >= 0 && b >= 0) {
      const std::vector<V3> M = g.standingNodes();
      if (M[size_t(a)].x > M[size_t(b)].x) std::swap(a, b);
      g.hand[0] = a; g.hand[1] = b;
    } else fprintf(stderr, "%s: no nodes \"%s\" for the hands\n", side.c_str(), handNames.c_str());
  } else if (g.vrm >= 0 && g.roles.count("leftHand") && g.roles.count("rightHand")) {  // a VRM's hands are its humanoid's (not a prop's, a backpack arm's)
    int a = g.roles["leftHand"], b = g.roles["rightHand"];
    const std::vector<V3> M = g.standingNodes();
    if (M[size_t(a)].x > M[size_t(b)].x) std::swap(a, b);
    g.hand[0] = a; g.hand[1] = b;
  } else gltfFindHands(g);
  for (int k = 0; k < 2; ++k) if (g.hand[k] >= 0) {  // (the hands' own bones, after the mesh's: where things are held)
    g.handBone[k] = int(g.boneNode.size()); g.boneNode.push_back(g.hand[k]); g.boneIbm.push_back(GAff{});
  }
  return true;
}

// The body's mesh recoloured: tint[k] (x < 0: as made) for paints[k], a material copy each (its texture times the color;
// a vertex-color copy keeps its shading, times the color too). ms gains the copies (the first time each is asked for).
inline HumanMesh gltfPainted(GltfChar &g, MaterialSet &ms, const V3 *tint, int n) {
  HumanMesh out = g.mesh;
  bool any = false;
  for (int k = 0; k < n && size_t(k) < g.paints.size(); ++k) any |= tint[k].x >= 0.f;
  if (!any) return out;
  auto q = [](float v) { return uint64_t(std::lround(std::fmin(std::fmax(v, 0.f), 1.f) * 255.f)); };
  for (Tri &t : out.tris) {
    auto it = g.tintSrc.find(t.mat);
    const int src = it != g.tintSrc.end() ? it->second : t.mat;
    int k = -1;
    for (int j = 0; j < n && size_t(j) < g.paints.size(); ++j) if (g.paints[size_t(j)].mat == src && tint[j].x >= 0.f) k = j;
    if (k < 0) continue;
    const V3 c = tint[k];
    const uint64_t key = (uint64_t(uint32_t(t.mat)) << 24) | (q(c.x) << 16) | (q(c.y) << 8) | q(c.z);
    auto pi = g.painted.find(key);
    if (pi == g.painted.end()) {
      Material m = ms.mats[size_t(t.mat)];
      const V3 o = ms.mats[size_t(src)].baseColor;  // (a vertex-color copy: its shade of the base, kept)
      auto r = [](float a, float b) { return b > 1e-3f ? std::fmin(a / b, 1.f) : 1.f; };
      const V3 shade = t.mat == src ? V3{1, 1, 1} : V3{r(m.baseColor.x, o.x), r(m.baseColor.y, o.y), r(m.baseColor.z, o.z)};
      m.baseColor = {c.x * shade.x, c.y * shade.y, c.z * shade.z};
      ms.mats.push_back(m); pi = g.painted.emplace(key, int(ms.mats.size()) - 1).first;
    }
    t.mat = pi->second;
  }
  return out;
}
