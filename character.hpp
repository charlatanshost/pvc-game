// Parametric SDF character: customization parameters + a small skeleton
// animation -> the list of blended primitives the GPU renders (CharacterSDF).
//
// The skeleton (about 20 joints for one character) is posed on the host: it
// is a few hundred flops. Then, every frame, the GPU bakes the posed shapes
// into a ~1 cm distance grid (about 2M voxels, all in parallel). Rays read the
// grid (8 loads) instead of evaluating every shape, so the cost of rendering
// the character doesn't grow with how detailed it is. The shapes themselves are
// only evaluated at hit points, for exact normals and part colors.
#pragma once
#include "scene.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>

// Style choices (the customizer's buttons). Hair styles 0-3 keep their old numbers.
enum HairStyle { kHairNone, kHairShort, kHairLong, kHairBun, kHairPony, kHairAfro, kHairMohawk, kHairBuzz, kNumHair };
enum TopStyle { kTopTee, kTopLong, kTopTank, kTopHoodie, kNumTop };
enum BottomStyle { kBottomPants, kBottomShorts, kBottomSkirt, kNumBottom };
enum ShoeStyle { kShoeSneaker, kShoeBoot, kShoeBare, kNumShoe };
enum FacialHair { kFaceNone, kFaceMustache, kFaceBeard, kFaceGoatee, kNumFace };
enum HatStyle { kHatNone, kHatBeanie, kHatCap, kNumHat };
enum GlassesStyle { kGlassesNone, kGlassesRound, kGlassesShades, kNumGlasses };

struct CharacterParams {
  // body
  float height = 1.75f;    // meters
  float build = 1.f;       // body width (0.75 slim .. 1.35 broad)
  float shoulders = 1.f;   // 0.8 .. 1.25
  float hips = 1.f;        // 0.8 .. 1.3
  float belly = 0.f;       // 0 .. 1
  float headSize = 1.f;    // 0.8 .. 1.25
  float armLength = 1.f;   // 0.85 .. 1.15
  float legLength = 1.f;   // 0.85 .. 1.15
  // face
  float eyeSize = 1.f;     // 0.7 .. 1.4
  float eyeSpacing = 1.f;  // 0.8 .. 1.2
  float brows = 1.f;       // 0 (none) .. 1.8
  float noseSize = 1.f;    // 0.5 .. 1.8
  float earSize = 1.f;     // 0.5 .. 1.8
  float mouthWidth = 1.f;  // 0.7 .. 1.35
  float smile = 0.35f;     // -1 frown .. 1 grin
  float jaw = 1.f;         // 0.8 .. 1.3
  float chin = 1.f;        // 0.6 .. 1.5
  // styles
  int hairStyle = kHairShort, facialHair = kFaceNone, hat = kHatNone, glasses = kGlassesNone;
  int top = kTopTee, bottom = kBottomPants, shoes = kShoeSneaker;
  // colors (customizable entries: skin, shirt, pants, shoes, hair, eyes, accent; the rest are derived)
  V3 colors[kNumParts] = {{0.80f, 0.56f, 0.42f},   // skin
                          {0.15f, 0.35f, 0.75f},   // shirt
                          {0.18f, 0.18f, 0.22f},   // pants
                          {0.45f, 0.25f, 0.12f},   // shoes
                          {0.20f, 0.12f, 0.07f},   // hair
                          {0.20f, 0.10f, 0.04f},   // eyes (iris)
                          {}, {}, {}, {},
                          {0.03f, 0.03f, 0.04f},   // accent: hat, glasses frames, hoodie strings
                          {}};
};

// Final colors of every part, including the derived ones.
inline void partColors(const CharacterParams &cp, V3 out[kNumParts]) {
  for (int i = 0; i < kNumParts; ++i) out[i] = cp.colors[i];
  const V3 skin = cp.colors[kPartSkin];
  out[kPartWhite] = {0.82f, 0.82f, 0.8f};
  out[kPartPupil] = {0.01f, 0.01f, 0.012f};
  out[kPartLips] = mul(skin, V3{0.86f, 0.58f, 0.58f});
  out[kPartMouth] = mul(skin, V3{0.35f, 0.15f, 0.15f});
  out[kPartSole] = cp.shoes == kShoeSneaker ? V3{0.85f, 0.85f, 0.83f} : V3{0.06f, 0.05f, 0.05f};
}

struct CharacterAnim {
  float phase = 0.f;    // walk cycle (radians)
  float amount = 0.f;   // 0 standing .. 1 full stride (smoothed)
  float yaw = 0.f;      // facing (radians, same convention as the camera)
  float time = 0.f;     // for idle breathing
  float air = 0.f;      // 0 grounded .. 1 airborne (smoothed)

  // speed: horizontal m/s; moveDir: horizontal velocity direction (if moving)
  void update(float dt, float speed, V3 moveDir, bool grounded) {
    time += dt;
    float target = std::fmin(speed / 5.f, 1.f);
    amount += (target - amount) * std::fmin(1.f, dt * 10.f);
    air += ((grounded ? 0.f : 1.f) - air) * std::fmin(1.f, dt * 8.f);
    phase += dt * speed * 2.1f;  // ~ one stride per 1.5 m
    if (speed > 0.3f) {          // turn smoothly towards the direction of travel
      float want = std::atan2(moveDir.x, moveDir.z), d = want - yaw;
      while (d > 3.14159265f) d -= 6.2831853f;
      while (d < -3.14159265f) d += 6.2831853f;
      yaw += d * std::fmin(1.f, dt * 12.f);
    }
  }
};

inline CharacterParams randomCharacter(uint32_t seed) {
  std::mt19937 rng(seed);
  auto u = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
  auto pick = [&](int n) { return std::min(int(u(0.f, float(n))), n - 1); };
  CharacterParams c;
  c.height = u(1.55f, 1.95f); c.build = u(0.8f, 1.3f); c.belly = u(0.f, 1.f) < 0.6f ? 0.f : u(0.2f, 1.f);
  c.shoulders = u(0.85f, 1.2f); c.hips = u(0.85f, 1.2f);
  c.headSize = u(0.85f, 1.2f); c.armLength = u(0.9f, 1.1f); c.legLength = u(0.9f, 1.1f);
  c.eyeSize = u(0.8f, 1.25f); c.eyeSpacing = u(0.88f, 1.12f); c.brows = u(0.5f, 1.5f);
  c.noseSize = u(0.6f, 1.6f); c.earSize = u(0.6f, 1.6f); c.mouthWidth = u(0.8f, 1.2f); c.smile = u(-0.2f, 0.9f);
  c.jaw = u(0.85f, 1.2f); c.chin = u(0.7f, 1.3f);
  c.hairStyle = pick(kNumHair);
  c.facialHair = u(0.f, 1.f) < 0.65f ? kFaceNone : 1 + pick(kNumFace - 1);
  c.hat = u(0.f, 1.f) < 0.75f ? kHatNone : 1 + pick(kNumHat - 1);
  c.glasses = u(0.f, 1.f) < 0.7f ? kGlassesNone : 1 + pick(kNumGlasses - 1);
  c.top = pick(kNumTop); c.bottom = pick(kNumBottom); c.shoes = u(0.f, 1.f) < 0.9f ? pick(2) : kShoeBare;
  const V3 skins[] = {{0.95f, 0.75f, 0.62f}, {0.80f, 0.56f, 0.42f}, {0.58f, 0.38f, 0.25f}, {0.36f, 0.22f, 0.14f}, {0.22f, 0.13f, 0.08f}};
  const V3 hairs[] = {{0.05f, 0.04f, 0.03f}, {0.20f, 0.12f, 0.07f}, {0.55f, 0.35f, 0.15f}, {0.85f, 0.70f, 0.40f}, {0.60f, 0.15f, 0.08f}, {0.75f, 0.75f, 0.78f}, {0.25f, 0.45f, 0.90f}};
  const V3 irises[] = {{0.20f, 0.10f, 0.04f}, {0.35f, 0.20f, 0.08f}, {0.10f, 0.30f, 0.60f}, {0.15f, 0.40f, 0.20f}, {0.45f, 0.45f, 0.50f}};
  c.colors[kPartSkin] = skins[pick(5)];
  c.colors[kPartHair] = hairs[pick(7)];
  c.colors[kPartEyes] = irises[pick(5)];
  c.colors[kPartShirt] = {u(0.05f, 0.9f), u(0.05f, 0.9f), u(0.05f, 0.9f)};
  c.colors[kPartPants] = {u(0.05f, 0.5f), u(0.05f, 0.5f), u(0.05f, 0.6f)};
  c.colors[kPartShoes] = {u(0.05f, 0.6f), u(0.05f, 0.4f), u(0.05f, 0.3f)};
  c.colors[kPartAccent] = {u(0.02f, 0.8f), u(0.02f, 0.6f), u(0.02f, 0.6f)};
  return c;
}

// The posed character in character space: x right, y up, z forward, feet at the origin.
struct CharPose { CharPrim prims[kMaxCharPrims]; int count = 0; };

// Pose the skeleton and emit the primitives. Order matters for carving: a
// carve only cuts what was added before it.
inline void buildCharacter(const CharacterParams &cp, const CharacterAnim &an, CharPose &out) {
  const float s = cp.height / 1.75f, w = cp.build, L = cp.legLength, A = cp.armLength;
  int n = 0;
  auto add = [&](int type, int part, V3 a, float ra, V3 b, float rb, float k) {
    if (n >= kMaxCharPrims) return;
    CharPrim &c = out.prims[n++];
    c.type = type; c.part = part; c.k = k; c.split = 1e9f;
    c.a = a; c.ra = ra; c.b = b; c.rb = rb;  // cap/torus/cylinder: b is a unit normal or axis
  };
  auto cone = [&](int part, V3 a, float ra, V3 b, float rb, float k) { add(kPrimRoundCone, part, a, ra, b, rb, k); };
  // a cone that changes from part p0 to p1 at fraction t along its axis
  auto cone2 = [&](int p0, int p1, float t, V3 a, float ra, V3 b, float rb, float k) {
    cone(p0 | (p1 << kPartSplit), a, ra, b, rb, k);
    if (n > 0) out.prims[n - 1].split = t;
  };
  auto ball = [&](int part, V3 c, float r, float k) { add(kPrimSphere, part, c, r, c, 0.f, k); };
  auto cap = [&](int part, V3 c, float r, V3 nrm, float off, float k) { add(kPrimCap, part, c, r, norm(nrm), off, k); };

  // ---- animation
  const float amt = an.amount * (1.f - an.air);
  const float sw = std::sin(an.phase) * 0.55f * amt;              // leg swing
  const float breathe = 0.006f * std::sin(an.time * 2.2f);
  const float bob = 0.035f * amt * std::fabs(std::cos(an.phase)) * s;
  const float tuck = 0.9f * an.air;                                // knees up in the air
  const float bt = std::fmod(an.time, 3.7f);                       // blink every 3.7 s, 0.16 s long
  const float blink = bt < 0.16f ? std::sin(bt / 0.16f * 3.14159265f) : 0.f;

  // ---- legs (thigh, shin, foot), hips at the pelvis
  const float thigh = 0.43f * L * s, shin = 0.41f * L * s, ankleH = 0.09f * s;
  const float hipY = thigh + shin + ankleH - 0.02f * s + bob;
  const float hp = cp.hips;
  const int thighPart = cp.bottom == kBottomPants ? kPartPants : cp.bottom == kBottomSkirt ? kPartSkin : kPartPants | (kPartSkin << kPartSplit);
  const int shinPart = cp.bottom == kBottomPants ? kPartPants : kPartSkin;
  float kneeY = 0.f;
  for (int side = -1; side <= 1; side += 2) {
    float swing = side * sw + 0.35f * an.air;                       // hip pitch (forward +)
    float knee = 0.12f + tuck + 0.9f * amt * std::fmax(0.f, std::sin(an.phase * side + 1.3f) * side * side);
    V3 hip{side * 0.095f * w * hp * s, hipY, 0};
    V3 kn = hip + V3{0, -std::cos(swing), std::sin(swing)} * thigh;
    kneeY = kn.y;
    float sa = swing - knee;
    V3 shinDir{0, -std::cos(sa), std::sin(sa)};
    V3 ank = kn + shinDir * shin;
    V3 fwd{0, -std::sin(sa) * 0.3f, std::cos(sa)};                  // foot points forward, follows the shin a little
    V3 heel = ank + V3{0, -0.035f * s, -0.035f * s}, toe = ank + V3{0, -0.06f * s, 0} + fwd * 0.16f * s;
    if (thighPart >> kPartSplit) cone2(kPartPants, kPartSkin, 0.45f, hip, 0.085f * w * s, kn, 0.062f * s, 0.04f);
    else cone(thighPart, hip, 0.085f * w * s, kn, 0.062f * s, 0.04f);
    cone(shinPart, kn, 0.06f * s, ank, 0.045f * s, 0.03f);
    if (cp.shoes == kShoeBare) {
      cone(kPartSkin, heel + V3{0, 0.01f * s, 0}, 0.04f * s, toe + V3{0, 0.005f * s, 0}, 0.03f * s, 0.02f);
    } else {
      if (cp.shoes == kShoeBoot) cone(kPartShoes, ank, 0.055f * s, ank - shinDir * (0.17f * s), 0.06f * s, 0.01f);
      cone(kPartShoes, heel + V3{0, 0.012f * s, 0}, 0.048f * s, toe + V3{0, 0.008f * s, 0}, 0.04f * s, 0.02f);
      cone(kPartSole, heel - V3{0, 0.012f * s, 0}, 0.047f * s, toe - V3{0, 0.004f * s, -0.008f * s}, 0.042f * s, 0.004f);
    }
  }

  // ---- torso: two side lobes (wider than deep) that change from pants to shirt at the waist
  const float pelvisY = hipY + 0.06f * s, chestY = hipY + 0.42f * s + breathe, shoulderY = hipY + 0.50f * s;
  const float waistY = hipY + 0.12f * s;
  const float shX = 0.19f * w * cp.shoulders * s;
  const int lowerTorso = kPartPants;
  for (int side = -1; side <= 1; side += 2)
    cone2(lowerTorso, kPartShirt, (waistY - pelvisY) / (chestY - pelvisY), V3{side * 0.07f * w * hp * s, pelvisY, 0}, 0.11f * w * s,
          V3{side * 0.09f * w * s, chestY, 0}, 0.115f * w * s, 0.08f);
  // pelvis: its rounded top reaches up into the shirt, so it switches at the waist too
  cone2(kPartPants, kPartShirt, (waistY - hipY) / (pelvisY + 0.01f * s - hipY), V3{0, hipY, 0}, 0.13f * w * hp * s,
        V3{0, pelvisY + 0.01f * s, 0}, 0.135f * w * hp * s, 0.06f);
  // shoulders: a bar between the shoulder joints
  cone(kPartShirt, V3{-shX * 0.8f, shoulderY - 0.02f * s, -0.01f * s}, 0.06f * w * s, V3{shX * 0.8f, shoulderY - 0.02f * s, -0.01f * s},
       0.06f * w * s, 0.07f);
  if (cp.belly > 0.01f)
    ball(kPartShirt, V3{0, pelvisY + 0.13f * s, 0.03f * s + 0.06f * cp.belly * s}, (0.09f + 0.07f * cp.belly) * w * s, 0.12f);
  if (cp.bottom == kBottomSkirt)
    cone2(kPartShirt, kPartPants, 0.f, V3{0, waistY - 0.01f * s, 0}, 0.135f * w * hp * s, V3{0, kneeY + 0.06f * s, 0.01f * s},
          0.2f * w * hp * s, 0.03f);  // (its rounded top shows the shirt: clean waistline)
  // collar, or a hood lying on the back
  if (cp.top == kTopHoodie) {
    ball(kPartShirt, V3{0, shoulderY + 0.035f * s, -0.075f * s}, 0.085f * s, 0.05f);
    for (int side = -1; side <= 1; side += 2)  // drawstrings
      cone(kPartAccent, V3{side * 0.03f * s, shoulderY + 0.01f * s, 0.085f * w * s}, 0.006f * s,
           V3{side * 0.033f * s, shoulderY - 0.13f * s, 0.105f * w * s}, 0.006f * s, 0.004f);
  } else {
    add(kPrimTorus, kPartShirt, V3{0, shoulderY + 0.01f * s, 0.005f * s}, 0.05f * s, norm(V3{0, 1, 0.25f}), 0.012f * s, 0.015f);
  }

  // ---- arms, swinging opposite to the legs
  const float upper = 0.29f * A * s, fore = 0.26f * A * s;
  for (int side = -1; side <= 1; side += 2) {
    float swing = -side * sw * 0.8f - 0.6f * an.air;
    float spread = 0.12f + 0.5f * an.air;                           // arms out when jumping
    V3 sh{side * shX, shoulderY, 0};
    V3 dir1 = norm(V3{side * spread, -std::cos(swing), std::sin(swing)});
    V3 el = sh + dir1 * upper;
    float bend = 0.25f + 0.35f * amt;
    V3 dir2 = norm(V3{side * spread * 0.5f, -std::cos(swing + bend), std::sin(swing + bend)});
    V3 wr = el + dir2 * fore;
    if (cp.top == kTopTank) cone(kPartSkin, sh, 0.055f * w * s, el, 0.046f * s, 0.05f);
    else if (cp.top == kTopTee) cone2(kPartShirt, kPartSkin, 0.5f, sh, 0.06f * w * s, el, 0.048f * s, 0.05f);
    else cone(kPartShirt, sh, 0.06f * w * s, el, 0.048f * s, 0.05f);
    bool sleeve = cp.top == kTopLong || cp.top == kTopHoodie;
    if (sleeve) cone2(kPartShirt, kPartSkin, 0.97f, el, 0.047f * s, wr, 0.038f * s, 0.02f);
    else cone(kPartSkin, el, 0.045f * s, wr, 0.035f * s, 0.02f);
    // hand: a flat palm (3 cones side by side), 4 slightly curled fingers and a thumb
    V3 f = dir2, across = norm(cross(V3{1, 0, 0}, f)), inward = cross(f, across) * float(-side);
    for (int k = -1; k <= 1; ++k)
      cone(kPartSkin, wr + f * (0.012f * s) + across * (k * 0.02f * s), 0.016f * s, wr + f * (0.07f * s) + across * (k * 0.022f * s),
           0.014f * s, 0.012f);
    const float flen[4] = {0.062f, 0.072f, 0.068f, 0.054f}, curl = 0.35f + 0.25f * an.air;
    for (int k = 0; k < 4; ++k) {
      V3 base = wr + f * (0.075f * s) + across * ((k - 1.5f) * 0.0185f * s);
      V3 d1 = f * std::cos(curl) + inward * std::sin(curl), d2 = f * std::cos(curl * 2.2f) + inward * std::sin(curl * 2.2f);
      V3 mid = base + d1 * (flen[k] * 0.55f * s);
      cone(kPartSkin, base, 0.0088f * s, mid, 0.0082f * s, 0.006f);
      cone(kPartSkin, mid, 0.0082f * s, mid + d2 * (flen[k] * 0.45f * s), 0.0072f * s, 0.003f);
    }
    V3 tb = wr + f * (0.03f * s) - across * (0.032f * s) + inward * (0.008f * s);
    cone(kPartSkin, tb, 0.011f * s, tb + f * (0.04f * s) - across * (0.018f * s) + inward * (0.022f * s), 0.0085f * s, 0.01f);
  }

  // ---- neck and head (head space: x right, y up, z forward, from the skull center)
  const float hr = 0.105f * cp.headSize * s;
  V3 neck0{0, shoulderY - 0.02f * s, 0}, head{0, shoulderY + 0.09f * s + hr, 0.01f * s};
  auto H = [&](float x, float y, float z) { return head + V3{x, y, z} * hr; };  // head-relative, in head radii
  auto surfZ = [&](float x, float y) { return std::sqrt(std::fmax(1.f - x * x - y * y, 0.f)); };  // skull front at (x, y)
  cone(kPartSkin, neck0, 0.055f * s, H(0, -0.6f, 0), 0.05f * s, 0.04f);
  ball(kPartSkin, head, hr, 0.03f);
  for (int side = -1; side <= 1; side += 2)  // jaw: two lobes, as wide as the jaw slider
    ball(kPartSkin, H(side * 0.17f * cp.jaw, -0.45f, 0.2f), hr * 0.62f, 0.02f);
  ball(kPartSkin, H(0, -0.74f, 0.52f), hr * 0.2f * cp.chin, 0.025f);  // chin
  // (blend radii are in meters: at the face's scale they must stay ~1-2 cm, or the
  //  blend swells the face and buries the eyes and lips)
  // nose
  float ns = cp.noseSize;
  cone(kPartSkin, H(0, -0.05f, 0.85f), hr * 0.16f, H(0, -0.32f, 0.95f + 0.25f * ns), hr * 0.13f * std::sqrt(ns), 0.02f);
  // ears
  for (int side = -1; side <= 1; side += 2)
    cone(kPartSkin, H(side * 0.92f, -0.05f, -0.05f), hr * 0.17f * cp.earSize, H(side * (1.0f + 0.12f * cp.earSize), 0.12f * cp.earSize, -0.1f),
         hr * 0.12f * cp.earSize, 0.015f);
  // beard / mustache (before the lips and the mouth carve, so the mouth stays open)
  const float mw = 0.23f * cp.mouthWidth, my = -0.44f, mz = surfZ(0.f, my), sm = 0.07f * cp.smile;
  if (cp.facialHair == kFaceBeard)
    cap(kPartHair, H(0, -0.42f, 0.2f), hr * 0.71f * std::sqrt(cp.jaw), V3{0, -1, -0.38f}, -0.13f * hr, 0.03f);
  if (cp.facialHair == kFaceGoatee) ball(kPartHair, H(0, -0.76f, 0.62f), hr * 0.17f * cp.chin + 0.04f * hr, 0.03f);
  if (cp.facialHair != kFaceNone)
    for (int side = -1; side <= 1; side += 2)
      cone(kPartHair, H(0, my + 0.11f, mz + 0.03f), hr * 0.05f, H(side * (mw + 0.03f), my + 0.04f + sm * 0.5f, surfZ(mw, my) - 0.02f), hr * 0.035f, 0.02f);
  // lips, then the mouth line carved between them (corners follow the smile)
  // the lower face is two jaw spheres: its surface depth at x (head radii)
  // (or the skull, whichever is further forward)
  auto faceZ = [&](float x) {
    float dx = std::fabs(x) - 0.17f * cp.jaw;
    return std::fmax(0.2f + std::sqrt(std::fmax(0.3844f - dx * dx, 0.f)), surfZ(x, my));
  };
  const float lz = faceZ(0.f);
  for (int side = -1; side <= 1; side += 2) {
    V3 corner = H(side * mw, my + sm, faceZ(mw) - 0.005f);
    cone(kPartLips, H(0, my + 0.04f, lz + 0.015f), hr * 0.045f, corner, hr * 0.02f, 0.012f);
    cone(kPartLips, H(0, my - 0.045f, lz + 0.01f), hr * 0.052f, corner, hr * 0.02f, 0.012f);
  }
  for (int side = -1; side <= 1; side += 2)
    cone(kPartMouth | kCarve, H(0, my, lz + 0.1f), hr * 0.016f, H(side * mw * 1.02f, my + sm, faceZ(mw) + 0.03f), hr * 0.009f, 0.005f);
  // eyes: white, iris, pupil (hard edges), an upper lid that blinks, brows
  const float er = 0.15f * cp.eyeSize, ex = 0.36f * cp.eyeSpacing, ey = 0.1f;
  for (int side = -1; side <= 1; side += 2) {
    float ez = surfZ(ex, ey) - 0.4f * er;  // the white bulges out of the skull by 0.6 radii
    V3 e = H(side * ex, ey, ez);
    V3 gaze = norm(V3{side * 0.05f, -0.03f, 1.f});
    ball(kPartWhite, e, er * hr, 0.f);
    float ir = 0.55f * er, pr = 0.5f * ir;
    ball(kPartEyes, e + gaze * ((er + 0.1f * er - ir) * hr), ir * hr, 0.f);
    ball(kPartPupil, e + gaze * ((er + 0.13f * er - pr) * hr), pr * hr, 0.f);
    float open = 0.6f - 1.7f * blink;                               // lid plane height (in eye radii)
    cap(kPartSkin, e, er * 1.13f * hr, V3{0, 1, 0.3f}, open * er * hr, 0.008f);
    if (cp.brows > 0.05f) {
      float bx0 = ex - 0.75f * er, bx1 = ex + 1.1f * er, by0 = ey + 1.6f * er, by1 = ey + 1.45f * er;
      cone(kPartHair, H(side * bx0, by0, surfZ(bx0, by0) - 0.01f), hr * 0.032f * cp.brows,
           H(side * bx1, by1, surfZ(bx1, by1) - 0.015f), hr * 0.022f * cp.brows, 0.012f);
    }
  }
  // hair
  const int hs = cp.hairStyle;
  if (hs != kHairNone) {
    // a slightly larger head sphere, cut by a plane tilted so it covers the top and back
    V3 c = H(0, 0.06f, -0.04f);
    if (hs == kHairBuzz || hs == kHairMohawk) cap(kPartHair, c, hr * 1.03f, V3{0, 0.8f, -0.6f}, -0.25f * hr, 0.005f);
    else if (hs == kHairAfro) cap(kPartHair, H(0, 0.25f, -0.12f), hr * 1.42f, V3{0, 0.6f, -0.8f}, -0.33f * hr, 0.03f);
    else cap(kPartHair, c, hr * 1.1f, V3{0, 0.8f, -0.6f}, -0.2f * hr, 0.01f);
    if (hs == kHairLong) {  // down the back to the shoulders, and locks at the sides
      cone(kPartHair, H(0, 0, -0.45f), hr * 0.85f, V3{0, shoulderY - 0.02f * s, -hr * 0.65f}, hr * 0.55f, 0.04f);
      for (int side = -1; side <= 1; side += 2)
        cone(kPartHair, H(side * 0.85f, 0.1f, -0.12f), hr * 0.3f, H(side * 0.8f, -1.35f, -0.3f), hr * 0.2f, 0.05f);
    }
    if (hs == kHairBun) ball(kPartHair, H(0, 0.85f, -0.65f), hr * 0.42f, 0.03f);
    if (hs == kHairPony) {
      ball(kPartHair, H(0, 0.15f, -1.05f), hr * 0.17f, 0.03f);
      cone(kPartHair, H(0, 0.05f, -1.12f), hr * 0.2f, H(0, -1.3f, -1.3f), hr * 0.09f, 0.02f);
    }
    if (hs == kHairMohawk) {
      cone(kPartHair, H(0, 0.8f, 0.55f), hr * 0.13f, H(0, 1.28f, -0.1f), hr * 0.16f, 0.04f);
      cone(kPartHair, H(0, 1.28f, -0.1f), hr * 0.16f, H(0, 0.55f, -1.0f), hr * 0.12f, 0.04f);
    }
  }
  // hats and glasses (accent color)
  if (cp.hat == kHatBeanie) {
    cap(kPartAccent, H(0, 0.12f, -0.03f), hr * 1.13f, V3{0, 1, -0.25f}, 0.f, 0.01f);
    ball(kPartAccent, H(0, 1.3f, -0.25f), hr * 0.2f, 0.02f);
  } else if (cp.hat == kHatCap) {
    cap(kPartAccent, H(0, 0.08f, -0.02f), hr * 1.1f, V3{0, 1, -0.12f}, 0.17f * hr, 0.01f);  // crown, above the brows
    add(kPrimCyl, kPartAccent, H(0, 0.37f, 0.95f), hr * 0.7f, norm(V3{0, 1, 0.18f}), hr * 0.05f, 0.01f);  // brim, at the crown's edge
  }
  if (cp.glasses != kGlassesNone) {
    // in front of the face across the whole frame (the face comes forward toward the nose)
    const float gr = er * 1.45f, gz = surfZ(std::fmax(ex - gr, 0.f), ey) + 0.11f;
    for (int side = -1; side <= 1; side += 2) {
      V3 g = H(side * ex, ey, gz);
      // (chunky on purpose: anything much thinner than the 8 mm bake voxels breaks up)
      add(kPrimTorus, kPartAccent, g, gr * hr, V3{0, 0, 1}, 0.04f * hr, 0.f);
      if (cp.glasses == kGlassesShades) add(kPrimCyl, kPartPupil, g, gr * hr, V3{0, 0, 1}, 0.03f * hr, 0.f);
      cone(kPartAccent, H(side * (ex + gr), ey, gz), 0.035f * hr, H(side * 0.97f, ey + 0.02f, -0.15f), 0.03f * hr, 0.005f);
    }
    cone(kPartAccent, H(-(ex - gr), ey + 0.03f, gz), 0.035f * hr, H(ex - gr, ey + 0.03f, gz), 0.035f * hr, 0.f);
  }

  out.count = n;
}

// Per-frame GPU bake of the posed character into its distance grid.
class CharacterBaker {
 public:
  static constexpr size_t kMaxVoxels = size_t(4) << 20;
  explicit CharacterBaker(sycl::queue &q) : q_(q) {
    grid_ = sycl::malloc_device<sycl::half>(kMaxVoxels, q_);
    prims_ = sycl::malloc_device<CharPrim>(kMaxCharPrims, q_);
    bounds_ = sycl::malloc_device<sycl::float4>(kMaxCharPrims, q_);
  }
  ~CharacterBaker() { q_.wait(); sycl::free(grid_, q_); sycl::free(prims_, q_); sycl::free(bounds_, q_); }

  // Enqueues upload + bake on q (in order with rendering). `pose` must stay
  // alive until the queue has run the upload. Returns what the renderer needs.
  CharacterSDF bake(const CharPose &pose, const CharacterParams &cp, float yaw, V3 pos, bool visible) {
    // tight bounds of this pose, plus a margin for the field around the surface
    V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (int i = 0; i < pose.count; ++i) {
      const CharPrim &c = pose.prims[i];
      V3 r{c.ra, c.ra, c.ra};
      lo = vmin(lo, c.a - r); hi = vmax(hi, c.a + r);
      // bounding sphere for the bake's culling
      V3 bc = c.a; float br = c.ra;
      if (c.type == kPrimRoundCone) { bc = (c.a + c.b) * 0.5f; br = len(c.b - c.a) * 0.5f + std::fmax(c.ra, c.rb); }
      if (c.type == kPrimTorus || c.type == kPrimCyl) br = c.ra + c.rb;
      boundsRing_[ring_][i] = sycl::float4{bc.x, bc.y, bc.z, br};
      if (c.type == kPrimRoundCone) { V3 r2{c.rb, c.rb, c.rb}; lo = vmin(lo, c.b - r2); hi = vmax(hi, c.b + r2); }
      if (c.type == kPrimTorus || c.type == kPrimCyl) { float e = c.ra + c.rb; lo = vmin(lo, c.a - V3{e, e, e}); hi = vmax(hi, c.a + V3{e, e, e}); }
    }
#ifndef PVC_CHAR_VOXEL
#define PVC_CHAR_VOXEL 0.008f
#endif
    float voxel = PVC_CHAR_VOXEL;  // fine enough for fingers, lips and brows
    const float pad = 0.03f;
    lo = lo - V3{pad, pad, pad}; hi = hi + V3{pad, pad, pad};
    V3 ext = hi - lo;
    int nx, ny, nz;
    for (;;) {  // coarser voxels if a huge character would overflow the buffer
      nx = int(std::ceil(ext.x / voxel)) + 1; ny = int(std::ceil(ext.y / voxel)) + 1; nz = int(std::ceil(ext.z / voxel)) + 1;
      if (size_t(nx) * ny * nz <= kMaxVoxels) break;
      voxel *= 1.15f;
    }
    hi = lo + V3{float(nx - 1), float(ny - 1), float(nz - 1)} * voxel;

    q_.memcpy(prims_, pose.prims, sizeof(CharPrim) * pose.count);
    q_.memcpy(bounds_, boundsRing_[ring_], sizeof(sycl::float4) * pose.count);
    ring_ = (ring_ + 1) % kRing;
    sycl::half *grid = grid_; const CharPrim *prims = prims_; const sycl::float4 *bounds = bounds_; int count = pose.count;
    q_.parallel_for(sycl::range<3>(nz, ny, nx), [=](sycl::item<3> it) {
      int z = int(it.get_id(0)), y = int(it.get_id(1)), x = int(it.get_id(2));
      V3 q = lo + V3{float(x), float(y), float(z)} * voxel;
      // Same blend as characterAnalytic, but the grid only keeps distances up to
      // kCharClamp: a shape whose bounding sphere is further than the current
      // distance + its blend radius can't change the stored value, so skip it.
      float d = kCharClamp;
#pragma unroll 1
      for (int i = 0; i < count; ++i) {
        sycl::float4 b = bounds[i];
        float lb = len(q - V3{b.x(), b.y(), b.z()}) - b.w();
        const CharPrim c = prims[i];
        bool carve = c.part & kCarve;
        if (carve ? lb > c.k - d : lb > d + c.k) continue;
        float di = charPrimDist(c, q);
        d = carve ? -smin(-d, di, c.k) : smin(d, di, c.k);
      }
      grid[(size_t(z) * ny + y) * nx + x] = sycl::half(sycl::clamp(d, -kCharClamp, kCharClamp));
    });

    CharacterSDF out{};
    out.pos = pos; out.cosY = std::cos(yaw); out.sinY = std::sin(yaw);
    out.visible = visible ? 1 : 0; out.count = pose.count;
    out.lo = lo; out.hi = hi; out.voxel = voxel;
    out.nx = nx; out.ny = ny; out.nz = nz;
    out.grid = grid_; out.prims = prims_; out.bounds = bounds_;
    partColors(cp, out.colors);
    return out;
  }

 private:
  sycl::queue &q_;
  sycl::half *grid_;
  CharPrim *prims_;
  sycl::float4 *bounds_;
  static constexpr int kRing = 8;  // host copies stay alive until their async uploads have run
  sycl::float4 boundsRing_[kRing][kMaxCharPrims];
  int ring_ = 0;
};

// ---- save / load (plain text, one "key values..." line each) ----------------
// Keys missing from a file keep their defaults, so older saves still load.
struct CharKeyF { const char *k; float CharacterParams::*p; };
struct CharKeyI { const char *k; int CharacterParams::*p; int n; };
static const CharKeyF kCharFloats[] = {
    {"height", &CharacterParams::height}, {"build", &CharacterParams::build}, {"shoulders", &CharacterParams::shoulders},
    {"hips", &CharacterParams::hips}, {"belly", &CharacterParams::belly}, {"head", &CharacterParams::headSize},
    {"arms", &CharacterParams::armLength}, {"legs", &CharacterParams::legLength}, {"eyesize", &CharacterParams::eyeSize},
    {"eyespacing", &CharacterParams::eyeSpacing}, {"brows", &CharacterParams::brows}, {"nose", &CharacterParams::noseSize},
    {"ears", &CharacterParams::earSize}, {"mouth", &CharacterParams::mouthWidth}, {"smile", &CharacterParams::smile},
    {"jaw", &CharacterParams::jaw}, {"chin", &CharacterParams::chin}};
static const CharKeyI kCharInts[] = {
    {"hair", &CharacterParams::hairStyle, kNumHair}, {"facialhair", &CharacterParams::facialHair, kNumFace},
    {"hat", &CharacterParams::hat, kNumHat}, {"glasses", &CharacterParams::glasses, kNumGlasses},
    {"top", &CharacterParams::top, kNumTop}, {"bottom", &CharacterParams::bottom, kNumBottom}, {"shoes", &CharacterParams::shoes, kNumShoe}};
struct CharKeyC { const char *k; int part; };
static const CharKeyC kCharColors[] = {{"skin", kPartSkin}, {"shirt", kPartShirt}, {"pants", kPartPants}, {"shoecolor", kPartShoes},
                                       {"haircolor", kPartHair}, {"eyes", kPartEyes}, {"accent", kPartAccent}};

inline bool saveCharacter(const CharacterParams &c, const std::string &path) {
  if (auto slash = path.find_last_of('/'); slash != std::string::npos) {
    std::string dir = path.substr(0, slash);
    std::string cmd = "mkdir -p '" + dir + "'";
    if (system(cmd.c_str()) != 0) return false;
  }
  FILE *f = fopen(path.c_str(), "w");
  if (!f) return false;
  fprintf(f, "# character (written by the customizer)\n");
  for (auto &e : kCharFloats) fprintf(f, "%s %.3f\n", e.k, c.*e.p);
  for (auto &e : kCharInts) fprintf(f, "%s %d\n", e.k, c.*e.p);
  for (auto &e : kCharColors) fprintf(f, "%s %.4f %.4f %.4f\n", e.k, c.colors[e.part].x, c.colors[e.part].y, c.colors[e.part].z);
  fclose(f);
  return true;
}

inline bool loadCharacter(CharacterParams &c, const std::string &path) {
  FILE *f = fopen(path.c_str(), "r");
  if (!f) return false;
  char key[32]; char line[256];
  while (fgets(line, sizeof line, f)) {
    if (line[0] == '#' || sscanf(line, "%31s", key) != 1) continue;
    const char *rest = line + strlen(key) + (line[strlen(key)] ? 1 : 0);
    float v; int iv; V3 col;
    for (auto &e : kCharFloats) if (!strcmp(key, e.k) && sscanf(rest, "%f", &v) == 1) c.*e.p = v;
    for (auto &e : kCharInts) if (!strcmp(key, e.k) && sscanf(rest, "%d", &iv) == 1) c.*e.p = std::min(std::max(iv, 0), e.n - 1);
    for (auto &e : kCharColors) if (!strcmp(key, e.k) && sscanf(rest, "%f %f %f", &col.x, &col.y, &col.z) == 3) c.colors[e.part] = col;
    // files from before the clothing styles: "shoes" was the shoe color
    if (!strcmp(key, "shoes") && sscanf(rest, "%f %f %f", &col.x, &col.y, &col.z) == 3) { c.colors[kPartShoes] = col; c.shoes = kShoeSneaker; }
  }
  fclose(f);
  return true;
}
