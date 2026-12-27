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
#include "staging.hpp"
#include "scene.hpp"
#include "expr.hpp"
#include "wardrobe.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>

// Style choices (the customizer's buttons). Hair styles 0-3 keep their old numbers.
enum HairStyle { kHairNone, kHairShort, kHairLong, kHairBun, kHairPony, kHairAfro, kHairMohawk, kHairBuzz, kNumHair };
enum TopStyle { kTopTee, kTopLong, kTopTank, kTopHoodie, kTopJacket, kNumTop };
enum BottomStyle { kBottomPants, kBottomShorts, kBottomSkirt, kBottomDress, kNumBottom };  // (a dress: a long skirt in the top's color)
enum ShoeStyle { kShoeSneaker, kShoeBoot, kShoeBare, kNumShoe };
enum FacialHair { kFaceNone, kFaceMustache, kFaceBeard, kFaceGoatee, kNumFace };
enum HatStyle { kHatNone, kHatBeanie, kHatCap, kHatStraw, kNumHat };
enum GlassesStyle { kGlassesNone, kGlassesRound, kGlassesShades, kNumGlasses };
enum MoleSpot { kMoleNone, kMoleCheek, kMoleLip, kMoleChin, kNumMole };

struct CharacterParams {
  // body
  float sex = 0.f;         // 0 male .. 1 female (shoulders, hips, chest, jaw, brow, limbs)
  float age = 30.f;        // years, 18 .. 85 (grey hair, posture, eyelids)
  float height = 1.75f;    // meters
  float build = 1.f;       // body width (0.75 slim .. 1.35 broad)
  float shoulders = 1.f;   // 0.8 .. 1.25
  float hips = 1.f;        // 0.8 .. 1.3
  float belly = 0.f;       // 0 .. 1
  float bump = 0.f;        // 0 .. 1: with child, how far along (not saved: main.cpp sets it from Village::carryProgress)
  float headSize = 1.f;    // 0.8 .. 1.25
  float armLength = 1.f;   // 0.85 .. 1.15
  float legLength = 1.f;   // 0.85 .. 1.15
  float muscle = 0.35f;    // 0 soft .. 1 athletic (limb, shoulder and chest muscle)
  float chest = 1.f;       // 0.6 .. 1.6 (bust or pectorals, ribcage depth)
  float waist = 1.f;       // 0.8 .. 1.25
  float thighs = 1.f;      // 0.8 .. 1.3 (thighs and seat)
  float torso = 1.f;       // 0.9 .. 1.12 (torso length)
  float neck = 1.f;        // 0.8 .. 1.3 (thickness)
  float neckLength = 1.f;  // 0.75 .. 1.3
  float hands = 1.f;       // 0.85 .. 1.2
  float feet = 1.f;        // 0.85 .. 1.2
  float weight = 0.f;      // 0 .. 1: fuller (body, belly, limbs, neck, cheeks, a soft chin); 0 as before
  // figure detail (the customizer's FIGURE tab; neutral as before)
  float bustLift = 0.5f;   // 0 lower and softer .. 1 high and firm, whatever the size (MakeHuman's breast firmness)
  float bustSpacing = 0.f; // -1 close .. 1 wide set
  float bustHeight = 0.f;  // -1 low .. 1 high on the chest
  float bustShape = 0.f;   // -1 round .. 1 pointed
  float bustFull = 0.f;    // -1 fuller below .. 1 fuller above
  float pecs = 0.f;        // -1 .. 1 pectoral muscle
  float vshape = 0.f;      // -1 straight .. 1 a V taper (broad back, narrow waist)
  float seat = 1.f;        // 0.7 .. 1.35 buttocks (on top of the thighs' share)
  float upperArms = 1.f;   // 0.8 .. 1.3 upper arm thickness
  float calves = 1.f;      // 0.8 .. 1.3
  float knees = 0.f;       // -1 bowed .. 1 knock-kneed
  // more detail by body area (MakeHuman people only; each -1.5 .. 1.5 about 0, MakeHuman's detail targets)
  float headShape = 0.f;   // round .. square
  float cheekFull = 0.f;   // hollow .. full cheeks
  float chinHeight = 0.f;  // short .. long chin
  float earsOut = 0.f;     // flat to the head .. sticking out
  float earPoint = 0.f;    // 0 .. 1 pointed ear tips
  float eyeHeight = 0.f;   // eyes set low .. high
  float eyeBags = 0.f;     // smooth .. bags under the eyes
  float browHeight = 0.f;  // brows low .. high
  float nostrils = 0.f;    // narrow .. flared
  float cupidBow = 0.f;    // flat .. a marked cupid's bow
  float back = 0.f;        // slim .. broad back muscles
  float forearms = 0.f;    // thin .. thick forearms
  float fingers = 0.f;     // short .. long fingers
  float ankles = 0.f;      // slender .. thick ankles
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
  float eyeTilt = 0.f;     // -1 outer corners down .. 1 up
  float eyeOpen = 1.f;     // 0.6 hooded .. 1.4 wide
  float browArch = 1.f;    // 0 straight .. 2 high arch
  float forehead = 1.f;    // 0.88 .. 1.15 (height)
  float cheeks = 1.f;      // 0.4 flat .. 1.6 high cheekbones
  float noseBridge = 0.f;  // -1 flat .. 1 high, aquiline
  float noseWidth = 1.f;   // 0.7 .. 1.5
  float noseTip = 0.f;     // -1 down .. 1 upturned
  float lips = 1.f;        // 0.6 thin .. 1.7 full
  // skin detail (painted): freckles over the cheeks and nose, rosy cheeks, a beauty mark (kMole)
  float freckles = 0.f;    // 0 .. 1
  float blush = 0.25f;     // 0 .. 1
  int mole = 0;            // kMole
  // styles
  int hairStyle = kHairShort, facialHair = kFaceNone, hat = kHatNone, glasses = kGlassesNone;
  int top = kTopTee, bottom = kBottomPants, shoes = kShoeSneaker;
  bool scarf = false;  // a knitted scarf round the neck, in the accent color (villagers in winter)
  bool ownHat = false; V3 hatColor{0.62f, 0.5f, 0.27f};  // a hat colored on its own (the player's wardrobe; else the accent, straw straw)
  // MakeHuman items (wardrobe.hpp): per slot the item + 1 (0: the basic style above, or nothing). Clothes take
  // their slot's color unless asMade (their own colors); a hat or shoes show only when worn (hat, shoes above)
  int wear[kNumWear] = {};
  int asMade = 0;
  float glow = 0.f;  // skin and hair give light: emission = their color x this (a spirit's; MakeHuman bodies only)
  // shape targets (wardrobe.hpp ShapeSlot): per slot the target + 1 (0: none) and its strength (0..1)
  int shape[kNumShape] = {};
  float shapeAmt[kNumShape] = {};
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
  // a rigged glTF body's paints recoloured (gltfchar.hpp GltfChar::paints; x < 0: as made)
  static constexpr int kTints = 4;
  V3 modelTint[kTints] = {{-1, -1, -1}, {-1, -1, -1}, {-1, -1, -1}, {-1, -1, -1}};
};

// Final colors of every part, including the derived ones.
inline void partColors(const CharacterParams &cp, V3 out[kNumParts]) {
  for (int i = 0; i < kNumParts; ++i) out[i] = cp.colors[i];
  const V3 skin = cp.colors[kPartSkin];
  out[kPartWhite] = {0.82f, 0.82f, 0.8f};
  out[kPartPupil] = {0.01f, 0.01f, 0.012f};
  out[kPartLips] = mul(skin, V3{0.9f, 0.68f, 0.66f} + V3{0.f, -0.06f, -0.05f} * cp.sex);
  out[kPartMouth] = mul(skin, V3{0.3f, 0.12f, 0.12f});
  out[kPartTeeth] = V3{0.78f, 0.74f, 0.64f} * (1.f - 0.15f * std::fmin(std::fmax((cp.age - 40.f) / 40.f, 0.f), 1.f));  // (a little duller with age)
  out[kPartSole] = cp.shoes == kShoeSneaker ? V3{0.85f, 0.85f, 0.83f} : V3{0.06f, 0.05f, 0.05f};
  out[kPartWood] = {0.36f, 0.24f, 0.13f};
  out[kPartMetal] = {0.42f, 0.42f, 0.43f};
  out[kPartStraw] = {0.62f, 0.5f, 0.27f};
  out[kPartLeaf] = {0.2f, 0.42f, 0.1f};
  out[kPartHat] = cp.ownHat ? cp.hatColor : cp.hat == kHatStraw ? out[kPartStraw] : cp.colors[kPartAccent];
  if (cp.bottom == kBottomDress) out[kPartPants] = out[kPartShirt];  // (one garment)
  // hair greys with age (from about 40, mostly grey by 70)
  float grey = std::fmin(std::fmax((cp.age - 38.f) / 32.f, 0.f), 1.f);
  grey = grey * grey * (3.f - 2.f * grey);
  out[kPartHair] = out[kPartHair] + (V3{0.62f, 0.61f, 0.6f} - out[kPartHair]) * (0.85f * grey);
}

// Work poses (villagers at work, npc.hpp): a tool in both hands, moving in a loop.
enum { kWorkNone = 0, kWorkFish = 1, kWorkHoe = 2, kWorkChop = 3, kWorkSweep = 4, kWorkSow = 5, kWorkHarvest = 6, kWorkShovel = 7, kWorkSplit = 8,
       kWorkRow = 9, kWorkPick = 10, kWorkHammer = 11, kWorkTend = 12 };  // (kWorkTend: the lab's staff at a tank or console: both hands on it at chest height, working over it; no tool)  // (kWorkHammer: the tinker at a bench, a hammer in the right hand, the left steadying the work)  // (kWorkPick: as kWorkSplit, with a pick: digging at an outcrop)  // (rowing: sitting in the boat, scene.hpp shape 23, facing its stern; the oars are drawn here)
// Loads carried (villagers taking the day's work home, or their goods to the market): logs on the right
// shoulder, a basket of vegetables in both hands, a string of fish in the right hand, a basket of bread.
enum { kCarryNone = 0, kCarryLogs = 1, kCarryVeg = 2, kCarryFish = 3, kCarryBread = 4, kCarryBaby = 5 };

// The gait (people's own numbers): steps a second at a speed (m/s), walking about 1.8 at 1.3 m/s, a run
// about 3 at 5 m/s, a sprint a little more; a step's length is speed over this
inline float gaitCadence(float v) { return std::fmin(1.2f + 0.5f * v, 2.6f + 0.08f * v); }
inline float gaitRun(float v) { const float t = std::fmin(std::fmax((v - 2.2f) / 1.4f, 0.f), 1.f); return t * t * (3.f - 2.f * t); }

struct CharacterAnim {
  float phase = 0.f;    // walk cycle (radians)
  float amount = 0.f;   // 0 standing .. 1 full stride (smoothed)
  float vel = 0.f;      // speed, m/s (smoothed): the gait's step rate and length (0: from amount, as amount x 5)
  float yaw = 0.f;      // facing (radians, same convention as the camera)
  float time = 0.f;     // for idle breathing
  float air = 0.f;      // 0 grounded .. 1 airborne (smoothed)
  int work = kWorkNone;  // set by the owner: the work pose wanted (only while standing still)
  int workKind = kWorkNone; float workAmt = 0.f, workT = 0.f;  // the pose shown, blended in 0..1; its loop time
  bool lantern = false; float lanternAmt = 0.f;  // set by the owner: a lantern carried in the right hand (after dark); blended in
  bool rodOwn = false; float rod = 0.f;  // the player's rod (kWorkFish): rod -1 pulled down by a bite .. 1 lifted to strike; else the villagers' own tug
  bool sit = false; float sitAmt = 0.f, seatH = 0.49f;  // set by the owner: sitting on a seat seatH up (m, under the feet); blended in
  int carry = kCarryNone; int carryKind = kCarryNone; float carryAmt = 0.f;  // set by the owner: a load carried (kCarry); the one shown, blended in
  int expr = kExprNeutral; float face[kFaceN] = {};  // set by the owner: the expression (kExpr); the face shown, eased toward it
  int gesture = kGestNone, gestKind = kGestNone; float gestAmt = 0.f, gestT = 0.f;  // set by the owner: a gesture (kGest); the one shown, blended in; its time
  // The eyes. Set by the owner: look (someone to look at) and where, lookX right / lookY up of straight
  // ahead (radians, the head's frame). Shown: gazeX, gazeY, flicking (saccades) to a new point now and
  // then: small flicks round a face they're looking at, now and then a glance away (more if sad, shy or
  // tired, who also look lower); idly, round about ahead.
  bool look = false; float lookX = 0.f, lookY = 0.f;
  float gazeX = 0.f, gazeY = -0.04f, sacT = 0.f, sacX = 0.f, sacY = 0.f; uint32_t sacN = 0;
  float blinkT = 1.f, blinkNext = -1.f;  // since the last blink began; till the next (irregular: 2-6 s, now and then two together)
  float talkT = 0.f;                    // set by the owner: seconds of speaking left (the mouth moves)
  static float hash01(uint32_t x) { x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16; return float(x & 0xffffffu) / 16777216.f; }
  void gazeTarget(float &tx, float &ty) const {
    const bool down = expr == kExprSad || expr == kExprShy || expr == kExprTired;
    tx = (look ? std::fmin(std::fmax(lookX, -0.55f), 0.55f) : 0.f) + sacX;
    ty = (look ? std::fmin(std::fmax(lookY, -0.4f), 0.35f) : -0.05f) + sacY - (down ? 0.12f : 0.f);
  }
  // paused views (dt 0): the face and the gesture at once
  void snap() {
    const float *t = exprFace(expr);
    for (int k = 0; k < kFaceN; ++k) face[k] = t[k];
    gestKind = gesture; gestAmt = gesture != kGestNone ? 1.f : 0.f;
    sacX = sacY = 0.f; gazeTarget(gazeX, gazeY);
  }
  void eyesUpdate(float dt) {
    if (dt <= 0.f) return;
    sacT -= dt;
    if (sacT <= 0.f) {  // a new point to look at
      const uint32_t h = sacN++ * 0x9E3779B1u + uint32_t(time * 1000.f);
      const float a = hash01(h), b = hash01(h + 1u), c = hash01(h + 2u);
      const bool down = expr == kExprSad || expr == kExprShy || expr == kExprTired;
      if (look && c > (down ? 0.6f : 0.85f)) {  // a glance away, short
        sacX = (a < 0.5f ? -1.f : 1.f) * (0.2f + 0.2f * b); sacY = -0.05f - 0.15f * hash01(h + 3u); sacT = 0.4f + 0.6f * b;
      } else if (look) {  // eye to eye, mouth: small flicks
        sacX = 0.05f * (a - 0.5f); sacY = 0.06f * (b - 0.6f); sacT = 0.7f + 2.f * c;
      } else {  // about
        sacX = 0.5f * (a - 0.5f); sacY = 0.16f * (b - 0.5f); sacT = 0.8f + 2.5f * c;
      }
    }
    float tx, ty; gazeTarget(tx, ty);
    const float k = std::fmin(1.f, dt * 28.f);  // (quick: a flick, not a drift)
    gazeX += (tx - gazeX) * k; gazeY += (ty - gazeY) * k;
    if (blinkNext == -1.f) blinkNext = 0.5f + 4.f * hash01(uint32_t(time * 1000.f) + 7u);  // (out of step with everyone else's)
    blinkT += dt; blinkNext -= dt;
    if (blinkNext <= 0.f) {
      blinkT = 0.f;
      const float r = hash01(sacN * 0x85EBCA6Bu + uint32_t(time * 977.f));
      blinkNext = r < 0.1f ? 0.35f : 2.f + 4.f * r;  // (a double blink now and then)
    }
    talkT = std::fmax(0.f, talkT - dt);
  }

  // speed: horizontal m/s; moveDir: horizontal velocity direction (if moving)
  void update(float dt, float speed, V3 moveDir, bool grounded) {
    time += dt;
    if (work != kWorkNone && workAmt < 0.01f) workKind = work;  // (a new tool only once the old one is put away)
    const float wt = work != kWorkNone && work == workKind && speed < 0.4f ? 1.f : 0.f;
    workAmt += (wt - workAmt) * std::fmin(1.f, dt * 3.f);
    workT = workAmt > 0.01f ? workT + dt : 0.f;
    lanternAmt += ((lantern ? 1.f : 0.f) - lanternAmt) * std::fmin(1.f, dt * 4.f);
    sitAmt += ((sit ? 1.f : 0.f) - sitAmt) * std::fmin(1.f, dt * 2.5f);
    if (carry != kCarryNone && carryAmt < 0.01f) carryKind = carry;  // (a new load only once the old one is put down)
    carryAmt += ((carry != kCarryNone && carry == carryKind ? 1.f : 0.f) - carryAmt) * std::fmin(1.f, dt * 4.f);
    const float *ft = exprFace(expr);
    for (int k = 0; k < kFaceN; ++k) face[k] += (ft[k] - face[k]) * std::fmin(1.f, dt * 6.f);
    eyesUpdate(dt);
    if (gesture != gestKind && gestAmt < 0.05f) { gestKind = gesture; gestT = 0.f; }  // (the next one once the last has let go)
    gestAmt += ((gesture != kGestNone && gesture == gestKind ? 1.f : 0.f) - gestAmt) * std::fmin(1.f, dt * 5.f);
    gestT += dt;
    float target = std::fmin(speed / 5.f, 1.f);
    amount += (target - amount) * std::fmin(1.f, dt * 10.f);
    air += ((grounded ? 0.f : 1.f) - air) * std::fmin(1.f, dt * 8.f);
    vel += (speed - vel) * std::fmin(1.f, dt * 10.f);
    phase += dt * 3.14159265f * gaitCadence(speed);  // (a step each half turn)
    if (speed > 0.3f) {          // turn smoothly towards the direction of travel
      float want = std::atan2(moveDir.x, moveDir.z), d = want - yaw;
      while (d > 3.14159265f) d -= 6.2831853f;
      while (d < -3.14159265f) d += 6.2831853f;
      yaw += d * std::fmin(1.f, dt * 12.f);
    }
  }
};

// Winter clothes over someone's own (snow on the ground): long sleeves instead of a T-shirt or
// tank top, a beanie, a knitted scarf in the accent color. Villagers (npc.hpp setWinter): h picks
// a hoodie or long sleeves, a beanie for 3 in 5 (over another hat too) and a knit color. The
// player (main.cpp, keepStyle): their own choices stay: long sleeves, a beanie only if they wear
// no hat, the scarf in their own accent color.
inline CharacterParams winterClothes(CharacterParams p, uint32_t h, bool keepStyle) {
  static const V3 kKnit[] = {{0.6f, 0.08f, 0.07f}, {0.12f, 0.3f, 0.15f}, {0.15f, 0.2f, 0.45f}, {0.75f, 0.6f, 0.2f}, {0.85f, 0.82f, 0.75f}, {0.45f, 0.15f, 0.35f}};
  if (p.top == kTopTee || p.top == kTopTank) p.top = keepStyle || !((h >> 4) & 1u) ? kTopLong : kTopHoodie;
  if (keepStyle ? p.hat == kHatNone : (p.hat != kHatBeanie && ((h >> 8) % 5u) < 3u)) p.hat = kHatBeanie;
  p.scarf = true;
  if (!keepStyle) p.colors[kPartAccent] = kKnit[(h >> 12) % 6u];
  return p;
}

// MakeHuman items for a random person (wardrobe.hpp), from a hash of their seed of its own (so the rest of
// their look is as before): everyday pieces now and then in each slot, fit for their sex; now and then
// (about one in twenty) something unusual: horns, wings, a tail, a costume, an odd skin. Never the
// player-only items (unusual 2).
inline void randomWear(CharacterParams &c, uint32_t seed) {
  const Wardrobe &W = wardrobe();
  for (int &w : c.wear) w = 0;
  uint32_t h = (seed ^ 0x6a09e667u) * 0x9E3779B1u | 1u;
  auto rnd = [&]() { h ^= h << 13; h ^= h >> 17; h ^= h << 5; return float(h >> 8) * (1.f / 16777216.f); };
  const int sex = c.sex > 0.5f ? 1 : 0;
  auto pickIn = [&](int s, int kind, bool packsOnly = false) {
    std::vector<int> ok;
    for (int i = 0; i < W.count(s); ++i) {
      const WearItem &it = W.slot[s][size_t(i)];
      if (it.unusual == kind && (it.sex < 0 || it.sex == sex) && it.tris < kVillagerMaxTris && (!packsOnly || it.path.rfind("../packs/", 0) == 0)) ok.push_back(i + 1);
    }
    return ok.empty() ? 0 : ok[std::min(size_t(rnd() * float(ok.size())), ok.size() - 1)];
  };
  auto maybe = [&](int s, float p, bool packsOnly = false) { if (rnd() < p) c.wear[s] = pickIn(s, 0, packsOnly); };
  if (c.hat == kHatNone && c.hairStyle != kHairNone) maybe(kWHair, 0.3f);
  maybe(kWBrows, 0.4f);
  maybe(kWLashes, 0.3f);
  if (c.facialHair != kFaceNone) maybe(kWBeard, 0.5f);
  maybe(kWTop, 0.35f);
  maybe(kWBottom, 0.3f);
  maybe(kWOutfit, 0.1f);
  if (c.shoes != kShoeBare) maybe(kWShoes, 0.35f);
  if (c.hat != kHatNone) maybe(kWHat, 0.6f);
  if (c.glasses != kGlassesNone) maybe(kWGlasses, 0.5f);
  maybe(kWGloves, 0.02f);
  maybe(kWNails, sex ? 0.15f : 0.03f);
  maybe(kWExtra, 0.05f);
  maybe(kWSkin, 0.08f, true);
  c.asMade = rnd() < 0.3f;
  for (int s = 0; s < kNumShape; ++s) { c.shape[s] = 0; c.shapeAmt[s] = 0.f; }
  for (int s : {int(kSEars), int(kSNose), int(kSCheeks), int(kSArms), int(kSHands)})  // (a person's own small differences)
    if (rnd() < 0.12f) if (const int v = pickIn(kNumWear + s, 0)) { c.shape[s] = v; c.shapeAmt[s] = 0.3f + 0.6f * rnd(); }
  if (rnd() < 0.025f) {  // a touch of an animal: ears most often (never a whole animal's body: four legs don't walk as two)
    static const int kOddShape[] = {kSEars, kSEars, kSEars, kSEars, kSNose, kSNose, kSHead, kSHead, kSMouth, kSEars};
    const int s = kOddShape[std::min(int(rnd() * 10.f), 9)];
    if (const int v = pickIn(kNumWear + s, 1)) { c.shape[s] = v; c.shapeAmt[s] = 0.6f + 0.4f * rnd(); }
  }
  if (rnd() < 0.05f) {  // something unusual
    static const int kOdd[] = {kWHorns, kWWings, kWTail, kWHat, kWOutfit, kWMask, kWCarry, kWSkin, kWGlasses, kWExtra, kWTop, kWShoes};
    int s = kOdd[std::min(int(rnd() * 12.f), 11)];
    if ((s == kWHat && c.hat == kHatNone) || (s == kWShoes && c.shoes == kShoeBare)) s = kWHorns;  // (the figure's own choices stay as they were)
    if (const int v = pickIn(s, 1)) c.wear[s] = v;
  }
}

// A believable random person: sex and age first, then body, coloring and clothes
// that go with them (natural skin, hair and eye colors; everyday clothing colors).
inline float f01(float x) { return std::fmin(std::fmax(x, 0.f), 1.f); }
inline CharacterParams randomCharacter(uint32_t seed) {
  std::mt19937 rng(seed);
  auto u = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
  auto gauss = [&](float m, float sd) { return std::normal_distribution<float>(m, sd)(rng); };
  auto pick = [&](int n) { return std::min(int(u(0.f, float(n))), n - 1); };
  auto clampf = [](float x, float a, float b) { return std::fmin(std::fmax(x, a), b); };
  auto lerp3 = [](V3 a, V3 b, float t) { return a + (b - a) * t; };
  // weighted choice: weights for options 0..n-1
  auto choose = [&](std::initializer_list<float> wts) {
    float tot = 0.f; for (float x : wts) tot += x;
    float r = u(0.f, tot); int i = 0;
    for (float x : wts) { if ((r -= x) < 0.f) return i; ++i; }
    return i - 1;
  };
  CharacterParams c;
  const bool female = u(0.f, 1.f) < 0.5f;
  c.sex = female ? u(0.8f, 1.f) : u(0.f, 0.2f);
  c.age = 18.f + 62.f * std::pow(u(0.f, 1.f), 1.5f);
  const float old = clampf((c.age - 35.f) / 45.f, 0.f, 1.f);
  // body (sizes relative to the sex's average; the build code already applies the sex differences)
  c.height = clampf(female ? gauss(1.63f, 0.065f) : gauss(1.76f, 0.07f), 1.48f, 2.0f) - 0.03f * old;
  c.build = clampf(gauss(1.f, 0.1f) + 0.05f * old, 0.8f, 1.3f);
  c.belly = u(0.f, 1.f) < 0.25f + 0.4f * old ? u(0.15f, 0.4f + 0.6f * old) : 0.f;
  c.shoulders = clampf(gauss(1.f, 0.06f), 0.85f, 1.2f); c.hips = clampf(gauss(1.f, 0.06f), 0.85f, 1.2f);
  c.headSize = clampf(gauss(1.f, 0.035f), 0.9f, 1.1f);
  c.armLength = clampf(gauss(1.f, 0.03f), 0.92f, 1.08f); c.legLength = clampf(gauss(1.f, 0.035f), 0.92f, 1.08f);
  // face
  c.eyeSize = clampf(gauss(1.f, 0.07f), 0.85f, 1.15f); c.eyeSpacing = clampf(gauss(1.f, 0.04f), 0.9f, 1.1f);
  c.brows = clampf(gauss(female ? 0.85f : 1.1f, 0.15f), 0.5f, 1.5f);
  c.noseSize = clampf(gauss(female ? 0.92f : 1.05f, 0.12f), 0.7f, 1.4f); c.earSize = clampf(gauss(1.f, 0.08f), 0.8f, 1.25f);
  c.mouthWidth = clampf(gauss(1.f, 0.06f), 0.85f, 1.15f); c.smile = clampf(gauss(0.25f, 0.2f), -0.2f, 0.7f);
  c.jaw = clampf(gauss(1.f, 0.06f), 0.88f, 1.15f); c.chin = clampf(gauss(1.f, 0.1f), 0.8f, 1.25f);
  // coloring: skin tone t from light to dark; hair and eyes follow it
  const float t = std::pow(u(0.f, 1.f), 1.2f);
  const V3 skinRamp[6] = {{0.93f, 0.76f, 0.65f}, {0.86f, 0.65f, 0.53f}, {0.75f, 0.53f, 0.40f},
                          {0.60f, 0.41f, 0.29f}, {0.43f, 0.28f, 0.19f}, {0.27f, 0.17f, 0.11f}};
  float sk = t * 5.f; int si = std::min(int(sk), 4);
  V3 skin = lerp3(skinRamp[si], skinRamp[si + 1], sk - si);
  skin = mul(skin, V3{u(0.97f, 1.03f), u(0.97f, 1.03f), u(0.95f, 1.05f)});
  c.colors[kPartSkin] = skin;
  const V3 hairs[8] = {{0.03f, 0.025f, 0.02f}, {0.09f, 0.055f, 0.035f}, {0.2f, 0.12f, 0.065f}, {0.38f, 0.25f, 0.14f},
                       {0.55f, 0.42f, 0.25f}, {0.74f, 0.6f, 0.38f}, {0.45f, 0.16f, 0.06f}, {0.3f, 0.1f, 0.05f}};
  int hi = t > 0.55f ? choose({6.f, 3.f, 0.6f, 0.f, 0.f, 0.f, 0.f, 0.f})
                     : choose({1.5f, 3.f, 3.f, 2.f, 1.2f, 1.f + 1.f * (0.3f - t), 0.4f, 0.4f});
  c.colors[kPartHair] = mul(hairs[hi], V3{u(0.92f, 1.08f), u(0.92f, 1.08f), u(0.92f, 1.08f)});
  const V3 irises[6] = {{0.12f, 0.06f, 0.03f}, {0.28f, 0.15f, 0.06f}, {0.35f, 0.3f, 0.12f}, {0.2f, 0.35f, 0.25f},
                        {0.2f, 0.32f, 0.5f}, {0.4f, 0.45f, 0.52f}};
  int ii = t > 0.5f ? choose({7.f, 2.f, 0.3f, 0.f, 0.f, 0.f}) : choose({2.f, 2.5f, 1.2f, 1.f, 1.6f, 0.8f});
  c.colors[kPartEyes] = irises[ii];
  // hair style, facial hair (men), accessories
  const bool afroOk = t > 0.6f;
  if (female) c.hairStyle = choose({0.02f, 1.5f, 4.f, 1.f, 1.6f, afroOk ? 1.f : 0.05f, 0.05f, 0.15f});
  else c.hairStyle = choose({0.3f + 2.5f * old, 5.f, 0.3f, 0.1f, 0.15f, afroOk ? 0.8f : 0.03f, 0.08f, 2.f});
  c.facialHair = female ? kFaceNone : choose({4.f, 1.f + old, 2.5f, 1.f});
  c.hat = choose({8.f, 1.f, 1.2f});
  c.glasses = choose({6.f - 3.f * old, 1.5f + 3.f * old, 0.8f});
  // clothes: everyday colors
  const V3 tops[12] = {{0.85f, 0.85f, 0.83f}, {0.06f, 0.06f, 0.07f}, {0.45f, 0.45f, 0.46f}, {0.1f, 0.14f, 0.3f},
                       {0.28f, 0.32f, 0.18f}, {0.4f, 0.1f, 0.12f}, {0.7f, 0.55f, 0.2f}, {0.45f, 0.6f, 0.78f},
                       {0.12f, 0.3f, 0.2f}, {0.72f, 0.66f, 0.55f}, {0.62f, 0.22f, 0.18f}, {0.6f, 0.4f, 0.5f}};
  const V3 pants[7] = {{0.12f, 0.17f, 0.3f}, {0.2f, 0.26f, 0.4f}, {0.05f, 0.05f, 0.06f}, {0.5f, 0.44f, 0.3f},
                       {0.28f, 0.28f, 0.3f}, {0.08f, 0.1f, 0.18f}, {0.25f, 0.27f, 0.17f}};
  const V3 shoes[5] = {{0.85f, 0.85f, 0.83f}, {0.05f, 0.05f, 0.05f}, {0.3f, 0.17f, 0.08f}, {0.35f, 0.35f, 0.37f}, {0.5f, 0.35f, 0.2f}};
  auto jitter = [&](V3 v) { return mul(v, V3{u(0.9f, 1.1f), u(0.9f, 1.1f), u(0.9f, 1.1f)}); };
  c.top = female ? choose({3.f, 2.f, 1.5f, 1.5f}) : choose({4.f, 2.f, 0.6f, 1.5f});
  c.bottom = female ? choose({3.f, 1.f, 1.5f}) : choose({5.f, 1.2f, 0.f});
  c.shoes = choose({5.f, 2.f, 0.25f});
  c.colors[kPartShirt] = jitter(tops[pick(12)]);
  c.colors[kPartPants] = jitter(pants[pick(7)]);
  c.colors[kPartShoes] = jitter(shoes[pick(5)]);
  c.colors[kPartAccent] = jitter(choose({3.f, 1.f, 1.f, 1.f}) == 0 ? V3{0.04f, 0.04f, 0.045f} : tops[pick(12)]);
  // finer body and face shape (drawn last, so earlier seeds keep their looks otherwise)
  c.muscle = clampf(gauss(female ? 0.3f : 0.45f, 0.15f) - 0.15f * old, 0.f, 0.9f);
  c.chest = clampf(gauss(1.f, female ? 0.18f : 0.1f), 0.7f, 1.45f);
  c.waist = clampf(gauss(1.f + 0.05f * old, 0.06f), 0.85f, 1.2f);
  c.thighs = clampf(gauss(1.f, 0.07f), 0.85f, 1.2f);
  c.torso = clampf(gauss(1.f, 0.025f), 0.94f, 1.06f);
  c.neck = clampf(gauss(1.f, 0.06f), 0.88f, 1.15f); c.neckLength = clampf(gauss(1.f, 0.07f), 0.85f, 1.15f);
  c.hands = clampf(gauss(1.f, 0.04f), 0.9f, 1.1f); c.feet = clampf(gauss(1.f, 0.04f), 0.9f, 1.1f);
  c.eyeTilt = clampf(gauss(0.f, 0.3f), -0.7f, 0.7f); c.eyeOpen = clampf(gauss(1.f, 0.1f) - 0.08f * old, 0.75f, 1.25f);
  c.browArch = clampf(gauss(female ? 1.25f : 0.85f, 0.25f), 0.2f, 1.8f);
  c.forehead = clampf(gauss(1.f, 0.04f), 0.9f, 1.1f); c.cheeks = clampf(gauss(1.f, 0.2f), 0.5f, 1.5f);
  c.noseBridge = clampf(gauss(t > 0.6f ? -0.25f : 0.05f, 0.35f), -0.9f, 0.9f);
  c.noseWidth = clampf(gauss(1.f + 0.2f * (t - 0.4f), 0.1f), 0.8f, 1.35f);
  c.noseTip = clampf(gauss(female ? 0.15f : -0.05f, 0.3f), -0.8f, 0.8f);
  c.lips = clampf(gauss(1.f + 0.12f * f01(c.sex) + 0.25f * (t - 0.4f), 0.15f), 0.65f, 1.6f);
  // garments added later (drawn last too)
  if (u(0.f, 1.f) < (female ? 0.1f : 0.16f) && c.top != kTopTank) c.top = kTopJacket;
  if (u(0.f, 1.f) < 0.45f && c.bottom == kBottomSkirt) c.bottom = kBottomDress;
  if (u(0.f, 1.f) < 0.04f + 0.12f * old && c.hat == kHatNone) c.hat = kHatStraw;
  // weight and skin detail (drawn last too): most lean to middling, some heavier (more with age);
  // freckles mostly on fair skin (red hair most), rosy cheeks, now and then a beauty mark
  c.weight = clampf(0.85f * std::pow(u(0.f, 1.f), 1.6f) + 0.15f * old * u(0.f, 1.f), 0.f, 1.f);
  c.freckles = u(0.f, 1.f) < (hi == 6 ? 0.6f : t < 0.3f ? 0.22f : 0.03f) ? u(0.3f, 1.f) : 0.f;
  c.blush = clampf(gauss(0.3f, 0.15f), 0.f, 0.8f);
  c.mole = u(0.f, 1.f) < 0.15f ? 1 + pick(3) : kMoleNone;
  // figure detail (drawn last too): how a bust sits goes its own way, not by its size (a little lower with age)
  c.bustLift = clampf(gauss(0.55f - 0.2f * old, 0.2f), 0.05f, 1.f);
  c.bustSpacing = clampf(gauss(0.f, 0.3f), -0.8f, 0.8f); c.bustHeight = clampf(gauss(0.f, 0.25f), -0.7f, 0.7f);
  c.bustShape = clampf(gauss(0.f, 0.3f), -0.8f, 0.8f); c.bustFull = clampf(gauss(0.f, 0.3f), -0.8f, 0.8f);
  c.pecs = clampf(gauss(female ? 0.f : 0.6f * (c.muscle - 0.4f), 0.25f), -0.7f, 0.9f);
  c.vshape = clampf(gauss(female ? -0.05f : 0.1f + 0.5f * (c.muscle - 0.4f), 0.25f), -0.7f, 0.9f);
  c.seat = clampf(gauss(1.f + (female ? 0.04f : 0.f), 0.08f), 0.8f, 1.25f);
  c.upperArms = clampf(gauss(1.f + 0.1f * (c.muscle - 0.35f), 0.06f), 0.85f, 1.2f); c.calves = clampf(gauss(1.f, 0.06f), 0.85f, 1.2f);
  c.knees = clampf(gauss(0.f, 0.15f), -0.5f, 0.5f);
  randomWear(c, seed);
  // the detail by body area (drawn after everything else, so earlier looks stay as they were); eye bags with age
  for (float *f : {&c.headShape, &c.cheekFull, &c.chinHeight, &c.earsOut, &c.eyeHeight, &c.browHeight, &c.nostrils, &c.cupidBow, &c.forearms, &c.fingers, &c.ankles})
    *f = clampf(gauss(0.f, 0.3f), -0.8f, 0.8f);
  c.back = clampf(gauss(female ? -0.1f : 0.5f * (c.muscle - 0.35f), 0.25f), -0.7f, 0.9f);
  c.eyeBags = clampf(gauss(-0.2f + 0.9f * old, 0.25f), -0.6f, 1.f);
  return c;
}

// Children. childLook: who a child of a and b will grow up to be (at 18): sex at random, the
// coloring of one or the other (skin between them), body and face between theirs with a little
// of their own; hair and clothes their own. childAt: that person at an age under 18 (a baby at
// 0): smaller, with a bigger head for the body, shorter legs, rounder and softer, the face
// young (big eyes, small nose and jaw), boys and girls alike till about 10.
inline CharacterParams childLook(const CharacterParams &a, const CharacterParams &b, uint32_t seed, int woman = -1) {
  CharacterParams c = randomCharacter(seed);  // (hair style, clothes, a share of the shape)
  for (int s : {int(kWHorns), int(kWWings), int(kWTail), int(kWSkin)}) {  // (horns, a tail, an odd skin: half the time, from a parent who has them)
    const CharacterParams &p = (seed >> 3) & 1u ? a : b, &q = (seed >> 3) & 1u ? b : a;
    const int v = p.wear[s] ? p.wear[s] : q.wear[s];
    if (v && ((seed >> (9 + s)) & 1u)) c.wear[s] = v;
  }
  for (int s = 0; s < kNumShape; ++s) {  // (their parents' shapes, an animal's ears or face too, half the time each)
    const CharacterParams &p = (seed >> (5 + s)) & 1u ? a : b;
    if (p.shape[s] && ((seed >> (20 + s)) & 1u)) { c.shape[s] = p.shape[s]; c.shapeAmt[s] = p.shapeAmt[s]; }
  }
  std::mt19937 rng(seed ^ 0x6C8E9CF5u);
  auto u = [&](float x, float y) { return std::uniform_real_distribution<float>(x, y)(rng); };
  const bool coin = u(0.f, 1.f) < 0.5f, female = woman < 0 ? coin : woman > 0;
  if ((c.sex > 0.5f) != female) {  // (a style for the sex: from another person of it)
    CharacterParams o = c;
    for (uint32_t k = 1; k < 64 && (o.sex > 0.5f) != female; ++k) o = randomCharacter(seed + k * 0x9E3779B9u);
    c.hairStyle = o.hairStyle; c.top = o.top; c.bottom = o.bottom;
  }
  c.sex = female ? u(0.8f, 1.f) : u(0.f, 0.2f);
  c.age = 18.f; c.facialHair = kFaceNone; c.belly = 0.f; c.glasses = u(0.f, 1.f) < 0.08f ? kGlassesRound : kGlassesNone;
  const float t = u(0.25f, 0.75f);  // (between the parents)
  auto mixf = [&](float x, float y, float own) { return (x + (y - x) * t) * 0.8f + own * 0.2f; };
  c.colors[kPartSkin] = a.colors[kPartSkin] + (b.colors[kPartSkin] - a.colors[kPartSkin]) * t;
  c.colors[kPartHair] = (u(0.f, 1.f) < 0.5f ? a : b).colors[kPartHair];
  c.colors[kPartEyes] = (u(0.f, 1.f) < 0.5f ? a : b).colors[kPartEyes];
  const float hs = female ? 1.63f / 1.76f : 1.f;  // (the parents' heights as for the child's sex)
  auto asSex = [&](const CharacterParams &p) { return p.height * (p.sex > 0.5f ? (female ? 1.f : 1.76f / 1.63f) : hs); };
  c.height = std::fmin(std::fmax(mixf(asSex(a), asSex(b), c.height), 1.5f), 1.98f);
  for (float CharacterParams::*m : {&CharacterParams::build, &CharacterParams::shoulders, &CharacterParams::hips, &CharacterParams::headSize,
                                    &CharacterParams::armLength, &CharacterParams::legLength, &CharacterParams::eyeSize, &CharacterParams::eyeSpacing,
                                    &CharacterParams::noseSize, &CharacterParams::earSize, &CharacterParams::mouthWidth, &CharacterParams::jaw,
                                    &CharacterParams::chin, &CharacterParams::eyeTilt, &CharacterParams::forehead, &CharacterParams::cheeks,
                                    &CharacterParams::noseBridge, &CharacterParams::noseWidth, &CharacterParams::noseTip, &CharacterParams::lips})
    c.*m = mixf(a.*m, b.*m, c.*m);
  c.build = std::fmin(c.build, 1.15f);
  return c;
}
inline CharacterParams childAt(const CharacterParams &grown, float age) {
  CharacterParams c = grown;
  age = std::fmin(std::fmax(age, 0.f), 18.f);
  c.age = age;
  if (age >= 18.f) return c;
  c.weight *= 0.5f; c.mole = kMoleNone;  // (puppy fat is in the shape already)
  // height as a share of the grown one (girls finish a little sooner)
  static const float kGrow[10] = {0.29f, 0.43f, 0.49f, 0.58f, 0.66f, 0.73f, 0.80f, 0.87f, 0.95f, 1.f};  // ages 0, 1, 2, 4, 6, 8, 10, 12, 14, 18
  static const float kAt[10] = {0.f, 1.f, 2.f, 4.f, 6.f, 8.f, 10.f, 12.f, 14.f, 18.f};
  const float ag = age * (grown.sex > 0.5f ? 1.1f : 1.f);
  int k = 0; while (k < 8 && kAt[k + 1] < ag) ++k;
  const float gr = kGrow[k] + (kGrow[k + 1] - kGrow[k]) * std::fmin((ag - kAt[k]) / (kAt[k + 1] - kAt[k]), 1.f);
  c.height = grown.height * gr;
  const float young = 1.f - std::fmin(std::fmax((age - 2.f) / 14.f, 0.f), 1.f);   // 1 a toddler .. 0 at 16
  const float puberty = std::fmin(std::fmax((age - 10.f) / 6.f, 0.f), 1.f);       // 0 till 10 .. 1 at 16
  // the head nears its grown size early: hr = 0.1 headSize s; a 1-year-old's is 3/4 of a grown one's
  static const float kHead[10] = {0.62f, 0.75f, 0.8f, 0.85f, 0.88f, 0.91f, 0.93f, 0.95f, 0.97f, 1.f};  // the head's size as a share of the grown one
  const float hd = kHead[k] + (kHead[k + 1] - kHead[k]) * std::fmin((ag - kAt[k]) / (kAt[k + 1] - kAt[k]), 1.f);
  c.headSize = grown.headSize * hd / gr;
  c.legLength = grown.legLength * (0.7f + 0.3f * (1.f - young * young) * 0.7f + 0.09f * (1.f - young));
  c.armLength = grown.armLength * (0.8f + 0.2f * (1.f - young));
  c.torso = grown.torso * (1.04f + 0.04f * young);
  c.neckLength = grown.neckLength * (0.85f + 0.15f * puberty);
  c.neck = grown.neck * (0.9f + 0.1f * puberty);
  c.sex = 0.5f + (grown.sex - 0.5f) * (0.35f + 0.65f * puberty);
  c.chest = 0.6f + (grown.chest - 0.6f) * puberty;
  c.muscle = grown.muscle * (0.3f + 0.7f * puberty);
  c.shoulders = grown.shoulders * (0.82f + 0.1f * (1.f - young) + 0.08f * puberty);
  c.hips = grown.hips * (0.92f + 0.08f * puberty);
  c.build = grown.build * (0.97f + 0.08f * young);
  c.belly = 0.25f * young;
  c.waist = grown.waist * (1.f + 0.1f * young);
  c.thighs = grown.thighs * (0.95f + 0.05f * young);
  c.bustLift = 0.5f + (grown.bustLift - 0.5f) * puberty;  // (the figure's detail comes with growing up)
  c.bustSpacing = grown.bustSpacing * puberty; c.bustHeight = grown.bustHeight * puberty; c.bustShape = grown.bustShape * puberty;
  c.bustFull = grown.bustFull * puberty; c.pecs = grown.pecs * puberty; c.vshape = grown.vshape * puberty;
  c.seat = 1.f + (grown.seat - 1.f) * puberty; c.upperArms = 1.f + (grown.upperArms - 1.f) * (0.5f + 0.5f * puberty);
  c.calves = 1.f + (grown.calves - 1.f) * (0.5f + 0.5f * puberty); c.knees = grown.knees * (0.5f + 0.5f * puberty);
  c.hands = grown.hands * (1.05f + 0.1f * young); c.feet = grown.feet * (1.05f + 0.1f * young);
  const float kid = 1.f - puberty;  // the young face
  c.eyeSize = grown.eyeSize * (1.f + 0.25f * kid);
  c.eyeOpen = std::fmax(grown.eyeOpen, 1.f) * (1.f + 0.15f * kid);
  c.smile = grown.smile + 0.2f * kid;
  c.lips = grown.lips * (1.f - 0.2f * kid);
  c.noseSize = grown.noseSize * (1.f - 0.35f * kid);
  c.noseBridge = grown.noseBridge * (1.f - kid) - 0.4f * kid;
  c.noseTip = grown.noseTip + 0.35f * kid;
  c.jaw = grown.jaw * (1.f - 0.12f * kid);
  c.chin = grown.chin * (1.f - 0.15f * kid);
  c.cheeks = grown.cheeks * (1.f - 0.3f * kid);
  c.brows = grown.brows * (1.f - 0.4f * kid);
  c.forehead = grown.forehead * (1.f + 0.08f * kid);
  c.earSize = grown.earSize * (1.f - 0.18f * kid);
  c.facialHair = kFaceNone;
  if (age < 6.f) { c.hat = kHatNone; c.scarf = false; }
  if (age < 3.f && c.hairStyle != kHairShort) c.hairStyle = kHairShort;
  return c;
}

// Body types (the customizer's quick picks): build, weight, muscle, shoulders, chest, waist, belly, hips, thighs, neck
enum { kBodySlim, kBodyAverage, kBodyFit, kBodyCurvy, kBodyHeavy, kBodyStocky, kNumBodyTypes };
static const float kBodyType[kNumBodyTypes][10] = {
    {0.84f, 0.f, 0.25f, 0.94f, 0.85f, 0.92f, 0.f, 0.94f, 0.9f, 0.92f},       // slim
    {1.f, 0.2f, 0.35f, 1.f, 1.f, 1.f, 0.1f, 1.f, 1.f, 1.f},                   // average
    {1.04f, 0.05f, 0.9f, 1.12f, 1.12f, 0.92f, 0.f, 0.98f, 1.06f, 1.1f},      // fit
    {1.f, 0.4f, 0.3f, 0.96f, 1.3f, 0.9f, 0.1f, 1.24f, 1.22f, 1.f},           // curvy
    {1.16f, 0.9f, 0.3f, 1.06f, 1.15f, 1.18f, 0.3f, 1.12f, 1.12f, 1.12f},     // heavy
    {1.2f, 0.45f, 0.65f, 1.18f, 1.1f, 1.1f, 0.3f, 1.02f, 1.1f, 1.22f}};      // stocky
inline float CharacterParams::*const *bodyTypeFields() {
  static float CharacterParams::*const k[10] = {&CharacterParams::build, &CharacterParams::weight, &CharacterParams::muscle, &CharacterParams::shoulders,
                                                &CharacterParams::chest, &CharacterParams::waist, &CharacterParams::belly, &CharacterParams::hips,
                                                &CharacterParams::thighs, &CharacterParams::neck};
  return k;
}
inline void applyBodyType(CharacterParams &c, int t) {
  if (t < 0 || t >= kNumBodyTypes) return;
  for (int k = 0; k < 10; ++k) c.*(bodyTypeFields()[k]) = kBodyType[t][k];
}
inline int bodyTypeOf(const CharacterParams &c) {  // the type these match (-1: their own)
  for (int t = 0; t < kNumBodyTypes; ++t) {
    bool same = true;
    for (int k = 0; k < 10 && same; ++k) same = std::fabs(c.*(bodyTypeFields()[k]) - kBodyType[t][k]) < 0.005f;
    if (same) return t;
  }
  return -1;
}

// The posed character in character space: x right, y up, z forward, feet at the origin.
// (CharRig, the pose's joints for a MakeHuman body: human.hpp)
struct CharPose {
  CharRig rig;
  CharPrim prims[kMaxCharPrims]; int count = 0; V3 head{}; float headR = 0.f, browX = 0.f, browW = 0.f, browArc = 0.f;
  V3 lantern{}; bool lanternLit = false;  // the carried lantern's flame (character space), if it's in hand
  V3 hand[2]{};                           // the palms, left and right (character space: things held, a ball caught)
  float browLift = 0.f, browKnit = 0.f, headPitch = 0.f;  // the expression: brows up, inner ends down (head units); the head tipped forward (radians)
  // painted detail (characterColor): the eyes and their lids (head units), the torso's bow and levels, garment styles
  float eyeX = 0.f, eyeY = 0.f, eyeR = 0.f, lidUp = 0.f, lidLo = 0.f, eyeTilt = 0.f, gazeX = 0.f, gazeY = 0.f;  // (gaze: head-local direction, x and y over z)
  float bow = 0.f, bowY = 0.f, bowZ = 0.f, waistY = 0.f, waistW = 0.f, shoulderY = 0.f, chestY = 0.f; int style = 0;
};

// Pose the skeleton and emit the primitives. Order matters for carving: a
// carve only cuts what was added before it.
// The simple figures' own ranges (the customizer's sliders go further for MakeHuman people: these are what the
// figures' shapes were made for, so a wider value is held to them)
inline CharacterParams figureRange(CharacterParams c) {
  static const struct { float CharacterParams::*p; float lo, hi; } kR[] = {
      {&CharacterParams::torso, 0.9f, 1.12f}, {&CharacterParams::armLength, 0.85f, 1.15f}, {&CharacterParams::legLength, 0.85f, 1.15f},
      {&CharacterParams::neck, 0.8f, 1.3f}, {&CharacterParams::neckLength, 0.75f, 1.3f}, {&CharacterParams::headSize, 0.8f, 1.25f},
      {&CharacterParams::hands, 0.85f, 1.2f}, {&CharacterParams::feet, 0.85f, 1.2f}, {&CharacterParams::shoulders, 0.8f, 1.25f},
      {&CharacterParams::vshape, -1.f, 1.f}, {&CharacterParams::bustSpacing, -1.f, 1.f}, {&CharacterParams::bustHeight, -1.f, 1.f},
      {&CharacterParams::bustShape, -1.f, 1.f}, {&CharacterParams::bustFull, -1.f, 1.f}, {&CharacterParams::pecs, -1.f, 1.f},
      {&CharacterParams::waist, 0.8f, 1.25f}, {&CharacterParams::belly, 0.f, 1.f}, {&CharacterParams::hips, 0.8f, 1.3f},
      {&CharacterParams::seat, 0.7f, 1.35f}, {&CharacterParams::thighs, 0.8f, 1.3f}, {&CharacterParams::upperArms, 0.8f, 1.3f},
      {&CharacterParams::calves, 0.8f, 1.3f}, {&CharacterParams::knees, -1.f, 1.f}, {&CharacterParams::eyeSize, 0.7f, 1.4f},
      {&CharacterParams::eyeSpacing, 0.8f, 1.2f}, {&CharacterParams::eyeTilt, -1.f, 1.f}, {&CharacterParams::eyeOpen, 0.6f, 1.4f},
      {&CharacterParams::browArch, 0.f, 2.f}, {&CharacterParams::forehead, 0.88f, 1.15f}, {&CharacterParams::cheeks, 0.4f, 1.6f},
      {&CharacterParams::noseSize, 0.5f, 1.8f}, {&CharacterParams::noseBridge, -1.f, 1.f}, {&CharacterParams::noseWidth, 0.7f, 1.5f},
      {&CharacterParams::noseTip, -1.f, 1.f}, {&CharacterParams::earSize, 0.5f, 1.8f}, {&CharacterParams::mouthWidth, 0.7f, 1.35f},
      {&CharacterParams::lips, 0.6f, 1.7f}, {&CharacterParams::smile, -1.f, 1.f}, {&CharacterParams::jaw, 0.8f, 1.3f},
      {&CharacterParams::chin, 0.6f, 1.5f}};
  for (const auto &r : kR) c.*r.p = std::fmin(std::fmax(c.*r.p, r.lo), r.hi);
  return c;
}

inline void buildCharacter(const CharacterParams &cpIn, const CharacterAnim &an, CharPose &out) {
  const CharacterParams cp0 = figureRange(cpIn);
  // weight (0 as given): wider and deeper, a belly, fuller thighs, chest, waist, neck, jaw and cheeks
  const float fat = std::fmin(std::fmax(cp0.weight, 0.f), 1.f);
  CharacterParams cpw = cp0;
  if (fat > 0.f) {
    cpw.build *= 1.f + 0.14f * fat; cpw.belly = std::fmin(cpw.belly + 0.3f * fat, 1.f); cpw.thighs *= 1.f + 0.18f * fat;
    cpw.hips *= 1.f + 0.06f * fat; cpw.neck *= 1.f + 0.22f * fat; cpw.chest *= 1.f + 0.1f * fat; cpw.waist *= 1.f + 0.12f * fat;
    cpw.jaw *= 1.f + 0.1f * fat; cpw.cheeks += 0.3f * fat;
  }
  const CharacterParams &cp = cpw;
  const float s = cp.height / 1.75f, w = cp.build, L = cp.legLength, A = cp.armLength;
  const float f = std::fmin(std::fmax(cp.sex, 0.f), 1.f);                  // 0 male .. 1 female
  const float old = std::fmin(std::fmax((cp.age - 35.f) / 45.f, 0.f), 1.f);  // 0 up to 35 .. 1 at 80
  const float mus = cp.muscle - 0.35f;                                     // muscle relative to the default
  const float tl = cp.torso;                                               // torso length
  auto mixf = [](float a, float b, float t) { return a + (b - a) * t; };
  int n = 0;
  auto add = [&](int type, int part, V3 a, float ra, V3 b, float rb, float k) -> CharPrim * {
    if (n >= kMaxCharPrims) return nullptr;
    CharPrim &c = out.prims[n++];
    c.type = type; c.part = part; c.k = k; c.split = 1e9f;
    c.a = a; c.ra = ra; c.b = b; c.rb = rb;  // cap/torus/cylinder: b is a unit normal or axis
    c.cn = {0, 0, 0}; c.co = 0.f;
    return &c;
  };
  auto cone = [&](int part, V3 a, float ra, V3 b, float rb, float k) { return add(kPrimRoundCone, part, a, ra, b, rb, k); };
  // a cone that changes from part p0 to p1 at fraction t along its axis
  auto cone2 = [&](int p0, int p1, float t, V3 a, float ra, V3 b, float rb, float k) {
    CharPrim *c = cone(p0 | (p1 << kPartSplit), a, ra, b, rb, k);
    if (c) c->split = t;
    return c;
  };
  auto ball = [&](int part, V3 c, float r, float k) { return add(kPrimSphere, part, c, r, c, 0.f, k); };
  auto cap = [&](int part, V3 c, float r, V3 nrm, float off, float k) { return add(kPrimCap, part, c, r, norm(nrm), off, k); };
  auto ell = [&](int part, V3 c, V3 r, float k) { return add(kPrimEllipsoid, part, c, std::fmax(r.x, std::fmax(r.y, r.z)), r, 0.f, k); };
  // keep only the side of a plane through point `at` facing `nrm`
  auto clip = [&](CharPrim *c, V3 nrm, V3 at) { if (c) { c->cn = norm(nrm); c->co = dot(at - c->a, c->cn); } };

  // ---- animation
  const float amt = an.amount * (1.f - an.air);
  // the gait: the legs swing as far as a step at this speed needs (a run's feet spread less: it flies between),
  // the knee bending as each leg swings through
  const float gv = an.vel > 0.01f ? an.vel : an.amount * 5.f, run = gaitRun(gv);
  const float stepLen = gv / gaitCadence(gv), legLen = (0.43f + 0.41f) * L * s;
  const float swAmp = std::asin(std::fmin(stepLen * (1.f - 0.4f * run) / (2.f * legLen), 0.8f)) * (1.f - an.air);
  const float kneeAmp = std::fmin(gv / 1.2f, 1.f) * (0.95f + 0.65f * run) * (1.f - an.air);
  const float sw = std::sin(an.phase) * swAmp;                     // leg swing
  const float breathe = 0.004f * std::sin(an.time * 2.2f);
  const float bob = 0.035f * amt * std::fabs(std::cos(an.phase)) * s;  // (in the air)
  const float tuck = 0.9f * an.air;                                // knees up in the air
  const float blink = an.blinkT < 0.16f ? std::sin(an.blinkT / 0.16f * 3.14159265f) : 0.f;  // 0.16 s long
  const float *fc = an.face;                                       // the expression (kFace)
  float mo = std::fmax(fc[kFaceOpen], 0.f);                  // mouth open: the jaw drops
  if (an.talkT > 0.f) {  // speaking: the jaw moves with the syllables (a few a second, uneven), easing in and out
    const float t = an.time, sy = 0.5f + 0.5f * std::sin(t * 13.f + 2.f * std::sin(t * 5.3f));
    mo = std::fmax(mo, 0.2f * sy * std::fmin(an.talkT * 4.f, 1.f) * (0.6f + 0.4f * std::sin(t * 2.1f)));
  }

  // ---- legs: thigh, knee, shin with a calf, foot. Proportions of an adult (1.75 m: hip joint at 0.91 m).
  const float thigh = 0.43f * L * s, shin = 0.41f * L * s, ankleH = 0.085f * s;
  // sitting (an.sitAmt): the hips just above the seat (the buttocks on it), the thighs forward
  // and the shins down to the floor (forward too, if the seat is low for them)
  const float st = an.sitAmt * an.sitAmt * (3.f - 2.f * an.sitAmt);
  const float hipSit = an.seatH + 0.09f * s, drop = hipSit - ankleH + 0.02f * s;  // (hip to ankle, down)
  float swSit = 1.5707963f, saSit = 0.f;  // thigh pitch from straight down; shin pitch (forward +)
  if (drop >= shin) swSit = std::acos(std::fmin((drop - shin) / thigh, 0.95f));
  else saSit = std::acos(std::fmax(drop / shin, 0.f));
  // each leg's swing and knee; on the ground the hips as low as the longer leg reaches (a foot planted)
  float legSwing[2], legKnee[2], legReach = 0.f;
  for (int k = 0; k < 2; ++k) {
    const float ph = an.phase + (k ? 0.f : 3.14159265f);  // (the legs half a turn apart; [1]: side +1)
    legSwing[k] = (k ? 1.f : -1.f) * sw + 0.35f * an.air;  // hip pitch (forward +)
    legKnee[k] = 0.1f + tuck + kneeAmp * std::fmax(0.f, std::sin(ph + 1.3f)) + 0.12f * run * amt * std::fmax(0.f, -std::sin(ph + 1.3f));
    legReach = std::fmax(legReach, thigh * std::cos(legSwing[k]) + shin * std::cos(legSwing[k] - legKnee[k]));
  }
  const float legReach0 = thigh + shin * std::cos(0.1f);  // (standing: as before, its knees' slight bend and all)
  const float hipStand = mixf(thigh + shin + ankleH - 0.02f * s + (legReach - legReach0), thigh + shin + ankleH - 0.02f * s + bob, an.air);
  const float hipY = mixf(hipStand, hipSit, st);
  const float hp = cp.hips * (1.f + 0.1f * f);
  const bool skirted = cp.bottom == kBottomSkirt || cp.bottom == kBottomDress;
  const int thighPart = cp.bottom == kBottomPants ? kPartPants : skirted ? kPartSkin : kPartPants | (kPartSkin << kPartSplit);
  const int shinPart = cp.bottom == kBottomPants ? kPartPants : kPartSkin;
  const float legR = mixf(1.f, 0.95f, f) * std::sqrt(w) * (1.f + 0.16f * mus) * (1.f + 0.1f * fat);
  const float thR = cp.thighs, fl = cp.feet;  // thigh thickness, foot length
  float kneeY = 0.f;
  V3 lap[2] = {};  // sitting: where each hand rests, on the thigh
  for (int side = -1; side <= 1; side += 2) {
    float swing = legSwing[side > 0], knee = legKnee[side > 0];
    swing = mixf(swing, swSit + 0.04f * side, st); knee = mixf(knee, swSit + 0.04f * side - saSit, st);  // (a little apart)
    V3 hip{side * (0.088f + 0.012f * f) * w * hp * s, hipY, 0};
    // walking, the feet land near one line under the body, not straight under each hip: the legs lean in
    // (3 cm at the ankle at full stride, so the shoes still pass; none sitting or in the air)
    const float legIn = 0.03f * s * amt * (1.f - st);
    V3 kn = hip + V3{0, -std::cos(swing), std::sin(swing)} * thigh;
    kn.x -= side * legIn * thigh / (thigh + shin);
    lap[side > 0] = hip + (kn - hip) * 0.62f + V3{side * 0.025f * s, 0.085f * legR * thR * s, 0.f};
    kneeY = kn.y;
    float sa = swing - knee;
    V3 shinDir{0, -std::cos(sa), std::sin(sa)}, back{0, -std::sin(sa), -std::cos(sa)};
    V3 ank = kn + shinDir * shin;
    ank.x -= side * legIn * shin / (thigh + shin);
    out.rig.hip[side > 0] = hip; out.rig.knee[side > 0] = kn; out.rig.ankle[side > 0] = ank;
    V3 fwd{0, -std::sin(sa) * 0.3f, std::cos(sa)};                  // foot points forward, follows the shin a little
    V3 heel = ank + V3{0, -0.035f * s, -0.04f * s * fl}, toe = ank + V3{0, -0.058f * s, 0} + fwd * ((0.17f - 0.015f * f) * fl * s);
    out.rig.toe[side > 0] = toe;
    float tr0 = 0.082f * legR * thR * s, tr1 = 0.05f * legR * (0.5f + 0.5f * thR) * s;
    if (thighPart >> kPartSplit) {  // shorts: the leg ends in a turned-up hem
      cone2(kPartPants, kPartSkin, 0.4f, hip, tr0, kn, tr1, 0.04f);
      const V3 u = norm(kn - hip), e = hip + (kn - hip) * 0.4f;
      const float r = tr0 + (tr1 - tr0) * 0.4f + 0.006f * s;
      clip(cone(kPartPants, e - u * (0.03f * s), r, e, r, 0.004f), u * -1.f, e);
    } else if (skirted) cone2(kPartPants, kPartSkin, 0.6f, hip, tr0, kn, tr1, 0.04f);  // (skirt-colored where it bulges out at the hips)
    else cone(thighPart, hip, tr0, kn, tr1, 0.04f);
    ball(shinPart, kn + V3{0, 0, 0.018f * s}, 0.042f * legR * s, 0.025f);                                   // knee
    cone(shinPart, kn, 0.046f * legR * s, ank, 0.03f * s, 0.025f);                                       // shin
    cone(shinPart, kn + shinDir * (0.07f * s) + back * (0.02f * s), 0.05f * legR * s,
         kn + shinDir * (0.26f * s) + back * (0.008f * s), 0.034f * legR * s, 0.03f);                     // calf
    if (cp.bottom == kBottomPants) {  // trousers: a straight leg standing off the shin, a flat hem over the shoe
      const V3 end = ank - shinDir * (0.025f * s);
      clip(cone(kPartPants, kn + shinDir * (0.04f * s), 0.05f * legR * s, end, 0.046f * legR * s, 0.02f), shinDir * -1.f, end);
    }
    if (cp.shoes == kShoeBare) {
      cone(kPartSkin, heel + V3{0, 0.012f * s, 0}, 0.034f * s, toe + V3{0, 0.006f * s, 0}, 0.028f * s, 0.02f);
    } else {
      if (cp.shoes == kShoeBoot) cone(kPartShoes, ank, 0.048f * s, ank - shinDir * (0.16f * s), 0.05f * s, 0.01f);
      cone(kPartShoes, heel + V3{0, 0.014f * s, 0}, 0.044f * s, toe + V3{0, 0.01f * s, 0}, 0.038f * s, 0.02f);
      cone(kPartSole, heel - V3{0, 0.012f * s, 0}, 0.044f * s, toe - V3{0, 0.004f * s, -0.008f * s}, 0.04f * s, 0.004f);
    }
  }

  // ---- torso: pelvis, belly, ribcage (ellipsoids); shoulders, chest, buttocks
  const float pelvisY = hipY + 0.045f * s, waistY = hipY + 0.19f * tl * s, chestY = hipY + 0.37f * tl * s + breathe;
  const float shoulderY = hipY + (0.525f * tl - 0.008f * old) * s;
  const float wa = cp.waist, ch = cp.chest;
  const float shX = (0.195f - 0.025f * f) * w * cp.shoulders * s;
  const float chestW = (0.155f - 0.018f * f) * w * cp.shoulders * s;
  const int torsoStart = n;  // (bowing tips everything from here on forward about the hips)
  ell(kPartPants, V3{0, pelvisY, -0.008f * s}, V3{0.152f * w * hp, 0.105f, 0.1f * std::sqrt(w)} * s, 0.05f);
  ell(kPartShirt, V3{0, waistY, 0.f}, V3{(0.128f - 0.014f * f) * w * wa * (1.f + 0.25f * cp.belly), 0.12f * tl, (0.092f * std::sqrt(w) * wa + 0.03f * cp.belly)} * s, 0.06f);
  ell(kPartShirt, V3{0, chestY, -0.005f * s}, V3{chestW / s, 0.155f * tl, (0.1f - 0.008f * f) * std::sqrt(w) * (0.92f + 0.08f * ch + 0.06f * mus)} * s, 0.06f);
  for (int side = -1; side <= 1; side += 2) {
    ball(kPartPants, V3{side * 0.062f * w * hp * s, hipY - 0.015f * s, -0.062f * s}, (0.072f + 0.012f * f) * std::sqrt(w * hp) * (0.5f + 0.5f * thR) * s, 0.04f);  // buttocks
    if (f > 0.35f) {  // breasts (under the shirt)
      float br = (0.042f + 0.016f * w) * std::sqrt((f - 0.35f) / 0.65f) * ch * s;
      const float drop = (0.02f * cp.bustHeight - 0.05f * (0.5f - cp.bustLift) * ch) * s;  // (set high or low; a softer one sits lower)
      ball(kPartShirt, V3{side * 0.068f * w * (1.f + 0.15f * cp.bustSpacing) * s, chestY - 0.045f * s + drop, 0.075f * std::sqrt(w) * s - 0.2f * br}, br, 0.045f);
    } else {          // pectorals
      float pm = std::sqrt(ch) * (1.f + 0.6f * mus);
      ell(kPartShirt, V3{side * 0.07f * w * s, chestY + 0.01f * s, 0.06f * std::sqrt(w) * s}, V3{0.07f, 0.055f, 0.03f * pm} * (w * s * std::sqrt(pm)), 0.03f);
    }
  }
  if (cp.belly > 0.01f)
    ell(kPartShirt, V3{0, waistY - 0.035f * s, 0.03f * s + 0.045f * cp.belly * s},
        V3{(0.085f + 0.05f * cp.belly) * w, 0.075f + 0.045f * cp.belly, (0.065f + 0.055f * cp.belly) * std::sqrt(w)} * s, 0.1f);  // (wide and soft, not a ball)
  if (cp.bump > 0.01f)  // with child: round, high and forward (not a soft belly)
    ell(kPartShirt, V3{0, waistY + 0.01f * s, (0.035f + 0.09f * cp.bump) * s},
        V3{(0.07f + 0.04f * cp.bump) * w, 0.07f + 0.05f * cp.bump, (0.05f + 0.085f * cp.bump)} * s, 0.06f);
  if (!skirted && (fat > 0.25f || cp.belly > 0.4f))  // fuller figures: the shirt hangs over the top of the hips (no trousers showing through)
    ell(kPartShirt, V3{0, pelvisY + 0.035f * s, -0.004f * s}, V3{0.152f * w * hp + 0.012f, 0.07f, 0.1f * std::sqrt(w) + 0.014f} * s, 0.04f);
  int skirtAt = -1;
  if (skirted) {  // (sitting: over the lap, toward the knees; a dress reaches down the calves)
    skirtAt = n;
    const bool dress = cp.bottom == kBottomDress;
    const float hemY = dress ? kneeY - 0.17f * s : kneeY + 0.06f * s, flare = dress ? 0.24f : 0.19f;
    const V3 top{0, waistY - 0.05f * s, 0}, hem = V3{0, hemY, 0.01f * s} + (V3{0, hipY - 0.01f * s, (dress ? 0.42f : 0.3f) * L * s} - V3{0, hemY, 0.01f * s}) * st;
    const V3 up = st > 0.f ? norm(top - hem) : V3{0, 1, 0};
    clip(cone2(kPartShirt, kPartPants, 0.f, top, 0.13f * w * hp * s, hem, flare * w * hp * s, 0.03f), up, hem + up * (0.01f * s));  // flat hem; (its rounded top shows the shirt: clean waistline)
  }
  // shoulders: deltoids at the joints and the trapezius slope up to the neck
  const int shoulderPart = cp.top == kTopTank ? kPartSkin : kPartShirt;
  for (int side = -1; side <= 1; side += 2) {
    ball(shoulderPart, V3{side * shX * 0.97f, shoulderY - 0.032f * s, -0.005f * s}, (0.044f - 0.007f * f) * std::sqrt(w) * (1.f + 0.3f * mus) * s, 0.05f);  // (smaller and lower: it read as a shoulder pad)
    cone(kPartShirt, V3{side * 0.045f * s, shoulderY + 0.045f * s, -0.02f * s}, 0.042f * (1.f + 0.25f * mus) * s,
         V3{side * shX * 0.82f, shoulderY + 0.005f * s, -0.01f * s}, 0.04f * std::sqrt(w) * (1.f + 0.25f * mus) * s, 0.05f);
  }
  // collar, or a hood lying on the back
  if (cp.top == kTopHoodie) {
    ball(kPartShirt, V3{0, shoulderY + 0.03f * s, -0.085f * s}, 0.085f * s, 0.05f);
    for (int side = -1; side <= 1; side += 2)  // drawstrings
      cone(kPartAccent, V3{side * 0.03f * s, shoulderY + 0.01f * s, 0.075f * w * s}, 0.005f * s,
           V3{side * 0.033f * s, shoulderY - 0.13f * s, 0.1f * w * s}, 0.005f * s, 0.004f);
  }  // (otherwise the neckline is simply where the skin of the neck meets the shirt)

  // garment shapes over the body, placed on the surface built so far (marched): the top's hem
  // standing off the trousers, a jacket's skirts and lapels, a shirt collar, a hoodie's pocket
  auto surf = [&](V3 from, V3 dir) {  // from outside, along dir: distance to the surface
    float t = 0.f; int part;
    for (int i = 0; i < 48; ++i) {
      float d = characterAnalytic(out.prims, n, from + dir * t, part);
      if (d < 0.0015f) break;  // (placing clothes: 1.5 mm will do, and this runs for every villager every frame)
      t += d;
    }
    return t;
  };
  const bool jacket = cp.top == kTopJacket;
  auto frontZ = [&](float x, float y) { return 0.3f * s - surf(V3{x, y, 0.3f * s}, V3{0, 0, -1}); };
  if (cp.top != kTopTank && cp.bottom != kBottomDress) {
    // the top's hem: down the front to where the trousers (or skirt) begin, then a lip round the body there
    float hemY = hipY - 0.03f * s;  // (a jacket comes down over the hips)
    if (!jacket) {  // (binary search: this runs for every villager every frame)
      float lo = hipY - 0.05f * s, hi = waistY;
      for (int i = 0; i < 5; ++i) {
        const float y = 0.5f * (lo + hi); int part;
        characterAnalytic(out.prims, n, V3{0, y, frontZ(0, y)}, part);
        (part == kPartShirt ? hi : lo) = y;
      }
      hemY = hi;
    }
    const float zf = frontZ(0, hemY + 0.02f * s), zb = -0.3f * s + surf(V3{0, hemY + 0.02f * s, -0.3f * s}, V3{0, 0, 1});
    const float zc = 0.5f * (zf + zb), xr = 0.35f * s - surf(V3{0.35f * s, hemY + 0.02f * s, zc}, V3{-1, 0, 0});
    const float lip = (jacket ? 0.011f : 0.006f) * s, hy = jacket ? 0.09f * s : 0.02f * s;
    clip(ell(kPartShirt, V3{0, hemY + hy - 0.004f * s, zc}, V3{xr + lip, hy, 0.5f * (zf - zb) + lip}, jacket ? 0.02f : 0.006f), V3{0, 1, 0}, V3{0, hemY, 0});
  }
  const float nr = (0.057f - 0.009f * f) * std::sqrt(w) * cp.neck * (1.f + 0.15f * mus) * s;  // (the neck's radius at its base)
  if (cp.top == kTopLong || jacket) {  // a collar round the neck; points (a shirt) or lapels down to a V (a jacket)
    add(kPrimTorus, kPartShirt, V3{0, shoulderY + 0.03f * s, -0.008f * s}, nr + 0.004f * s, norm(V3{0, 1.f, 0.35f}), 0.01f * s, 0.006f);
    for (int side = -1; side <= 1; side += 2) {
      if (jacket) {
        const float y0 = shoulderY + 0.0f * s, y1 = chestY - 0.07f * s, x0 = side * (nr + 0.012f * s), x1 = side * 0.031f * s;
        cone(kPartShirt, V3{x0, y0, frontZ(x0, y0) + 0.002f * s}, 0.011f * s, V3{x1, y1, frontZ(x1, y1) + 0.002f * s}, 0.007f * s, 0.006f);
      } else {
        const float y0 = shoulderY + 0.01f * s, y1 = shoulderY - 0.04f * s, x0 = side * 0.03f * s, x1 = side * 0.05f * s;
        cone(kPartShirt, V3{x0, y0, frontZ(x0, y0) + 0.002f * s}, 0.01f * s, V3{x1, y1, frontZ(x1, y1) + 0.002f * s}, 0.005f * s, 0.005f);
      }
    }
  }
  if (cp.top == kTopHoodie) {  // the pouch pocket stands out a little
    const float y = waistY - 0.02f * s;
    ell(kPartShirt, V3{0, y, frontZ(0, y) - 0.012f * s}, V3{0.6f * 0.128f * w * cp.waist * s, 0.05f * s, 0.02f * s}, 0.012f);
  }

  // ---- work: a tool held in both hands (fishing rod, hoe, axe, broom); the arms reach for its grips
  const float wb = an.workKind != kWorkNone ? an.workAmt : 0.f;
  V3 grip[2] = {};  // hand targets: [0] left (side -1), [1] right
  struct ToolPiece { int part; V3 a; float ra; V3 b; float rb; int type; };  // (type: a round cone; kPrimCyl / kPrimTorus: a center, radius, axis, half-height / tube)
  ToolPiece tool[4]; int nTool = 0;
  if (wb > 0.f) {
    const float T = an.workT;
    auto P = [&](float x, float y, float z) { return V3{x * s, shoulderY + y * s, z * s}; };
    auto fr = [](float x) { return x - std::floor(x); };
    auto sm = [](float x) { x = std::fmin(std::fmax(x, 0.f), 1.f); return x * x * (3.f - 2.f * x); };
    auto piece = [&](int part, V3 a, float ra, V3 b, float rb, int type = kPrimRoundCone) { if (nTool < 4) tool[nTool++] = {part, a, ra, b, rb, type}; };
    if (an.workKind == kWorkFish) {  // rod held at the belly, its tip over the water; it bobs, and now and then a tug
      const float pitch = 0.42f + 0.04f * std::sin(T * 0.8f) + (an.rodOwn ? 0.22f * an.rod : 0.12f * std::pow(std::fmax(0.f, std::sin(T * 0.37f)), 30.f));
      V3 B = P(0.04f, -0.55f + 0.2f * st, 0.16f + 0.1f * st), D = norm(V3{0.03f, std::sin(pitch), std::cos(pitch)});  // (sitting: over the knees)
      grip[1] = B + D * (0.08f * s); grip[0] = B + D * (0.4f * s);
      piece(kPartWood, B, 0.016f * s, B + D * (2.1f * s), 0.007f * s);
    } else if (an.workKind == kWorkRow) {  // the handles pulled to the chest (the blades in the water), then pushed forward (out of it)
      const float u = fr(T / 2.4f), drive = u < 0.5f ? sm(u / 0.5f) : 1.f - sm((u - 0.5f) / 0.5f), in = u < 0.5f ? 1.f : 0.f;
      const float hz = 0.44f - 0.36f * drive, hy = 0.3f + mixf(-0.02f, 0.1f, std::sin(3.14159265f * std::fmin(u / 0.5f, 1.f)) * in);  // (feet-relative, m)
      for (int k = 0; k < 2; ++k) {  // [0] left, [1] right: the rowlocks on the gunwales, a little behind the rower
        const float sd = k ? 1.f : -1.f;
        const V3 R{0.42f * sd, 0.3f, -0.12f}, G{0.17f * sd, hy, hz};
        const V3 D = norm(R - G), tip = R + D * 1.45f;
        grip[k] = G;
        piece(kPartWood, G - D * 0.06f, 0.019f, tip, 0.016f);                  // the loom and shaft
        piece(kPartWood, R + D * 1.05f, 0.03f, tip + D * 0.02f, 0.05f);        // the blade
      }
    } else if (an.workKind == kWorkHoe) {  // raise, strike the ground in front, pull back
      const float u = fr(T / 1.6f), lift = u < 0.55f ? sm(u / 0.55f) : u < 0.68f ? 1.f - sm((u - 0.55f) / 0.13f) : 0.f;
      const float a = 0.7f + 1.3f * lift;  // handle angle from straight down toward the front
      V3 D{0, -std::cos(a), std::sin(a)}, C = P(-0.03f, -0.42f + 0.3f * lift, 0.25f + 0.05f * lift - 0.04f * (u > 0.68f ? sm((u - 0.68f) / 0.3f) : 0.f));
      grip[0] = C; grip[1] = C - D * (0.4f * s);
      V3 head = C + D * (1.15f * s), blade{0, -std::sin(a), -std::cos(a)};
      piece(kPartWood, C - D * (0.5f * s), 0.016f * s, head, 0.015f * s);
      for (int k = -1; k <= 1; k += 2) piece(kPartMetal, head + V3{k * 0.03f * s, 0, 0}, 0.022f * s, head + V3{k * 0.03f * s, 0, 0} + blade * (0.14f * s), 0.012f * s);
    } else if (an.workKind == kWorkChop) {  // the axe back over the right shoulder, then a swing into the trunk in front
      const float u = fr(T / 2.f), up = u < 0.6f ? sm(u / 0.6f) : u < 0.7f ? 1.f - sm((u - 0.6f) / 0.1f) : 0.f;
      const V3 Dr = norm(V3{0.35f, 0.75f, -0.55f}), Ds = norm(V3{-0.1f, 0.02f, 1.f});
      V3 D = norm(Ds + (Dr - Ds) * up), G = P(0.f, -0.36f, 0.22f) + (P(0.18f, 0.12f, -0.02f) - P(0.f, -0.36f, 0.22f)) * up;
      grip[0] = G + D * (0.02f * s); grip[1] = G + D * (0.14f * s);
      V3 edge = Dr - D * dot(Dr, D);  // the blade leads the swing: away from the raised direction
      edge = len(edge) > 1e-3f ? norm(edge) * -1.f : V3{0, -1, 0};
      V3 head = G + D * (0.66f * s);
      piece(kPartWood, G - D * (0.04f * s), 0.018f * s, G + D * (0.72f * s), 0.016f * s);
      piece(kPartMetal, head - edge * (0.03f * s), 0.04f * s, head + edge * (0.12f * s), 0.016f * s);
    } else if (an.workKind == kWorkSplit || an.workKind == kWorkPick) {  // the axe (or pick) raised over the head, then brought down in front
      const float u = fr(T / 1.6f), up = u < 0.6f ? sm(u / 0.6f) : u < 0.72f ? 1.f - sm((u - 0.6f) / 0.12f) : 0.f;
      const V3 Dr = norm(V3{0.05f, 0.85f, -0.5f}), Ds = norm(V3{0.f, -0.75f, 0.65f});  // raised: back over the head; struck: down and out
      V3 D = norm(Ds + (Dr - Ds) * up), G = P(0.02f, -0.42f, 0.3f) + (P(0.04f, 0.3f, 0.02f) - P(0.02f, -0.42f, 0.3f)) * up;
      grip[0] = G + D * (0.02f * s); grip[1] = G + D * (0.14f * s);
      V3 edge = Dr - D * dot(Dr, D);  // the blade leads the swing
      edge = len(edge) > 1e-3f ? norm(edge) * -1.f : V3{0, 0, 1};
      V3 head = G + D * (0.66f * s);
      piece(kPartWood, G - D * (0.04f * s), 0.018f * s, G + D * (0.72f * s), 0.016f * s);
      if (an.workKind == kWorkPick) {  // a pick: an iron bar across the handle's end, both ends drawn to points curving back
        piece(kPartMetal, head + edge * (0.2f * s) - D * (0.05f * s), 0.008f * s, head, 0.026f * s);
        piece(kPartMetal, head - edge * (0.18f * s) - D * (0.04f * s), 0.01f * s, head, 0.026f * s);
      } else piece(kPartMetal, head - edge * (0.03f * s), 0.04f * s, head + edge * (0.12f * s), 0.016f * s);
    } else if (an.workKind == kWorkSweep) {  // broom swept side to side in front
      const float w = std::sin(6.2831853f * T / 1.4f);
      V3 Bt{(-0.22f + 0.28f * w) * s, 0.03f * s, 0.55f * s}, Tp = P(0.05f + 0.05f * w, -0.15f, 0.15f);
      V3 D = norm(Tp - Bt);
      grip[1] = Tp; grip[0] = Tp + (Bt - Tp) * 0.22f;
      piece(kPartWood, Bt + D * (0.1f * s), 0.014f * s, Tp + D * (0.15f * s), 0.014f * s);
      piece(kPartStraw, Bt + D * (0.16f * s), 0.03f * s, Bt - D * (0.02f * s), 0.065f * s);
    } else if (an.workKind == kWorkSow) {  // a seed bag on the left hip; the right hand dips in and casts the seed in an arc
      const float u = fr(T / 1.8f);
      const V3 bag = P(-0.2f, -0.6f, 0.1f), dip = P(-0.13f, -0.5f, 0.14f);
      grip[0] = P(-0.21f, -0.48f, 0.1f);
      if (u < 0.3f) grip[1] = dip + (P(0.08f, -0.42f, 0.22f) - dip) * (1.f - sm(u / 0.3f));        // to the bag
      else if (u < 0.7f) {                                                                       // and out in an arc
        const float a = sm((u - 0.3f) / 0.4f) * 1.6f;
        grip[1] = P(0.05f + 0.32f * std::sin(a), -0.42f + 0.1f * std::sin(a * 1.4f), 0.14f + 0.3f * std::sin(a * 0.9f + 0.2f));
      } else grip[1] = P(0.37f, -0.36f, 0.32f) + (P(0.08f, -0.42f, 0.22f) - P(0.37f, -0.36f, 0.32f)) * sm((u - 0.7f) / 0.3f);
      piece(kPartStraw, bag, 0.085f * s, bag + V3{0.f, 0.14f * s, 0.f}, 0.06f * s);              // the bag
      piece(kPartStraw, bag + V3{0.f, 0.14f * s, 0.f}, 0.035f * s, P(-0.12f, 0.f, 0.f), 0.01f * s);  // its strap, over the shoulder
    } else if (an.workKind == kWorkHarvest) {  // a basket of the harvest held low in front, lifted now and then to settle it
      const float u = fr(T / 2.6f), b = 0.05f * std::pow(std::fmax(0.f, std::sin(6.2831853f * u)), 4.f);
      const V3 c = P(0.f, -0.74f + b, 0.27f);
      grip[0] = c + V3{-0.16f * s, 0.04f * s, 0.f}; grip[1] = c + V3{0.16f * s, 0.04f * s, 0.f};
      piece(kPartStraw, c, 0.15f * s, V3{0.f, 1.f, 0.f}, 0.065f * s, kPrimCyl);                       // the basket
      piece(kPartWood, c + V3{0.f, 0.065f * s, 0.f}, 0.15f * s, V3{0.f, 1.f, 0.f}, 0.014f * s, kPrimTorus);  // its rim
      piece(kPartLeaf, c + V3{-0.06f * s, 0.07f * s, 0.f}, 0.075f * s, c + V3{0.06f * s, 0.08f * s, 0.f}, 0.07f * s);  // cabbages heaped in it
    } else if (an.workKind == kWorkShovel) {  // push the shovel into the snow, lift, toss it to the right, back
      const float u = fr(T / 2.2f);
      const float push = u < 0.45f ? sm(u / 0.45f) : 1.f, lift = u < 0.45f ? 0.f : u < 0.7f ? sm((u - 0.45f) / 0.25f) : 1.f - sm((u - 0.7f) / 0.3f);
      const float back = u < 0.7f ? 0.f : sm((u - 0.7f) / 0.3f);
      V3 Bt{-0.04f * s, 0.04f * s, (0.5f + 0.25f * (push - back)) * s};
      Bt = Bt + (V3{0.42f * s, 0.6f * s, 0.55f * s} - Bt) * lift;
      const V3 Tp = P(0.08f + 0.1f * lift, -0.3f + 0.05f * lift, 0.12f + 0.08f * push);
      const V3 D = norm(Tp - Bt), across = norm(cross(D, V3{0.f, 1.f, 0.f}));
      grip[1] = Tp; grip[0] = Tp + (Bt - Tp) * 0.3f;
      const V3 h = Bt + D * (0.26f * s);
      piece(kPartWood, h, 0.015f * s, Tp + D * (0.06f * s), 0.016f * s);
      for (int k = -1; k <= 1; ++k) piece(kPartMetal, h + across * (0.065f * k * s), 0.026f * s, Bt + across * (0.075f * k * s), 0.022f * s);
    } else if (an.workKind == kWorkTend) {  // at a tank or a console: both hands on it at chest height, moving over it, now and then a pause
      const float a = T * 1.4f;
      grip[1] = P(0.13f + 0.05f * std::sin(a), -0.24f + 0.04f * std::sin(a * 1.7f), 0.36f);
      grip[0] = P(-0.13f + 0.04f * std::sin(a * 0.8f + 1.f), -0.26f + 0.03f * std::sin(a * 1.3f + 2.f), 0.35f);
    } else if (an.workKind == kWorkHammer) {  // at a bench (its top at waist height): the hammer lifted, brought down on the work; the left hand holds it
      const float u = fr(T / 0.95f), up = u < 0.6f ? sm(u / 0.6f) : u < 0.7f ? 1.f - sm((u - 0.6f) / 0.1f) : 0.f;
      const V3 Ds = norm(V3{-0.3f, -0.35f, 0.88f}), Dr = norm(V3{-0.15f, 0.75f, 0.6f});
      const V3 D = norm(Ds + (Dr - Ds) * up), G = P(0.12f, -0.36f, 0.18f) + (P(0.16f, -0.12f, 0.15f) - P(0.12f, -0.36f, 0.18f)) * up;
      grip[1] = G + D * (0.03f * s); grip[0] = P(-0.1f, -0.47f, 0.36f);
      const V3 head = G + D * (0.25f * s), edge = norm(cross(D, V3{1.f, 0.f, 0.f}));
      piece(kPartWood, G - D * (0.03f * s), 0.013f * s, head, 0.012f * s);
      piece(kPartMetal, head - edge * (0.045f * s), 0.022f * s, head + edge * (0.055f * s), 0.02f * s);
    }
  }
  // ---- a load carried (not at work, not sitting): the hands on it (hb per hand: [0] left, [1] right)
  const float cb = an.carryKind != kCarryNone && wb <= 0.f ? an.carryAmt * (1.f - st) : 0.f;
  float hb[2] = {wb, wb};
  if (cb > 0.f) {
    auto P = [&](float x, float y, float z) { return V3{x * s, shoulderY + y * s, z * s}; };
    auto piece = [&](int part, V3 a, float ra, V3 b, float rb, int type = kPrimRoundCone) { if (nTool < 4) tool[nTool++] = {part, a, ra, b, rb, type}; };
    const float sway = 0.015f * std::sin(an.phase) * an.amount;
    if (an.carryKind == kCarryLogs) {  // three logs over the right shoulder, front to back, the right hand on them in front
      const V3 c = P(0.18f, 0.05f, -0.03f);
      const V3 o[3] = {{-0.03f, 0.f, 0.f}, {0.045f, 0.f, 0.03f}, {0.008f, 0.062f, -0.02f}};
      for (int k = 0; k < 3; ++k) piece(kPartWood, c + o[k] * s + V3{0.f, 0.f, -0.34f * s}, 0.037f * s, c + o[k] * s + V3{0.f, 0.f, 0.32f * s}, 0.034f * s);
      grip[1] = P(0.16f, 0.03f, 0.22f); hb[1] = cb;
    } else if (an.carryKind == kCarryFish) {  // a string of three fish from the right hand, at the side
      const V3 g = P(0.25f, -0.6f, 0.06f + sway), k0 = g + V3{0.f, -0.09f * s, 0.f};
      grip[1] = g; hb[1] = cb;
      piece(kPartStraw, g, 0.004f * s, k0, 0.004f * s);
      for (int k = 0; k < 3; ++k) {
        const V3 h = k0 + V3{(k - 1) * 0.035f * s, 0.f, (k == 1 ? 0.02f : -0.01f) * s};
        piece(kPartMetal, h, 0.012f * s, h + V3{0.f, -(0.2f + 0.03f * k) * s, 0.f}, 0.032f * s);
      }
    } else if (an.carryKind == kCarryBaby) {  // a baby cradled in both arms: a swaddled bundle across the chest, the head in the left elbow
      const V3 c = P(0.f, -0.3f, 0.21f) + V3{0.f, 0.3f * sway * s, 0.f};
      piece(kPartWhite, c + V3{-0.1f * s, 0.02f * s, 0.f}, 0.07f * s, c + V3{0.13f * s, -0.025f * s, 0.01f * s}, 0.055f * s);
      piece(kPartSkin, c + V3{-0.18f * s, 0.055f * s, 0.03f * s}, 0.05f * s, c + V3{-0.2f * s, 0.065f * s, 0.03f * s}, 0.052f * s);  // (a short cone: equal ends are degenerate)
      grip[0] = c + V3{-0.07f * s, -0.06f * s, 0.02f * s}; grip[1] = c + V3{0.1f * s, -0.065f * s, 0.03f * s}; hb[0] = hb[1] = cb;
    } else {  // a basket in both hands, low in front: vegetables (cabbages) or loaves
      const V3 c = P(0.f, -0.66f, 0.27f) + V3{0.f, sway * s, 0.f};
      grip[0] = c + V3{-0.16f * s, 0.04f * s, 0.f}; grip[1] = c + V3{0.16f * s, 0.04f * s, 0.f}; hb[0] = hb[1] = cb;
      piece(kPartStraw, c, 0.15f * s, V3{0.f, 1.f, 0.f}, 0.065f * s, kPrimCyl);
      piece(kPartWood, c + V3{0.f, 0.065f * s, 0.f}, 0.15f * s, V3{0.f, 1.f, 0.f}, 0.014f * s, kPrimTorus);
      if (an.carryKind == kCarryBread)
        for (int k = -1; k <= 1; k += 2) piece(kPartStraw, c + V3{k * 0.07f * s, 0.07f * s, -0.03f * s}, 0.045f * s, c + V3{k * 0.05f * s, 0.08f * s, 0.06f * s}, 0.04f * s);
      else piece(kPartLeaf, c + V3{-0.06f * s, 0.07f * s, 0.f}, 0.075f * s, c + V3{0.06f * s, 0.08f * s, 0.f}, 0.07f * s);
    }
  }
  // ---- a gesture (not at work or carrying): hand targets gG with weights gW, how tight each fist is,
  // the elbow's pole; and how far the upper body bows (about the hips) and the head nods (about the neck)
  const float gw = an.gestKind != kGestNone ? an.gestAmt * (1.f - wb) * (1.f - cb) : 0.f;
  V3 gG[2] = {}, gPole[2] = {V3{-0.7f, -1.f, -0.3f}, V3{0.7f, -1.f, -0.3f}};
  float gW[2] = {0.f, 0.f}, gCurl[2] = {0.3f, 0.3f};
  float bow = 0.12f * fc[kFaceSlump], nod = 0.35f * fc[kFaceHead];
  bow += 0.14f * run * amt;  // (running: leaning into it)
  if (gw > 0.f) {
    const float T = an.gestT;
    auto P = [&](float x, float y, float z) { return V3{x * s, shoulderY + y * s, z * s}; };
    auto sm = [](float x) { x = std::fmin(std::fmax(x, 0.f), 1.f); return x * x * (3.f - 2.f * x); };
    auto both = [&](float curl) { gW[0] = gW[1] = gw; gCurl[0] = gCurl[1] = curl; };
    switch (an.gestKind) {
      case kGestWave:  // the right hand raised beside the head, waving side to side
        gG[1] = P(0.3f + 0.08f * std::sin(T * 8.f), 0.24f, 0.1f); gW[1] = gw; gCurl[1] = 0.f; gPole[1] = {1.f, -0.6f, 0.f};
        break;
      case kGestCheer:  // both fists punched up, looking up
        for (int k = 0; k < 2; ++k) gG[k] = P((k ? 0.24f : -0.24f), 0.52f + 0.05f * std::sin(T * 9.f + 3.14159f * k), 0.06f);
        both(0.9f); gPole[0] = {-1.f, 0.f, 0.f}; gPole[1] = {1.f, 0.f, 0.f}; nod -= 0.2f * gw;
        break;
      case kGestBow: {  // a hand to the stomach and a bow from the hips; held, then back up
        const float e = sm(T / 0.5f) * (1.f - sm((T - 1.3f) / 0.6f));
        gG[1] = P(0.03f, -0.42f, 0.17f); gW[1] = gw; gCurl[1] = 0.25f;
        bow += 0.55f * e * gw; nod += 0.2f * e * gw;
        break;
      }
      case kGestKiss:  // hands on their upper arms, leaning in, the head tipped forward
        for (int k = 0; k < 2; ++k) { gG[k] = P((k ? 0.2f : -0.2f), -0.08f, 0.37f); gPole[k] = {k ? 1.f : -1.f, -0.8f, 0.f}; }
        both(0.35f); bow += 0.1f * gw; nod += 0.22f * gw;
        break;
      case kGestCuddle:  // sitting close: the right arm round the shoulders of someone at your right, the left hand in the lap
        gG[1] = P(0.4f, -0.08f, -0.1f); gPole[1] = {0.5f, -0.6f, -0.8f};
        gG[0] = P(0.05f, -0.5f, 0.24f); gPole[0] = {-1.f, -1.f, 0.f};
        both(0.3f); nod += 0.12f * gw; bow += 0.04f * gw;
        break;
      case kGestSlow: {  // a slow dance, close: the left hand at their waist, the right on their shoulder; a gentle sway
        const float sw = std::sin(T * 1.6f);
        gG[0] = P(-0.13f, -0.36f + 0.01f * sw, 0.34f); gPole[0] = {-1.f, -1.f, 0.f};
        gG[1] = P(0.15f, 0.04f, 0.34f); gPole[1] = {1.f, -0.6f, 0.f};
        both(0.3f); bow += (0.06f + 0.03f * sw) * gw; nod += 0.1f * gw;
        break;
      }
      case kGestHoldL: case kGestHoldR: {  // a hand held by someone walking beside you: low, out to that side
        const int k = an.gestKind == kGestHoldR ? 1 : 0;
        gG[k] = P(k ? 0.33f : -0.33f, -0.5f, 0.06f); gPole[k] = {k ? 1.f : -1.f, -0.4f, -0.6f}; gW[k] = gw; gCurl[k] = 0.55f;
        break;
      }
      case kGestStir: {  // stirring a pot low in front: the right hand circling, the left steadying the pot's rim
        const float a = T * 4.f;
        gG[1] = P(0.06f + 0.06f * std::cos(a), -0.5f, 0.36f + 0.06f * std::sin(a)); gPole[1] = {1.f, -1.f, 0.f};
        gG[0] = P(-0.16f, -0.52f, 0.34f); gPole[0] = {-1.f, -1.f, 0.f};
        both(0.6f); gCurl[0] = 0.3f; bow += 0.12f * gw; nod += 0.15f * gw;
        break;
      }
      case kGestSpar: {  // fists up, jabbing in turn, a bob
        const float ph = T * 5.f;
        for (int k = 0; k < 2; ++k) {
          const float jab = std::fmax(0.f, std::sin(ph + 3.14159f * k));
          gG[k] = P(k ? 0.12f : -0.12f, 0.02f, 0.2f + 0.22f * jab * jab); gPole[k] = {k ? 1.f : -1.f, -1.f, -0.3f};
        }
        both(0.95f); bow += (0.08f + 0.03f * std::sin(ph * 2.f)) * gw; nod += 0.1f * gw;
        break;
      }
      case kGestTell: {  // telling a story: the right hand open, moving with the words; the left resting
        const float sw = std::sin(T * 1.7f), sw2 = std::sin(T * 2.9f + 1.f);
        gG[1] = P(0.24f + 0.06f * sw, -0.3f + 0.08f * sw2, 0.3f); gPole[1] = {1.f, -1.f, -0.2f};
        gW[1] = gw; gCurl[1] = 0.05f; nod += 0.04f * sw2 * gw;
        break;
      }
      case kGestShove: {  // both hands thrust forward at someone's chest, a lean into it; then back
        const float e = sm(T / 0.15f) * (1.f - sm((T - 0.7f) / 0.4f)), out = sm(T / 0.18f) - 0.5f * sm((T - 0.35f) / 0.3f);
        for (int k = 0; k < 2; ++k) { gG[k] = P((k ? 0.16f : -0.16f), -0.12f, 0.2f + 0.3f * out); gPole[k] = {k ? 1.f : -1.f, -0.8f, -0.2f}; }
        both(0.1f); gW[0] *= e; gW[1] *= e; bow += 0.12f * out * gw;
        break;
      }
      case kGestHug:  // both arms round someone just in front
        for (int k = 0; k < 2; ++k) { gG[k] = P((k ? 0.09f : -0.09f), -0.16f, 0.4f); gPole[k] = {k ? 1.f : -1.f, -0.3f, 0.f}; }
        both(0.5f); nod += 0.08f * gw;
        break;
      case kGestDance: {  // the arms pumping in turn to a beat, the head bobbing, a sway
        const float ph = T * 6.2831853f * 1.1f;
        for (int k = 0; k < 2; ++k) {
          const float up = 0.5f + 0.5f * std::sin(ph + 3.14159f * k), sd = k ? 1.f : -1.f;
          gG[k] = P(sd * (0.26f + 0.06f * up), -0.28f + 0.5f * up, 0.2f); gPole[k] = {sd, -0.7f, 0.f};
        }
        both(0.8f); nod += 0.12f * std::sin(2.f * ph) * gw; bow += 0.05f * std::sin(ph) * gw;
        break;
      }
      case kGestShrug: {  // the hands out, palms up
        const float e = sm(T / 0.3f) * (1.f - sm((T - 1.4f) / 0.4f));
        for (int k = 0; k < 2; ++k) { gG[k] = P((k ? 0.36f : -0.36f), -0.46f, 0.22f); gPole[k] = {k ? 0.6f : -0.6f, -1.f, -0.4f}; }
        both(0.f); gW[0] *= e; gW[1] *= e; nod -= 0.06f * e * gw;
        break;
      }
      case kGestLaugh:  // hands on the belly, doubled over a little, shaking
        for (int k = 0; k < 2; ++k) gG[k] = P((k ? 0.1f : -0.1f), -0.42f, 0.21f);
        both(0.4f); bow += (0.12f + 0.05f * std::sin(T * 13.f)) * gw; nod -= 0.12f * gw;
        break;
      case kGestClap: {  // hands meeting in front
        const float c = std::fabs(std::sin(T * 6.f));
        for (int k = 0; k < 2; ++k) { gG[k] = P((k ? 1.f : -1.f) * (0.015f + 0.09f * c), -0.22f, 0.34f); gPole[k] = {k ? 1.f : -1.f, -1.f, 0.2f}; }
        both(0.05f);
        break;
      }
      case kGestPat:  // a hand on the shoulder of someone in front, patting
        gG[1] = P(0.1f, -0.04f + 0.025f * std::sin(T * 7.f), 0.5f); gW[1] = gw; gCurl[1] = 0.25f; nod += 0.12f * gw;
        break;
      case kGestNod:  // yes
        nod += 0.17f * (0.5f - 0.5f * std::cos(T * 7.f)) * gw;
        break;
      case kGestThink:  // the chin on the right fist, the left arm across under the elbow
        gG[1] = P(0.03f, 0.05f, 0.13f); gPole[1] = {0.3f, -1.f, 0.6f};
        gG[0] = P(0.1f, -0.33f, 0.17f); gPole[0] = {-0.5f, -1.f, 0.2f};
        both(0.9f); gCurl[0] = 0.4f; nod += 0.1f * gw;
        break;
      case kGestHighFive: {  // the right hand up, open; a slap forward to meet theirs, held, then down
        const float e = sm(T / 0.3f) * (1.f - sm((T - 1.1f) / 0.4f)), hit = sm((T - 0.3f) / 0.15f) - 0.4f * sm((T - 0.5f) / 0.3f);
        gG[1] = P(0.13f, 0.34f, 0.18f + 0.16f * hit); gW[1] = gw * e; gCurl[1] = 0.f; gPole[1] = {1.f, -0.3f, -0.5f};
        nod -= 0.08f * e * gw;
        break;
      }
      case kGestCatch: {  // a game of catch: ready with both hands out; then an underarm toss (kCatchCycle)
        const float u = std::fmod(T, kCatchCycle);
        const V3 ready[2] = {P(-0.07f, -0.17f, 0.4f), P(0.07f, -0.17f, 0.4f)}, back = P(0.2f, -0.56f, 0.02f), rel = P(0.12f, -0.08f, 0.46f);
        gG[0] = ready[0]; gG[1] = ready[1]; both(0.25f);
        gPole[0] = {-1.f, -1.f, 0.f}; gPole[1] = {1.f, -1.f, 0.f};
        if (u < kCatchToss) {  // down and back, then forward and up: let go
          const float a = sm(u / (0.45f * kCatchToss)), b = sm((u - 0.45f * kCatchToss) / (0.55f * kCatchToss));
          gG[1] = ready[1] + (back - ready[1]) * a + (rel - back) * b;
          gW[0] *= 1.f - 0.7f * (a - b * 0.3f); gCurl[1] = 0.5f * (1.f - b);
          bow += 0.08f * (a - b) * gw;
        } else if (u < 1.1f) {  // the hand comes back to ready
          const float b = sm((u - kCatchToss) / 0.6f);
          gG[1] = rel + (ready[1] - rel) * b; gW[0] *= 0.3f + 0.7f * b;
        } else if (u > kCatchCycle - 0.35f) {  // reaching for it as it comes
          const float r = sm((u - (kCatchCycle - 0.35f)) / 0.2f);
          for (int k = 0; k < 2; ++k) gG[k] = gG[k] + V3{0.f, 0.03f * r * s, 0.05f * r * s};
          gCurl[0] = gCurl[1] = 0.25f + 0.35f * sm((u - (kCatchCycle - 0.1f)) / 0.1f);
        }
        nod -= 0.1f * gw;
        break;
      }
      case kGestSing: {  // the right hand on the heart, the left out and swaying; the head up, the mouth open with the tune
        const float sw2 = std::sin(T * 2.2f);
        gG[1] = P(0.03f, -0.2f, 0.17f); gPole[1] = {1.f, -1.f, -0.2f};
        gG[0] = P(-0.44f, -0.22f + 0.05f * sw2, 0.13f); gPole[0] = {-1.f, -0.8f, -0.2f};
        both(0.2f); gCurl[1] = 0.35f;
        nod -= (0.16f + 0.04f * sw2) * gw; bow -= 0.03f * gw;
        mo = std::fmax(mo, gw * (0.3f + 0.25f * std::sin(T * 5.3f) + 0.12f * std::sin(T * 11.f)));
        break;
      }
      case kGestEat: {  // a plate held in the left hand; a bite to the mouth now and then, then chewing
        const float u = std::fmod(T, 3.f), up = sm(u / 0.4f) * (1.f - sm((u - 0.9f) / 0.4f));
        gG[0] = P(-0.03f, -0.4f, 0.3f); gPole[0] = {-1.f, -1.f, 0.f};
        gG[1] = P(0.12f, -0.38f, 0.32f) + (P(0.03f, 0.14f, 0.15f) - P(0.12f, -0.38f, 0.32f)) * up; gPole[1] = {1.f, -0.6f, -0.3f};
        both(0.45f); gCurl[0] = 0.1f;
        nod += (0.12f - 0.1f * up) * gw;
        if (u > 0.9f && u < 2.4f) mo = std::fmax(mo, gw * 0.12f * (0.5f + 0.5f * std::sin(u * 18.f)));  // chewing
        break;
      }
      case kGestArgue: {  // jabbing a finger at them, the other hand on the hip, leaning in
        gG[1] = P(0.14f, -0.08f + 0.03f * std::sin(T * 9.f), 0.44f + 0.06f * std::sin(T * 9.f)); gPole[1] = {1.f, -0.6f, 0.f};
        gG[0] = P(-0.3f, -0.52f, -0.02f); gPole[0] = {-1.f, 0.2f, -0.6f};
        both(0.75f);
        bow += 0.06f * gw; nod -= 0.05f * gw;
        mo = std::fmax(mo, gw * (0.15f + 0.15f * std::sin(T * 7.f)));
        break;
      }
      case kGestBeckon:  // come here: the right hand out, palm up, fingers curling in
        gG[1] = P(0.16f, -0.24f, 0.36f); gW[1] = gw; gPole[1] = {1.f, -1.f, -0.2f};
        gCurl[1] = 0.15f + 0.8f * (0.5f + 0.5f * std::sin(T * 6.f));
        break;
    }
  }
  // two-bone reach: elbow and wrist for a wrist target (elbow toward `pole`)
  auto reach = [](V3 sh, V3 target, float l1, float l2, V3 pole, V3 &el, V3 &wr) {
    V3 d = target - sh;
    float dist = std::fmin(std::fmax(len(d), 0.02f), (l1 + l2) * 0.999f);
    d = norm(d);
    float ca = std::fmin(std::fmax((l1 * l1 + dist * dist - l2 * l2) / (2.f * l1 * dist), -1.f), 1.f);
    V3 pp = pole - d * dot(pole, d);
    pp = len(pp) > 1e-4f ? norm(pp) : V3{0, -1, 0};
    el = sh + d * (l1 * ca) + pp * (l1 * std::sqrt(1.f - ca * ca));
    wr = sh + d * dist;
  };

  // ---- arms, swinging opposite to the legs
  const float upper = 0.29f * A * s, fore = 0.255f * A * s, armR = mixf(1.f, 0.86f, f) * std::sqrt(w) * (1.f + 0.3f * mus) * (1.f + 0.18f * fat);
  const float hs = s * (1.f - 0.08f * f) * cp.hands;  // hand size
  const float la = an.lanternAmt * (1.f - wb) * (1.f - st) * (1.f - cb) * (1.f - gW[1]);  // the lantern (not while at work, sitting, carrying or using the hand)
  V3 rWr{}, rFd{0, -1, 0};                      // the right hand, for the lantern
  for (int side = -1; side <= 1; side += 2) {
    float swing = -side * sw * 0.8f - 0.6f * an.air;
    float spread = 0.1f + 0.5f * an.air;                            // arms out when jumping
    V3 sh{side * shX, shoulderY - 0.02f * s, 0};
    V3 dir1 = norm(V3{side * spread, -std::cos(swing), std::sin(swing)});
    V3 el = sh + dir1 * upper;
    float bend = 0.22f + 0.35f * amt + 1.1f * run * amt;  // (running: elbows bent)
    V3 dir2 = norm(V3{side * spread * 0.5f, -std::cos(swing + bend), std::sin(swing + bend)});
    V3 wr = el + dir2 * fore;
    const float hw = hb[side > 0];
    if (hw > 0.f) {  // at work (or carrying): the wrist just short of the grip, elbows down and out
      V3 g = grip[side > 0], wt = g + norm(sh - g) * (0.06f * hs), we, ww;
      reach(sh, wt, upper, fore, V3{side * 0.7f, -1.f, -0.3f}, we, ww);
      el = el + (we - el) * hw; wr = wr + (ww - wr) * hw;
      dir2 = norm(wr - el);
    }
    if (st > 0.f && wb <= 0.f) {  // sitting: the hands rest on the thighs, elbows back and out
      V3 we, ww;
      reach(sh, lap[side > 0] - V3{0.f, 0.f, 0.07f * hs}, upper, fore, V3{side * 0.5f, -0.4f, -1.f}, we, ww);
      el = el + (we - el) * st; wr = wr + (ww - wr) * st;
      dir2 = norm(wr - el);
    }
    if (side > 0 && la > 0.f) {  // carrying the lantern: the forearm forward, the hand a little out, swaying with the stride
      V3 wt{shX + 0.06f * s, shoulderY - 0.43f * s, (0.2f + 0.03f * std::sin(an.phase) * an.amount) * s}, we, ww;
      reach(sh, wt, upper, fore, V3{0.7f, -1.f, -0.3f}, we, ww);
      el = el + (we - el) * la; wr = wr + (ww - wr) * la;
      dir2 = norm(wr - el);
    }
    if (gW[side > 0] > 0.f) {  // a gesture: over everything else
      const V3 g = gG[side > 0];
      V3 we, ww;
      reach(sh, g + norm(sh - g) * (0.06f * hs), upper, fore, gPole[side > 0], we, ww);
      const float k = gW[side > 0];
      el = el + (we - el) * k; wr = wr + (ww - wr) * k;
      dir2 = norm(wr - el);
    }
    if (cp.top == kTopTank) cone(kPartSkin, sh, 0.047f * armR * s, el, 0.036f * armR * s, 0.04f);
    else if (cp.top == kTopTee) {  // the sleeve ends in a turned-up hem
      cone2(kPartShirt, kPartSkin, 0.45f, sh, 0.052f * armR * s, el, 0.038f * armR * s, 0.04f);
      const V3 u = norm(el - sh), e = sh + (el - sh) * 0.45f;
      const float r = (0.052f + (0.038f - 0.052f) * 0.45f) * armR * s + 0.005f * s;
      clip(cone(kPartShirt, e - u * (0.025f * s), r, e, r, 0.004f), u * -1.f, e);
    }
    else cone(kPartShirt, sh, 0.052f * armR * s, el, 0.04f * armR * s, 0.04f);
    bool sleeve = cp.top == kTopLong || cp.top == kTopHoodie || cp.top == kTopJacket;
    // forearm: thick below the elbow, thin at the wrist
    if (sleeve) {  // (a cuff at the wrist)
      cone2(kPartShirt, kPartSkin, 0.97f, el, 0.042f * armR * s, wr, 0.031f * s, 0.02f);
      const V3 u = norm(wr - el), e = el + (wr - el) * 0.97f;
      const float r = (0.031f + 0.003f) * s + (cp.top == kTopJacket ? 0.006f : 0.002f) * s;
      clip(cone(kPartShirt, e - u * (0.04f * s), r, e, r, 0.006f), u * -1.f, e);
    }
    else {
      cone(kPartSkin, el, 0.036f * armR * s, wr, 0.026f * s, 0.02f);
      cone(kPartSkin, el + dir2 * (0.05f * s), 0.04f * armR * s, el + dir2 * (0.15f * s), 0.032f * armR * s, 0.025f);
    }
    // hand: a flat palm (3 cones side by side), 4 slightly curled fingers and a thumb
    V3 fd = dir2, across = norm(cross(V3{1, 0, 0}, fd)), inward = cross(fd, across) * float(-side);
    for (int k = -1; k <= 1; ++k)
      cone(kPartSkin, wr + fd * (0.012f * hs) + across * (k * 0.019f * hs), 0.014f * hs, wr + fd * (0.07f * hs) + across * (k * 0.021f * hs),
           0.012f * hs, 0.01f);
    float curl = 0.32f + 0.25f * an.air + 0.6f * hb[side > 0] + (side > 0 ? 0.6f * la : 0.f);  // (gripping)
    curl += (gCurl[side > 0] - curl) * gW[side > 0];
    const float flen[4] = {0.068f, 0.078f, 0.074f, 0.058f};
    if (side > 0) { rWr = wr; rFd = fd; }
    out.rig.curl[side > 0] = curl;
    out.rig.sh[side > 0] = sh; out.rig.el[side > 0] = el; out.rig.wr[side > 0] = wr; out.rig.hand[side > 0] = wr + fd * (0.1f * hs); out.rig.across[side > 0] = across;
    out.hand[side > 0] = wr + fd * (0.055f * hs) + inward * (0.025f * hs);
    for (int k = 0; k < 4; ++k) {
      V3 base = wr + fd * (0.075f * hs) + across * ((k - 1.5f) * 0.018f * hs);
      V3 d1 = fd * std::cos(curl) + inward * std::sin(curl), d2 = fd * std::cos(curl * 2.2f) + inward * std::sin(curl * 2.2f);
      V3 mid = base + d1 * (flen[k] * 0.55f * hs);
      cone(kPartSkin, base, 0.0082f * hs, mid, 0.0075f * hs, 0.005f);
      cone(kPartSkin, mid, 0.0075f * hs, mid + d2 * (flen[k] * 0.45f * hs), 0.0064f * hs, 0.003f);
    }
    V3 tb = wr + fd * (0.03f * hs) - across * (0.03f * hs) + inward * (0.008f * hs);
    cone(kPartSkin, tb, 0.0105f * hs, tb + fd * (0.04f * hs) - across * (0.016f * hs) + inward * (0.02f * hs), 0.008f * hs, 0.008f);
  }
  if (wb > 0.5f || cb > 0.5f)  // the tool or the load (it appears once the hands are on their way to it)
    for (int k = 0; k < nTool; ++k) add(tool[k].type, tool[k].part, tool[k].a, tool[k].ra, tool[k].b, tool[k].rb, 0.f);
  out.lanternLit = false;
  if (la > 0.5f) {  // the lantern hangs straight down from the fist: a bail, a roof, four corner bars, a base
    const V3 gp = rWr + rFd * (0.06f * hs), dn{0, -1, 0};
    const V3 roof = gp + dn * (0.05f * s), top = roof + dn * (0.035f * s), bot = top + dn * (0.13f * s);
    cone(kPartMetal, gp, 0.004f * s, roof, 0.004f * s, 0.f);
    cone(kPartMetal, roof, 0.012f * s, top, 0.06f * s, 0.f);
    for (int k = 0; k < 4; ++k) {
      const V3 o{(k & 1 ? 0.045f : -0.045f) * s, 0.f, (k & 2 ? 0.045f : -0.045f) * s};
      cone(kPartMetal, top + o, 0.006f * s, bot + o, 0.006f * s, 0.f);
    }
    cone(kPartMetal, bot, 0.062f * s, bot + dn * (0.015f * s), 0.058f * s, 0.f);
    out.lantern = (top + bot) * 0.5f; out.lanternLit = true;
  }

  // ---- neck and head. Head units: hr = 0.1 m for a 1.75 m adult, origin at the skull's center,
  // x right, y up, z forward. Chin at y -0.95, eyes at +0.05, crown at +1.03: about 1/7.5 of the height.
  const float hr = 0.1f * cp.headSize * (1.f - 0.04f * f) * s;
  const float kidLift = cp.age < 18.f ? std::fmax(hr - 0.1f * s, 0.f) * 0.95f : 0.f;  // (a child's bigger head sits higher: the chin clear of the shoulders)
  const V3 head{0, shoulderY + (0.205f + 0.07f * (cp.neckLength - 1.f)) * s - 0.012f * old * s + kidLift, 0.012f * s + 0.01f * old * s};
  auto H = [&](float x, float y, float z) { return head + V3{x, y, z} * hr; };
  const float jw = cp.jaw * (1.08f - 0.1f * f);  // jaw width: wider and squarer in men
  const float nk = cp.neck * (1.f + 0.15f * mus);
  cone(kPartSkin, V3{0, shoulderY - 0.02f * s, -0.015f * s}, (0.057f - 0.009f * f) * std::sqrt(w) * nk * s, H(0, -0.62f, -0.2f), 0.048f * s * (1.f - 0.1f * f) * nk, 0.03f);
  if (cp.scarf) {  // wound round the neck (tilted: lower in front), one end hanging down the chest
    const float nr = (0.057f - 0.009f * f) * std::sqrt(w) * nk * s;
    add(kPrimTorus, kPartAccent, V3{0, shoulderY + 0.035f * s, 0.f}, nr + 0.02f * s, norm(V3{0, 1.f, 0.3f}), 0.032f * s, 0.01f);
    cone(kPartAccent, V3{0.035f * s, shoulderY + 0.01f * s, 0.07f * s}, 0.028f * s, V3{0.05f * s, shoulderY - 0.2f * s, 0.09f * w * s + 0.03f * cp.belly * s}, 0.025f * s, 0.01f);
  }
  const int headStart = n;  // (nodding turns everything from here on about the top of the neck)
  // cranium (a taller forehead raises the top of the skull; the hair follows it)
  const V3 crC = H(0, 0.18f + 0.43f * (cp.forehead - 1.f), -0.08f), crR = V3{0.76f, 0.86f * cp.forehead, 0.96f} * hr;
  ell(kPartSkin, crC, crR, 0.03f);
  ell(kPartSkin, H(0, -0.3f, 0.22f), V3{0.6f * jw, 0.62f, 0.6f} * hr, 0.03f);                 // face: cheeks, upper jaw
  for (int side = -1; side <= 1; side += 2) {
    cone(kPartSkin, H(side * 0.58f * jw, -0.3f, -0.1f), 0.16f * hr, H(side * 0.24f * jw, -0.86f - 0.12f * mo, 0.48f - 0.03f * mo), 0.12f * hr, 0.03f);  // jaw
    const float ck = cp.cheeks - 1.f;
    const float lift = std::fmax(fc[kFaceSmile], 0.f);  // (a smile bunches the cheeks up and forward)
    ball(kPartSkin, H(side * (0.43f + 0.06f * ck), -0.1f + 0.04f * ck + 0.05f * lift, 0.5f + 0.1f * ck + 0.05f * lift), (0.17f + 0.05f * ck + 0.02f * lift) * hr, 0.03f);  // cheekbone
    cone(kPartSkin, H(side * 0.05f, 0.24f, 0.8f), (0.09f + 0.03f * (1.f - f)) * hr,
         H(side * 0.48f, 0.27f, 0.6f), (0.07f + 0.02f * (1.f - f)) * hr, 0.03f);                                            // brow ridge
  }
  ball(kPartSkin, H(0, -0.88f - 0.14f * mo, 0.58f - 0.03f * mo), (0.15f + 0.03f * (1.f - f)) * cp.chin * hr, 0.025f);                                // chin
  if (fat > 0.3f)  // a soft fullness under the jaw
    ell(kPartSkin, H(0, -0.9f - 0.1f * mo, 0.2f), V3{0.44f * jw, 0.2f, 0.4f} * ((0.75f + 0.35f * fat) * hr), 0.06f);
  // nose: bridge from between the eyes (via a midpoint: flat .. high, aquiline), rounded tip
  // (down .. upturned), nostril wings (width)
  const float ns = cp.noseSize, nb = cp.noseBridge, nw = cp.noseWidth, nt = cp.noseTip;
  const V3 nTop = H(0, 0.12f, 0.8f + 0.03f * nb), nTip = H(0, -0.29f + 0.06f * nt, 0.9f + 0.12f * ns - 0.02f * std::fabs(nt));
  const V3 nMid = (nTop + nTip) * 0.5f + V3{0, 0, 0.08f * nb * hr};  // (on the straight line at nb = 0: the old nose)
  const float tipR = 0.075f * std::sqrt(ns) * (0.8f + 0.2f * nw) * hr, midR = 0.5f * (0.06f * hr + 0.075f * std::sqrt(ns) * hr);
  cone(kPartSkin, nTop, 0.06f * hr, nMid, midR, 0.012f);
  cone(kPartSkin, nMid, midR, nTip, tipR, 0.012f);
  for (int side = -1; side <= 1; side += 2)
    ball(kPartSkin, H(side * 0.1f * std::sqrt(ns) * nw, -0.33f + 0.03f * nt, 0.78f), 0.07f * std::sqrt(nw) * hr, 0.015f);
  // ears: flat ovals at the sides, from brow to nose height
  for (int side = -1; side <= 1; side += 2)
    ell(kPartSkin, H(side * 0.76f, -0.08f, -0.1f), V3{0.06f, 0.24f, 0.14f} * (hr * cp.earSize), 0.012f);
  // eye sockets: carved into everything so far
  const float ex = 0.31f * cp.eyeSpacing, ey = 0.05f, er = 0.12f * cp.eyeSize * (1.f + 0.05f * f);
  for (int side = -1; side <= 1; side += 2) ball(kPartSkin | kCarve, H(side * ex, ey + 0.01f, 0.86f), 0.15f * hr, 0.03f);  // (shallow: no dark ring round the eye)

  // where the face surface is: march straight back from in front of the head (head units)
  auto faceZ = [&](float x, float y) {
    float z = 1.6f; int part;
    for (int i = 0; i < 48; ++i) {
      float d = characterAnalytic(out.prims, n, H(x, y, z), part) / hr;
      if (d < 0.002f) break;
      z -= d;
    }
    return z;
  };

  // beard and mustache (before the lips and the mouth carve, so the mouth stays open)
  // (a smile pulls the corners wide and back more than up: no V)
  const float my = -0.56f, mw = 0.21f * cp.mouthWidth * (1.f + 0.15f * std::fmax(fc[kFaceSmile], 0.f) - 0.1f * mo), sm = 0.06f * cp.smile + 0.06f * fc[kFaceSmile];
  const float lz = faceZ(0.f, my), cz = faceZ(mw, my + sm);
  if (cp.facialHair == kFaceBeard)
    clip(ell(kPartHair, H(0, -0.42f, 0.2f), V3{0.66f * jw, 0.62f, 0.62f} * hr, 0.02f), V3{0, -1, -0.15f}, H(0, my + 0.05f, 0));
  if (cp.facialHair == kFaceGoatee) ball(kPartHair, H(0, -0.82f, 0.62f), (0.15f * cp.chin + 0.05f) * hr, 0.02f);
  if (cp.facialHair != kFaceNone)
    for (int side = -1; side <= 1; side += 2)
      cone(kPartHair, H(0, my + 0.1f, lz + 0.01f), 0.045f * hr, H(side * (mw + 0.02f), my + 0.02f + 0.5f * sm, cz - 0.03f), 0.03f * hr, 0.015f);
  // lips, then the mouth line carved between them (corners follow the smile)
  const float lipF = (1.f + 0.25f * f) * cp.lips;
  for (int side = -1; side <= 1; side += 2) {
    V3 corner = H(side * mw, my + sm, cz - 0.02f);
    cone(kPartLips, H(0, my + 0.03f + 0.03f * mo, lz - 0.012f), 0.028f * lipF * hr, corner, 0.01f * hr, 0.008f);
    cone(kPartLips, H(0, my - 0.035f - 0.17f * mo, lz - 0.02f - 0.04f * mo), 0.035f * lipF * hr, corner, 0.01f * hr, 0.008f);
  }
  // the philtrum: two faint ridges from under the nose to the upper lip's bow
  for (int side = -1; side <= 1; side += 2)
    cone(kPartSkin, H(side * 0.045f, -0.38f, faceZ(0.045f, -0.38f) - 0.03f), 0.022f * hr, H(side * 0.04f, my + 0.06f, lz - 0.025f), 0.02f * hr, 0.02f);
  // the mouth line (closed: lips meeting, no dark band) or open: a wider carve, down between the parted
  // lips, a cavity behind them, dark within, the teeth top and bottom (the lower with the jaw)
  for (int side = -1; side <= 1; side += 2)  // (lip-colored: the dark is the cavity's)
    cone(kPartLips | kCarve, H(0, my - 0.07f * mo, lz + 0.06f), (0.018f + 0.09f * mo) * hr, H(side * mw * 1.02f, my + sm - 0.02f * mo, cz + 0.03f), (0.007f + 0.02f * mo) * hr, 0.004f);
  if (mo > 0.06f) {
    ell(kPartMouth | kCarve, H(0, my - 0.06f * mo, lz - 0.12f), V3{0.8f * mw, 0.03f + 0.1f * mo, 0.14f} * hr, 0.01f);
    ell(kPartMouth, H(0, my - 0.06f * mo, lz - 0.34f), V3{0.85f * mw, 0.05f + 0.12f * mo, 0.1f} * hr, 0.f);  // (the back, in shadow)
    ell(kPartTeeth, H(0, my + 0.005f, lz - 0.1f), V3{0.72f * mw, 0.045f, 0.07f} * hr, 0.f);
    ell(kPartTeeth, H(0, my - 0.025f - 0.15f * mo, lz - 0.12f), V3{0.62f * mw, 0.035f, 0.06f} * hr, 0.f);
  }
  // eyes in their sockets: upper lid (blinks) and lower lid, then white, iris, pupil (hard
  // edges; the iris and pupil are painted on in characterColor, these give the cornea's bulge).
  // The lids come first so they can blend into the socket (no ball-in-a-hole edge) without
  // the blend swelling them over the eyeball. (Brows are painted too.)
  for (int side = -1; side <= 1; side += 2) {
    V3 e = H(side * ex, ey, 0.66f);
    const float eo = cp.eyeOpen - 1.f, tilt = 0.55f * cp.eyeTilt;
    // lid plane heights (eye radii; the planes lean forward, so the lid edges cross the
    // front of the eye lower than this): about 0.4 eye radii above and below its center
    float open = 0.64f + 0.3f * eo + 0.45f * fc[kFaceEyes] - 1.35f * blink - 0.08f * old;
    const float lower = 0.58f + 0.15f * eo - 0.22f * std::fmax(fc[kFaceSmile], 0.f) + 0.12f * std::fmax(fc[kFaceEyes], 0.f);  // (a smile pushes the lower lids up)
    out.lidUp = open; out.lidLo = lower;
    // tilt: the lid lines rise (or drop) toward the outer corners
    cap(kPartSkin, e, er * 1.12f * hr, V3{-side * tilt, 1, 0.35f}, open * er * hr, 0.006f);
    cap(kPartSkin, e, er * 1.08f * hr, V3{side * tilt, -1, 0.25f}, lower * er * hr, 0.006f);
  }
  // the gaze (head-local): where they look, both eyes turned in a little to meet there
  const float gx = std::tan(an.gazeX), gy = std::tan(an.gazeY);
  out.gazeX = gx; out.gazeY = gy;
  {
    float *rf = out.rig.face;
    rf[kFaceRigSmile] = fc[kFaceSmile]; rf[kFaceRigOpen] = mo; rf[kFaceRigEyes] = fc[kFaceEyes]; rf[kFaceRigBrowUp] = fc[kFaceBrowUp];
    rf[kFaceRigKnit] = fc[kFaceBrowKnit]; rf[kFaceRigBlink] = blink; rf[kFaceRigGazeX] = an.gazeX; rf[kFaceRigGazeY] = an.gazeY;
  }
  for (int side = -1; side <= 1; side += 2) {
    V3 e = H(side * ex, ey, 0.66f);
    V3 gaze = norm(V3{gx - side * 0.03f, gy, 1.f});
    ball(kPartWhite, e, er * hr, 0.f);
    float ir = 0.5f * er, pr = 0.42f * ir;
    ball(kPartEyes, e + gaze * ((er + 0.08f * er - ir) * hr), ir * hr, 0.f);
    ball(kPartPupil, e + gaze * ((er + 0.1f * er - pr) * hr), pr * hr, 0.f);
  }
  // hair: the cranium grown a little, cut by a tilted plane: the hairline runs from the
  // forehead down past the temples to the nape
  const int hs2 = cp.hairStyle;
  const V3 hairN{0, 1, -0.55f};
  if (hs2 != kHairNone) {
    float g = hs2 == kHairBuzz || hs2 == kHairMohawk ? 1.02f : hs2 == kHairAfro ? 1.38f : hs2 == kHairShort ? 1.045f : 1.065f;
    // Shifted back and up, the shell sinks into the forehead at the front: hair thins out to
    // nothing at the hairline instead of ending in a ledge (the helmet look), thick at the crown.
    V3 c = hs2 == kHairAfro ? H(0, 0.3f, -0.12f) : crC + V3{0, 0.04f, -0.07f - 0.4f * (g - 1.f)} * hr;
    if (hs2 == kHairMohawk) {
      cone(kPartHair, H(0, 0.85f, 0.5f), 0.1f * hr, H(0, 1.25f, -0.1f), 0.13f * hr, 0.03f);
      cone(kPartHair, H(0, 1.25f, -0.1f), 0.13f * hr, H(0, 0.6f, -0.95f), 0.1f * hr, 0.03f);
      g = 1.012f;
    }
    const float hl = 0.7f * (cp.forehead - 1.f);  // (the hairline follows the forehead)
    const bool hatOn = cp.hat != kHatNone;  // (a hat presses the hair flat: no volume under it)
    if (hs2 == kHairAfro && !hatOn) {  // big and round, sitting high: a sphere of hair, its front cut back off the face
      clip(ell(kPartHair, H(0, 0.5f, -0.3f), V3{1.3f, 1.12f, 1.22f} * hr, 0.03f), V3{0, 0.25f, -1.f}, H(0, 0.4f + hl, 0.55f));
      clip(ell(kPartHair, c, crR * 1.12f, 0.006f), hairN, H(0, 0.42f + hl, 0.9f));
    } else
      clip(ell(kPartHair, c, crR * g, 0.006f), hairN, H(0, (hs2 == kHairAfro ? 0.42f : 0.48f) + hl, 0.9f));
    if (!hatOn && (hs2 == kHairShort || hs2 == kHairLong || hs2 == kHairBun || hs2 == kHairPony)) {
      // volume: the hair stands off the crown instead of being painted on the skull
      clip(ell(kPartHair, crC + V3{0, 0.17f, -0.17f} * hr, V3{0.8f, 0.8f, 0.98f} * hr, 0.04f), hairN, H(0, 0.56f + hl, 0.9f));  // (back: it thins out toward the hairline, no ledge)
      if (hs2 == kHairShort)  // a little lift at the front
        clip(ell(kPartHair, H(0.08f, 0.82f + hl, 0.35f), V3{0.55f, 0.28f, 0.42f} * hr, 0.04f), hairN, H(0, 0.5f + hl, 0.9f));
    }
    if (hs2 == kHairLong) {  // down the back to the shoulder blades, a side-swept fringe, and full locks framing the face
      clip(ell(kPartHair, H(0, -0.25f, -0.45f), V3{0.9f, 1.1f, 0.68f} * hr, 0.03f), V3{0, 0, -1}, H(0, 0, -0.1f));
      cone(kPartHair, H(0, -0.6f, -0.55f), 0.66f * hr, V3{0, shoulderY - 0.1f * s, -0.075f * s}, 0.55f * hr, 0.04f);
      if (!hatOn) clip(ell(kPartHair, H(0.15f, 0.62f + hl, 0.58f), V3{0.66f, 0.3f, 0.4f} * hr, 0.03f), norm(V3{-0.35f, 1, 0}), H(0.15f, 0.42f + hl, 0.8f));
      for (int side = -1; side <= 1; side += 2)
        cone(kPartHair, H(side * 0.82f, 0.3f, -0.1f), 0.27f * hr, H(side * 0.86f, -1.3f, -0.38f), 0.17f * hr, 0.04f);
    }
    if (hs2 == kHairBun) ball(kPartHair, H(0, 0.72f, -0.82f), 0.3f * hr, 0.02f);
    if (hs2 == kHairPony) {
      ball(kPartHair, H(0, 0.2f, -1.02f), 0.14f * hr, 0.02f);
      cone(kPartHair, H(0, 0.08f, -1.08f), 0.16f * hr, H(0, -1.4f, -1.22f), 0.07f * hr, 0.02f);
    }
  }
  // hats (kPartHat: the accent color unless colored on their own) and glasses (accent color)
  if (cp.hat == kHatBeanie) {
    clip(ell(kPartHat, crC + V3{0, 0.04f, 0} * hr, crR * 1.13f, 0.008f), V3{0, 1, -0.25f}, H(0, 0.38f, 0.9f));
    ball(kPartHat, H(0, 1.22f, -0.2f), 0.17f * hr, 0.02f);
  } else if (cp.hat == kHatCap) {
    clip(ell(kPartHat, crC + V3{0, 0.03f, 0} * hr, crR * 1.1f, 0.008f), V3{0, 1, -0.12f}, H(0, 0.45f, 0.9f));
    add(kPrimCyl, kPartHat, H(0, 0.48f, 1.02f), 0.55f * hr, norm(V3{0, 1, 0.18f}), 0.04f * hr, 0.01f);  // brim
  } else if (cp.hat == kHatStraw) {  // a wide brim, tipped down at the front; its band is painted (characterColor)
    const float g = hs2 == kHairAfro ? 1.42f : 1.16f;
    clip(ell(kPartHat, crC + V3{0, 0.08f, 0} * hr, crR * g, 0.008f), V3{0, 1, 0.12f}, H(0, 0.4f, 0.9f));
    add(kPrimCyl, kPartHat, H(0, 0.47f, -0.05f), (hs2 == kHairAfro ? 1.9f : 1.6f) * hr, norm(V3{0, 1, 0.12f}), 0.03f * hr, 0.012f);
  }
  if (cp.glasses != kGlassesNone) {
    // in front of the face across the whole frame
    // in front of the face all around the rim (brow, cheekbones and nose differ per face);
    // a gap under a voxel would fuse the frame with the skin
    const float gr = 0.2f;
    float gz = -1e9f;
    for (int k = 0; k < 8; ++k) {
      float a = k * 0.785398f, rr = gr + 0.04f;
      gz = std::fmax(gz, faceZ(ex + rr * std::cos(a), ey + rr * std::sin(a)));
    }
    gz += 0.1f;
    // (chunky on purpose: anything much thinner than the 6 mm bake voxels breaks up into beads,
    // more so tipped against the grid by a nod: the tube at least 4.6 mm)
    const float gt = std::fmax(0.036f * hr, 0.0046f);
    for (int side = -1; side <= 1; side += 2) {
      V3 g = H(side * ex, ey, gz);
      add(kPrimTorus, kPartAccent, g, gr * hr, V3{0, 0, 1}, gt, 0.f);
      if (cp.glasses == kGlassesShades) add(kPrimCyl, kPartPupil, g, gr * hr, V3{0, 0, 1}, 0.035f * hr, 0.f);
      // temple arms: out to the side of the head, then back to the ear (outside the skin all the way)
      V3 hinge = H(side * (0.84f + 0.08f * std::fmax(cp.cheeks - 1.f, 0.f)), ey + 0.02f, std::fmin(gz - 0.15f, 0.45f));  // (outside wide cheekbones)
      cone(kPartAccent, H(side * (ex + gr), ey, gz), gt * 0.95f, hinge, gt * 1.05f, 0.f);  // (as thin as the rim where they meet: no lump)
      cone(kPartAccent, hinge, gt * 1.05f, H(side * 0.83f, ey + 0.03f, -0.12f), gt * 0.95f, 0.f);
    }
    cone(kPartAccent, H(-(ex - gr), ey + 0.04f, gz), gt * 0.95f, H(ex - gr, ey + 0.04f, gz), gt * 0.95f, 0.f);
  }

  // nodding (the head about the top of the neck), then bowing (the upper body about the hips): turn
  // the shapes about x (forward tips down). Points, axes and normals turn; ellipsoids pitch about
  // their centers
  V3 headC = head;
  auto turn = [&](int from, float a, V3 pv, int skip) {
    if (std::fabs(a) < 1e-4f) return;
    const float ca = std::cos(a), sa = std::sin(a);
    auto rot = [&](V3 v) { return V3{v.x, v.y * ca - v.z * sa, v.y * sa + v.z * ca}; };
    auto pt = [&](V3 p) { return pv + rot(p - pv); };
    for (int i = from; i < n; ++i) {
      if (i == skip) continue;
      CharPrim &c = out.prims[i];
      c.a = pt(c.a);
      if (c.type == kPrimRoundCone || c.type == kPrimSphere) c.b = pt(c.b);
      else if (c.type != kPrimEllipsoid) c.b = rot(c.b);
      else c.rb = std::sin(std::asin(c.rb) + a);  // (pitched about its center)
      c.cn = rot(c.cn);
    }
    headC = pt(headC);
    if (out.lanternLit && from == torsoStart) out.lantern = pt(out.lantern);
    if (from == torsoStart) {
      for (V3 &h : out.hand) h = pt(h);
      for (int k = 0; k < 2; ++k) for (V3 *r : {&out.rig.sh[k], &out.rig.el[k], &out.rig.wr[k], &out.rig.hand[k]}) *r = pt(*r);
      for (V3 &d : out.rig.across) d = rot(d);  // (a direction: turned, not moved)
    }
  };
  turn(headStart, nod, H(0, -0.62f, -0.2f), -1);
  turn(torsoStart, bow, V3{0, hipY, -0.02f * s}, skirtAt);
  out.browLift = 0.1f * fc[kFaceBrowUp]; out.browKnit = 0.08f * fc[kFaceBrowKnit]; out.headPitch = nod + bow;
  out.rig.hipY = hipY; out.rig.hipY0 = thigh + shin + ankleH - 0.02f * s; out.rig.bow = bow; out.rig.nod = nod;
  out.count = n;
  out.head = headC; out.headR = hr;
  out.eyeX = ex; out.eyeY = ey; out.eyeR = er; out.eyeTilt = 0.55f * cp.eyeTilt;
  out.bow = bow; out.bowY = hipY; out.bowZ = -0.02f * s; out.waistY = waistY; out.waistW = 0.128f * w * cp.waist * s;
  out.style = cp.top | (cp.bottom << 4) | (cp.hat << 8); out.shoulderY = shoulderY; out.chestY = chestY;
  out.browX = ex - 0.15f; out.browW = cp.brows > 0.05f ? (0.07f - 0.006f * f) * cp.brows : 0.f;
  out.browArc = (0.1f + 0.04f * f) * std::pow(std::fmax(cp.browArch, 0.f), 1.6f);  // 0 straight .. 3x the default arch
}

// Grid for a pose: tight bounds plus a margin for the field around the surface,
// coarser voxels if a huge character would overflow maxVoxels. Also fills each
// primitive's bounding sphere (for the bake's culling and characterNear).
struct CharGridPlan { V3 lo, hi; float voxel; int nx, ny, nz; };
#ifndef PVC_CHAR_VOXEL
#define PVC_CHAR_VOXEL 0.006f
#endif
inline CharGridPlan planCharGrid(const CharPose &pose, float voxel, sycl::float4 *bounds, size_t maxVoxels) {
  V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
  for (int i = 0; i < pose.count; ++i) {
    const CharPrim &c = pose.prims[i];
    V3 r{c.ra, c.ra, c.ra};
    lo = vmin(lo, c.a - r); hi = vmax(hi, c.a + r);
    V3 bc = c.a; float br = c.ra;
    if (c.type == kPrimRoundCone) { bc = (c.a + c.b) * 0.5f; br = len(c.b - c.a) * 0.5f + std::fmax(c.ra, c.rb); }
    if (c.type == kPrimTorus || c.type == kPrimCyl) br = c.ra + c.rb;
    bounds[i] = sycl::float4{bc.x, bc.y, bc.z, br};
    if (c.type == kPrimRoundCone) { V3 r2{c.rb, c.rb, c.rb}; lo = vmin(lo, c.b - r2); hi = vmax(hi, c.b + r2); }
    if (c.type == kPrimTorus || c.type == kPrimCyl) { float e = c.ra + c.rb; lo = vmin(lo, c.a - V3{e, e, e}); hi = vmax(hi, c.a + V3{e, e, e}); }
  }
  const float pad = 0.03f;
  CharGridPlan g;
  g.lo = lo - V3{pad, pad, pad}; hi = hi + V3{pad, pad, pad};
  V3 ext = hi - g.lo;
  for (;;) {
    g.nx = int(std::ceil(ext.x / voxel)) + 1; g.ny = int(std::ceil(ext.y / voxel)) + 1; g.nz = int(std::ceil(ext.z / voxel)) + 1;
    if (size_t(g.nx) * g.ny * g.nz <= maxVoxels) break;
    voxel *= 1.15f;
  }
  g.voxel = voxel;
  g.hi = g.lo + V3{float(g.nx - 1), float(g.ny - 1), float(g.nz - 1)} * voxel;
  return g;
}
// One voxel of the bake: the same blend as characterAnalytic, but the grid only
// keeps distances up to kCharClamp, so a shape whose bounding sphere is further than
// the current distance + its blend radius can't change the stored value: skip it.
// Bakes with a work-group per brick of voxels: the group first lists, in order, the
// primitives that can reach any of its voxels (one lane per primitive, one prefix
// scan), then each voxel loops over only those. Same test as charBakeVoxel's
// per-voxel skip (a primitive matters within kCharClamp + its blend), so the result
// is identical; most bricks see a handful of the ~100-160 primitives.
constexpr int kCharBakeWG = 256;  // >= kMaxCharPrims
static_assert(kCharBakeWG >= kMaxCharPrims, "one lane per primitive");
template <typename Group>
static inline int charCullGroup(Group g, int lane, V3 q, bool valid, const CharPrim *prims, const sycl::float4 *bounds, int count, int *list) {
  using sycl::minimum; using sycl::maximum;
  V3 lo = valid ? q : V3{1e30f, 1e30f, 1e30f}, hi = valid ? q : V3{-1e30f, -1e30f, -1e30f};
  lo = {sycl::reduce_over_group(g, lo.x, minimum<float>()), sycl::reduce_over_group(g, lo.y, minimum<float>()), sycl::reduce_over_group(g, lo.z, minimum<float>())};
  hi = {sycl::reduce_over_group(g, hi.x, maximum<float>()), sycl::reduce_over_group(g, hi.y, maximum<float>()), sycl::reduce_over_group(g, hi.z, maximum<float>())};
  const V3 c = (lo + hi) * 0.5f;
  const float h = len(hi - lo) * 0.5f;
  bool keep = false;
  if (lane < count && hi.x >= lo.x) {
    sycl::float4 b = bounds[lane];
    keep = len(c - V3{b.x(), b.y(), b.z()}) - b.w() - h <= kCharClamp + prims[lane].k;
#ifdef PVC_BAKE_NOCULL  // A/B: every primitive (the old per-voxel loop's work)
    keep = true;
#endif
  }
  int pos = sycl::exclusive_scan_over_group(g, keep ? 1 : 0, sycl::plus<int>());
  int n = sycl::reduce_over_group(g, keep ? 1 : 0, sycl::plus<int>());
  if (keep) list[pos] = lane;
  sycl::group_barrier(g);
  return n;
}
static inline sycl::half charBakeVoxelList(const CharPrim *prims, const sycl::float4 *bounds, const int *list, int n, V3 q) {
  float d = kCharClamp;
#pragma unroll 1
  for (int k = 0; k < n; ++k) {
    const int i = list[k];
    sycl::float4 b = bounds[i];
    float lb = len(q - V3{b.x(), b.y(), b.z()}) - b.w();
    const CharPrim c = prims[i];
    bool carve = c.part & kCarve;
    if (carve ? lb > c.k - d : lb > d + c.k) continue;
    float di = charPrimDist(c, q);
    d = carve ? -smin(-d, di, c.k) : smin(d, di, c.k);
  }
  return sycl::half(sycl::clamp(d, -kCharClamp, kCharClamp));
}

static inline sycl::half charBakeVoxel(const CharPrim *prims, const sycl::float4 *bounds, int count, V3 q) {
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
  return sycl::half(sycl::clamp(d, -kCharClamp, kCharClamp));
}
// What the renderer needs to know about a baked pose.
inline CharacterSDF charSDF(const CharGridPlan &g, const CharPose &pose, const CharacterParams &cp, float yaw, V3 pos, bool visible,
                            const sycl::half *grid, const CharPrim *prims, const sycl::float4 *bounds) {
  CharacterSDF out{};
  out.pos = pos; out.cosY = std::cos(yaw); out.sinY = std::sin(yaw);
  out.visible = visible ? 1 : 0; out.count = pose.count;
  out.lo = g.lo; out.hi = g.hi; out.voxel = g.voxel;
  out.nx = g.nx; out.ny = g.ny; out.nz = g.nz;
  out.grid = grid; out.prims = prims; out.bounds = bounds;
  partColors(cp, out.colors);
  out.head = pose.head; out.headR = pose.headR;
  out.browX = pose.browX; out.browW = pose.browW; out.browArc = pose.browArc;
  out.browLift = pose.browLift; out.browKnit = pose.browKnit;
  out.headSin = std::sin(pose.headPitch); out.headCos1 = std::cos(pose.headPitch) - 1.f;
  out.eyeX = pose.eyeX; out.eyeY = pose.eyeY; out.eyeR = pose.eyeR; out.lidUp = pose.lidUp; out.lidLo = pose.lidLo; out.eyeTilt = pose.eyeTilt;
  out.gazeX = pose.gazeX; out.gazeY = pose.gazeY;
  out.freckles = cp.freckles; out.blush = cp.blush; out.mole = float(cp.mole);
  out.bowSin = std::sin(pose.bow); out.bowCos1 = std::cos(pose.bow) - 1.f; out.bowY = pose.bowY; out.bowZ = pose.bowZ;
  out.waistY = pose.waistY; out.waistW = pose.waistW; out.style = pose.style; out.shoulderY = pose.shoulderY; out.chestY = pose.chestY;
  out.prevPos = pos; out.prevCosY = out.cosY; out.prevSinY = out.sinY;  // no motion unless the caller knows better
  return out;
}

// Per-frame GPU bake of the player's posed character into its distance grid.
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
    const CharGridPlan g = planCharGrid(pose, PVC_CHAR_VOXEL, boundsRing_[ring_], kMaxVoxels);  // 6 mm: fine enough for fingers and lips
    q_.memcpy(prims_, stage(pose.prims, sizeof(CharPrim) * pose.count), sizeof(CharPrim) * pose.count);  // (pinned: async)
    q_.memcpy(bounds_, stage(boundsRing_[ring_], sizeof(sycl::float4) * pose.count), sizeof(sycl::float4) * pose.count);
    ring_ = (ring_ + 1) % kRing;
    sycl::half *grid = grid_; const CharPrim *prims = prims_; const sycl::float4 *bounds = bounds_; int count = pose.count;
    const V3 lo = g.lo; const float voxel = g.voxel; const int nx = g.nx, ny = g.ny;
    lastVoxels_ = long(g.nx) * g.ny * g.nz;
    const int nz = g.nz;
    // bricks of 8x8x4 voxels (x fastest), one work-group each
    auto up = [](int v, int m) { return size_t((v + m - 1) / m * m); };
    sycl::nd_range<3> r{{up(nz, 4), up(ny, 8), up(nx, 8)}, {4, 8, 8}};
    lastEv_ = q_.submit([&](sycl::handler &h) {
      sycl::local_accessor<int, 1> list(kCharBakeWG, h);
      h.parallel_for(r, [=](sycl::nd_item<3> it) {
        int z = int(it.get_global_id(0)), y = int(it.get_global_id(1)), x = int(it.get_global_id(2));
        const bool valid = x < nx && y < ny && z < nz;
        const V3 q = lo + V3{float(x), float(y), float(z)} * voxel;
        int n = charCullGroup(it.get_group(), int(it.get_local_linear_id()), q, valid, prims, bounds, count,
                              list.get_multi_ptr<sycl::access::decorated::no>().get());
        if (valid) grid[(size_t(z) * ny + y) * nx + x] = charBakeVoxelList(prims, bounds, list.get_multi_ptr<sycl::access::decorated::no>().get(), n, q);
      });
    });
    return charSDF(g, pose, cp, yaw, pos, visible, grid_, prims_, bounds_);
  }

  sycl::event lastEvent() const { return lastEv_; }  // the last bake (for GPU timing)
  long lastVoxels() const { return lastVoxels_; }

 private:
  sycl::event lastEv_;
  long lastVoxels_ = 0;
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
    {"sex", &CharacterParams::sex}, {"age", &CharacterParams::age}, {"height", &CharacterParams::height}, {"build", &CharacterParams::build}, {"shoulders", &CharacterParams::shoulders},
    {"hips", &CharacterParams::hips}, {"belly", &CharacterParams::belly}, {"head", &CharacterParams::headSize},
    {"arms", &CharacterParams::armLength}, {"legs", &CharacterParams::legLength}, {"eyesize", &CharacterParams::eyeSize},
    {"eyespacing", &CharacterParams::eyeSpacing}, {"brows", &CharacterParams::brows}, {"nose", &CharacterParams::noseSize},
    {"ears", &CharacterParams::earSize}, {"mouth", &CharacterParams::mouthWidth}, {"smile", &CharacterParams::smile},
    {"jaw", &CharacterParams::jaw}, {"chin", &CharacterParams::chin},
    {"muscle", &CharacterParams::muscle}, {"chest", &CharacterParams::chest}, {"waist", &CharacterParams::waist},
    {"thighs", &CharacterParams::thighs}, {"torso", &CharacterParams::torso}, {"neck", &CharacterParams::neck},
    {"necklength", &CharacterParams::neckLength}, {"hands", &CharacterParams::hands}, {"feet", &CharacterParams::feet},
    {"eyetilt", &CharacterParams::eyeTilt}, {"eyeopen", &CharacterParams::eyeOpen}, {"browarch", &CharacterParams::browArch},
    {"forehead", &CharacterParams::forehead}, {"cheeks", &CharacterParams::cheeks}, {"nosebridge", &CharacterParams::noseBridge},
    {"nosewidth", &CharacterParams::noseWidth}, {"nosetip", &CharacterParams::noseTip}, {"lips", &CharacterParams::lips},
    {"weight", &CharacterParams::weight}, {"freckles", &CharacterParams::freckles}, {"blush", &CharacterParams::blush},
    {"bustlift", &CharacterParams::bustLift}, {"bustspacing", &CharacterParams::bustSpacing}, {"bustheight", &CharacterParams::bustHeight},
    {"bustshape", &CharacterParams::bustShape}, {"bustfull", &CharacterParams::bustFull}, {"pecs", &CharacterParams::pecs},
    {"vshape", &CharacterParams::vshape}, {"seat", &CharacterParams::seat}, {"upperarms", &CharacterParams::upperArms},
    {"calves", &CharacterParams::calves}, {"knees", &CharacterParams::knees},
    {"headshape", &CharacterParams::headShape}, {"cheekfull", &CharacterParams::cheekFull}, {"chinheight", &CharacterParams::chinHeight},
    {"earsout", &CharacterParams::earsOut}, {"earpoint", &CharacterParams::earPoint}, {"eyeheight", &CharacterParams::eyeHeight},
    {"eyebags", &CharacterParams::eyeBags}, {"browheight", &CharacterParams::browHeight}, {"nostrils", &CharacterParams::nostrils},
    {"cupidbow", &CharacterParams::cupidBow}, {"back", &CharacterParams::back}, {"forearms", &CharacterParams::forearms},
    {"fingers", &CharacterParams::fingers}, {"ankles", &CharacterParams::ankles}};
static const CharKeyI kCharInts[] = {
    {"hair", &CharacterParams::hairStyle, kNumHair}, {"facialhair", &CharacterParams::facialHair, kNumFace},
    {"hat", &CharacterParams::hat, kNumHat}, {"glasses", &CharacterParams::glasses, kNumGlasses},
    {"top", &CharacterParams::top, kNumTop}, {"bottom", &CharacterParams::bottom, kNumBottom}, {"shoes", &CharacterParams::shoes, kNumShoe},
    {"mole", &CharacterParams::mole, kNumMole}, {"asmade", &CharacterParams::asMade, 2}};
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
  for (int k = 0; k < CharacterParams::kTints; ++k)
    if (c.modelTint[k].x >= 0.f) fprintf(f, "tint%d %.4f %.4f %.4f\n", k + 1, c.modelTint[k].x, c.modelTint[k].y, c.modelTint[k].z);
  for (int s = 0; s < kNumWear; ++s)  // (by name: a save still loads if the catalogue changes)
    if (const WearItem *it = wardrobe().item(s, c.wear[s])) fprintf(f, "wear_%s %s\n", kWearKey[s], it->name.c_str());
  for (int s = 0; s < kNumShape; ++s)
    if (const WearItem *it = wardrobe().item(kNumWear + s, c.shape[s])) fprintf(f, "shape_%s %s %.3f\n", kShapeKey[s], it->name.c_str(), c.shapeAmt[s]);
  fclose(f);
  return true;
}

// A "wear_<slot> <name>" line: the item of that name (an unknown name: the basic choice)
inline bool setWearKey(CharacterParams &c, const char *key, const char *rest) {
  char name[256]; float amt = 1.f;
  if (!strncmp(key, "shape_", 6)) {  // "shape_<slot> <name> <strength>"
    if (sscanf(rest, "%255s %f", name, &amt) < 1) return false;
    for (int s = 0; s < kNumShape; ++s)
      if (!strcmp(key + 6, kShapeKey[s])) { c.shape[s] = wardrobe().find(kNumWear + s, name); c.shapeAmt[s] = std::fmin(std::fmax(amt, 0.f), 1.f); return true; }
    return false;
  }
  if (strncmp(key, "wear_", 5)) return false;
  if (sscanf(rest, "%255s", name) != 1) return false;
  if (!strcmp(key + 5, "body")) {  // (older saves: horns, wings and tails were all "body")
    const int s = bodyPartSlot(name); c.wear[s] = wardrobe().find(s, name); return true;
  }
  for (int s = 0; s < kNumWear; ++s) if (!strcmp(key + 5, kWearKey[s])) { c.wear[s] = wardrobe().find(s, name); return true; }
  return false;
}
// One "key value" line of a character file (as loadCharacter reads it): false if the key is unknown
inline bool setCharacterKey(CharacterParams &c, const std::string &line) {
  char key[32]; float v; int iv;
  if (sscanf(line.c_str(), "%31s", key) != 1) return false;
  const char *rest = line.c_str() + strlen(key);
  for (auto &e : kCharFloats) if (!strcmp(key, e.k) && sscanf(rest, "%f", &v) == 1) { c.*e.p = v; return true; }
  for (auto &e : kCharInts) if (!strcmp(key, e.k) && sscanf(rest, "%d", &iv) == 1) { c.*e.p = std::min(std::max(iv, 0), e.n - 1); return true; }
  V3 col;
  if (!strncmp(key, "tint", 4) && key[4] >= '1' && key[4] < '1' + CharacterParams::kTints && !key[5] && sscanf(rest, "%f %f %f", &col.x, &col.y, &col.z) == 3) {
    c.modelTint[key[4] - '1'] = col; return true;
  }
  return setWearKey(c, key, rest);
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
    if (!strncmp(key, "tint", 4) && key[4] >= '1' && key[4] < '1' + CharacterParams::kTints && !key[5] && sscanf(rest, "%f %f %f", &col.x, &col.y, &col.z) == 3)
      c.modelTint[key[4] - '1'] = col;
    setWearKey(c, key, rest);
    // files from before the clothing styles: "shoes" was the shoe color
    if (!strcmp(key, "shoes") && sscanf(rest, "%f %f %f", &col.x, &col.y, &col.z) == 3) { c.colors[kPartShoes] = col; c.shoes = kShoeSneaker; }
  }
  fclose(f);
  return true;
}
