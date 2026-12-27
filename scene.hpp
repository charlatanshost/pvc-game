// Scene description and shading shared by every render path:
// SDF world, materials, sky/sun, RNG, camera, and the single-kernel
// ("megakernel") raymarch / path-trace functions.
#pragma once
#include "vecmath.hpp"
#include "mesh.hpp"
#include "bake.hpp"
#include "human.hpp"
#include "terrain.hpp"
#include "sky.hpp"

// ---- dynamic world state, resident on the GPU ------------------------------
// One device_global holds everything the SDF world needs beyond constants:
// baked mesh props now, game objects later. The host updates it with a single
// q.memcpy(gWorld, ...) per change; kernels read it with no extra arguments.
// ---- SDF character ----------------------------------------------------------
// A character is a list of primitives in world space, rebuilt by the host
// every frame from the customization parameters and the animation pose (see
// character.hpp), and smoothly blended together on the GPU. Each primitive
// belongs to a part (skin, shirt, ...) that picks its color.
// The first 6 parts and kPartAccent take their colors from the customization;
// the rest are derived from them (see partColors in character.hpp).
enum CharPart { kPartSkin, kPartShirt, kPartPants, kPartShoes, kPartHair, kPartEyes,
                kPartWhite, kPartPupil, kPartLips, kPartSole, kPartAccent, kPartMouth,
                kPartWood, kPartMetal, kPartStraw, kPartLeaf,  // work tools (character.hpp work poses); the harvest
                kPartHat,  // a hat: the accent color, a straw hat straw; the player's, their wardrobe's (CharacterParams::hatColor)
                kPartTeeth,  // seen when the mouth opens
                kNumParts };
enum CharPrimType { kPrimRoundCone = 0, kPrimCap = 1, kPrimSphere = 2, kPrimTorus = 3, kPrimCyl = 4, kPrimEllipsoid = 5 };
// CharPrim::part packs: bits 0-7 the part; bits 8-15 a second part used past
// `split` along a round cone's axis (0 at a, 1 at b), for sleeves and waistlines;
// bit 16 = carve (subtracted from the body instead of added: the mouth).
constexpr int kPartSplit = 8, kCarve = 1 << 16;
struct CharPrim {
  V3 a; float ra;   // round cone: endpoints and radii. cap: sphere center a, radius ra,
  V3 b; float rb;   //   kept where dot(p - a, b) >= rb (b = unit plane normal).
                    // torus: center a, unit axis b, radii ra (ring) rb (tube).
                    // cylinder: center a, unit axis b, radius ra, half length rb.
                    // ellipsoid: center a, radii b (axis-aligned in character space, then pitched
                    //   forward about x by asin(rb): nodding heads, bows), ra = largest radius.
  int type, part;
  float k;          // smooth-union radius with the rest of the body (0 = hard edge)
  float split;      // see `part` (may be past 1: the cone's rounded end; 1e9 = none)
  V3 cn; float co;  // optional clip plane: keep where dot(p - a, cn) >= co (cn = 0: none). Hairlines, beards, lids.
};
constexpr int kMaxCharPrims = 160;
// What the renderer sees of the character: an axis-aligned grid in character
// space, re-baked from the primitives on the GPU every frame (see
// character.hpp), plus the primitives themselves for exact normals and colors
// at hit points.
struct CharacterSDF {
  V3 pos; float cosY;          // feet position, facing
  float sinY; int visible, count, _p0;
  V3 lo; float voxel;          // grid min corner (character space)
  V3 hi; float _p1;            // grid max corner: everything lies inside
  int nx, ny, nz, _p2;
  const sycl::half *grid;      // nx*ny*nz distances, clamped to +-kCharClamp
  const CharPrim *prims;       // character space
  const sycl::float4 *bounds;  // per primitive: bounding sphere (center, radius), character space
  V3 colors[kNumParts];
  V3 head; float headR;        // skull center and head unit (character space), for skin coloring
  float browX, browW, browArc, browLift;  // painted brows (head units): inner end x, half height (0: none), arch height; raised
  V3 prevPos; float prevCosY;  // last frame's feet position and facing (motion vectors for the denoiser and upscaler)
  float prevSinY, browKnit;    // brows: inner ends lowered (head units; - raised)
  float headSin, headCos1;     // the head tipped forward (nodding, bowing): sin, cos - 1 (zero: upright)
  // painted detail: the eyes (head units: center x and y, radius; lid plane heights in eye radii; tilt),
  // the torso's bow (about y, z), the waist (height, half width) and the garment styles (top | bottom << 4)
  float eyeX, eyeY, eyeR, lidUp;
  float lidLo, eyeTilt, bowSin, bowCos1;
  float bowY, bowZ, waistY, waistW;
  int style; float shoulderY, chestY, mole;  // (style: top | bottom << 4 | hat << 8; mole: kMole, as a float)
  float gazeX, gazeY, freckles, blush;      // where the eyes look (head-local direction: x and y over z); skin detail (0..1)
};
constexpr float kCharClamp = 0.25f;
// NPCs (npc.hpp): the visible ones, nearest first, and a sphere around all of
// them so rays far from the crowd skip it with one test.
constexpr int kMaxNpcs = 28;       // drawn at once (the nearest; a ray's NPC mask is 32 bits)
constexpr int kMaxVillagers = 64;  // living on the island (npc.hpp simulates them all)
struct alignas(16) NpcBound { V3 c; float r; int n, _p[3]; };

// An instance of a baked SDF in the world. kind 1: drawn as SDF and solid
// ("prop"); kind 2: collision proxy for a triangle-traced model (never drawn).
enum PropKind { kPropRender = 1, kPropCollide = 2 };
struct PropInstance { V3 pos; float scale, cosY, sinY, radius; int bake, kind; };  // radius: world bounding sphere
constexpr int kMaxBakes = 16, kMaxProps = 64;
constexpr int kOrbGrid = 5, kOrbs = kOrbGrid * kOrbGrid;
// Small lights the path tracer samples directly (next-event estimation), so they
// light their surroundings without noise. orb >= 0: collectible orb #orb (moves,
// gone when collected); -2: the gallery's orbiting red sphere; -1: a lamp (a bulb,
// on a post when postY < pos.y), drawn analytically and lit by sky.lamps; -3: lit on its
// own schedule (lantern night, your home); -4: the cooking fire (flickers, drawn as flames,
// burns by day too: fireFlicker); -5: an enchanted lamp (always lit, like -3, its bulb dimmed to
// kEnchGlowMax so its colour shows).
struct PointLight { V3 pos; float radius; V3 emit; int orb; float postY, _p[3]; };
#ifndef PVC_MAX_LIGHTS
#define PVC_MAX_LIGHTS 160
#endif
constexpr int kMaxLights = PVC_MAX_LIGHTS;  // (culled per frame to the near ones: WorldState::near)
// An errand item lying on the ground (errand.hpp, fetch errands).
// Small things on the ground: the errand item and the plants to pick nearest the player
// (errand.hpp, forage.hpp). The host uploads the list when it changes.
constexpr int kMaxItems = 48, kTrampleN = 64;
constexpr float kTrampleTexel = 0.5f;  // the grass trample mask: kTrampleN^2 texels of this size (m)
struct ItemState {
  V3 pos; float cosY, sinY;  // on the ground; its yaw
  int kind; float scale;     // shape (itemShape); times life size (kItemScale, kPlantScale)
  float amt;                 // how much of it there is (the work things: growth, logs, fish)
  float bound;               // its bounding sphere's radius (m; centered kItemCenterU * scale up): itemBound
};
struct ItemsState {
  int n; float trampleX0, trampleZ0; int _p0;  // items it[0, n); the mask's corner
  V3 c; float r;                               // a sphere around all of them: rays that miss it skip the list
  int petLook[4];                              // your pets' coats (pet.hpp): the dog's color and markings, the cat's
  ItemState it[kMaxItems];
  uint32_t trample[kTrampleN * kTrampleN / 32];  // bit: no grass blades in this texel (around the items, so they show)
};
// Decks to walk on (the jetties, scene.hpp shape 36): flat boxes in the collision world only (game.hpp
// collideDist), so the player and the villagers stand on them. Drawn as items; nothing here costs the render.
constexpr int kMaxDecks = 4;
struct Deck { V3 c; float ux; float uz, hl, hw, _p; };  // the top's center; along (ux, 0, uz): half length hl, half width hw
struct Decks { int n, _p[3]; Deck d[kMaxDecks]; };
// Solid boxes (the fences, lamp posts and arbors in your yard): in the collision world only, like the decks,
// so the player and the villagers walk round them. Drawn as items.
constexpr int kMaxSolids = 40;
struct Solid { V3 c; float ux; float uz, hx, hy, hz; };  // the box's center; along (ux, 0, uz): half length hx; half height hy, half width hz
struct Solids { int n, _p[3]; Solid s[kMaxSolids]; };
#include "footprints.hpp"  // SnowPrints: footprints in the snow near the player
struct WorldState {
  BakedSDFView bakes[kMaxBakes];   // one per distinct baked model (res 0 = unused)
  PropInstance props[kMaxProps];   // instances: all kPropRender first, then kPropCollide
  int nProps, nRender;             // props[0, nRender) are drawn; the rest only collide
  uint32_t orbAlive;               // game objectives: bit k = orb k not yet collected
  CharacterSDF character;          // the player
  int open, fireLight;             // 1: open world (terrain, water, trees) instead of the gallery; the cooking fire's light (-1: none)
  int playerPass, _p0;             // 1: the player is drawn by the character passes (charMarch), not scene()
  HumanView humans[kHumanSlots];  // (static_assert below: room for every drawn villager)   // MakeHuman bodies (human.hpp; on: instead of an SDF figure): [0] the player's, then villagers'
  int humanN, _phu;                // (slots in use)
  TerrainView terrain;             // open world only
  SkyState sky;                    // sun/moon light, sky table, fog (updated every frame)
  V3 orbOrigin; float orbSpacing;  // collectible orbs: a kOrbGrid^2 lattice around orbOrigin
  float orbRadius;
  int houseLight0, houseLightN, _p1;  // the lanterns inside the villagers' houses: lights[houseLight0, +houseLightN)
  float orbBaseY[kOrbs];           // each orb's resting height
  PointLight lights[kMaxLights];   // lamps first: lights[0, nLamps)
  int nLights, nLamps;
  int lamp0, homeLight;             // lights before lamp0 are skipped (lantern night's, while it isn't on); your home's lantern (-1: none)
  int nNear;                        // the lights near enough the camera to light what's seen: lights[near[0, nNear)]
  uint8_t near[kMaxLights];         // (ascending; set per frame by main.cpp lightMask; lamp0 still applies)
  // your home's inside, as a box (light picking: its walls hide the lights on the other side)
  V3 homeC; float homeHW;          // floor center; half width along homeSide
  V3 homeSide; float homeHD;       // half depth along homeOut
  V3 homeOut; float homeH;         // height to the ridge
  float homeWX, homeWZ, homeWHW, homeWHD;  // its wing's inside (the home designer): middle along homeSide, homeOut; half sizes (0: none)
  float homePX, homePZ, homePHW, homePHD;  // its porch's deck, the same way (no grass through it)
  // its upper floor (house stage 4): the floor's top above homeC (0: none; above it the lantern lights[homeLight + 1]
  // is picked, below it lights[homeLight]); its stairs' slope (collision only: over the steps' edges, from rampA on
  // the floor to rampB at the top, rampHW to either side)
  float homeUpY, rampHW; int rampOn, _p2;
  V3 rampA; float _p3;
  V3 rampB; float _p4;
  // NPCs (npc.hpp); npcBound and npcs are adjacent: the host uploads both in one copy
  NpcBound npcBound;               // NPCs: npcs[0, npcBound.n) are drawn
  CharacterSDF npcs[kMaxNpcs];
  ItemsState items;                // small things on the ground: the errand item, plants to pick
  SnowPrints prints;               // footprints in the snow (the host uploads the header, the cells and p[0, n))
  Decks decks;                     // the jetties' decks (collision only)
  Solids solids;                   // your yard's fences, lamp posts and arbors (collision only)
};
namespace syclex = sycl::ext::oneapi::experimental;
inline syclex::device_global<WorldState> gWorld;

// world point -> prop-local point (inverse of: rotate by yaw, scale, translate)
static inline V3 propLocal(const PropInstance &in, V3 p) {
  V3 d = (p - in.pos) * (1.f / in.scale);
  return {in.cosY * d.x - in.sinY * d.z, d.y, in.sinY * d.x + in.cosY * d.z};
}
// Distance to the nearest baked instance of `kind` if it is closer than dBest
// (else dBest and idx = -1). The bounding-sphere test is a lower bound, so
// most scene() evaluations skip an instance without touching its grid.
static inline float propsDistance(V3 p, float dBest, int &idx, int kind = kPropRender) {
  const WorldState &w = gWorld.get();
  float d = dBest; idx = -1;
  const int first = kind == kPropRender ? 0 : w.nRender, last = kind == kPropRender ? w.nRender : w.nProps;
  for (int i = first; i < last; ++i) {
    const PropInstance in = w.props[i];
    float lb = len(p - in.pos) - in.radius;
    if (lb >= d) continue;
    float di = bakedDistance(w.bakes[in.bake], propLocal(in, p), kind == kPropRender ? 2.f : 6.f) * in.scale;
    if (di < d) { d = di; idx = i; }
  }
  return d;
}

struct Camera {
  V3 pos; float yaw, pitch;
  float focalAdj;  // the field of view (settings, Controls): the focal length less 1.5 (0, as {pos, yaw, pitch} leaves it: the usual 67 degrees)
  bool operator==(const Camera &o) const {
    return pos.x == o.pos.x && pos.y == o.pos.y && pos.z == o.pos.z && yaw == o.yaw && pitch == o.pitch && focalAdj == o.focalAdj;
  }
};
static inline float camFocal(const Camera &c) { return 1.5f + c.focalAdj; }

// ---- RNG (PCG hash) --------------------------------------------------------
static inline uint32_t pcg(uint32_t v) {
  uint32_t s = v * 747796405u + 2891336453u;
  uint32_t w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
  return (w >> 22u) ^ w;
}
struct Rng {
  uint32_t s;
  float next() { s = pcg(s); return (s >> 8) * (1.f / 16777216.f); }
};
static inline V3 randUnitSphere(Rng &r) {
  float z = 2.f * r.next() - 1.f, a = 6.2831853f * r.next(), rr = sycl::sqrt(1.f - z * z);
  return {rr * sycl::cos(a), rr * sycl::sin(a), z};
}
static inline V3 cosineSample(V3 n, Rng &r) {
  float u1 = r.next(), u2 = r.next();
  float rr = sycl::sqrt(u1), phi = 6.2831853f * u2;
  V3 t = sycl::fabs(n.x) > 0.5f ? V3{0, 1, 0} : V3{1, 0, 0};
  V3 b1 = norm(cross(t, n)), b2 = cross(n, b1);
  return norm(b1 * (rr * sycl::cos(phi)) + b2 * (rr * sycl::sin(phi)) + n * sycl::sqrt(1.f - u1));
}

// ---- scene -----------------------------------------------------------------
static inline float sdBox(V3 p, V3 b) {
  V3 q{sycl::fabs(p.x) - b.x, sycl::fabs(p.y) - b.y, sycl::fabs(p.z) - b.z};
  V3 m{sycl::fmax(q.x, 0.f), sycl::fmax(q.y, 0.f), sycl::fmax(q.z, 0.f)};
  return len(m) + sycl::fmin(sycl::fmax(q.x, sycl::fmax(q.y, q.z)), 0.f);
}

// Round cone between a (radius r1) and b (radius r2): exact distance (Inigo Quilez).
static inline float sdRoundCone(V3 p, V3 a, V3 b, float r1, float r2) {
  V3 ba = b - a;
  float l2 = dot(ba, ba), rr = r1 - r2, a2 = l2 - rr * rr, il2 = 1.f / l2;
  V3 pa = p - a;
  float y = dot(pa, ba), z = y - l2;
  V3 xv = pa * l2 - ba * y;
  float x2 = dot(xv, xv), y2 = y * y * l2, z2 = z * z * l2;
  float k = (rr > 0.f ? 1.f : rr < 0.f ? -1.f : 0.f) * rr * rr * x2;
  if ((z > 0.f ? 1.f : z < 0.f ? -1.f : 0.f) * a2 * z2 > k) return sycl::sqrt(x2 + z2) * il2 - r2;
  if ((y > 0.f ? 1.f : y < 0.f ? -1.f : 0.f) * a2 * y2 < k) return sycl::sqrt(x2 + y2) * il2 - r1;
  return (sycl::sqrt(x2 * a2 * il2) + y * rr) * il2 - r1;
}
static inline float smin(float a, float b, float k) {
  if (k <= 0.f) return sycl::fmin(a, b);
  float h = sycl::fmax(k - sycl::fabs(a - b), 0.f) / k;
  return sycl::fmin(a, b) - h * h * k * 0.25f;
}
static inline float charPrimShape(const CharPrim &c, V3 p) {
  if (c.type == kPrimSphere) return len(p - c.a) - c.ra;
  if (c.type == kPrimCap) return sycl::fmax(len(p - c.a) - c.ra, c.rb - dot(p - c.a, c.b));
  if (c.type == kPrimEllipsoid) {  // approximate (Quilez): exact on the surface, a bound nearby
    V3 q = p - c.a;
    const float ps = c.rb, pc = sycl::sqrt(1.f - ps * ps);  // (pitched: back to its own axes)
    q = V3{q.x, q.y * pc + q.z * ps, q.z * pc - q.y * ps};
    V3 a{q.x / c.b.x, q.y / c.b.y, q.z / c.b.z}, b{a.x / c.b.x, a.y / c.b.y, a.z / c.b.z};
    float k0 = len(a), k1 = sycl::fmax(len(b), 1e-6f);
    return k0 * (k0 - 1.f) / k1;
  }
  if (c.type == kPrimTorus || c.type == kPrimCyl) {
    V3 q = p - c.a;
    float h = dot(q, c.b), r = len(q - c.b * h);
    if (c.type == kPrimTorus) { float x = r - c.ra; return sycl::sqrt(x * x + h * h) - c.rb; }
    float dx = r - c.ra, dy = sycl::fabs(h) - c.rb;
    float ox = sycl::fmax(dx, 0.f), oy = sycl::fmax(dy, 0.f);
    return sycl::fmin(sycl::fmax(dx, dy), 0.f) + sycl::sqrt(ox * ox + oy * oy);
  }
  return sdRoundCone(p, c.a, c.b, c.ra, c.rb);
}
static inline float charPrimDist(const CharPrim &c, V3 p) {
  float d = charPrimShape(c, p);
  if (c.cn.x != 0.f || c.cn.y != 0.f || c.cn.z != 0.f) d = sycl::fmax(d, c.co - dot(p - c.a, c.cn));
  return d;
}
static inline int charPrimPart(const CharPrim &c, V3 p) {
  int a = c.part & 255, b = (c.part >> kPartSplit) & 255;
  if (c.split >= 1e8f || c.type != kPrimRoundCone) return a;  // 1e9 = no second part
  V3 ab = c.b - c.a;
  float t = dot(p - c.a, ab) / dot(ab, ab);
  return t < c.split ? a : b;
}
// Exact blended distance in character space; part = the part of the primitive
// whose surface is closest (|distance|: also right on carved surfaces).
static inline float characterAnalytic(const CharPrim *prims, int count, V3 q, int &part) {
  float d = 1e30f, nearest = 1e30f; int best = 0;
#pragma unroll 1
  for (int i = 0; i < count; ++i) {
    const CharPrim c = prims[i];
    float di = charPrimDist(c, q);
    if (i == 0) d = di;
    else if (c.part & kCarve) d = -smin(-d, di, c.k);  // smooth subtraction
    else d = smin(d, di, c.k);
    float ad = sycl::fabs(di);
    if (ad < nearest) { nearest = ad; best = i; }
  }
  part = charPrimPart(prims[best], q);
  return d;
}
// The same blend, only valid near the surface (|result| < reach): primitives whose
// bounding sphere is further than reach + their blend radius can't change it and
// are skipped. Hit points only need this, and with ~70 primitives it skips most.
static inline float characterNear(const CharPrim *prims, const sycl::float4 *bounds, int count, V3 q, int &part, float reach, int *bestOut = nullptr) {
  float d = reach, nearest = 1e30f; int best = 0;
#pragma unroll 1
  for (int i = 0; i < count; ++i) {
    sycl::float4 b = bounds[i];
    float lb = len(q - V3{b.x(), b.y(), b.z()}) - b.w();
    const CharPrim c = prims[i];
    bool carve = c.part & kCarve;
    if (carve ? lb > c.k - d : lb > d + c.k) continue;
    float di = charPrimDist(c, q);
    d = carve ? -smin(-d, di, c.k) : smin(d, di, c.k);
    float ad = sycl::fabs(di);
    if (ad < nearest) { nearest = ad; best = i; }
  }
  part = charPrimPart(prims[best], q);
  if (bestOut) *bestOut = best;
  return d;
}
static inline V3 characterLocal(const CharacterSDF &ch, V3 p) {
  V3 d = p - ch.pos;
  return {ch.cosY * d.x - ch.sinY * d.z, d.y, ch.sinY * d.x + ch.cosY * d.z};
}
static inline float charGrid(const CharacterSDF &ch, int x, int y, int z) {
  x = sycl::clamp(x, 0, ch.nx - 1); y = sycl::clamp(y, 0, ch.ny - 1); z = sycl::clamp(z, 0, ch.nz - 1);
  return float(ch.grid[(size_t(z) * ch.ny + y) * ch.nx + x]);
}
// Distance to the character if it can be closer than dBest (hit = 1), else dBest.
// Cost is a box test, plus 8 grid reads near the character: independent of
// how many primitives the character is made of.
static inline float charDistance(const CharacterSDF &ch, V3 p, float dBest, int &hit) {
  hit = 0;
#ifdef PVC_NOCHAR
  return dBest;
#endif
  if (!ch.visible) return dBest;
  V3 q = characterLocal(ch, p);
  V3 c = (ch.lo + ch.hi) * 0.5f, h = (ch.hi - ch.lo) * 0.5f;
  V3 o{sycl::fmax(sycl::fabs(q.x - c.x) - h.x, 0.f), sycl::fmax(sycl::fabs(q.y - c.y) - h.y, 0.f), sycl::fmax(sycl::fabs(q.z - c.z) - h.z, 0.f)};
  float boxD = len(o);
  if (boxD >= dBest) return dBest;
  hit = 1;
  if (boxD > 0.f) return boxD + ch.voxel;  // outside the grid: the box is a lower bound
  V3 g = (q - ch.lo) * (1.f / ch.voxel);
  int x = int(sycl::floor(g.x)), y = int(sycl::floor(g.y)), z = int(sycl::floor(g.z));
  float fx = g.x - x, fy = g.y - y, fz = g.z - z;
  auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
  float c00 = lerp(charGrid(ch, x, y, z), charGrid(ch, x + 1, y, z), fx);
  float c10 = lerp(charGrid(ch, x, y + 1, z), charGrid(ch, x + 1, y + 1, z), fx);
  float c01 = lerp(charGrid(ch, x, y, z + 1), charGrid(ch, x + 1, y, z + 1), fx);
  float c11 = lerp(charGrid(ch, x, y + 1, z + 1), charGrid(ch, x + 1, y + 1, z + 1), fx);
  return lerp(lerp(c00, c10, fy), lerp(c01, c11, fy), fz);
}
// Which character: who = 0 the player, 1 + i NPC i. Hits carry it to shading in
// their mesh-material slot (surfaceOf's meshMat).
static inline const CharacterSDF &characterRef(int who) {
  const WorldState &w = gWorld.get();
  return who >= 1 ? w.npcs[who - 1] : w.character;
}
// Motion vectors for the characters: where a point p on character `who` (or a direction
// there) was last frame. Rigid: the body's position and facing; limbs swinging within it
// are left to the denoiser's same-surface tolerance.
static inline V3 characterPrevDir(int who, V3 v) {
  const CharacterSDF &ch = characterRef(who);
  V3 q{ch.cosY * v.x - ch.sinY * v.z, v.y, ch.sinY * v.x + ch.cosY * v.z};  // to character space
  float c = ch.prevCosY, s = ch.prevSinY;
  return {c * q.x + s * q.z, q.y, -s * q.x + c * q.z};                    // back out, last frame's facing
}
static inline V3 characterPrevPoint(int who, V3 p) {
  return characterRef(who).prevPos + characterPrevDir(who, p - characterRef(who).pos);
}
// NPCs are not part of scene(): there they cost every march step of every ray
// (about 0.4 ms of sdfHit) even with no NPC around. Rays meet them in passes of
// their own instead (npcHit, shadowNpc in wavefront.hpp): one ray-sphere test
// against the whole crowd, and only rays through it sphere-trace the NPC grids.
// Ray vs sphere via the point of closest approach (the textbook form cancels
// catastrophically for far rays): entry and exit distances, false if missed.
static inline bool raySphere(V3 ro, V3 rd, V3 c, float r, float &t0, float &t1) {
  V3 oc = ro - c;
  float b = dot(oc, rd);
  V3 cp = oc - rd * b;
  float h = r * r - dot(cp, cp);
  if (h <= 0.f) return false;
  h = sycl::sqrt(h); t0 = -b - h; t1 = -b + h;
  return true;
}
// The player too, in the wavefront path tracer (WorldState::playerPass): in scene() it cost
// every march step of every ray (about 1 ms of sdfHit and 0.4 ms of shadowSdf). Mask bit
// kPlayerBit is the player.
static_assert(kHumanSlots >= kMaxNpcs + 1, "a MakeHuman slot for the player and each drawn villager");
constexpr int kPlayerBit = 31;
static_assert(kMaxNpcs <= kPlayerBit, "NPC mask bits");
static inline bool charSphere(const CharacterSDF &ch, V3 ro, V3 rd, float tMax, float &a, float &b) {
  V3 lc = (ch.lo + ch.hi) * 0.5f;
  V3 c = ch.pos + V3{ch.cosY * lc.x + ch.sinY * lc.z, lc.y, -ch.sinY * lc.x + ch.cosY * lc.z};
  return raySphere(ro, rd, c, len(ch.hi - ch.lo) * 0.5f, a, b) && b > 0.f && a < tMax;
}
static inline bool npcMarch(V3 ro, V3 rd, float tMax, float &tHit, int &who) {
  const WorldState &w = gWorld.get();
  const NpcBound nb = w.npcBound;
  // the characters this ray can meet (most rays: none or one or two), by each one's bounding sphere
  uint32_t mask = 0; float tA = 1e30f, tB = 0.f, a, b;
  if (w.playerPass && w.character.visible && (!w.humans[0].on || w.humans[0].props) && charSphere(w.character, ro, rd, tMax, a, b)) {
    mask = 1u << kPlayerBit; tA = a; tB = b;
  }
  float t0, t1;
  if (nb.n > 0 && raySphere(ro, rd, nb.c, nb.r, t0, t1) && t1 >= 0.f && t0 <= tMax) {
#pragma unroll 1
    for (int i = 0; i < nb.n; ++i)
      if (charSphere(w.npcs[i], ro, rd, tMax, a, b)) { mask |= 1u << i; tA = sycl::fmin(tA, a); tB = sycl::fmax(tB, b); }
  }
  if (!mask) return false;
  float t = sycl::fmax(tA, 0.f), tEnd = sycl::fmin(tB, tMax);
#pragma unroll 1
  for (int k = 0; k < 96 && t < tEnd; ++k) {
    V3 p = ro + rd * t;
    float d = 1e30f; int hit;
    for (uint32_t m = mask; m; m &= m - 1) {
      int i = sycl::ctz(m);
      float di = charDistance(i == kPlayerBit ? w.character : w.npcs[i], p, d, hit);
      if (hit && di < d) { d = di; who = i == kPlayerBit ? 0 : 1 + i; }
    }
    if (d < sycl::clamp(0.0005f * t, 0.0002f, 0.3f)) { tHit = t; return true; }
    t += d;
  }
  return false;
}
// The player's MakeHuman body (human.hpp), when on: the ray in character space through its own
// BVH (hair, brows and lashes are alpha cutouts). Out: the hit distance, the world normal (normal
// maps applied) and the surface.
static inline bool humanHit(V3 ro, V3 rd, float tMax, float &tHit, V3 &nOut, SurfaceProps *surf, bool any, int *whoOut = nullptr, V3 *prevOut = nullptr) {
  const WorldState &w = gWorld.get();
  bool got = false; float t = tMax; int slot = -1, gotWho = 0; MeshHitInfo h{}; V3 ldHit{0, 0, 1};
#pragma unroll 1
  for (int s = 0; s < w.humanN; ++s) {
    const HumanView &hv = w.humans[s];
    if (!hv.on) continue;
    if (hv.who == 0 && (!w.playerPass || !w.character.visible)) continue;
    const CharacterSDF &ch = characterRef(hv.who);
    {  // its bounding sphere first (most rays: past every body); + 0.4 m for a pose's reach beyond the standing bounds
      const V3 lc = (hv.lo + hv.hi) * 0.5f;
      const V3 c = ch.pos + V3{ch.cosY * lc.x + ch.sinY * lc.z, lc.y, -ch.sinY * lc.x + ch.cosY * lc.z};
      float a, b;
      if (!raySphere(ro, rd, c, len(hv.hi - hv.lo) * 0.5f + 0.4f, a, b) || b < 0.f || a > t) continue;
    }
    const V3 lo = characterLocal(ch, ro), ld{ch.cosY * rd.x - ch.sinY * rd.z, rd.y, ch.sinY * rd.x + ch.cosY * rd.z};
    MeshView mv; mv.nodes = hv.nodes; mv.pos = hv.pos; mv.tris = hv.tris; mv.valid = 1;
    mv.mats = MaterialView{hv.mats, hv.texs, hv.texels};
    MeshHitInfo hh;
    if (!traceMeshInline(mv, lo, ld, t, hh, any)) continue;
    got = true; slot = s; gotWho = hv.who; h = hh; ldHit = ld;
    if (any) break;
  }
  if (!got) return false;
  tHit = t;
  if (whoOut) *whoOut = gotWho;
  const HumanView &hv = w.humans[slot];
  const CharacterSDF &ch = characterRef(hv.who);
  V3 n = h.n;
  const bool back = dot(n, ldHit) > 0.f;
  if (back) n = n * -1.f;  // (two-sided: hair cards, the inside of a sleeve)
  nOut = {ch.cosY * n.x + ch.sinY * n.z, n.y, -ch.sinY * n.x + ch.cosY * n.z};
  if (prevOut) {  // where this point was last frame: the same spot of last frame's triangle, out by last frame's place and facing
    if (hv.prev && h.tri >= 0) {
      const TriPos a = hv.prev[h.tri];
      const V3 lp = a.v0 + a.e1 * h.bu + a.e2 * h.bv;
      *prevOut = ch.prevPos + V3{ch.prevCosY * lp.x + ch.prevSinY * lp.z, lp.y, -ch.prevSinY * lp.x + ch.prevCosY * lp.z};
    } else *prevOut = characterPrevPoint(hv.who, ro + rd * t);
  }
  if (surf) {
    *surf = evalMaterial(MaterialView{hv.mats, hv.texs, hv.texels}, h.mat, h.tu, h.tv);
    if (back && h.mat == hv.skinMat) { surf->albedo = V3{0.1f, 0.025f, 0.025f}; surf->roughness = 0.6f; surf->emissive = V3{0, 0, 0}; }  // (inside the mouth)
  }
  return true;
}
#ifndef PVC_SKIN_SOFT
#define PVC_SKIN_SOFT 0.015f  // (m: the soft skin normal's step; 0.0015 is the plain one)
#endif
// Exact normal at a character hit (from the primitives, not the grid: no facets).
static inline V3 characterNormal(const CharacterSDF &ch, V3 p) {
  V3 q = characterLocal(ch, p);
  // tetrahedral gradient: 4 samples instead of 6 (the hit point is within a voxel of the surface)
  const float e = 0.0015f, reach = 0.03f; int part;
  auto D = [&](V3 o) { return characterNear(ch.prims, ch.bounds, ch.count, q + o, part, reach); };
  V3 k0{1, -1, -1}, k1{-1, -1, 1}, k2{-1, 1, -1}, k3{1, 1, 1};
  V3 n = norm(k0 * D(k0 * e) + k1 * D(k1 * e) + k2 * D(k2 * e) + k3 * D(k3 * e));
  return {ch.cosY * n.x + ch.sinY * n.z, n.y, -ch.sinY * n.x + ch.cosY * n.z};  // back to world
}
// Soft skin (camera rays on near characters): the exact normal n (world) blended with the
// gradient over a wider step. Light scatters under skin, so no chiselled creases; far cheaper
// than subsurface scattering (four more evaluations, skin hits only).
static inline V3 characterSoftNormal(const CharacterSDF &ch, V3 p, V3 n) {
  V3 q = characterLocal(ch, p);
  const float es = PVC_SKIN_SOFT; int part;
  auto D = [&](V3 o) { return characterNear(ch.prims, ch.bounds, ch.count, q + o, part, 0.03f); };
  V3 k0{1, -1, -1}, k1{-1, -1, 1}, k2{-1, 1, -1}, k3{1, 1, 1};
  V3 w = norm(k0 * D(k0 * es) + k1 * D(k1 * es) + k2 * D(k2 * es) + k3 * D(k3 * es));
  w = {ch.cosY * w.x + ch.sinY * w.z, w.y, -ch.sinY * w.x + ch.cosY * w.z};
  return norm(n * 0.35f + w * 0.65f);
}
static inline int characterPart(const CharacterSDF &ch, V3 p) {
  int part; characterNear(ch.prims, ch.bounds, ch.count, characterLocal(ch, p), part, 0.03f);
  return part;
}
// Part color with painted detail. The shapes are a hundred-odd blended primitives;
// what a face and clothes have below that scale is painted here, at the hit point,
// from the exact primitives (so it's as sharp as the pixels, not the bake's voxels):
// skin flush, pores, brows and lash lines; irises with fibers, a dark rim and a pupil;
// lip lines; hair in locks and strands; cloth weave, hems with stitching, seams, a
// button placket (long sleeves) and a pouch pocket (hoodies).
static inline V3 characterColor(const CharacterSDF &ch, V3 p, int *partOut = nullptr, bool detail = true) {
  V3 q = characterLocal(ch, p);
  int part, best; characterNear(ch.prims, ch.bounds, ch.count, q, part, 0.03f, &best);
  if (partOut) *partOut = part;
  V3 c = ch.colors[part];
  const float hr = ch.headR;
  auto mixv = [](V3 a, V3 b, float t) { return a + (b - a) * t; };
  auto headLocal = [&]() {  // head units, the nod undone
    V3 h = (q - ch.head) * (1.f / hr);
    const float hc = 1.f + ch.headCos1, hsn = ch.headSin;
    return V3{h.x, h.y * hc + h.z * hsn, h.z * hc - h.y * hsn};
  };
  if (!detail) {
    // (bounce light: only the average color matters)
  } else if ((part == kPartWhite || part == kPartEyes || part == kPartPupil) && hr > 0.f && ch.eyeR > 0.f) {
    // the eye, painted on the eyeball: the modeled iris and pupil are a few millimeters,
    // too small for the bake, and read as glass. Angle off the gaze (sine): iris, pupil.
    V3 h = headLocal();
    const float side = h.x < 0.f ? -1.f : 1.f;
    V3 d = norm(h - V3{side * ch.eyeX, ch.eyeY, 0.66f});
    V3 g = norm(V3{ch.gazeX - side * 0.03f, ch.gazeY, 1.f});  // (as character.hpp's eyes)
    float cz = dot(d, g);
    V3 lat = d - g * cz;
    float r = cz > 0.f ? len(lat) : 2.f;
    const float ri = 0.46f, rp = 0.16f;  // (an iris about 11 mm across on a 24 mm eyeball)
    V3 sclera = V3{0.84f, 0.81f, 0.78f} * (1.f - 0.1f * sycl::smoothstep(0.5f, 0.95f, r));
    sclera = mixv(sclera, V3{0.8f, 0.6f, 0.58f}, 0.25f * sycl::smoothstep(0.6f, 0.95f, r));  // pinker into the corners
    c = sclera;
    if (r < ri + 0.03f) {
      V3 ux = norm(V3{1.f, 0.f, 0.f} - g * g.x), uy = cross(g, ux);
      float ca = dot(lat, ux) / sycl::fmax(r, 1e-4f), sa = dot(lat, uy) / sycl::fmax(r, 1e-4f);
      float t = r / ri;
      float fib = gnoise(ca * 7.f + t * 1.3f, sa * 7.f, 41u) + 0.5f * gnoise(ca * 19.f, sa * 19.f + t * 2.f, 42u);  // radial fibers
      V3 ic = ch.colors[kPartEyes];
      V3 iris = ic * (0.8f + 0.45f * fib);
      iris = iris + (ic * 0.6f + V3{0.09f, 0.06f, 0.01f}) * (0.5f * sycl::exp(-(t - 0.48f) * (t - 0.48f) / 0.02f));  // a lighter ring round the pupil
      iris = iris * (1.f - 0.65f * sycl::smoothstep(0.72f, 1.f, t));  // the dark rim
      c = mixv(sclera, iris, sycl::smoothstep(ri + 0.03f, ri - 0.01f, r));
      c = mixv(c, V3{0.008f, 0.008f, 0.01f}, sycl::smoothstep(rp + 0.02f, rp - 0.01f, r));
    }
  } else if (part == kPartSkin && hr > 0.f) {
    V3 h = headLocal();
    auto blob = [&](float x, float y, float z, float r) {
      V3 d = V3{sycl::fabs(h.x) - x, h.y - y, h.z - z};
      return sycl::exp(-dot(d, d) / (r * r));
    };
    float flush = 0.55f * (0.4f + 2.4f * ch.blush) * blob(0.42f, -0.25f, 0.55f, 0.28f) + 0.5f * blob(0.f, -0.32f, 0.95f, 0.2f) + 0.45f * blob(0.78f, -0.08f, -0.08f, 0.25f);  // (rosy cheeks: blush)
    float shade = 0.5f * blob(0.31f, 0.05f, 0.7f, 0.16f);  // around the eyes
    c = mul(c, V3{1.f + 0.06f * flush, 1.f - 0.1f * flush, 1.f - 0.08f * flush}) * (1.f - 0.1f * shade);
    c = c * (0.96f + 0.08f * gnoise(q.x * 90.f + q.z * 40.f, q.y * 90.f, 31u));  // pores and blotches, very faint
    c = mul(c, V3{1.03f, 0.985f, 0.97f});  // (a little warmth: light that scattered under the skin comes out redder)
    if (ch.freckles > 0.f && h.z > 0.3f) {  // freckles: specks over the cheeks and the bridge of the nose
      const float zone = sycl::fmin(blob(0.3f, -0.18f, 0.72f, 0.3f) + 0.8f * blob(0.f, -0.12f, 0.95f, 0.16f), 1.f);
      const float sp = gnoise(h.x * 34.f, h.y * 34.f, 45u) + 0.3f * gnoise(h.x * 90.f, h.y * 90.f, 46u);
      const float spot = sycl::smoothstep(0.55f - 0.38f * ch.freckles * zone, 0.7f - 0.38f * ch.freckles * zone, sp) * zone;
      c = mixv(c, mul(c, V3{0.74f, 0.56f, 0.46f}), 0.8f * spot);
    }
    if (ch.mole > 0.5f && h.z > 0.3f) {  // a beauty mark: on a cheek, above the lip or on the chin
      const int mk = int(ch.mole + 0.5f);
      const float px = mk == 1 ? 0.34f : mk == 2 ? 0.16f : -0.13f, py = mk == 1 ? -0.3f : mk == 2 ? -0.44f : -0.8f;
      const float dm = sycl::sqrt((h.x - px) * (h.x - px) + (h.y - py) * (h.y - py));
      c = mixv(c, mul(c, V3{0.32f, 0.22f, 0.18f}), 0.9f * sycl::smoothstep(0.03f, 0.018f, dm));
    }
    // eyebrows, painted: an arch that tapers outward, with hair strands along it. (Modeled
    // brows blended with the brow ridge into dark wedges: hit points take the nearest shape's color.)
    float bt = (sycl::fabs(h.x) - ch.browX) * 3.f;  // 0 inner end .. 1 outer end
    if (ch.browW > 0.f && h.z > 0.3f && bt > -0.1f && bt < 1.1f) {
      float yc = 0.215f + ch.browArc * bt * (1.f - bt) - 0.03f * bt + ch.browLift - ch.browKnit * sycl::fmax(1.f - bt, 0.f);
      float w = ch.browW * (1.f - 0.55f * bt);
      float m = sycl::smoothstep(-0.1f, 0.08f, bt) * sycl::smoothstep(1.1f, 0.85f, bt) * sycl::smoothstep(w, 0.4f * w, sycl::fabs(h.y - yc));
      float hairs = gnoise(h.x * 70.f, (h.y - 0.4f * sycl::fabs(h.x)) * 260.f, 36u);
      m *= sycl::clamp(0.7f + 0.6f * hairs, 0.f, 1.f);
      c = c + (ch.colors[kPartHair] * 0.55f - c) * (0.92f * m);  // (brows read darker than scalp hair)
    }
    // the lids: lashes along the upper lid's edge (heavier toward the outer corner), a pink
    // rim along the lower, a crease above. Lid edges are the planes the lid shapes are cut by.
    if (ch.eyeR > 0.f && h.z > 0.3f) {
      const float side = h.x < 0.f ? -1.f : 1.f, er = ch.eyeR;
      V3 e = (h - V3{side * ch.eyeX, ch.eyeY, 0.66f}) * (1.f / er);  // eye radii
      float de = len(e);
      if (de < 1.6f) {
        V3 nu = norm(V3{-side * ch.eyeTilt, 1.f, 0.35f}), nl = norm(V3{side * ch.eyeTilt, -1.f, 0.25f});
        float su = dot(e, nu) - ch.lidUp, sl = dot(e, nl) - ch.lidLo;  // 0 at each lid's edge, rising over the lid
        float out = sycl::clamp(side * e.x, -1.f, 1.f);
        float lash = sycl::smoothstep(0.2f + 0.08f * out, 0.03f, su) * sycl::smoothstep(-0.06f, 0.f, su) * sycl::smoothstep(1.5f, 1.15f, de);
        lash *= 0.8f + 0.25f * gnoise(e.x * 30.f, su * 3.f, 37u);
        c = mixv(c, ch.colors[kPartHair] * 0.1f + V3{0.01f, 0.008f, 0.008f}, sycl::clamp(1.05f * lash, 0.f, 1.f));
        float low = sycl::smoothstep(0.1f, 0.f, sl) * sycl::smoothstep(-0.06f, 0.f, sl) * sycl::smoothstep(1.4f, 1.1f, de);
        c = mixv(c, mul(c, V3{0.82f, 0.6f, 0.58f}), 0.6f * low);
        float crease = sycl::exp(-(su - 0.62f) * (su - 0.62f) / 0.012f) * sycl::smoothstep(1.55f, 1.2f, de) * sycl::smoothstep(-0.8f, -0.2f, out);
        c = c * (1.f - 0.14f * crease);
      }
    }
  } else if (part == kPartLips && hr > 0.f) {
    V3 h = headLocal();
    c = c * (0.92f + 0.08f * gnoise(h.x * 150.f, h.y * 10.f, 38u));  // fine vertical lines
    c = mixv(c, ch.colors[kPartSkin], 0.3f * sycl::smoothstep(0.08f, 0.24f, sycl::fabs(h.x)));  // softer toward the corners
  } else if (part == kPartHair && hr > 0.f) {
    // locks with their own shade, strands along them: noise round the head (periodic: no
    // seam at the back) and slowly down it, in head units (it nods with the head)
    V3 h = headLocal();
    float u = sycl::atan2(h.x, h.z) * 0.15915494f + 0.5f;
    float lock = gnoiseP(u * 36.f, h.y * 1.3f + 20.f, 36, 33u);
    float strand = gnoiseP(u * 200.f + 2.f * lock, h.y * 4.f + 20.f, 200, 34u);
    float fine = gnoiseP(u * 512.f, h.y * 9.f + 20.f, 512, 39u);
    c = c * sycl::clamp(0.82f + 0.3f * lock + 0.14f * strand + 0.07f * fine, 0.55f, 1.25f);
  } else if (part == kPartShirt || part == kPartPants) {
    const CharPrim pc = ch.prims[best];
    // the weave: a plain weave for tops, a diagonal twill for trousers (2-3 mm), and a little unevenness
    float wv = part == kPartPants ? sycl::sin((q.y + 0.7f * (q.x + q.z)) * 2600.f)
                                  : 0.5f * (sycl::sin((q.x + q.z) * 2300.f) + sycl::sin(q.y * 2300.f));
    c = c * (0.95f + 0.03f * wv + 0.05f * gnoise(q.x * 300.f + q.y * 300.f, q.z * 300.f - q.y * 300.f, 35u));
    // the torso with the bow undone (for the placket and the pocket)
    V3 t = q - V3{0.f, ch.bowY, ch.bowZ};
    {
      const float bc = 1.f + ch.bowCos1, bs = ch.bowSin;
      t = V3{t.x, t.y * bc + t.z * bs + ch.bowY, t.z * bc - t.y * bs + ch.bowZ};
    }
    // hems: where a sleeve, a shorts leg or a skirt ends (a cone's color split, or a cut)
    float hem = 1e9f, run = 0.f;  // distance from the edge; a coordinate along it
    if (pc.type == kPrimRoundCone) {
      V3 ab = pc.b - pc.a; float L = len(ab);
      V3 u = ab * (1.f / sycl::fmax(L, 1e-5f));
      float ta = dot(q - pc.a, u);
      V3 rv = q - pc.a - u * ta;
      V3 e1 = norm(cross(u, sycl::fabs(u.y) < 0.9f ? V3{0, 1, 0} : V3{1, 0, 0})), e2 = cross(u, e1);
      run = sycl::atan2(dot(rv, e2), dot(rv, e1)) * len(rv);
      if (pc.split < 1e8f && (pc.part & 255) == part) hem = pc.split * L - ta;
      // seams down the sides of a trouser leg (front-to-back plane through the axis)
      if (part == kPartPants) {
        V3 fwd = V3{0, 0, 1} - u * u.z;
        fwd = len(fwd) > 0.3f ? norm(fwd) : V3{0, 1, 0};
        float sd = sycl::fabs(dot(rv, fwd));
        c = c * (1.f - 0.3f * sycl::smoothstep(0.0028f, 0.0006f, sd));
      }
    }
    if (pc.cn.x != 0.f || pc.cn.y != 0.f || pc.cn.z != 0.f) {
      float hc = dot(q - pc.a, pc.cn) - pc.co;
      if (hc < hem) { hem = hc; run = q.x + q.z; }
    }
    if (hem > -0.002f && hem < 0.024f) {  // (lines a few mm wide: a pixel is about 3 mm on a villager near by)
      c = c * (1.f - 0.08f * sycl::smoothstep(0.024f, 0.02f, hem));                      // the turned-up band
      c = c * (1.f - 0.3f * sycl::exp(-(hem - 0.0012f) * (hem - 0.0012f) / 4e-6f));     // the edge
      c = c * (1.f - 0.22f * sycl::exp(-(hem - 0.021f) * (hem - 0.021f) / 2.5e-6f));    // the fold
      float dash = sycl::smoothstep(0.1f, 0.5f, sycl::sin(run * 1300.f));                // stitches, 5 mm
      c = c * (1.f - 0.3f * dash * sycl::exp(-(hem - 0.012f) * (hem - 0.012f) / 1.5e-6f));
    }
    // side seams down a shirt's body (the front-to-back middle of its torso shapes)
    if (part == kPartShirt && pc.type == kPrimEllipsoid && sycl::fabs(t.x) > 0.04f)
      c = c * (1.f - 0.28f * sycl::smoothstep(0.0028f, 0.0006f, sycl::fabs(q.z - pc.a.z)));
    const int top = ch.style & 15;  // (TopStyle, character.hpp: 1 long sleeves, 3 hoodie)
    const bool body = pc.type == kPrimEllipsoid || pc.type == kPrimSphere;
    if (part == kPartShirt && (body || top == 4) && t.z > 0.f) {
      if (top == 1 && t.y > ch.waistY - 0.12f) {  // a button placket down the front
        float ax = sycl::fabs(t.x);
        c = c * (1.f - 0.3f * sycl::smoothstep(0.0028f, 0.0006f, sycl::fabs(ax - 0.017f)));
        const float sp = 0.075f;
        float cy = sycl::round((t.y - ch.waistY) / sp) * sp + ch.waistY;
        float bd = sycl::sqrt(t.x * t.x + (t.y - cy) * (t.y - cy));
        if (bd < 0.0075f) {  // a button: lighter or darker than the cloth, a rim, two holes
          const float lum = c.x + c.y + c.z;
          V3 button = lum > 1.2f ? c * 0.55f : mixv(c, V3{0.86f, 0.83f, 0.76f}, 0.7f);
          button = button * (1.f - 0.35f * sycl::smoothstep(0.004f, 0.0068f, bd));
          float holes = sycl::fmin(len(V3{t.x - 0.0018f, t.y - cy, 0.f}), len(V3{t.x + 0.0018f, t.y - cy, 0.f}));
          button = button * (1.f - 0.6f * sycl::smoothstep(0.0011f, 0.0006f, holes));
          c = mixv(c, button, sycl::smoothstep(0.0075f, 0.0062f, bd));
        }
      } else if (top == 4 && pc.type != kPrimRoundCone && pc.type != kPrimCyl) {  // a jacket, open down the front over a shirt (accent color)
        // (the opening: a V from the collar down to where the lapels meet, then straight down)
        const float yc = ch.chestY - 0.07f, y0 = ch.shoulderY;
        const float hw = t.y < yc ? 0.024f : 0.024f + (0.062f - 0.024f) * sycl::fmin((t.y - yc) / (y0 - yc), 1.f);
        const float ax = sycl::fabs(t.x);
        if (ax < hw) c = ch.colors[kPartAccent] * (0.95f + 0.05f * wv) * (1.f - 0.4f * sycl::smoothstep(hw - 0.008f, hw, ax));  // (shadow under the edge)
        else c = c * (1.f - 0.25f * sycl::smoothstep(hw + 0.003f, hw, ax));
      } else if (top == 3) {  // a pouch pocket: a top edge and slanted openings at the sides
        const float y0 = ch.waistY - 0.085f, y1 = ch.waistY + 0.045f, pb = 0.85f * ch.waistW, pt = 0.5f * ch.waistW;
        float ax = sycl::fabs(t.x);
        float dTop = (ax < pt) ? sycl::fabs(t.y - y1) : len(V3{ax - pt, t.y - y1, 0.f});
        // the opening: from (pt, y1) down to (pb, y0)
        V3 sa{pt, y1, 0.f}, sb{pb, y0, 0.f}, sp{ax, t.y, 0.f};
        float h = sycl::clamp(dot(sp - sa, sb - sa) / dot(sb - sa, sb - sa), 0.f, 1.f);
        float dSide = len(sp - (sa + (sb - sa) * h));
        c = c * (1.f - 0.32f * sycl::smoothstep(0.003f, 0.0006f, dTop));
        c = c * (1.f - 0.55f * sycl::smoothstep(0.0045f, 0.001f, dSide));  // (an opening: deeper shadow)
        float inside = (t.y < y1 && t.y > y0 && ax < pt + (pb - pt) * (y1 - t.y) / (y1 - y0)) ? 1.f : 0.f;
        float dash = sycl::smoothstep(0.1f, 0.5f, sycl::sin(t.x * 1300.f));
        c = c * (1.f - 0.25f * inside * dash * sycl::exp(-(dTop - 0.008f) * (dTop - 0.008f) / 1.5e-6f));
      }
    }
  }
  return c;
}

// ---- collectible orbs: a 5x5 lattice ------------------------------------------
// Evaluated in O(1): only the nearest lattice cell is tested. If that orb is
// already collected, every other orb is still at least (spacing - distance to
// this cell's center) away in xz, which is a safe step for the marcher.
static const V3 kOrbEmit{0.4f, 5.0f, 1.6f};
static inline V3 orbCenter(int i, int j, float t) {
  const WorldState &w = gWorld.get();
  const int hg = kOrbGrid / 2;
  float ph = float(i * 7 + j * 3);
  return {w.orbOrigin.x + w.orbSpacing * i, w.orbBaseY[(i + hg) * kOrbGrid + (j + hg)] + 0.25f * sycl::sin(t * 2.f + ph),
          w.orbOrigin.z + w.orbSpacing * j};
}
static inline float orbsDistance(V3 p, float t) {
  const WorldState &w = gWorld.get();
  const int hg = kOrbGrid / 2;
  const float sp = w.orbSpacing;
  float lx = p.x - w.orbOrigin.x, lz = p.z - w.orbOrigin.z;
  int i = sycl::clamp(int(sycl::round(lx / sp)), -hg, hg);
  int j = sycl::clamp(int(sycl::round(lz / sp)), -hg, hg);
  V3 c = orbCenter(i, j, t);
  uint32_t bit = 1u << ((i + hg) * kOrbGrid + (j + hg));
  if (w.orbAlive & bit) return len(p - c) - w.orbRadius;
  float dx = p.x - c.x, dz = p.z - c.z;
  float lb = sp - sycl::sqrt(dx * dx + dz * dz);
  float ext = sp * hg;  // distance to the lattice's xz box
  float bx = sycl::fmax(sycl::fabs(lx) - ext, 0.f), bz = sycl::fmax(sycl::fabs(lz) - ext, 0.f);
  return sycl::fmax(lb, sycl::sqrt(bx * bx + bz * bz)) - w.orbRadius;
}

// ---- an errand item on the ground (fetch errands) ----------------------------------
// Small objects made of a few primitives, in item space (meters, y up from the ground),
// drawn bigger than life (errand items kItemScale, plants kPlantScale) so they can be
// seen from a few meters away, plants above the grass.
// part: which piece is nearest (its color comes from itemAlbedo).
static constexpr float kItemScale = 1.4f, kPlantScale = 2.2f, kFireScale = 3.6f;  // (kFireScale: the village fire, shape 13)
static constexpr float kFurnScale = 4.6f;  // furniture (shapes 14-16): life size, drawn as items so they cost nothing elsewhere
static constexpr float kItemBoundU = 0.26f, kItemCenterU = 0.086f;  // bounding sphere per unit of scale: radius, height of its center
// Shade's own helpers are forced inline: IGC inlines against a budget for the whole module, so
// more code elsewhere (an item shape) turned them into calls and made `shade` 0.2 ms slower (FINDINGS.md).
#define PVC_INLINE __attribute__((always_inline))
// The bounding sphere's radius (m) for an item of this shape and scale: kItemBoundU * scale,
// tighter for the furniture you make (they're small for the scale, and fill the view indoors).
static inline float itemBound(int kind, float scale) {
  return kind == 30 ? 0.65f : kind == 31 ? 0.8f : kind == 32 ? 1.14f : kind == 33 ? 0.75f : kind == 34 ? 0.46f : kind == 35 ? 2.2f
       : kind == 36 ? 2.6f : kind == 37 ? 0.95f : kind == 38 ? 1.9f : kind == 39 ? 1.45f : kind == 40 ? 1.f : kind == 41 ? 0.62f
       : kind == 42 ? 1.8f : kind == 43 ? 0.98f : kind == 44 ? 0.56f : kind == 45 ? 2.25f : kind == 47 ? 1.7f : kind == 48 ? 5.f : kind == 49 ? 2.4f
       : kind == 50 ? 1.35f : kind == 51 ? 1.65f : kind == 52 ? 0.75f : kind == 53 ? 2.2f : kind == 54 ? 2.55f
       : kind == 55 ? 1.05f : kind == 56 ? 0.65f : kind == 57 ? 0.5f : kind == 58 ? 0.62f
       : kind == 59 ? 0.8f : kind == 60 ? 1.55f : kind == 61 ? 0.85f : kind == 62 ? 4.6f
       : kind == 63 ? 1.7f : kind == 64 ? 2.3f : kind == 65 ? 1.5f : kind == 66 ? 3.5f : kind == 67 ? 2.6f : kind == 68 ? 1.25f
       : kind == 69 ? 0.75f : kind == 70 ? 1.45f : kind == 71 ? 5.6f : kItemBoundU * scale;  // (42-44: the animals, at kFurnScale)
}
static inline float sdCyl(V3 p, float r, float y0, float y1) {  // vertical cylinder
  float dx = sycl::sqrt(p.x * p.x + p.z * p.z) - r, dy = sycl::fmax(y0 - p.y, p.y - y1);
  return sycl::fmin(sycl::fmax(dx, dy), 0.f) + sycl::sqrt(sycl::fmax(dx, 0.f) * sycl::fmax(dx, 0.f) + sycl::fmax(dy, 0.f) * sycl::fmax(dy, 0.f));
}
static inline float sdEllipsoid(V3 p, V3 r) {  // a bound-safe approximation (Inigo Quilez)
  V3 a{p.x / r.x, p.y / r.y, p.z / r.z}, b{p.x / (r.x * r.x), p.y / (r.y * r.y), p.z / (r.z * r.z)};
  float k0 = len(a), k1 = len(b);
  return k1 > 1e-6f ? k0 * (k0 - 1.f) / k1 : -sycl::fmin(r.x, sycl::fmin(r.y, r.z));
}
static inline float sdTorusY(V3 p, float R, float r) {  // lying flat
  float a = sycl::sqrt(p.x * p.x + p.z * p.z) - R;
  return sycl::sqrt(a * a + p.y * p.y) - r;
}
// The animals (creatures.hpp; item shapes 42 deer, 43 fox, 44 rabbit), in meters, facing +z,
// standing on y = 0. pose (Creature::pose): gait phase 0..1 + 2 x gait (0 stand, 1 walk, 2 run)
// + 8 x head level (0 up .. 7 down, grazing). Parts: 0 coat, 1 white (belly, tail, chest),
// 2 dark (nose, eyes, hooves; a fox's legs), 3 legs.
static inline float creatureShape(int kind, V3 p, float pose, int &part) {
  const float hl = sycl::floor(pose * 0.125f), r0 = pose - 8.f * hl;
  const float gait = sycl::floor(r0 * 0.5f), ph = r0 - 2.f * gait, head = hl * (1.f / 7.f);
  const float w = 6.2831853f * ph;
  float d = 1e30f; part = 0;
  auto add = [&](float di, int pi) { if (di < d) { d = di; part = pi; } };
  // a leg from the hip, swung by a (radians, + forward; under 0.7: short series for sin and cos) and
  // lifted, bent at the knee (+z: forward)
  auto leg = [&](V3 hip, float L, float a, float lift, float knee, float ra, float rb) {
    const float a2 = a * a, ca = 1.f - a2 * (0.5f - a2 * (1.f / 24.f)), sa = a * (1.f - a2 * (1.f / 6.f));
    const V3 foot = hip + V3{0.f, -L * ca + lift, L * sa};
    const V3 k = (hip + foot) * 0.5f + V3{0.f, 0.f, knee};
    const float rm = 0.5f * (ra + rb);
    return sycl::fmin(sdRoundCone(p, hip, k, ra, rm), sdRoundCone(p, k, foot, rm, rb));
  };
  // swing and lift for a gait phase offset (its sine and cosine: so, co): walk A, run (gallop) more
  const float A = gait < 0.5f ? 0.f : gait < 1.5f ? 0.3f : 0.6f, lift = gait < 0.5f ? 0.f : gait < 1.5f ? 0.06f : 0.13f;
  float cw; const float sw = sycl::sincos(w, &cw);
  auto swing = [&](float so, float co) { return A * (sw * co + cw * so); };
  auto raise = [&](float so, float co, float s) { return lift * s * sycl::fmax(cw * co - sw * so, 0.f); };
  const bool run = gait > 1.5f;
  // the offsets' sines and cosines: 0, 1/4, 1/2, 3/4 of a cycle; 0.08 and 0.58 (a gallop's second leg)
  constexpr float s08 = 0.4817537f, c08 = 0.8763067f;
  if (kind == 0) {  // deer: a deep chest, slim legs, the neck up or down to graze
    const float far = sdBox(p - V3{0.f, 0.86f, 0.08f}, {0.32f, 0.86f, 1.05f});
    if (far > 0.05f) return far;
    const float bob = run ? 0.06f * sycl::sin(2.f * w) : 0.f;
    const V3 b{0.f, bob, 0.f};
    float body = sdRoundCone(p, V3{0.f, 0.94f, -0.34f} + b, V3{0.f, 0.97f, 0.26f} + b, 0.2f, 0.19f);
    body = smin(body, sdEllipsoid(p - V3{0.f, 0.9f, 0.2f} - b, {0.17f, 0.25f, 0.2f}), 0.08f);   // the chest
    body = smin(body, sdEllipsoid(p - V3{0.f, 0.92f, -0.32f} - b, {0.17f, 0.22f, 0.2f}), 0.08f);  // the haunches
    // legs (only where they could come nearer than the body): walk LH 0, LF .25, RH .5, RF .75;
    // gallop: fronts together, hinds half a cycle on
    float lg = sdBox(p - V3{0.f, 0.4f + bob, 0.f}, {0.18f, 0.44f, 0.98f});
    if (lg < body + 0.06f) {
      const float sLF = run ? 0.f : 1.f, cLF = run ? 1.f : 0.f, sRF = run ? s08 : -1.f, cRF = run ? c08 : 0.f;
      const float sLH = run ? 0.f : 0.f, cLH = run ? -1.f : 1.f, sRH = run ? -s08 : 0.f, cRH = run ? -c08 : -1.f;
      lg = leg(V3{0.1f, 0.74f, 0.3f} + b, 0.72f, swing(sLF, cLF), raise(sLF, cLF, 1.f), -0.03f, 0.045f, 0.018f);
      lg = sycl::fmin(lg, leg(V3{-0.1f, 0.74f, 0.3f} + b, 0.72f, swing(sRF, cRF), raise(sRF, cRF, 1.f), -0.03f, 0.045f, 0.018f));
      lg = sycl::fmin(lg, leg(V3{0.1f, 0.76f, -0.32f} + b, 0.74f, swing(sLH, cLH), raise(sLH, cLH, 1.f), 0.07f, 0.06f, 0.018f));
      lg = sycl::fmin(lg, leg(V3{-0.1f, 0.76f, -0.32f} + b, 0.74f, swing(sRH, cRH), raise(sRH, cRH, 1.f), 0.07f, 0.06f, 0.018f));
    }
    // the neck from the shoulders: forward and up, or down to the grass
    const float na = 0.65f + 1.45f * head;
    const V3 nb = V3{0.f, 1.0f, 0.3f} + b, nt = nb + V3{0.f, sycl::cos(na), sycl::sin(na)} * (0.4f + 0.12f * head);
    body = smin(body, sdRoundCone(p, nb, nt, 0.12f, 0.075f), 0.07f);
    const V3 m = norm(V3{0.f, -0.45f - 0.55f * head, 0.9f - 0.65f * head});  // where the muzzle points
    const V3 tip = nt + m * 0.27f;
    body = smin(body, sdRoundCone(p, nt, tip, 0.09f, 0.038f), 0.035f);
    const V3 up = V3{0.f, m.z, -m.y};  // the head's up
    const V3 ex{sycl::fabs(p.x), p.y, p.z};
    body = sycl::fmin(body, sdEllipsoid(ex - (nt + up * 0.1f + V3{0.085f, 0.f, -0.04f}), {0.065f, 0.085f, 0.022f}));  // ears, a little out
    // thighs into the body; colored by whichever is nearer (a pale belly and rump)
    const int bodyPart = (p.y < 0.8f + bob && p.z > -0.25f && p.z < 0.2f) || (p.z < -0.48f && p.y > 0.78f + bob) ? 1 : 0;
    const int legPart = p.y < 0.05f ? 2 : 3;
    add(smin(body, lg, 0.06f), lg < body ? legPart : bodyPart);
    add(sdEllipsoid(p - V3{0.f, 1.02f, -0.55f} - b, {0.045f, 0.07f, 0.04f}), 0);  // the tail
    add(len(p - tip) - 0.026f, 2);                                                  // the nose
    add(len(ex - (nt + m * 0.07f + up * 0.04f + V3{0.065f, 0.f, 0.f})) - 0.016f, 2);  // eyes
    return d;
  }
  if (kind == 1) {  // fox: low and long, a bushy tail with a white tip
    const float far = sdBox(p - V3{0.f, 0.32f, -0.12f}, {0.2f, 0.32f, 0.72f});
    if (far > 0.05f) return far;
    const float bob = run ? 0.03f * sycl::sin(2.f * w) : 0.f;
    const V3 b{0.f, bob, 0.f};
    // trot: diagonal pairs; run: a gallop as the deer's (only near the legs)
    float lg = sdBox(p - V3{0.f, 0.16f + bob, 0.f}, {0.12f, 0.18f, 0.48f});
    if (lg < 0.02f) {
      const float sRF = run ? s08 : 0.f, cRF = run ? c08 : -1.f, sRH = run ? -s08 : 0.f, cRH = run ? -c08 : 1.f;
      lg = leg(V3{0.07f, 0.3f, 0.2f} + b, 0.3f, swing(0.f, 1.f), raise(0.f, 1.f, 0.5f), -0.015f, 0.03f, 0.016f);
      lg = sycl::fmin(lg, leg(V3{-0.07f, 0.3f, 0.2f} + b, 0.3f, swing(sRF, cRF), raise(sRF, cRF, 0.5f), -0.015f, 0.03f, 0.016f));
      lg = sycl::fmin(lg, leg(V3{0.07f, 0.31f, -0.22f} + b, 0.31f, swing(0.f, -1.f), raise(0.f, -1.f, 0.5f), 0.03f, 0.04f, 0.016f));
      lg = sycl::fmin(lg, leg(V3{-0.07f, 0.31f, -0.22f} + b, 0.31f, swing(sRH, cRH), raise(sRH, cRH, 0.5f), 0.03f, 0.04f, 0.016f));
    }
    add(lg, 2);
    float body = sdRoundCone(p, V3{0.f, 0.35f, -0.24f} + b, V3{0.f, 0.37f, 0.18f} + b, 0.1f, 0.095f);
    const V3 hc = V3{0.f, 0.46f - 0.2f * head, 0.32f + 0.06f * head} + b;  // the head; down: sniffing the ground
    body = smin(body, sdRoundCone(p, V3{0.f, 0.38f, 0.2f} + b, hc, 0.08f, 0.065f), 0.04f);
    const V3 m = norm(V3{0.f, -0.25f - 0.6f * head, 0.95f - 0.4f * head});
    const V3 tip = hc + m * 0.16f;
    body = smin(body, sdRoundCone(p, hc, tip, 0.065f, 0.02f), 0.02f);
    const V3 ex{sycl::fabs(p.x), p.y, p.z};
    body = sycl::fmin(body, sdRoundCone(ex, hc + V3{0.04f, 0.04f, -0.02f}, hc + V3{0.05f, 0.13f, -0.03f}, 0.028f, 0.004f));  // ears
    const float chest = sdEllipsoid(p - V3{0.f, 0.32f, 0.22f} - b, {0.07f, 0.08f, 0.06f});
    add(body, chest < 0.01f || p.y < 0.28f + bob ? 1 : 0);
    // the tail: out behind, curving down, swinging a little as it trots
    const float tw = run ? 0.f : 0.06f * sycl::sin(w);
    const V3 t0 = V3{0.f, 0.36f, -0.3f} + b, t1 = V3{tw, 0.26f, -0.62f} + b;
    add(sdRoundCone(p, t0, t1, 0.045f, 0.075f), p.z < -0.6f ? 1 : 0);
    add(len(p - tip) - 0.016f, 2);
    add(len(ex - (hc + m * 0.05f + V3{0.035f, 0.035f, 0.f})) - 0.012f, 2);
    return d;
  }
  // rabbit: sitting (stand), hopping (walk, run): the body rises and stretches, the hind legs kick back
  const float far = sdBox(p - V3{0.f, 0.3f, 0.f}, {0.12f, 0.3f, 0.26f});
  if (far > 0.04f) return far;
  const float hop = gait < 0.5f ? 0.f : sycl::sin(3.1415927f * ph), hh = (run ? 0.16f : 0.07f) * hop, st = (run ? 0.05f : 0.025f) * hop;
  const V3 b{0.f, hh, 0.f};
  const float hd = head;
  float body = sdEllipsoid(p - V3{0.f, 0.12f, -0.02f} - b, {0.085f, 0.095f, 0.13f + st});
  const V3 hc = V3{0.f, 0.21f - 0.08f * hd, 0.1f + 0.04f * hd + st} + b;
  body = smin(body, len(p - hc) - 0.058f, 0.035f);
  const V3 ex{sycl::fabs(p.x), p.y, p.z};
  const float earBack = gait > 1.5f ? 0.09f : 0.f;  // running: flattened back
  body = sycl::fmin(body, sdRoundCone(ex, hc + V3{0.02f, 0.03f, -0.02f}, hc + V3{0.03f, 0.15f - earBack, -0.04f - earBack}, 0.018f, 0.012f));
  // feet: hind feet flat under the body, kicked back mid-hop; small front paws
  const float kick = 0.08f * hop;
  body = sycl::fmin(body, sdEllipsoid(ex - (V3{0.05f, 0.025f + 0.5f * hh, -0.06f - kick}), {0.025f, 0.025f, 0.07f}));
  body = sycl::fmin(body, sdEllipsoid(ex - (V3{0.03f, 0.03f + 0.3f * hh, 0.08f + 0.5f * st}), {0.018f, 0.03f, 0.02f}));
  add(body, 0);
  add(len(p - V3{0.f, 0.13f, -0.16f - st} - b) - 0.035f, 1);  // the tail
  add(len(ex - (hc + V3{0.035f, 0.015f, 0.03f})) - 0.011f, 2);  // eyes
  return d;
}
// Your pets (pet.hpp; item shapes 55 dog, 56 cat), in meters, facing +z, standing on y = 0. The
// pose (Pet::pose) packs: gait phase 0..1 + 2 x gait (0 stand, 1 walk, 2 run) + 8 x the head (0 up ..
// 7 down) + 64 x (posture x 4 + how far into it, 0..3) + 2048 floppy ears + 4096 a stick in the mouth
// + 8192 wagging (the phase swings the tail). Postures: 0 standing, 1 sitting, 2 lying (head down:
// asleep, eyes shut), 3 a play bow (a cat: crouched to pounce), 4 leaping. The cat is the same build at
// 0.52 the size with its own head, ears and tail. Parts: 0 coat, 1 the pale chest, 2 dark (nose, eyes;
// the stick), 3 paws, 4 the muzzle.
static inline float petShape(int cat, V3 pw, float pose, int &part) {
  const float k = cat ? 0.52f : 1.f, ik = 1.f / k;
  const V3 p = pw * ik;  // (in the dog's meters)
  const float far = sdBox(p - V3{0.f, 0.52f, -0.06f}, {0.32f, 0.56f, 0.84f});
  if (far > 0.05f) { part = 0; return far * k; }
  const int I = int(sycl::floor(pose));
  const float ph = pose - float(I), w = 6.2831853f * ph;
  const int gait = (I >> 1) & 3, hl = (I >> 3) & 7, code = (I >> 6) & 31;
  const bool floppy = !cat && ((I >> 11) & 1), stick = !cat && ((I >> 12) & 1), wag = (I >> 13) & 1;
  const int post = sycl::min(code >> 2, 4);
  const float b = float(code & 3) * (1.f / 3.f), head = float(hl) * (1.f / 7.f);
  float d = 1e30f; part = 0;
  auto add = [&](float di, int pi) { if (di < d) { d = di; part = pi; } };
  auto mixv = [&](V3 a, V3 c) { return a + (c - a) * b; };
  // the posture's key points (standing, and the one it's going into by b)
  struct Pts { V3 hip, sh, hd, fTop, fKnee, fFoot, hTop, hKnee, hFoot, t0, t1, t2; };
  Pts s{{0.f, 0.47f, -0.25f}, {0.f, 0.49f, 0.19f}, {0.f, 0.7f, 0.34f},
        {0.075f, 0.42f, 0.2f}, {0.075f, 0.21f, 0.19f}, {0.075f, 0.f, 0.22f},
        {0.08f, 0.43f, -0.27f}, {0.08f, 0.22f, -0.35f}, {0.08f, 0.f, -0.28f},
        {0.f, 0.52f, -0.36f}, {0.f, 0.66f, -0.46f}, {0.f, 0.75f, -0.5f}};
  if (cat) { s.t1 = {0.f, 0.8f, -0.52f}; s.t2 = {0.f, 1.02f, -0.46f}; s.hd = {0.f, 0.66f, 0.3f}; }
  Pts g = s;
  if (post == 1) {         // sitting
    g = {{0.f, 0.17f, -0.17f}, {0.f, 0.47f, 0.1f}, {0.f, 0.74f, 0.22f},
         {0.075f, 0.4f, 0.12f}, {0.075f, 0.2f, 0.16f}, {0.075f, 0.f, 0.19f},
         {0.09f, 0.18f, -0.17f}, {0.125f, 0.14f, 0.04f}, {0.085f, 0.f, 0.f},
         {0.f, 0.12f, -0.3f}, {0.f, 0.03f, -0.44f}, {0.05f, 0.025f, -0.58f}};
    if (cat) { g.t1 = {0.16f, 0.03f, -0.3f}; g.t2 = {0.2f, 0.03f, 0.f}; g.hd = {0.f, 0.72f, 0.18f}; }
  } else if (post == 2) {  // lying down, front paws forward
    g = {{0.f, 0.15f, -0.27f}, {0.f, 0.17f, 0.15f}, {0.f, 0.36f, 0.33f},
         {0.08f, 0.12f, 0.16f}, {0.08f, 0.06f, 0.3f}, {0.075f, 0.f, 0.45f},
         {0.1f, 0.14f, -0.27f}, {0.155f, 0.09f, -0.1f}, {0.12f, 0.f, -0.3f},
         {0.f, 0.14f, -0.37f}, {0.06f, 0.04f, -0.52f}, {0.16f, 0.03f, -0.62f}};
    if (cat) { g.t1 = {0.18f, 0.04f, -0.38f}; g.t2 = {0.26f, 0.04f, -0.05f}; }
  } else if (post == 3) {  // a play bow (the dog), crouched to pounce (the cat)
    g = s;
    g.sh = {0.f, 0.24f, 0.2f}; g.hd = {0.f, 0.36f, 0.38f};
    g.fTop = {0.075f, 0.2f, 0.22f}; g.fKnee = {0.075f, 0.05f, 0.33f}; g.fFoot = {0.075f, 0.f, 0.48f};
    g.t1 = {0.f, 0.74f, -0.48f}; g.t2 = {0.f, 0.86f, -0.5f};
    if (cat) {  // low all over, haunches up a little, the tail out behind
      g.hip = {0.f, 0.3f, -0.25f}; g.hTop = {0.08f, 0.28f, -0.27f}; g.hKnee = {0.13f, 0.12f, -0.12f}; g.hFoot = {0.08f, 0.f, -0.3f};
      g.sh = {0.f, 0.22f, 0.17f}; g.hd = {0.f, 0.3f, 0.36f};
      g.t0 = {0.f, 0.3f, -0.36f}; g.t1 = {0.f, 0.22f, -0.6f}; g.t2 = {0.f, 0.2f, -0.86f};
    }
  } else if (post == 4) {  // leaping: stretched out, front paws reaching
    g = s;
    g.hip = {0.f, 0.5f, -0.27f}; g.sh = {0.f, 0.58f, 0.2f}; g.hd = {0.f, 0.74f, 0.38f};
    g.fTop = {0.075f, 0.52f, 0.22f}; g.fKnee = {0.075f, 0.42f, 0.38f}; g.fFoot = {0.075f, 0.36f, 0.56f};
    g.hTop = {0.08f, 0.46f, -0.28f}; g.hKnee = {0.08f, 0.32f, -0.42f}; g.hFoot = {0.08f, 0.22f, -0.62f};
    g.t0 = {0.f, 0.5f, -0.37f}; g.t1 = {0.f, 0.52f, -0.58f}; g.t2 = {0.f, 0.56f, -0.8f};
  }
  const V3 hip = mixv(s.hip, g.hip), sh = mixv(s.sh, g.sh);
  // the head: up, or down to the ground (sniffing, eating; lying: asleep on the paws)
  const V3 hdDown = post == 2 ? V3{0.f, 0.12f, 0.43f} : V3{0.f, 0.2f, 0.44f};
  const V3 hd = mixv(s.hd, g.hd) + (hdDown - mixv(s.hd, g.hd)) * (head * (post == 2 ? b : 1.f));
  const bool asleep = post == 2 && hl == 7 && b > 0.9f;
  const float bob = gait == 2 ? 0.03f * sycl::sin(2.f * w) : 0.f;
  const V3 B{0.f, bob, 0.f};
  // the body: a tapered barrel, a deep chest, the haunches
  const float rr = cat ? 0.115f : 0.135f;
  float body = sdRoundCone(p, hip + B, sh + B, rr, rr + 0.015f);
  body = smin(body, sdEllipsoid(p - (sh + B + V3{0.f, -0.04f, 0.03f}), {cat ? 0.115f : 0.13f, cat ? 0.15f : 0.17f, cat ? 0.12f : 0.14f}), 0.05f);
  body = smin(body, sdEllipsoid(p - (hip + B), {cat ? 0.11f : 0.125f, cat ? 0.13f : 0.14f, cat ? 0.12f : 0.13f}), 0.05f);
  // legs: walking (diagonal pairs) or running (a gallop) only when standing
  const float A = post == 0 && gait > 0 ? (gait == 1 ? 0.09f : 0.17f) : 0.f, lift = gait == 1 ? 0.06f : 0.1f;
  float lg = 1e30f;
  const float side = sycl::fabs(p.x);
  for (int f = 0; f < 2; ++f) {      // front, hind
    for (int sd = 0; sd < 2; ++sd) {  // left, right
      const float sg = sd ? -1.f : 1.f;
      const float off = gait == 2 ? (f ? 0.5f : 0.f) + (sd ? 0.08f : 0.f) : (f ? 0.5f : 0.f) + (sd ? 0.5f : 0.f);
      const float a = w + 6.2831853f * off, sw = A * sycl::sin(a), up = A > 0.f ? lift * sycl::fmax(sycl::cos(a), 0.f) : 0.f;
      const V3 top = f ? mixv(s.hTop, g.hTop) : mixv(s.fTop, g.fTop), kn = f ? mixv(s.hKnee, g.hKnee) : mixv(s.fKnee, g.fKnee);
      V3 ft = f ? mixv(s.hFoot, g.hFoot) : mixv(s.fFoot, g.fFoot);
      ft = ft + V3{0.f, up, sw};
      const V3 knee = kn + V3{0.f, 0.5f * up, 0.5f * sw};
      const V3 T{sg * top.x, top.y + bob, top.z}, K{sg * knee.x, knee.y + bob * 0.5f, knee.z}, F{sg * ft.x, ft.y, ft.z};
      const float r0 = f ? 0.062f : 0.052f;
      lg = sycl::fmin(lg, sycl::fmin(sdRoundCone(p, T, K, r0, 0.037f), sdRoundCone(p, K, F + V3{0.f, 0.025f, 0.f}, 0.037f, 0.03f)));
      lg = sycl::fmin(lg, sdEllipsoid(p - (F + V3{0.f, 0.022f, 0.02f}), {0.032f, 0.024f, 0.045f}));  // the paw
    }
  }
  (void)side;
  // the neck and head; the muzzle points along m (level, or down as the head goes down)
  const V3 nb = sh + B + V3{0.f, 0.06f, 0.05f};
  body = smin(body, sdRoundCone(p, nb, hd, cat ? 0.075f : 0.085f, cat ? 0.065f : 0.075f), 0.04f);
  const float down = sycl::fmin(sycl::fmax((sh.y + 0.2f - hd.y) * 2.f, 0.f), 1.f);
  const V3 m = norm(V3{0.f, -0.15f - 0.75f * down, 1.f - 0.5f * down});
  const V3 up{0.f, m.z, -m.y};
  const float hr = cat ? 0.105f : 0.1f;
  body = smin(body, sdEllipsoid(p - hd, {hr, hr * 0.95f, hr * 1.1f}), 0.03f);
  const float mz = cat ? 0.06f : 0.17f;
  const float muzzle = sdRoundCone(p, hd + m * 0.04f - up * 0.015f, hd + m * mz - up * (cat ? 0.03f : 0.025f), cat ? 0.05f : 0.055f, cat ? 0.035f : 0.038f);
  const V3 ex{side, p.y, p.z};
  // ears: pricked (the dog's up, the cat's pointed), or floppy, hanging at the sides
  float ears;
  if (floppy) ears = sdEllipsoid(ex - (hd + up * 0.02f - m * 0.02f + V3{0.085f, -0.035f, 0.f}), {0.02f, 0.075f, 0.045f});
  else ears = sdRoundCone(ex, hd + up * (cat ? 0.07f : 0.05f) - m * 0.02f + V3{cat ? 0.055f : 0.045f, 0.f, 0.f},
                          hd + up * (cat ? 0.17f : 0.15f) - m * 0.04f + V3{cat ? 0.075f : 0.065f, 0.f, 0.f}, cat ? 0.04f : 0.03f, 0.005f);
  // the tail: three points, swung side to side when wagging (the phase)
  const float wg = wag ? sycl::sin(w) : 0.f;
  const V3 t0 = mixv(s.t0, g.t0) + B, t1 = mixv(s.t1, g.t1) + B + V3{0.08f * wg, 0.f, 0.f}, t2 = mixv(s.t2, g.t2) + B + V3{0.16f * wg, 0.f, 0.f};
  const float tr = cat ? 0.035f : 0.032f;
  const float tail = sycl::fmin(sdRoundCone(p, t0, t1, tr, tr * 0.9f), sdRoundCone(p, t1, t2, tr * 0.9f, cat ? tr * 0.8f : tr * 0.6f));
  // pale: a bib down the chest
  const V3 rc = p - (sh + B);
  const int bodyPart = rc.z > 0.08f && rc.y < 0.04f && rc.y > -0.24f && sycl::fabs(p.x) < 0.075f ? 1 : 0;  // (a bib down the front of the chest: a pale band underneath reads as a diaper)
  add(smin(body, lg, 0.04f), lg < body ? (p.y < 0.13f ? 3 : 0) : bodyPart);
  add(muzzle, 4);
  add(ears, 0);
  add(tail, cat && post != 1 && post != 2 ? 0 : 0);
  add(len(p - (hd + m * (mz + 0.015f) - up * 0.01f)) - (cat ? 0.014f : 0.022f), 2);  // the nose
  if (!asleep) add(len(ex - (hd + m * 0.06f + up * 0.035f + V3{cat ? 0.05f : 0.042f, 0.f, 0.f})) - (cat ? 0.018f : 0.014f), 2);  // eyes
  else add(sdRoundCone(ex, hd + m * 0.065f + up * 0.03f + V3{0.03f, 0.f, 0.f}, hd + m * 0.055f + up * 0.03f + V3{0.06f, 0.f, 0.f}, 0.006f, 0.006f), 2);
  if (stick) add(sdRoundCone(p, hd + m * 0.12f - up * 0.04f + V3{-0.22f, 0.f, 0.f}, hd + m * 0.12f - up * 0.04f + V3{0.22f, 0.f, 0.f}, 0.018f, 0.015f), 2);
  return d * k;
}
static inline float itemShape(int kind, V3 q, float amt, int &part) {
  float d = 1e30f; part = 0;
  auto add = [&](float di, int pi) { if (di < d) { d = di; part = pi; } };
  switch (kind) {
    case 0:   // jar of honey: amber glass, a cloth cap tied with string
    case 6: { // pot of jam: shorter, dark red, a white cap
      const float h = kind == 0 ? 0.13f : 0.1f;
      add(sdCyl(q, kind == 0 ? 0.062f : 0.055f, 0.f, h) - 0.008f, 0);
      add(sdCyl(q, 0.07f, h, h + 0.022f) - 0.004f, 1);
      add(sdTorusY(q - V3{0.f, h - 0.004f, 0.f}, 0.066f, 0.004f), 2);
      break;
    }
    case 1: { // letter: a bundle of envelopes tied crosswise
      add(sdBox(q - V3{0.f, 0.022f, 0.f}, {0.11f, 0.02f, 0.075f}) - 0.003f, 0);
      add(sdBox(q - V3{0.f, 0.022f, 0.f}, {0.008f, 0.0245f, 0.0785f}), 1);
      add(sdBox(q - V3{0.f, 0.022f, 0.f}, {0.1135f, 0.0245f, 0.008f}), 1);
      break;
    }
    case 2: { // basket of eggs: a wicker bowl with a handle, eggs inside
      float bowl = sycl::fmax(sdCyl(q, 0.13f, 0.f, 0.1f) - 0.006f, -(sdCyl(q, 0.115f, 0.015f, 0.2f)));
      add(bowl, 0);
      V3 hq{q.x, q.y - 0.1f, q.z};
      const float ring = sycl::sqrt(hq.x * hq.x + hq.y * hq.y) - 0.12f;
      add(sycl::fmax(sycl::sqrt(ring * ring + hq.z * hq.z) - 0.009f, -hq.y), 0);
      for (int k = 0; k < 4; ++k) {
        float a = 1.5708f * k + 0.4f, c, sn = sycl::sincos(a, &c);
        add(sdEllipsoid(q - V3{0.055f * c, 0.06f, 0.055f * sn}, {0.03f, 0.042f, 0.03f}), 1);
      }
      break;
    }
    case 3: { // loaf of bread, scored on top
      float loaf = sdEllipsoid(q - V3{0.f, 0.045f, 0.f}, {0.14f, 0.07f, 0.08f});
      loaf = sycl::fmax(loaf, -q.y);
      const float u = q.x * 14.f + 0.5f, sc = sycl::fabs(u - sycl::floor(u) - 0.5f) / 14.f - 0.006f;  // three cuts across
      add(sycl::fmax(loaf, -sycl::fmax(sc, 0.103f - q.y)), 0);
      break;
    }
    case 4: { // wool scarf: a coil with a tail hanging out
      add(sdTorusY(q - V3{0.f, 0.03f, 0.f}, 0.07f, 0.032f), 0);
      add(sdTorusY(q - V3{0.f, 0.075f, 0.f}, 0.055f, 0.028f), 0);
      add(sdBox(q - V3{0.13f, 0.012f, 0.03f}, {0.07f, 0.008f, 0.035f}) - 0.004f, 1);
      break;
    }
    case 5: { // bag of apples: a burlap sack, apples spilling out
      add(sdEllipsoid(q - V3{0.f, 0.09f, 0.f}, {0.11f, 0.1f, 0.1f}), 0);
      add(sdRoundCone(q, V3{0.f, 0.17f, 0.f}, V3{0.f, 0.21f, 0.f}, 0.035f, 0.045f), 0);
      add(sdCyl(q, 0.04f, 0.172f, 0.182f) - 0.003f, 2);
      add(len(q - V3{0.15f, 0.036f, 0.03f}) - 0.036f, 1);
      add(len(q - V3{0.12f, 0.034f, -0.07f}) - 0.034f, 1);
      break;
    }
    case 8: { // bundle of herbs: leafy stems tied with twine, a few small flowers
      for (int k = 0; k < 5; ++k) {
        const float z = -0.045f + 0.0225f * k, y = 0.03f + 0.012f * float(k & 1), x1 = 0.1f + 0.02f * float((k * 3) % 4) / 3.f;
        add(sdRoundCone(q, V3{-0.12f, 0.022f, 0.3f * z}, V3{x1, y, z}, 0.006f, 0.005f), 0);
        add(sdEllipsoid(q - V3{x1 - 0.02f, y + 0.004f, z}, {0.045f, 0.012f, 0.02f}), 0);
        add(len(q - V3{x1 + 0.024f, y + 0.008f, z}) - (k & 1 ? 0.016f : 0.013f), 2);  // a flower head on each
      }
      add(sdTorusY(V3{q.y - 0.024f, q.x + 0.04f, q.z}, 0.02f, 0.005f), 1);
      break;
    }
    case 9: { // mushrooms, growing: three caps on short stems
      for (int k = 0; k < 3; ++k) {
        const float a = 2.1f * k, r = k ? 0.05f : 0.f, h = k == 0 ? 0.075f : k == 1 ? 0.055f : 0.04f, cr = k == 0 ? 0.045f : 0.035f;
        const V3 b{r * sycl::cos(a), 0.f, r * sycl::sin(a)};
        add(sdCyl(q - b, 0.011f, -0.01f, h), 1);
        add(sycl::fmax(sdEllipsoid(q - b - V3{0.f, h, 0.f}, {cr, 0.03f, cr}), h - 0.004f - q.y), 0);
      }
      break;
    }
    case 10: { // wildflowers, growing: a clump of stems with heads in two colors, leaves at the foot
      add(sdEllipsoid(q - V3{0.f, 0.012f, 0.f}, {0.07f, 0.015f, 0.06f}), 0);
      for (int k = 0; k < 6; ++k) {
        const float a = 1.047f * k + 0.3f, r = 0.035f + 0.012f * float(k % 3), h = 0.13f + 0.025f * float((k * 5) % 4);
        const V3 top{r * 1.4f * sycl::cos(a), h, r * 1.4f * sycl::sin(a)};
        add(sdRoundCone(q, V3{r * 0.4f * sycl::cos(a), 0.f, r * 0.4f * sycl::sin(a)}, top, 0.004f, 0.003f), 0);
        add(len(q - top) - 0.02f, 2 + (k & 1));
      }
      break;
    }
    case 11: { // berries, growing: a leafy sprig hung with red berries
      for (int k = 0; k < 5; ++k) {
        const float a = 1.2566f * k, y = 0.04f + 0.03f * float(k % 3);
        const V3 lc{0.045f * sycl::cos(a), y, 0.045f * sycl::sin(a)};
        add(sdEllipsoid(q - lc, {0.045f, 0.012f, 0.03f}), 0);
        add(len(q - lc - V3{0.02f * sycl::cos(a + 0.6f), -0.018f, 0.02f * sycl::sin(a + 0.6f)}) - 0.014f, 1);
        add(len(q - lc - V3{0.03f * sycl::cos(a - 0.5f), -0.022f, 0.03f * sycl::sin(a - 0.5f)}) - 0.012f, 1);
      }
      add(sdRoundCone(q, V3{0.f, 0.f, 0.f}, V3{0.f, 0.11f, 0.f}, 0.008f, 0.005f), 2);
      break;
    }
    case 12: { // herbs, growing: upright leafy stems with purple flower heads
      for (int k = 0; k < 5; ++k) {
        const float a = 1.2566f * k + 0.5f, r = 0.03f, h = 0.12f + 0.02f * float(k & 1);
        const V3 b{r * sycl::cos(a), 0.f, r * sycl::sin(a)}, top{r * 1.6f * sycl::cos(a), h, r * 1.6f * sycl::sin(a)};
        add(sdRoundCone(q, b, top, 0.005f, 0.004f), 0);
        add(sdEllipsoid(q - (b + top) * 0.5f - V3{0.012f * sycl::cos(a), 0.f, 0.012f * sycl::sin(a)}, {0.025f, 0.008f, 0.018f}), 0);
        add(len(q - top - V3{0.f, 0.012f, 0.f}) - 0.014f, 2);
      }
      break;
    }
    case 13: { // cooking fire: a ring of stones round crossed logs, an iron pot hung from a tripod
      for (int k = 0; k < 9; ++k) {
        const float a = 0.698f * k, c = sycl::cos(a), sn = sycl::sin(a);
        add(sdEllipsoid(q - V3{0.19f * c, 0.018f, 0.19f * sn}, {0.04f, 0.03f, 0.036f}), 0);
      }
      for (int k = 0; k < 3; ++k) {
        const float a = 2.094f * k + 0.3f, c = sycl::cos(a), sn = sycl::sin(a);
        add(sdRoundCone(q, V3{0.13f * c, 0.012f, 0.13f * sn}, V3{-0.02f * c, 0.06f, -0.02f * sn}, 0.016f, 0.012f), 1);    // logs, leaning in
        add(sdRoundCone(q, V3{0.2f * c, 0.f, 0.2f * sn}, V3{0.f, 0.33f, 0.f}, 0.006f, 0.005f), 3);                       // tripod legs
      }
      add(sycl::fmax(sdEllipsoid(q - V3{0.f, 0.18f, 0.f}, {0.06f, 0.05f, 0.06f}), q.y - 0.205f), 2);                       // pot
      add(sdTorusY(q - V3{0.f, 0.205f, 0.f}, 0.05f, 0.005f), 2);                                                              // its rim
      add(sdRoundCone(q, V3{0.f, 0.21f, 0.f}, V3{0.f, 0.33f, 0.f}, 0.003f, 0.003f), 2);                                      // chain
      break;
    }
    // furniture: modeled in meters (p), life size at kFurnScale; local +z: its front
    case 14: { // bed: a wooden frame with a headboard (-x), mattress, pillow and a quilt
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      add((sdBox(p - V3{0.f, 0.24f, 0.f}, {0.93f, 0.11f, 0.45f}) - 0.02f) * u, 0);
      add((sdBox(p - V3{-0.91f, 0.43f, 0.f}, {0.035f, 0.4f, 0.45f}) - 0.015f) * u, 0);   // headboard
      add((sdBox(p - V3{0.91f, 0.3f, 0.f}, {0.035f, 0.18f, 0.45f}) - 0.015f) * u, 0);    // footboard
      add((sdBox(p - V3{0.f, 0.4f, 0.f}, {0.86f, 0.06f, 0.41f}) - 0.03f) * u, 1);        // mattress
      add(sdEllipsoid(p - V3{-0.66f, 0.52f, 0.f}, {0.17f, 0.07f, 0.3f}) * u, 1);          // pillow
      add((sdBox(p - V3{0.27f, 0.43f, 0.f}, {0.6f, 0.065f, 0.44f}) - 0.025f) * u, 2);    // quilt
      break;
    }
    case 15: { // chest: a wooden box with a lid, iron bands and a lock in front
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      add((sdBox(p - V3{0.f, 0.24f, 0.f}, {0.43f, 0.23f, 0.25f}) - 0.015f) * u, 0);
      add((sdBox(p - V3{0.f, 0.52f, 0.f}, {0.445f, 0.05f, 0.265f}) - 0.025f) * u, 0);    // lid
      for (int k = -1; k <= 1; k += 2)
        add(sdBox(p - V3{0.3f * k, 0.3f, 0.f}, {0.025f, 0.3f, 0.285f}) * u, 1);          // bands
      add(sdBox(p - V3{0.f, 0.43f, 0.27f}, {0.05f, 0.065f, 0.02f}) * u, 1);              // lock
      break;
    }
    case 16: { // stove: an iron box with a brass-trimmed fire door, a stove pipe and a copper pot on top
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      add((sdBox(p - V3{0.f, 0.42f, 0.f}, {0.3f, 0.32f, 0.26f}) - 0.02f) * u, 0);
      for (int k = -1; k <= 1; k += 2)
        add(sdBox(p - V3{0.24f * k, 0.06f, 0.f}, {0.04f, 0.06f, 0.2f}) * u, 0);          // feet
      add(sdBox(p - V3{0.f, 0.4f, 0.28f}, {0.15f, 0.11f, 0.02f}) * u, 1);                // fire door
      add(sdCyl(p - V3{-0.15f, 0.f, -0.12f}, 0.06f, 0.7f, 1.35f) * u, 0);                // stove pipe
      add(sycl::fmax(sdCyl(p - V3{0.1f, 0.f, 0.03f}, 0.12f, 0.74f, 0.9f) - 0.01f, -sdCyl(p - V3{0.1f, 0.f, 0.03f}, 0.1f, 0.78f, 1.f)) * u, 2);  // pot
      break;
    }
    case 20: { // workbench: a thick top on four legs and a shelf; a saw, a hammer and a half-carved bird on top
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.48f, 0.f}, {0.68f, 0.5f, 0.33f});
      if (far > 0.05f) { d = far * u; break; }
      add((sdBox(p - V3{0.f, 0.86f, 0.f}, {0.64f, 0.035f, 0.29f}) - 0.008f) * u, 0);           // top
      for (int k = -1; k <= 1; k += 2)
        for (int l = -1; l <= 1; l += 2)
          add(sdBox(p - V3{0.57f * k, 0.41f, 0.22f * l}, {0.04f, 0.41f, 0.04f}) * u, 1);        // legs
      add(sdBox(p - V3{0.f, 0.18f, 0.f}, {0.56f, 0.015f, 0.2f}) * u, 1);                       // shelf
      add(sdBox(p - V3{-0.28f, 0.9f, 0.06f}, {0.2f, 0.003f, 0.055f}) * u, 2);                   // saw blade
      add(sdBox(p - V3{-0.52f, 0.915f, 0.06f}, {0.05f, 0.018f, 0.035f}) * u, 0);                // its handle
      add(sdRoundCone(p, V3{0.06f, 0.912f, 0.12f}, V3{0.3f, 0.912f, 0.18f}, 0.014f, 0.012f) * u, 1);  // hammer
      add(sdBox(p - V3{0.06f, 0.925f, 0.12f}, {0.022f, 0.025f, 0.06f}) * u, 2);
      add(sdEllipsoid(p - V3{0.36f, 0.94f, -0.12f}, {0.075f, 0.045f, 0.04f}) * u, 3);           // the bird
      add((len(p - V3{0.42f, 0.995f, -0.12f}) - 0.03f) * u, 3);
      add(sdEllipsoid(p - V3{0.27f, 0.955f, -0.12f}, {0.05f, 0.012f, 0.03f}) * u, 3);           // its tail
      break;
    }
    case 21: { // wall shelf on two brackets, and what's on show on it (amt: bits 1 sachet, 2 bird, 3 spoon)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 1.12f, 0.f}, {0.53f, 0.18f, 0.16f});
      if (far > 0.05f) { d = far * u; break; }
      add((sdBox(p - V3{0.f, 1.12f, 0.f}, {0.5f, 0.018f, 0.13f}) - 0.004f) * u, 0);
      for (int k = -1; k <= 1; k += 2) add(sdBox(p - V3{0.4f * k, 1.03f, -0.08f}, {0.018f, 0.075f, 0.045f}) * u, 0);
      const int bits = int(amt + 0.5f);
      if (bits & 2) {  // a herb sachet: a little cloth bag tied at the neck
        add(sdEllipsoid(p - V3{-0.3f, 1.2f, 0.f}, {0.055f, 0.065f, 0.05f}) * u, 1);
        add(sdRoundCone(p, V3{-0.3f, 1.25f, 0.f}, V3{-0.3f, 1.3f, 0.f}, 0.022f, 0.032f) * u, 1);
        add(sdTorusY(p - V3{-0.3f, 1.255f, 0.f}, 0.024f, 0.006f) * u, 3);
      }
      if (bits & 4) {  // a carved bird
        add(sdEllipsoid(p - V3{0.f, 1.19f, 0.f}, {0.08f, 0.05f, 0.045f}) * u, 2);
        add((len(p - V3{0.07f, 1.245f, 0.f}) - 0.034f) * u, 2);
        add(sdEllipsoid(p - V3{-0.085f, 1.2f, 0.f}, {0.05f, 0.012f, 0.03f}) * u, 2);
        add(sdRoundCone(p, V3{0.1f, 1.245f, 0.f}, V3{0.125f, 1.24f, 0.f}, 0.01f, 0.003f) * u, 3);  // beak
      }
      if (bits & 8) {  // a wooden spoon, laid across
        add(sdRoundCone(p, V3{0.2f, 1.15f, 0.06f}, V3{0.36f, 1.15f, -0.02f}, 0.01f, 0.008f) * u, 2);
        add(sdEllipsoid(p - V3{0.41f, 1.152f, -0.045f}, {0.045f, 0.014f, 0.032f}) * u, 2);
      }
      break;
    }
    case 22: { // flower wreath, hung flat on a wall (local z: out of the wall): leaves round a ring, flowers, a red bow
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.2f, 0.f}, {0.27f, 0.27f, 0.08f});
      if (far > 0.05f) { d = far * u; break; }
      const V3 r{p.x, p.y - 0.2f, p.z};
      const float a = sycl::sqrt(r.x * r.x + r.y * r.y) - 0.19f;
      add((sycl::sqrt(a * a + r.z * r.z) - 0.045f) * u, 0);
      for (int k = 0; k < 8; ++k) {
        const float an = 0.785f * k + 0.3f;
        add((len(r - V3{0.19f * sycl::cos(an), 0.19f * sycl::sin(an), 0.035f}) - 0.03f) * u, 1 + (k & 1));
      }
      for (int k = -1; k <= 1; k += 2) {
        add(sdEllipsoid(r - V3{0.045f * k, -0.2f, 0.05f}, {0.045f, 0.025f, 0.012f}) * u, 3);
        add(sdRoundCone(r, V3{0.01f * k, -0.21f, 0.05f}, V3{0.04f * k, -0.3f, 0.045f}, 0.012f, 0.008f) * u, 3);
      }
      break;
    }
    // the villagers' work, in meters at kFurnScale like the furniture (amt: how far along)
    case 17: { // crop bed: two ridges of tilled soil along x, three cabbages on each (amt: growth 0..1, ripe at 1)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.13f, 0.f}, {0.66f, 0.22f, 0.52f});  // (far from it all: one box, not 30 ellipsoids)
      if (far > 0.05f) { d = far * u; break; }
      for (int r = -1; r <= 1; r += 2)
        add((sdBox(p - V3{0.f, -0.03f, 0.25f * r}, {0.58f, 0.07f, 0.1f}) - 0.045f) * u, 0);
      const float g = sycl::fmin(sycl::fmax(amt, 0.f), 1.f);
      // the plants on this ridge nearest p: the one in its cell and the next one along (they may touch)
      const int col = sycl::min(sycl::max(int(sycl::floor(p.x / 0.4f + 1.5f)), 0), 2), col2 = p.x > -0.4f + 0.4f * float(col) ? col + 1 : col - 1;
      if (g > 0.08f)
        for (int t = 0; t < 2; ++t) {
          const int k = (t ? col2 : col) + (p.z > 0.f ? 3 : 0);
          if ((t ? col2 : col) < 0 || (t ? col2 : col) > 2) continue;
          const float s = (0.05f + 0.15f * g) * (0.88f + 0.05f * float((k * 7) % 5));
          const V3 c{-0.4f + 0.4f * float(k % 3), 0.09f, k < 3 ? -0.25f : 0.25f};
          for (int l = 0; l < 5; ++l) {  // outer leaves, cupped round the middle
            const float a = 1.2566f * l + 0.5f * float(k), ca = sycl::cos(a), sa = sycl::sin(a);
            add(sdEllipsoid(p - c - V3{0.45f * s * ca, 0.3f * s, 0.45f * s * sa}, {0.6f * s, 0.3f * s, 0.6f * s}) * u, 1);
          }
          if (g > 0.4f) add((len(p - c - V3{0.f, 0.55f * s, 0.f}) - 0.55f * s * (g - 0.25f) / 0.75f) * u, 2);  // the head, filling out
        }
      break;
    }
    case 18: { // woodpile: split logs stacked between two posts, a chopping stump with the axe in it (amt: logs, up to 15)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.16f, 0.38f, 0.045f}, {0.88f, 0.39f, 0.34f});
      if (far > 0.05f) { d = far * u; break; }
      for (int k = -1; k <= 1; k += 2) {
        add(sdBox(p - V3{0.62f * k, 0.36f, 0.f}, {0.035f, 0.36f, 0.035f}) * u, 2);   // posts
        add(sdBox(p - V3{0.f, 0.035f, 0.15f * k}, {0.66f, 0.035f, 0.04f}) * u, 2);   // rails on the ground
      }
      const int n = sycl::min(int(amt + 0.5f), 15), full = n / 5;
      // rows of 5, from the bottom; each log along z, its cut end to the front. The full rows: only
      // the log in p's cell (0.22 m apart, 0.2 m thick: the nearest); the row on top, one by one
      auto logAt = [&](int k) {
        const float cx = -0.44f + 0.22f * float(k % 5), cy = 0.17f + 0.19f * float(k / 5);
        const float dr = sycl::sqrt((p.x - cx) * (p.x - cx) + (p.y - cy) * (p.y - cy)) - 0.1f, dz = sycl::fabs(p.z) - 0.24f;
        const float d = sycl::fmin(sycl::fmax(dr, dz), 0.f) + sycl::sqrt(sycl::fmax(dr, 0.f) * sycl::fmax(dr, 0.f) + sycl::fmax(dz, 0.f) * sycl::fmax(dz, 0.f));
        add(d * u, dz > dr ? 1 : 0);
      };
      if (full > 0) logAt(sycl::min(sycl::max(int(sycl::floor((p.y - 0.17f) / 0.19f + 0.5f)), 0), full - 1) * 5 +
                          sycl::min(sycl::max(int(sycl::floor((p.x + 0.44f) / 0.22f + 0.5f)), 0), 4));
      for (int k = full * 5; k < n; ++k) logAt(k);
      const V3 st = p - V3{0.85f, 0.f, 0.2f};  // (inside the bounding sphere: 1.2 m round 0.4 m up)
      add(sdCyl(st, 0.17f, 0.f, 0.34f) * u, st.y > 0.325f ? 1 : 0);                   // stump
      add(sdRoundCone(st, V3{0.02f, 0.36f, 0.f}, V3{-0.12f, 0.7f, 0.05f}, 0.018f, 0.015f) * u, 2);  // axe handle
      add(sdBox(st - V3{0.05f, 0.36f, 0.f}, {0.07f, 0.03f, 0.012f}) * u, 3);           // its head, in the stump
      break;
    }
    case 19: { // fish drying rack: two A-frames and a pole, fish hung from it by twine (amt: fish, up to 6)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.6f, 0.f}, {0.8f, 0.6f, 0.34f});
      if (far > 0.05f) { d = far * u; break; }
      for (int k = -1; k <= 1; k += 2)
        for (int l = -1; l <= 1; l += 2)
          add(sdRoundCone(p, V3{0.7f * k, 0.f, 0.3f * l}, V3{0.7f * k, 1.15f, 0.f}, 0.03f, 0.022f) * u, 0);
      add(sdRoundCone(p, V3{-0.76f, 1.12f, 0.f}, V3{0.76f, 1.12f, 0.f}, 0.025f, 0.025f) * u, 0);
      const int n = sycl::min(int(amt + 0.5f), 6);
      for (int k = 0; k < n; ++k) {
        const V3 f = p - V3{-0.5f + 0.2f * float(k), 0.f, 0.f};
        add(sdRoundCone(f, V3{0.f, 0.97f, 0.f}, V3{0.f, 1.11f, 0.f}, 0.004f, 0.004f) * u, 2);
        add(sdEllipsoid(f - V3{0.f, 0.8f, 0.f}, {0.055f, 0.15f, 0.022f}) * u, 1);       // hung by the tail: head down
        add(sdEllipsoid(f - V3{0.f, 0.97f, 0.f}, {0.05f, 0.035f, 0.01f}) * u, 1);       // tail fin
      }
      break;
    }
    // ---- what the villagers' stories leave (errand.hpp kStory; main.cpp places them), in meters
    case 23: { // rowing boat, bow along +x: a painted hull, wooden inside, two thwarts, oars shipped along the sides
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.2f, 0.f}, {1.2f, 0.4f, 0.8f});
      if (far > 0.05f) { d = far * u; break; }
      const V3 h = p - V3{0.f, 0.32f, 0.f};
      const float outer = sycl::fmax(sdEllipsoid(h, {1.15f, 0.36f, 0.46f}), h.y);   // the lower half of an ellipsoid
      const float inner = sdEllipsoid(h - V3{0.f, 0.02f, 0.f}, {1.07f, 0.31f, 0.39f});
      add(sycl::fmax(outer, -inner) * u, outer > -inner ? (h.y > -0.07f ? 3 : 0) : 1);  // the hull: a white band below the rim
      for (int k = -1; k <= 1; k += 2) add(sdBox(p - V3{0.38f * k, 0.25f, 0.f}, {0.08f, 0.02f, 0.37f}) * u, 1);  // thwarts
      if (amt < 0.5f) {  // (rowing, amt 1: the oars are out, drawn in the rower's hands: character.hpp kWorkRow)
        for (int k = -1; k <= 1; k += 2) add(sdRoundCone(p, V3{0.75f, 0.3f, 0.3f * k}, V3{-0.85f, 0.26f, 0.33f * k}, 0.018f, 0.018f) * u, 2);  // oars
        for (int k = -1; k <= 1; k += 2) add(sdBox(p - V3{-0.72f, 0.26f, 0.33f * k}, {0.14f, 0.01f, 0.04f}) * u, 2);  // their blades
      } else for (int k = -1; k <= 1; k += 2) add(sdBox(p - V3{0.5f, 0.335f, 0.405f * k}, {0.025f, 0.02f, 0.015f}) * u, 2);  // rowlocks
      break;
    }
    case 24: { // scarecrow: a post and crossbar, a red shirt, a sacking head, a straw hat, straw at the cuffs
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.75f, 0.f}, {0.75f, 0.78f, 0.3f});
      if (far > 0.05f) { d = far * u; break; }
      add(sdBox(p - V3{0.f, 0.66f, 0.f}, {0.03f, 0.66f, 0.03f}) * u, 0);                       // post
      add(sdRoundCone(p, V3{-0.52f, 1.06f, 0.f}, V3{0.52f, 1.06f, 0.f}, 0.055f, 0.055f) * u, 1);  // sleeves on the crossbar
      add(sdEllipsoid(p - V3{0.f, 0.95f, 0.f}, {0.2f, 0.24f, 0.13f}) * u, 1);                   // shirt
      add(sdEllipsoid(p - V3{0.f, 1.27f, 0.f}, {0.11f, 0.12f, 0.1f}) * u, 2);                   // head
      add(sdCyl(p - V3{0.f, 1.35f, 0.f}, 0.22f, 0.f, 0.012f) * u, 3);                           // hat: brim,
      add((sdCyl(p - V3{0.f, 1.35f, 0.f}, 0.105f, 0.f, 0.13f) - 0.01f) * u, 3);                // crown
      for (int k = -1; k <= 1; k += 2) add(sdRoundCone(p, V3{0.55f * k, 1.06f, 0.f}, V3{0.66f * k, 1.0f, 0.f}, 0.035f, 0.05f) * u, 3);  // straw cuffs
      add(sdRoundCone(p, V3{0.f, 0.72f, 0.f}, V3{0.f, 0.6f, 0.f}, 0.11f, 0.05f) * u, 3);          // and straw below the shirt
      break;
    }
    case 25: { // bench: a seat of three boards on four legs, a back of two rails, local +z: the front
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.43f, -0.03f}, {0.8f, 0.45f, 0.26f});
      if (far > 0.05f) { d = far * u; break; }
      for (int k = 0; k < 3; ++k) add((sdBox(p - V3{0.f, 0.44f, -0.12f + 0.12f * k}, {0.75f, 0.02f, 0.052f}) - 0.004f) * u, 0);
      for (int k = -1; k <= 1; k += 2) {
        add(sdBox(p - V3{0.62f * k, 0.21f, 0.14f}, {0.035f, 0.21f, 0.035f}) * u, 1);   // front legs
        add(sdBox(p - V3{0.62f * k, 0.43f, -0.2f}, {0.035f, 0.43f, 0.035f}) * u, 1);   // back legs, up to the back
        add(sdBox(p - V3{0.62f * k, 0.38f, -0.03f}, {0.03f, 0.025f, 0.2f}) * u, 1);    // seat rails
      }
      for (int k = 0; k < 2; ++k) add((sdBox(p - V3{0.f, 0.62f + 0.17f * k, -0.215f}, {0.72f, 0.045f, 0.014f}) - 0.004f) * u, 0);  // back rails
      break;
    }
    case 26: { // flower bed: a low border of logs round a mound of soil, two rows of flowers in mixed colors
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.2f, 0.f}, {0.7f, 0.25f, 0.32f});
      if (far > 0.05f) { d = far * u; break; }
      add(sycl::fmax(sdEllipsoid(p, {0.6f, 0.12f, 0.24f}), -p.y) * u, 0);                       // soil
      const float bx = sycl::fabs(p.x) - 0.62f, bz = sycl::fabs(p.z) - 0.26f;               // the border: a rounded rectangle ring
      const float ring = sycl::fabs(sycl::fmin(sycl::fmax(bx, bz), 0.f) + sycl::sqrt(sycl::fmax(bx, 0.f) * sycl::fmax(bx, 0.f) + sycl::fmax(bz, 0.f) * sycl::fmax(bz, 0.f))) - 0.035f;
      add(sycl::fmax(ring, sycl::fabs(p.y - 0.035f) - 0.035f) * u, 1);
      // flowers on a grid 0.17 m apart, 7 along x, 2 rows: only those in p's cell and its neighbor along x
      const int cx = sycl::min(sycl::max(int(sycl::floor(p.x / 0.17f + 3.5f)), 0), 6);
      for (int kx = sycl::max(cx - 1, 0); kx <= sycl::min(cx + 1, 6); ++kx)
        for (int kz = 0; kz < 2; ++kz) {
          const float fx = (kx - 3) * 0.17f + 0.03f * float(kz), fz = kz ? 0.09f : -0.09f, hgt = 0.26f + 0.06f * float((kx * 3 + kz) % 3);
          add(sdRoundCone(p, V3{fx, 0.06f, fz}, V3{fx, hgt, fz}, 0.008f, 0.006f) * u, 2);                    // stem
          add(sdEllipsoid(p - V3{fx + 0.03f, 0.1f, fz}, {0.04f, 0.012f, 0.02f}) * u, 2);                    // a leaf
          add(sdEllipsoid(p - V3{fx, hgt + 0.02f, fz}, {0.055f, 0.035f, 0.055f}) * u, 3);                                          // the flower
        }
      break;
    }
    case 27: { // harvest feast table: a trestle table, a cloth runner, loaves, a pie, a bowl of apples, pumpkins (one under it)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.45f, 0.f}, {1.f, 0.5f, 0.45f});
      if (far > 0.05f) { d = far * u; break; }
      add((sdBox(p - V3{0.f, 0.72f, 0.f}, {0.95f, 0.025f, 0.4f}) - 0.005f) * u, 0);              // the top
      add(sdBox(p - V3{0.f, 0.752f, 0.f}, {0.97f, 0.004f, 0.2f}) * u, 1);                       // the runner
      for (int k = -1; k <= 1; k += 2)
        for (int j = -1; j <= 1; j += 2) add(sdBox(p - V3{0.75f * k, 0.35f, 0.27f * j}, {0.035f, 0.35f, 0.035f}) * u, 0);  // legs
      add(sdBox(p - V3{0.f, 0.14f, 0.f}, {0.75f, 0.025f, 0.025f}) * u, 0);                      // the stretcher
      add(sdEllipsoid(p - V3{-0.62f, 0.8f, 0.06f}, {0.15f, 0.065f, 0.08f}) * u, 2);              // loaves
      add(sdEllipsoid(p - V3{-0.66f, 0.79f, -0.2f}, {0.1f, 0.05f, 0.06f}) * u, 2);
      add((sdCyl(p - V3{0.22f, 0.f, -0.02f}, 0.14f, 0.755f, 0.8f) - 0.008f) * u, 2);             // the pie
      add(sycl::fmax(sdCyl(p - V3{-0.22f, 0.f, -0.18f}, 0.13f, 0.75f, 0.82f), -sdCyl(p - V3{-0.22f, 0.f, -0.18f}, 0.115f, 0.765f, 0.9f)) * u, 0);  // a bowl
      for (int k = 0; k < 4; ++k)                                                                 // apples in it
        add((len(p - V3{-0.22f + 0.055f * sycl::cos(1.57f * k), 0.81f, -0.18f + 0.055f * sycl::sin(1.57f * k)}) - 0.04f) * u, 3);
      add(sdEllipsoid(p - V3{0.66f, 0.835f, 0.1f}, {0.12f, 0.085f, 0.12f}) * u, 3);              // pumpkins
      add(sdEllipsoid(p - V3{0.4f, 0.15f, 0.05f}, {0.19f, 0.14f, 0.19f}) * u, 3);
      add(sdEllipsoid(p - V3{0.66f, 0.8f, -0.22f}, {0.08f, 0.06f, 0.08f}) * u, 3);
      break;
    }
    case 48: { // a bridge section, 8 m along local x, the deck's top 0.4 m above the item (amt: the stage built, 1 posts,
               // 2 the deck, 3 the railings; + 4 for the last section, with posts at its far end too)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const int a = int(amt + 0.5f), st = a & 3; const bool last = (a & 4) != 0;
      const float far = sdBox(p - V3{0.f, -0.6f, 0.f}, {4.1f, 2.05f, 1.25f});
      if (far > 0.05f) { d = far * u; break; }
      const V3 m{p.x, p.y, sycl::fabs(p.z)};
      const float px = sycl::fmin(sycl::fmax(sycl::round(p.x * 0.25f), -1.f), last ? 1.f : 0.f) * 4.f;  // posts every 4 m
      add(sdCyl(m - V3{px, 0.f, 1.02f}, 0.1f, -2.6f, st >= 3 ? 1.22f : 0.3f) * u, 1);
      if (st >= 2) {
        const float cx = sycl::fmin(sycl::fmax(sycl::floor(p.x * 5.f), -20.f), 19.f) * 0.2f + 0.1f;  // planks across, 0.2 m apart
        add((sdBox(p - V3{cx, 0.375f, 0.f}, {0.086f, 0.025f, 1.08f}) - 0.004f) * u, 0);
        add(sdBox(m - V3{0.f, 0.29f, 0.9f}, {4.f, 0.06f, 0.06f}) * u, 1);                         // stringers
        add(sdBox(p - V3{0.f, 0.29f, 0.f}, {4.f, 0.06f, 0.06f}) * u, 1);
      }
      if (st >= 3) {
        add((sdBox(m - V3{0.f, 1.15f, 1.02f}, {4.f, 0.045f, 0.06f}) - 0.01f) * u, 2);           // the handrail,
        add(sdBox(m - V3{0.f, 0.75f, 1.02f}, {4.f, 0.03f, 0.03f}) * u, 2);                      // a rope below it
      }
      break;
    }
    case 49: { // the building site: a notice board facing local +z, and timber stacked beside it (amt 0-1: how much)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.9f, 0.8f, 0.f}, {1.75f, 0.95f, 0.75f});
      if (far > 0.05f) { d = far * u; break; }
      for (int k = -1; k <= 1; k += 2) add(sdCyl(p - V3{0.42f * k, 0.f, 0.f}, 0.045f, 0.f, 1.65f) * u, 0);  // the board's posts,
      add((sdBox(p - V3{0.f, 1.28f, 0.f}, {0.5f, 0.3f, 0.025f}) - 0.005f) * u, 0);                       // the board,
      add(sdBox(p - V3{0.f, 1.62f, 0.f}, {0.56f, 0.03f, 0.08f}) * u, 0);                                 // its little roof
      add(sdBox(p - V3{-0.1f, 1.3f, 0.03f}, {0.15f, 0.2f, 0.006f}) * u, 3);                              // notices pinned on it
      add(sdBox(p - V3{0.22f, 1.25f, 0.03f}, {0.12f, 0.15f, 0.006f}) * u, 3);
      const int n = int(sycl::round(sycl::fmin(sycl::fmax(amt, 0.f), 1.f) * 9.f));                     // logs, in a pyramid of 4, 3, 2
      for (int k = 0; k < n; ++k) {
        const int row = k < 4 ? 0 : k < 7 ? 1 : 2, col = k - (row == 0 ? 0 : row == 1 ? 4 : 7);
        const V3 c{1.25f + 0.13f * row + 0.26f * col, 0.13f + 0.225f * row, 0.f};
        add(sdRoundCone(p, c - V3{0.f, 0.f, 0.65f}, c + V3{0.f, 0.f, 0.65f}, 0.12f, 0.12f) * u, len(V3{p.x - c.x, p.y - c.y, 0.f}) < 0.085f ? 2 : 1);
      }
      break;
    }
    case 50: { // yard fence: a length of white pickets, 2 m along local x, on two rails between posts (posts and pickets
               // reach 0.5 m into the ground: level on a slope)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.3f, 0.f}, {1.08f, 0.82f, 0.1f});
      if (far > 0.05f) { d = far * u; break; }
      const V3 m{sycl::fabs(p.x), p.y, p.z};
      add((sdBox(m - V3{0.96f, 0.3f, 0.f}, {0.045f, 0.8f, 0.045f}) - 0.006f) * u, 1);               // posts
      add((sdBox(m - V3{1.f, 1.115f, 0.f}, {0.06f, 0.015f, 0.06f})) * u, 1);                          // their caps
      for (int k = 0; k < 2; ++k) add(sdBox(p - V3{0.f, 0.3f + 0.45f * k, -0.035f}, {0.96f, 0.035f, 0.018f}) * u, 1);  // rails
      const float cx = -0.88f + 0.16f * sycl::fmin(sycl::fmax(sycl::floor((p.x + 0.96f) / 0.16f), 0.f), 11.f);  // 12 pickets
      const float px = sycl::fabs(p.x - cx);
      add(sycl::fmax(sdBox(p - V3{cx, 0.23f, 0.f}, {0.034f, 0.73f, 0.012f}), (p.y + 1.4f * px - 0.98f) * 0.581f) * u, 0);  // pointed
      break;
    }
    case 51: { // yard gate: two posts 1.3 m apart along local x, a braced leaf hung from the -x one (amt 0-1: swung open, toward +z)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.35f, 0.5f}, {0.74f, 0.86f, 0.72f});
      if (far > 0.05f) { d = far * u; break; }
      const V3 m{sycl::fabs(p.x), p.y, p.z};
      add((sdBox(m - V3{0.65f, 0.35f, 0.f}, {0.055f, 0.85f, 0.055f}) - 0.006f) * u, 1);             // posts
      add(sdBox(m - V3{0.65f, 1.215f, 0.f}, {0.07f, 0.018f, 0.07f}) * u, 1);
      const float a = sycl::fmin(sycl::fmax(amt >= 2.f ? amt - 2.f : amt, 0.f), 1.f) * 1.75f, ca = sycl::cos(a), sa = sycl::sin(a);
      const V3 l{(p.x + 0.58f) * ca + p.z * sa, p.y, -(p.x + 0.58f) * sa + p.z * ca};                 // the leaf's frame: along +x from the hinge
      for (int k = 0; k < 2; ++k) add(sdBox(l - V3{0.58f, 0.25f + 0.62f * k, -0.03f}, {0.57f, 0.04f, 0.018f}) * u, 1);  // its rails
      const float bx = 0.083f + 0.166f * sycl::fmin(sycl::fmax(sycl::floor(l.x / 0.166f), 0.f), 6.f);  // 7 boards
      add(sycl::fmax(sdBox(l - V3{bx, 0.55f, 0.f}, {0.07f, 0.45f, 0.013f}), (l.y + 1.2f * sycl::fabs(l.x - bx) - 1.0f) * 0.64f) * u, 0);
      add(sdRoundCone(l, V3{0.08f, 0.27f, -0.045f}, V3{1.08f, 0.85f, -0.045f}, 0.025f, 0.025f) * u, 1);  // the brace
      break;
    }
    case 52: { // planter: a plank box, soil, two rows of flowers in mixed colors
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.35f, 0.f}, {0.48f, 0.37f, 0.21f});
      if (far > 0.05f) { d = far * u; break; }
      add((sycl::fmax(sdBox(p - V3{0.f, 0.19f, 0.f}, {0.45f, 0.19f, 0.18f}), -sdBox(p - V3{0.f, 0.3f, 0.f}, {0.41f, 0.2f, 0.14f})) - 0.005f) * u, 0);
      add(sdBox(p - V3{0.f, 0.32f, 0.f}, {0.41f, 0.02f, 0.14f}) * u, 1);                             // soil
      const int cx = sycl::min(sycl::max(int(sycl::floor(p.x / 0.16f + 2.5f)), 0), 4);
      for (int kx = sycl::max(cx - 1, 0); kx <= sycl::min(cx + 1, 4); ++kx)
        for (int kz = 0; kz < 2; ++kz) {
          const float fx = (kx - 2) * 0.16f + 0.03f * float(kz), fz = kz ? 0.06f : -0.06f, hgt = 0.52f + 0.06f * float((kx * 3 + kz) % 3);
          add(sdRoundCone(p, V3{fx, 0.33f, fz}, V3{fx, hgt, fz}, 0.009f, 0.006f) * u, 2);
          add(sdEllipsoid(p - V3{fx + 0.035f, 0.4f, fz}, {0.045f, 0.013f, 0.022f}) * u, 2);
          add(sdEllipsoid(p - V3{fx, hgt + 0.02f, fz}, {0.06f, 0.038f, 0.06f}) * u, 3);
        }
      break;
    }
    case 53: { // lamp post: a dark post, an open lantern frame on top round the candle's glow (a light: main.cpp yardLight0)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 1.15f, 0.f}, {0.16f, 1.4f, 0.16f});
      if (far > 0.05f) { d = far * u; break; }
      const V3 m{sycl::fabs(p.x), p.y, sycl::fabs(p.z)};
      add((sdBox(p - V3{0.f, 0.95f, 0.f}, {0.05f, 1.15f, 0.05f}) - 0.006f) * u, 1);                  // the post
      add(sdBox(p - V3{0.f, 0.08f, 0.f}, {0.1f, 0.08f, 0.1f}) * u, 1);                                // its foot
      add(sdTorusY(p - V3{0.f, 2.12f, 0.f}, 0.085f, 0.012f) * u, 2);                                  // the lantern: a ring at the bottom,
      add(sdBox(m - V3{0.085f, 2.27f, 0.085f}, {0.011f, 0.15f, 0.011f}) * u, 2);                      // four corner bars,
      add(sdBox(p - V3{0.f, 2.43f, 0.f}, {0.13f, 0.018f, 0.13f}) * u, 2);                              // a roof
      add(sdEllipsoid(p - V3{0.f, 2.47f, 0.f}, {0.07f, 0.04f, 0.07f}) * u, 2);
      add(sdCyl(p - V3{0.f, 2.12f, 0.f}, 0.022f, 0.f, 0.1f) * u, 3);                                   // and the candle
      break;
    }
    case 54: { // arbor: an arch on four posts, slats up the sides and across the top, flowering vines (a walk-through, along local z)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 1.2f, 0.f}, {0.86f, 1.56f, 0.5f});
      if (far > 0.05f) { d = far * u; break; }
      const V3 m{sycl::fabs(p.x), p.y, sycl::fabs(p.z)};
      add((sdBox(m - V3{0.7f, 0.85f, 0.3f}, {0.045f, 1.15f, 0.045f}) - 0.005f) * u, 0);              // posts, to 2 m
      for (int k = 0; k < 3; ++k) add(sdBox(m - V3{0.7f, 0.5f + 0.5f * k, 0.f}, {0.018f, 0.02f, 0.3f}) * u, 1);  // side slats
      const V3 c{p.x, p.y - 2.f, 0.f};
      const float rr = sycl::sqrt(c.x * c.x + c.y * c.y) - 0.7f, rib = sycl::sqrt(rr * rr + (m.z - 0.3f) * (m.z - 0.3f)) - 0.04f;
      add(sycl::fmax(rib, -c.y) * u, 0);                                                              // the arch's two ribs
      const float th = sycl::atan2(sycl::fmax(c.y, 0.f), c.x), kth = sycl::fmin(sycl::fmax(sycl::round(th / 0.5236f), 0.f), 6.f) * 0.5236f;
      const V3 bp{0.7f * sycl::cos(kth), 2.f + 0.7f * sycl::sin(kth), 0.f};
      add(sdRoundCone(p, bp - V3{0.f, 0.f, 0.42f}, bp + V3{0.f, 0.f, 0.42f}, 0.025f, 0.025f) * u, 1);  // slats across the top
      for (int k = 0; k < 5; ++k) {  // the vine: leaves and flowers along the ribs (both, by symmetry in z)
        const float t = 0.35f + 0.6f * float(k);
        const V3 lp{0.76f * sycl::cos(t), 2.f + 0.76f * sycl::sin(t), 0.33f};
        add(sdEllipsoid(V3{p.x, p.y, m.z} - lp, {0.11f, 0.08f, 0.09f}) * u, 2);
        add(sdEllipsoid(V3{p.x, p.y, m.z} - lp - V3{0.04f, 0.05f, 0.05f}, {0.04f, 0.04f, 0.04f}) * u, 3);
      }
      for (int k = 0; k < 3; ++k) {  // and up the posts
        add(sdEllipsoid(m - V3{0.74f, 0.7f + 0.5f * k, 0.33f}, {0.08f, 0.13f, 0.08f}) * u, 2);
        add(sdEllipsoid(m - V3{0.79f, 0.82f + 0.5f * k, 0.37f}, {0.035f, 0.035f, 0.035f}) * u, 3);
      }
      break;
    }
    case 47: { // wardrobe: a tall cupboard on four short feet, two paneled doors (front +z), a cornice, brass knobs
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.98f, 0.f}, {0.5f, 0.98f, 0.31f});
      if (far > 0.05f) { d = far * u; break; }
      add((sdBox(p - V3{0.f, 1.0f, -0.01f}, {0.44f, 0.86f, 0.26f}) - 0.01f) * u, 0);             // the body
      add((sdBox(p - V3{0.f, 1.9f, 0.f}, {0.48f, 0.04f, 0.3f}) - 0.008f) * u, 1);                // cornice
      add((sdBox(p - V3{0.f, 0.15f, 0.f}, {0.46f, 0.025f, 0.285f}) - 0.006f) * u, 1);            // plinth
      for (int k = -1; k <= 1; k += 2)
        for (int j = -1; j <= 1; j += 2) add(sdBox(p - V3{0.4f * k, 0.065f, 0.22f * j}, {0.035f, 0.065f, 0.035f}) * u, 1);  // feet
      const V3 r{sycl::fabs(p.x) - 0.225f, p.y, p.z};                                            // each door's own frame
      add(sdBox(r - V3{0.f, 1.0f, 0.258f}, {0.17f, 0.76f, 0.01f}) * u, 1);                      // its raised panel
      add(sdBox(p - V3{0.f, 1.0f, 0.258f}, {0.004f, 0.84f, 0.006f}) * u, 1);                   // the doors' meeting
      for (int k = -1; k <= 1; k += 2) add((len(p - V3{0.035f * k, 1.02f, 0.285f}) - 0.018f) * u, 2);  // knobs
      break;
    }
    case 46:   // a ball (a game of catch, main.cpp): red leather, a pale seam round it
      add(len(q - V3{0.f, 0.055f, 0.f}) - 0.055f, sycl::fabs(q.y - 0.055f) < 0.006f ? 1 : 0);
      break;
    case 45: { // market stall: a counter, a striped awning on four posts (higher at the back), the goods on the counter.
      // amt: the goods (1 fish, 2 vegetables, 3 firewood, 4 baking, 0 none) + 8 x the awning's color. Front: +z.
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 1.1f, 0.06f}, {1.05f, 1.12f, 0.64f});
      if (far > 0.05f) { d = far * u; break; }
      const int goods = int(amt) % 8;
      add((sdBox(p - V3{0.f, 0.84f, 0.f}, {0.92f, 0.025f, 0.38f}) - 0.005f) * u, 0);  // the counter
      add(sdBox(p - V3{0.f, 0.46f, 0.36f}, {0.9f, 0.35f, 0.012f}) * u, 0);             // its front boards
      for (int k = -1; k <= 1; k += 2) {                                               // posts
        add(sdBox(p - V3{0.88f * k, 1.04f, 0.4f}, {0.03f, 1.04f, 0.03f}) * u, 0);
        add(sdBox(p - V3{0.88f * k, 1.13f, -0.4f}, {0.03f, 1.13f, 0.03f}) * u, 0);
      }
      {  // the awning: a sheet from 2.26 m at the back down to 1.98 m past the front, and a flap hanging off its front
        constexpr float ca = 0.9645f, sa = 0.2640f;  // (its slope: 0.28 m over 1.02 m)
        const V3 a = p - V3{0.f, 2.12f, 0.11f};
        add(sdBox(V3{a.x, a.y * ca + a.z * sa, a.z * ca - a.y * sa}, {1.02f, 0.012f, 0.54f}) * u, 1);
        add(sdBox(p - V3{0.f, 1.9f, 0.63f}, {1.02f, 0.085f, 0.008f}) * u, 1);
      }
      if (goods == 1) {         // fish laid in a row
        for (int k = 0; k < 5; ++k)
          add(sdEllipsoid(p - V3{-0.6f + 0.3f * k, 0.895f, (k & 1) ? 0.1f : -0.08f}, {0.13f, 0.03f, 0.045f}) * u, 2);
      } else if (goods == 2) {  // cabbages and carrots
        for (int k = 0; k < 3; ++k) add((len(p - V3{-0.66f + 0.22f * k, 0.96f, (k & 1) ? 0.12f : -0.06f}) - 0.1f) * u, 2);
        for (int k = 0; k < 4; ++k) add(sdEllipsoid(p - V3{0.25f + 0.1f * k, 0.9f, 0.02f * (k & 1)}, {0.03f, 0.03f, 0.1f}) * u, 3);
      } else if (goods == 3) {  // split logs, two rows deep
        for (int k = 0; k < 7; ++k) {
          const float x = -0.36f + 0.12f * float(k % 4) + (k >= 4 ? 0.06f : 0.f), y = k >= 4 ? 1.02f : 0.92f;
          add(sdRoundCone(p, V3{x, y, -0.24f}, V3{x, y, 0.24f}, 0.056f, 0.056f) * u, 2);
        }
      } else if (goods == 4) {  // loaves and jars
        for (int k = 0; k < 3; ++k) add(sdEllipsoid(p - V3{-0.62f + 0.26f * k, 0.92f, (k & 1) ? 0.1f : -0.05f}, {0.13f, 0.06f, 0.075f}) * u, 2);
        for (int k = 0; k < 3; ++k) add((sdCyl(p - V3{0.25f + 0.17f * k, 0.f, 0.04f}, 0.055f, 0.865f, 1.f) - 0.005f) * u, 3);
      }
      break;
    }
    case 28: { // garden bed: a plank border round a soil mound, a crop in a grid (amt: kGardenAmt)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.4f, 0.f}, {0.66f, 0.42f, 0.46f});
      if (far > 0.05f) { d = far * u; break; }
      const int crop = int(sycl::floor(amt * 0.25f)); float g = amt - 4.f * float(crop); g = g >= 2.f ? g - 2.f : g;  // (2: watered today)
      add(sycl::fmax(sdBox(p - V3{0.f, 0.1f, 0.f}, {0.62f, 0.1f, 0.42f}), -sdBox(p - V3{0.f, 0.15f, 0.f}, {0.57f, 0.1f, 0.37f})) * u, 1);  // planks
      add((sdBox(p - V3{0.f, 0.07f, 0.f}, {0.57f, 0.07f, 0.37f}) - 0.015f) * u, 0);                               // soil
      if (crop < 1 || g <= 0.f) break;
      // one plant per cell, only the nearest: each keeps 2.5 cm clear of its cell's edge, so the distance to the
      // edge plus that bounds every neighbor (rays don't step into one unseen)
      const float cx = crop == 1 ? 0.19f : 0.38f, cz = crop == 1 ? 0.185f : 0.37f;
      const int nx = crop == 1 ? 6 : 3, nz = crop == 1 ? 4 : 2;
      const int ix = sycl::min(sycl::max(int(sycl::floor(p.x / cx + 0.5f * nx)), 0), nx - 1), iz = sycl::min(sycl::max(int(sycl::floor(p.z / cz + 0.5f * nz)), 0), nz - 1);
      const V3 c{(float(ix) + 0.5f - 0.5f * nx) * cx, 0.16f, (float(iz) + 0.5f - 0.5f * nz) * cz};
      const V3 l = p - c;
      const float edge = sycl::fmax(sycl::fmin(0.5f * cx - sycl::fabs(l.x), 0.5f * cz - sycl::fabs(l.z)), 0.f) + 0.025f;
      const float h = float((ix * 7 + iz * 3) % 5) * 0.06f;  // a little variety
      float dp = 1e30f; int pp = 2;
      auto plant = [&](float di, int pi) { if (di < dp) { dp = di; pp = pi; } };
      if (crop == 1) {         // carrots: a feathery tuft, orange shoulders showing when ripe
        const float th = (0.05f + 0.12f * g) * (0.9f + h);
        for (int k = 0; k < 4; ++k) {  // fronds splayed outward
          const float a = 1.571f * k + 7.f * h, ca = sycl::cos(a), sa = sycl::sin(a);
          plant(sdRoundCone(l, V3{0.008f * ca, 0.01f, 0.008f * sa}, V3{0.05f * ca * (0.5f + g), th, 0.05f * sa * (0.5f + g)}, 0.006f, 0.016f), 2);
        }
        if (g > 0.65f) plant(sdCyl(l, 0.028f, -0.03f, 0.016f) - 0.004f, 3);
      } else if (crop == 2) {  // tomatoes: a staked plant, red fruit once it's well on
        const float hh = 0.12f + 0.42f * g, sz = 0.5f + 0.5f * g;
        if (g > 0.2f) plant(sdBox(l - V3{0.07f, 0.3f, 0.f}, {0.01f, 0.3f, 0.01f}), 1);
        plant(sdEllipsoid(l - V3{0.f, 0.3f * hh, 0.f}, {0.11f * sz, 0.32f * hh, 0.11f * sz}), 2);  // a bushy plant: two clumps
        plant(sdEllipsoid(l - V3{0.01f, 0.72f * hh, -0.01f}, {0.085f * sz, 0.3f * hh, 0.085f * sz}), 2);
        if (g > 0.6f)
          for (int k = 0; k < 3; ++k) {
            const float a = 2.094f * k + 5.f * h;
            plant(len(l - V3{0.095f * sycl::cos(a) * sz, hh * (0.3f + 0.22f * k), 0.095f * sycl::sin(a) * sz}) - 0.036f * g, 3);
          }
      } else {                 // pumpkin: broad leaves, the fruit swelling beside them
        const float sz = 0.4f + 0.6f * g, r = 0.03f + 0.09f * g;
        plant(sdEllipsoid(l - V3{-0.05f, 0.07f * sz, -0.04f}, {0.11f * sz, 0.08f * sz, 0.11f * sz}), 2);
        if (g > 0.3f) plant(sdEllipsoid(l - V3{0.03f, 0.8f * r, 0.03f}, {r, 0.8f * r, r}), 3);
      }
      add(sycl::fmin(dp, edge) * u, dp <= edge ? pp : 0);
      break;
    }
    // furniture you made (errand.hpp kPieceShape), local +z its front; amt > 0.5: being carried
    // where it can't go (itemAlbedo tints it)
    case 30: { // chair: a seat with a cushion on four legs, a back of two posts and three slats
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.48f, 0.f}, {0.24f, 0.49f, 0.24f});
      if (far > 0.05f) { d = far * u; break; }
      add((sdBox(p - V3{0.f, 0.44f, 0.f}, {0.2f, 0.02f, 0.2f}) - 0.006f) * u, 0);              // seat
      add((sdBox(p - V3{0.f, 0.485f, 0.02f}, {0.17f, 0.018f, 0.16f}) - 0.012f) * u, 2);         // cushion
      for (int k = -1; k <= 1; k += 2) {
        add(sdBox(p - V3{0.175f * k, 0.21f, 0.175f}, {0.022f, 0.21f, 0.022f}) * u, 1);          // front legs
        add(sdBox(p - V3{0.175f * k, 0.47f, -0.18f}, {0.022f, 0.47f, 0.022f}) * u, 1);          // back legs, up into the back
        add(sdBox(p - V3{0.175f * k, 0.13f, 0.f}, {0.012f, 0.015f, 0.17f}) * u, 1);             // stretchers
      }
      for (int k = 0; k < 3; ++k) add((sdBox(p - V3{0.f, 0.62f + 0.13f * k, -0.18f}, {0.16f, 0.03f, 0.01f}) - 0.004f) * u, 0);  // slats
      break;
    }
    case 31: { // table: a plank top on four turned legs with rails, a jar of wildflowers on it
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.48f, 0.f}, {0.6f, 0.5f, 0.4f});
      if (far > 0.05f) { d = far * u; break; }
      add((sdBox(p - V3{0.f, 0.735f, 0.f}, {0.55f, 0.022f, 0.35f}) - 0.006f) * u, 0);          // top
      for (int k = -1; k <= 1; k += 2) {
        for (int l = -1; l <= 1; l += 2) {
          const V3 lp = p - V3{0.47f * k, 0.f, 0.27f * l};
          add((sdCyl(lp, 0.026f + 0.008f * sycl::cos(lp.y * 30.f), 0.f, 0.72f)) * u, 1);       // turned legs
        }
        add(sdBox(p - V3{0.47f * k, 0.65f, 0.f}, {0.015f, 0.04f, 0.25f}) * u, 1);             // rails
        add(sdBox(p - V3{0.f, 0.65f, 0.27f * k}, {0.45f, 0.04f, 0.015f}) * u, 1);
      }
      const V3 j = p - V3{0.12f, 0.f, -0.05f};
      const float nearJar = sdBox(j - V3{0.f, 0.89f, 0.f}, {0.09f, 0.14f, 0.09f});
      if (nearJar < d * kFurnScale) {  // (the jar and flowers: only near them)
        add(sycl::fmax(sdCyl(j, 0.05f, 0.757f, 0.88f) - 0.006f, -sdCyl(j, 0.042f, 0.77f, 1.f)) * u, 2);  // the jar
        for (int k = 0; k < 4; ++k) {                                                             // flowers in it
          const float a = 1.57f * float(k) + 0.4f, fx = 0.045f * sycl::cos(a), fz = 0.045f * sycl::sin(a), h = 0.98f + 0.03f * float(k & 1);
          add(sdRoundCone(j, V3{0.f, 0.8f, 0.f}, V3{fx, h, fz}, 0.004f, 0.004f) * u, 3);
          add((len(j - V3{fx * 1.1f, h + 0.012f, fz * 1.1f}) - 0.024f) * u, 3);
        }
      }
      break;
    }
    case 32: { // rug: a woven rug in stripes with a fringe at both ends, flat on the floor
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      add((sdBox(p - V3{0.f, 0.006f, 0.f}, {0.82f, 0.004f, 0.52f}) - 0.002f) * u, 0);
      const float fr = sdBox(p - V3{0.f, 0.003f, 0.f}, {0.9f, 0.003f, 0.5f});                 // the fringe, past the ends
      add((sycl::fabs(p.x) > 0.83f ? fr : 1e3f) * u, 1);
      break;
    }
    case 33: { // a heap the keeper swept up: autumn leaves, or shoveled snow (amt: its size 0..1, + 10: snow)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const bool snow = amt > 5.f; const float sz = 0.4f + 0.6f * sycl::fmin(sycl::fmax(snow ? amt - 10.f : amt, 0.f), 1.f);
      const float far = sdBox(p - V3{0.f, 0.2f * sz, 0.f}, {0.62f * sz, 0.26f * sz, 0.5f * sz});
      if (far > 0.05f) { d = far * u; break; }
      float m = sdEllipsoid(p, V3{0.55f, 0.32f, 0.45f} * sz);
      m = sycl::fmin(m, sdEllipsoid(p - V3{0.22f, 0.f, 0.12f} * sz, V3{0.32f, 0.22f, 0.3f} * sz));
      if (!snow) m += 0.012f * sycl::sin(p.x * 61.f) * sycl::sin(p.z * 53.f + p.y * 37.f);  // leafy, lumpy
      add(sycl::fmax(m * (snow ? 1.f : 0.8f), -p.y) * u, snow ? 1 : 0);
      break;
    }
    case 35: { // the woodcutter's signpost: a squared post with a little roof, three painted arms with pointed
               // ends (amt: each arm's direction in 32nds of a turn from the post's +z, 5 bits each, lowest the top arm)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 1.15f, 0.f}, {0.8f, 1.2f, 0.8f});
      if (far > 0.05f) { d = far * u; break; }
      add((sdBox(p - V3{0.f, 1.05f, 0.f}, {0.055f, 1.05f, 0.055f}) - 0.006f) * u, 0);                  // post
      add(sycl::fmax(sdBox(p - V3{0.f, 2.17f, 0.f}, {0.11f, 0.07f, 0.11f}), sycl::fabs(p.x) + p.y - 2.3f) * u, 2);  // its roof
      int bits = int(amt);
      for (int k = 0; k < 3; ++k) {
        const float a = 6.2831853f * float(bits & 31) / 32.f, sa = sycl::sin(a), ca = sycl::cos(a), h = 1.88f - 0.25f * float(k);
        bits >>= 5;
        const float along = p.x * sa + p.z * ca, across = p.x * ca - p.z * sa, y = p.y - h;
        float b = sdBox(V3{along - 0.4f, y, across}, {0.36f, 0.065f, 0.018f});
        b = sycl::fmax(b, (along - 0.7f) + sycl::fabs(y) * 0.9f);  // the pointed end
        add((b - 0.004f) * u, 1);
      }
      break;
    }
    case 34: { // a meal on your table (pushed at the top's height): amt = dish (0-9: errand.hpp recipe r, dishItem(r))
               // + 20 for a plate (else the serving dish) + how much is eaten (0..0.99). Parts: 0 crockery, 1 food, 2 crust/garnish
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const bool plate = amt >= 19.5f; const float a = plate ? amt - 20.f : amt;
      const int dish0 = sycl::min(int(a), 9); const float left = 1.f - (a - float(dish0));
      // (the flour dishes: the pies drawn as the berry pie; cakes, turnovers and flatbread their own way)
      const bool baked = dish0 == 5 || dish0 == 7 || dish0 == 9;
      const int dish = dish0 == 6 || dish0 == 8 ? 1 : dish0;
      if (len(p - V3{0.f, 0.06f, 0.f}) > 0.2f) { d = (len(p - V3{0.f, 0.06f, 0.f}) - 0.18f) * u; break; }
      if (baked) {  // griddle cakes in a stack, turnovers (half moons) or a round of flatbread: on a plate, or a board
        add(sycl::fmax(sdCyl(p, plate ? 0.11f : 0.15f, 0.f, 0.012f), -sdCyl(p, plate ? 0.085f : 0.13f, 0.006f, 1.f)) * u, 0);
        add(sdCyl(p, plate ? 0.09f : 0.135f, 0.f, 0.006f) * u, 0);
        if (left > 0.05f) {
          if (dish0 == 5) {  // cakes: a stack, a drizzle of honey on top
            const int n = plate ? sycl::max(1, int(3.f * left + 0.5f)) : sycl::max(1, int(6.f * left + 0.5f));
            add(sdCyl(p, 0.06f, 0.006f, 0.006f + 0.013f * float(n)) * u, 1);
            add(sdCyl(p, 0.035f, 0.006f + 0.013f * float(n), 0.009f + 0.013f * float(n)) * u, 2);
          } else if (dish0 == 7) {  // turnovers: one, or three on the board
            const int n = plate ? 1 : sycl::max(1, int(3.f * left + 0.5f));
            for (int k = 0; k < n; ++k) {
              const V3 c = plate ? V3{0.f, 0.006f, 0.f} : V3{0.07f * sycl::cos(2.094f * float(k)), 0.006f, 0.07f * sycl::sin(2.094f * float(k))};
              add(sycl::fmax(sdEllipsoid(p - c, V3{0.055f, 0.025f, 0.055f}), c.z - p.z) * u, 1);
            }
          } else {  // flatbread: a round, flecked with herbs, eaten from one side
            add(sycl::fmax(sdEllipsoid(p - V3{0.f, 0.008f, 0.f}, V3{plate ? 0.07f : 0.12f, 0.016f, plate ? 0.07f : 0.12f}), p.x - (plate ? 0.07f : 0.12f) * (2.f * left - 1.f)) * u, 1);
          }
        }
      } else if (plate && dish == 3) {  // a cup of tea on a saucer
        add(sdCyl(p, 0.065f, 0.f, 0.008f) * u, 0);
        add(sycl::fmax(sdCyl(p, 0.04f, 0.008f, 0.07f), -sdCyl(p, 0.034f, 0.014f, 1.f)) * u, 0);
        add(sdTorusY(V3{p.x - 0.045f, p.z, 0.04f - p.y}, 0.016f, 0.005f) * u, 0);
        if (left > 0.05f) add(sdCyl(p, 0.035f, 0.01f, 0.014f + 0.045f * left) * u, 1);
      } else if (plate) {  // a plate with a helping on it
        add(sycl::fmax(sdCyl(p, 0.11f, 0.f, 0.016f), -sdCyl(p, 0.085f, 0.008f, 1.f)) * u, 0);
        add(sdCyl(p, 0.09f, 0.f, 0.008f) * u, 0);
        if (left > 0.05f) {
          const float k = 0.4f + 0.6f * left;
          if (dish == 1) add(sdBox(p - V3{0.f, 0.022f, 0.f}, V3{0.035f, 0.014f, 0.045f} * k) * u, 2);    // a slice of pie
          else if (dish == 2) add(sdEllipsoid(p - V3{0.f, 0.02f, 0.f}, V3{0.07f * k, 0.015f, 0.025f}) * u, 1);  // a piece of fish
          else add(sdEllipsoid(p - V3{0.f, 0.01f, 0.f}, V3{0.06f * k, 0.012f * k + 0.004f, 0.06f * k}) * u, 1);  // a bowlful
        }
      } else if (dish == 3) {  // a teapot
        add((len(p - V3{0.f, 0.07f, 0.f}) - 0.07f) * u, 0);
        add(sdRoundCone(p, V3{0.05f, 0.06f, 0.f}, V3{0.11f, 0.11f, 0.f}, 0.014f, 0.007f) * u, 0);
        add(sdTorusY(V3{p.x + 0.075f, p.z, p.y - 0.075f}, 0.028f, 0.006f) * u, 0);
        add((len(p - V3{0.f, 0.15f, 0.f}) - 0.014f) * u, 2);
      } else if (dish == 1 || dish == 2) {  // a pie in its dish, or the fish on a long platter
        if (dish == 1) {
          add(sycl::fmax(sdCyl(p, 0.11f, 0.f, 0.03f), -sdCyl(p, 0.1f, 0.006f, 1.f)) * u, 0);
          if (left > 0.05f) add(sycl::fmax(sdCyl(p, 0.1f, 0.006f, 0.04f), p.x - 0.1f + 0.2f * (1.f - left)) * u, 2);
        } else {
          add((sdEllipsoid(p - V3{0.f, 0.008f, 0.f}, V3{0.16f, 0.012f, 0.08f})) * u, 0);
          if (left > 0.05f) {
            add(sdEllipsoid(p - V3{0.02f * (1.f - left), 0.025f, 0.f}, V3{0.11f * left + 0.01f, 0.018f, 0.035f}) * u, 1);
            add(sdEllipsoid(p - V3{-0.12f, 0.025f, 0.f}, V3{0.025f, 0.004f, 0.025f}) * u, 2);  // herbs by it
          }
        }
      } else {  // soup or stew in a big bowl, the level going down
        const float inner = sdEllipsoid(p - V3{0.f, 0.08f, 0.f}, V3{0.1f, 0.072f, 0.1f});
        add(sycl::fmax(sycl::fmax(sdEllipsoid(p - V3{0.f, 0.08f, 0.f}, V3{0.11f, 0.08f, 0.11f}), -inner), sycl::fmax(p.y - 0.08f, -p.y)) * u, 0);
        add(sycl::fmax(sycl::fmax(inner, p.y - 0.02f - 0.05f * left), -p.y) * u, 1);
      }
      break;
    }
    case 29: { // fishing float at the water line, red over white, a stick on top (amt: its bob, local units;
               // + 10: in a hole cut in the ice, dark water in a ring of broken ice; + 20: a bite, a ripple round it)
      const bool rip = amt > 15.f; const float a = rip ? amt - 20.f : amt;
      const bool ice = a > 5.f; const V3 f = q - V3{0.f, ice ? a - 10.f : a, 0.f};
      if (rip) add(sdTorusY(q - V3{0.f, 0.008f, 0.f}, 0.1f, 0.007f), 1);
      add(len(f - V3{0.f, 0.012f, 0.f}) - 0.045f, f.y > 0.016f ? 0 : 1);  // (bigger than life, to be seen from the shore)
      add(sdCyl(f, 0.006f, 0.04f, 0.1f), 0);
      if (ice) {
        add(sdCyl(q, 0.19f, -0.03f, 0.006f), 2);
        add(sdTorusY(q - V3{0.f, 0.006f, 0.f}, 0.21f, 0.022f + 0.008f * sycl::sin(sycl::atan2(q.z, q.x) * 7.f)), 3);
      }
      break;
    }
    // ---- the second stories' (main.cpp places them), in meters
    case 36: { // jetty: plank deck on two stringers and posts, from the shore (-x) out over the water (+x), the item at
               // the water line; taller mooring posts and a coil of rope at the far end
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, -0.05f, 0.f}, {2.3f, 0.7f, 0.62f});
      if (far > 0.05f) { d = far * u; break; }
      const V3 m{p.x, p.y, sycl::fabs(p.z)};  // (mirrored across)
      const float cx = sycl::fmin(sycl::fmax(sycl::round(p.x * 5.f), -11.f), 11.f) * 0.2f;  // the nearest plank
      add((sdBox(p - V3{cx, 0.33f, 0.f}, {0.086f, 0.022f, 0.52f}) - 0.004f) * u, 0);
      add(sdBox(m - V3{0.f, 0.26f, 0.42f}, {2.2f, 0.05f, 0.04f}) * u, 1);                     // stringers
      const float px = sycl::fmin(sycl::fmax(sycl::round(p.x / 1.45f), -1.f), 1.f) * 1.45f;
      add(sdCyl(m - V3{px, 0.f, 0.5f}, 0.065f, -0.75f, 0.3f) * u, 1);                         // posts
      add((sdCyl(m - V3{2.14f, 0.f, 0.5f}, 0.075f, -0.75f, 0.62f) - 0.01f) * u, 1);           // mooring posts
      add(sdTorusY(p - V3{1.75f, 0.385f, -0.15f}, 0.1f, 0.026f) * u, 2);                      // a coil of rope
      add(sdTorusY(p - V3{1.75f, 0.425f, -0.15f}, 0.08f, 0.024f) * u, 2);
      break;
    }
    case 37: { // beehive: a straw skep on a little stand, its door to local +z; flowers planted round the foot
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.45f, 0.f}, {0.6f, 0.5f, 0.6f});
      if (far > 0.05f) { d = far * u; break; }
      const V3 m{sycl::fabs(p.x), p.y, sycl::fabs(p.z)};
      add((sdBox(p - V3{0.f, 0.42f, 0.f}, {0.3f, 0.022f, 0.3f}) - 0.005f) * u, 0);              // the stand: top,
      add(sdBox(m - V3{0.24f, 0.2f, 0.24f}, {0.03f, 0.2f, 0.03f}) * u, 0);                     // legs
      const V3 h = p - V3{0.f, 0.447f, 0.f};
      add(sycl::fmax(sdEllipsoid(h, {0.25f, 0.4f, 0.25f}) + 0.006f * sycl::sin(h.y * 80.f), -h.y) * u, 1);  // coiled straw
      add(sdBox(h - V3{0.f, 0.035f, 0.235f}, {0.055f, 0.03f, 0.025f}) * u, 2);                 // its door
      for (int k = 0; k < 5; ++k) {  // flowers
        const float a = 1.2566f * k + 0.4f, x = 0.48f * sycl::cos(a), z = 0.48f * sycl::sin(a), hgt = 0.26f + 0.05f * float(k % 3);
        add(sdRoundCone(p, V3{x, 0.f, z}, V3{x, hgt, z}, 0.009f, 0.006f) * u, 3);
        add(sdEllipsoid(p - V3{x, hgt + 0.02f, z}, {0.05f, 0.03f, 0.05f}) * u, 4);
      }
      break;
    }
    case 38: { // well: a stone wall round dark water, two posts holding a little gabled roof (ridge along x), a
               // windlass with a rope down to the bucket
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 1.02f, 0.f}, {0.92f, 1.08f, 0.92f});
      if (far > 0.05f) { d = far * u; break; }
      const float r = sycl::sqrt(p.x * p.x + p.z * p.z);
      add(sycl::fmax(sycl::fabs(r - 0.62f) - 0.13f, sycl::fabs(p.y - 0.37f) - 0.37f) * u, 0);  // the wall
      add(sdCyl(p, 0.5f, 0.f, 0.3f) * u, 1);                                                   // the water
      const V3 m{sycl::fabs(p.x), p.y, p.z};
      add(sdBox(m - V3{0.66f, 1.05f, 0.f}, {0.05f, 0.75f, 0.05f}) * u, 2);                      // posts
      const float sl = (sycl::fabs(p.z) * 0.8f + p.y - 2.05f) * 0.78f;                         // the roof's slopes
      add(sycl::fmax(sycl::fmax(sycl::fabs(sl + 0.03f) - 0.03f, sycl::fabs(p.x) - 0.84f), sycl::fabs(p.z) - 0.64f) * u, 3);
      add(sdRoundCone(p, V3{-0.64f, 1.3f, 0.f}, V3{0.64f, 1.3f, 0.f}, 0.055f, 0.055f) * u, 2);   // the windlass
      add(sdBox(p - V3{0.76f, 1.22f, 0.f}, {0.02f, 0.1f, 0.02f}) * u, 2);                      // its handle
      add(sdCyl(p, 0.012f, 0.98f, 1.3f) * u, 4);                                               // the rope
      add(sycl::fmax(sdCyl(p, 0.11f, 0.8f, 0.98f), -sdCyl(p, 0.095f, 0.82f, 1.1f)) * u, 2);    // the bucket
      add(sdTorusY(p - V3{0.f, 0.92f, 0.f}, 0.113f, 0.008f) * u, 4);                           // its band
      break;
    }
    case 39: { // bird table: a post on crossed feet, a tray with a rim and a little roof; berries and seed on it, a
               // robin (looking along +x) and a finch
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.88f, 0.f}, {0.4f, 0.92f, 0.38f});
      if (far > 0.05f) { d = far * u; break; }
      const V3 m{sycl::fabs(p.x), p.y, sycl::fabs(p.z)};
      add(sdBox(p - V3{0.f, 0.66f, 0.f}, {0.035f, 0.66f, 0.035f}) * u, 0);                      // post
      add(sycl::fmin(sdBox(p - V3{0.f, 0.035f, 0.f}, {0.28f, 0.035f, 0.035f}), sdBox(p - V3{0.f, 0.035f, 0.f}, {0.035f, 0.035f, 0.28f})) * u, 0);
      add(sycl::fmax(sdBox(p - V3{0.f, 1.33f, 0.f}, {0.27f, 0.035f, 0.21f}), -sdBox(p - V3{0.f, 1.37f, 0.f}, {0.245f, 0.035f, 0.185f})) * u, 0);  // tray
      add(sdBox(m - V3{0.23f, 1.5f, 0.f}, {0.018f, 0.16f, 0.018f}) * u, 0);                     // roof posts
      const float sl = (sycl::fabs(p.z) * 0.75f + p.y - 1.8f) * 0.8f;
      add(sycl::fmax(sycl::fmax(sycl::fabs(sl + 0.015f) - 0.015f, sycl::fabs(p.x) - 0.33f), sycl::fabs(p.z) - 0.3f) * u, 1);
      for (int k = 0; k < 4; ++k) add((len(p - V3{-0.02f + 0.035f * float(k & 1), 1.385f, 0.08f + 0.03f * float(k >> 1)}) - 0.016f) * u, 3);  // berries
      add(sdEllipsoid(p - V3{-0.03f, 1.37f, -0.08f}, {0.07f, 0.012f, 0.05f}) * u, 6);          // seed
      const float bu = u * 1.5f;  // (the birds: half again life size, to be seen)
      const V3 rb = (p - V3{0.1f, 1.37f, 0.f}) * (1.f / 1.5f);  // the robin
      add(smin(sdEllipsoid(rb - V3{0.f, 0.05f, 0.f}, {0.06f, 0.045f, 0.042f}), len(rb - V3{0.05f, 0.1f, 0.f}) - 0.033f, 0.02f) * bu, 2);
      add(sdEllipsoid(rb - V3{0.035f, 0.055f, 0.f}, {0.035f, 0.04f, 0.036f}) * bu, 3);         // its red breast
      add(sdBox(rb - V3{-0.075f, 0.065f, 0.f}, {0.03f, 0.006f, 0.016f}) * bu, 2);              // tail
      add(sdRoundCone(rb, V3{0.078f, 0.1f, 0.f}, V3{0.1f, 0.097f, 0.f}, 0.007f, 0.002f) * bu, 4);  // beak
      const V3 fb = (p - V3{-0.15f, 1.37f, -0.04f}) * (1.f / 1.5f);  // the finch, looking the other way
      add(smin(sdEllipsoid(fb - V3{0.f, 0.045f, 0.f}, {0.05f, 0.038f, 0.035f}), len(fb - V3{-0.042f, 0.085f, 0.f}) - 0.027f, 0.018f) * bu, 5);
      add(sdRoundCone(fb, V3{-0.065f, 0.083f, 0.f}, V3{-0.083f, 0.08f, 0.f}, 0.008f, 0.003f) * bu, 4);
      break;
    }
    case 40: { // carved wooden bear sitting on a stump, facing local +z, a carved fish in its paws
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.62f, 0.f}, {0.5f, 0.66f, 0.5f});
      if (far > 0.05f) { d = far * u; break; }
      const V3 m{sycl::fabs(p.x), p.y, p.z};
      add((sdCyl(p, 0.38f, 0.f, 0.14f) - 0.01f) * u, 1);                                       // the stump
      float b = sdEllipsoid(p - V3{0.f, 0.5f, -0.03f}, {0.31f, 0.36f, 0.27f});                  // body
      b = smin(b, len(p - V3{0.f, 0.96f, 0.05f}) - 0.18f, 0.06f);                               // head
      b = smin(b, sdEllipsoid(p - V3{0.f, 0.92f, 0.2f}, {0.08f, 0.065f, 0.1f}), 0.03f);         // snout
      b = sycl::fmin(b, len(m - V3{0.12f, 1.11f, 0.02f}) - 0.055f);                             // ears
      b = smin(b, sdRoundCone(m, V3{0.22f, 0.7f, 0.04f}, V3{0.12f, 0.46f, 0.2f}, 0.085f, 0.065f), 0.03f);  // arms
      b = smin(b, sdEllipsoid(m - V3{0.16f, 0.22f, 0.15f}, {0.11f, 0.1f, 0.17f}), 0.04f);       // legs
      add(b * u, 0);
      add((len(p - V3{0.f, 0.94f, 0.3f}) - 0.028f) * u, 2);                                    // nose
      add((len(m - V3{0.07f, 1.01f, 0.19f}) - 0.018f) * u, 2);                                  // eyes
      add(sycl::fmin(sdEllipsoid(p - V3{0.f, 0.47f, 0.27f}, {0.15f, 0.045f, 0.035f}),           // the fish
                     sycl::fmax(sdBox(p - V3{0.17f, 0.47f, 0.27f}, {0.04f, 0.05f, 0.012f}), sycl::fabs(p.y - 0.47f) - (p.x - 0.13f) * 1.2f)) * u, 3);
      break;
    }
    case 55: case 56: {  // your pets (petShape), in meters at kFurnScale
      d = petShape(kind - 55, q * kFurnScale, amt, part) * (1.f / kFurnScale);
      break;
    }
    case 57: {  // a stick to fetch, along local x (thrown, or dropped at your feet)
      const V3 p = q * kFurnScale;
      d = sdRoundCone(p, V3{-0.22f, 0.02f, 0.f}, V3{0.22f, 0.02f, 0.01f}, 0.02f, 0.016f) * (1.f / kFurnScale);
      part = 2;
      break;
    }
    case 58: {  // a remembrance stone: an upright slab with a rounded top on a low plinth, flowers laid at its foot (front: local +z)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.46f, 0.05f}, {0.36f, 0.48f, 0.3f});
      if (far > 0.05f) { d = far * u; break; }
      const float slab = sdBox(p - V3{0.f, 0.42f, 0.f}, {0.22f, 0.26f, 0.055f}) - 0.015f;
      const float top = sycl::sqrt(p.x * p.x + (p.y - 0.68f) * (p.y - 0.68f)) - 0.235f;  // (the arch, as a cylinder through the slab)
      add(sycl::fmax(sycl::fmin(slab, sycl::fmax(top, sycl::fabs(p.z) - 0.07f)), -p.y) * u, 0);
      add((sdBox(p - V3{0.f, 0.08f, 0.04f}, {0.3f, 0.08f, 0.14f}) - 0.01f) * u, 1);             // the plinth
      const V3 f = p - V3{-0.06f, 0.2f, 0.12f};                                                // flowers laid on it: a little bunch, stems and heads
      add(sdRoundCone(f, V3{-0.08f, 0.f, -0.02f}, V3{0.1f, 0.01f, 0.03f}, 0.016f, 0.012f) * u, 2);
      float h = len(f - V3{0.11f, 0.02f, 0.03f}) - 0.035f;
      h = sycl::fmin(h, len(f - V3{0.08f, 0.04f, -0.03f}) - 0.03f);
      h = sycl::fmin(h, len(f - V3{0.13f, 0.035f, 0.08f}) - 0.028f);
      add(h * u, 3);
      break;
    }
    case 42: case 43: case 44: {  // the animals (creatureShape), in meters at kFurnScale
      d = creatureShape(kind - 42, q * kFurnScale, amt, part) * (1.f / kFurnScale);
      break;
    }
    case 59: { // music box: a wooden cabinet on four short legs, a crank at its side and a brass horn rising from the top (front +z)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.62f, -0.02f}, {0.32f, 0.66f, 0.32f});
      if (far > 0.05f) { d = far * u; break; }
      add((sdBox(p - V3{0.f, 0.42f, 0.f}, {0.24f, 0.13f, 0.18f}) - 0.012f) * u, 0);  // the cabinet
      for (int k = 0; k < 4; ++k) add(sdRoundCone(p, V3{(k & 1) ? 0.2f : -0.2f, 0.f, (k & 2) ? 0.14f : -0.14f}, V3{(k & 1) ? 0.19f : -0.19f, 0.3f, (k & 2) ? 0.13f : -0.13f}, 0.018f, 0.022f) * u, 0);
      add(sdRoundCone(p, V3{0.25f, 0.44f, 0.f}, V3{0.31f, 0.44f, 0.f}, 0.012f, 0.012f) * u, 1);  // the crank: an axle
      add(sdRoundCone(p, V3{0.31f, 0.44f, 0.f}, V3{0.31f, 0.36f, 0.04f}, 0.01f, 0.01f) * u, 1);  //   its arm
      add(sdRoundCone(p, V3{0.31f, 0.36f, 0.04f}, V3{0.35f, 0.36f, 0.04f}, 0.016f, 0.016f) * u, 0);  //   and handle
      add(sdRoundCone(p, V3{0.02f, 0.55f, -0.04f}, V3{0.04f, 0.78f, -0.08f}, 0.025f, 0.03f) * u, 1);  // the horn: a neck,
      add(sdRoundCone(p, V3{0.04f, 0.78f, -0.08f}, V3{0.05f, 0.92f, -0.14f}, 0.03f, 0.035f) * u, 1);  //   bending forward,
      {                                                                                                 //   flaring to a bell facing front
        const V3 ha{0.05f, 0.92f, -0.14f}, hb{0.06f, 1.02f, 0.12f};
        const float outer = sdRoundCone(p, ha, hb, 0.035f, 0.125f), inner = sdRoundCone(p, ha + (hb - ha) * 0.15f, hb + (hb - ha) * 0.08f, 0.024f, 0.112f);
        add(sycl::fmax(outer, -inner) * u, outer < -0.006f ? 2 : 1);  // (brass outside; dark down its throat)
      }
      break;
    }
    case 60: { // telescope: three wooden legs from a brass head 1.2 m up; the tube tilted up toward local -z, the eyepiece at the back
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.85f, -0.15f}, {0.5f, 0.9f, 0.75f});
      if (far > 0.05f) { d = far * u; break; }
      const V3 head{0.f, 1.2f, 0.f};
      for (int k = 0; k < 3; ++k) {
        const float a = 6.2831853f * float(k) / 3.f + 0.5f;
        add(sdRoundCone(p, V3{0.42f * sycl::cos(a), 0.f, 0.42f * sycl::sin(a)}, head, 0.018f, 0.024f) * u, 0);
      }
      add((len(p - head) - 0.05f) * u, 1);                                                       // the head
      const V3 back = head + V3{0.f, -0.2f, 0.42f}, front = head + V3{0.f, 0.32f, -0.62f};      // the tube, up and out
      add(sdRoundCone(p, back, front, 0.05f, 0.075f) * u, 1);
      add(sdRoundCone(p, front - (front - back) * 0.04f, front + (front - back) * 0.03f, 0.085f, 0.085f) * u, 0);  // a wooden band at its mouth
      add(sdRoundCone(p, back, back + V3{0.f, -0.04f, 0.1f}, 0.022f, 0.018f) * u, 2);            // the eyepiece
      break;
    }
    case 62: { // the tinker's water mill (main.cpp Mill), in meters: y 0 the water level, local +z out over the lake. amt: the stage
               // standing: 1 the footings (stone, from the lake bed) and the wheel's pier, 2 the wheel on its axle (+x side),
               // 3 the millhouse (stone walls, a slate roof); then the wheel turns. Parts: 0 stone, 1 wood, 2 slate, 3 dark (iron, glass)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const int st = int(amt + 0.5f);
      const float far = sdBox(p - V3{0.6f, 0.75f, 0.05f}, {2.95f, 3.4f, 2.35f});
      if (far > 0.05f) { d = far * u; break; }
      add((sdBox(p - V3{0.f, -1.1f, -0.1f}, {1.75f, 1.5f, 1.85f}) - 0.04f) * u, 0);  // the footings, up 0.4 m out of the water
      add((sdBox(p - V3{3.05f, -0.9f, 0.9f}, {0.18f, 1.6f, 0.28f}) - 0.03f) * u, 0);  // the pier for the axle's far end
      if (st >= 2 && sdBox(p - V3{2.2f, 0.8f, 0.9f}, {0.68f, 1.42f, 1.42f}) * u < d) {  // (the wheel and axle, only when its box is nearer than
        const V3 c{2.45f, 0.8f, 0.9f};                                                        //  what's found: it's the costly part, and no nearer than its box)
        const float rot = st >= 3 ? -0.6f * gWorld.get().sky.cloudTime : 0.f;  // (turned by the water running under it, toward the lake)
        const float wx = p.x - c.x, dy = p.y - c.y, dz = p.z - c.z, wr = sycl::sqrt(dy * dy + dz * dz);
        const float a = sycl::atan2(dz, dy) + rot;
        add(sdCyl(V3{dy, wx, dz}, 0.07f, -0.85f, 0.62f) * u, 3);  // the axle (along x: from the wall, x 1.6, to the pier)
        add(sdCyl(V3{dy, wx, dz}, 0.17f, -0.3f, 0.3f) * u, 1);  // the hub
        const float rimD = len(V3{wr - 1.3f, sycl::fabs(wx) - 0.24f, 0.f}) - 0.05f;  // two rims
        add(rimD * u, 1);
        {  // (no early out round these alone: one let the march step into the paddles)
          const float s6 = 1.0471976f, a6 = a - s6 * sycl::round(a / s6);  // six spokes, each side
          const float sp = sdBox(V3{wr * sycl::cos(a6) - 0.7f, wr * sycl::sin(a6), sycl::fabs(wx) - 0.24f}, {0.6f, 0.035f, 0.035f});
          add(sp * u, 1);
          const float s12 = 0.5235988f, a12 = a - s12 * sycl::round(a / s12);  // twelve paddles across
          const float pd = sdBox(V3{wr * sycl::cos(a12) - 1.18f, wr * sycl::sin(a12), wx}, {0.2f, 0.025f, 0.27f});
          add(pd * u, 1);
        }
      }
      if (st >= 3) {
        add((sdBox(p - V3{0.f, 1.6f, -0.1f}, {1.6f, 1.2f, 1.75f}) - 0.02f) * u, 0);  // the walls
        const float ax = sycl::fabs(p.x), ay = p.y - 2.8f;
        const float roof = sycl::fmax(sycl::fmax(0.575f * ax + 0.818f * ay - 1.064f, -ay - 0.12f), sycl::fabs(p.z + 0.1f) - 2.f);  // a slate gable, ridge along z
        add(sycl::fmax(roof, 0.96f - (0.575f * ax + 0.818f * ay)) * u, 2);  // (a slab 0.1 m thick)
        add(sycl::fmax(sycl::fmax(0.575f * ax + 0.818f * ay - 0.97f, -ay), sycl::fabs(p.z + 0.1f) - 1.75f) * u, 0);  // the gable ends under it, stone
        add(sdBox(p - V3{0.f, 1.2f, -1.87f}, {0.42f, 0.8f, 0.04f}) * u, 1);  // the door, on the land end
        add(sdBox(p - V3{-1.62f, 1.9f, -0.4f}, {0.04f, 0.32f, 0.3f}) * u, 3);  // a window on the far side
        add(sdBox(p - V3{0.f, 3.05f, 1.67f}, {0.25f, 0.25f, 0.04f}) * u, 3);   // and one up in the lake end's gable
      }
      break;
    }
    case 63: { // a tall case clock (front +z): plinth, trunk, hood with its dial; the hands show amt's hour (amt: the hour, +100 carried
               // where it can't go); a brass pendulum bob swinging at the trunk's window. Parts: 0 wood, 1 brass, 2 dark (hands), 3 the dial
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 1.0f, 0.f}, {0.27f, 1.02f, 0.19f});
      if (far > 0.05f) { d = far * u; break; }
      add((sdBox(p - V3{0.f, 0.26f, 0.f}, {0.22f, 0.26f, 0.15f}) - 0.01f) * u, 0);  // the plinth
      add((sdBox(p - V3{0.f, 0.97f, 0.f}, {0.17f, 0.46f, 0.12f}) - 0.006f) * u, 0);  // the trunk
      add((sdBox(p - V3{0.f, 1.67f, 0.f}, {0.22f, 0.24f, 0.15f}) - 0.01f) * u, 0);  // the hood
      add(sycl::fmax(len(V3{p.x, p.y - 1.86f, 0.f}) - 0.2f, sycl::fabs(p.z) - 0.13f) * u, 0);  // its arched top
      add((len(p - V3{0.f, 2.0f, 0.f}) - 0.035f) * u, 1);  // a brass finial
      const V3 fc{0.f, 1.68f, 0.166f};  // (proud of the hood's rounded front, 0.16)
      add(sycl::fmax(len(V3{p.x, p.y - fc.y, 0.f}) - 0.16f, sycl::fabs(p.z - fc.z) - 0.004f) * u, 3);  // the dial
      add(sycl::fmax(sycl::fabs(len(V3{p.x, p.y - fc.y, 0.f}) - 0.168f) - 0.012f, sycl::fabs(p.z - fc.z) - 0.008f) * u, 1);  // its brass ring
      {
        const float hr = sycl::fmod(amt, 50.f), ah = 6.2831853f * hr / 12.f, am = 6.2831853f * (hr - sycl::floor(hr));
        const V3 h0 = fc + V3{0.f, 0.f, 0.008f}, m0 = fc + V3{0.f, 0.f, 0.012f};  // (local x is the viewer's left, facing the front)
        add(sdRoundCone(p, h0, h0 + V3{-0.09f * sycl::sin(ah), 0.09f * sycl::cos(ah), 0.f}, 0.009f, 0.006f) * u, 2);  // the hour hand
        add(sdRoundCone(p, m0, m0 + V3{-0.13f * sycl::sin(am), 0.13f * sycl::cos(am), 0.f}, 0.006f, 0.004f) * u, 2);  // the minute hand
      }
      add(sdBox(p - V3{0.f, 0.95f, 0.124f}, {0.08f, 0.26f, 0.004f}) * u, 2);  // the window in the trunk (dark glass)
      {
        const float sw = 0.22f * sycl::sin(gWorld.get().sky.cloudTime * 3.3f);  // (a second's beat)
        const V3 piv{0.f, 1.18f, 0.135f}, bob = piv + V3{0.36f * sycl::sin(sw), -0.36f * sycl::cos(sw), 0.f};
        add(sdRoundCone(p, piv, bob, 0.004f, 0.004f) * u, 1);
        add(sycl::fmax(len(V3{p.x - bob.x, p.y - bob.y, 0.f}) - 0.05f, sycl::fabs(p.z - bob.z) - 0.008f) * u, 1);  // the bob
      }
      break;
    }
    case 64: { // a weathervane on a post: compass arms N E S W, and over them a gilt rooster on an arrow that swings with the wind
               // (amt +2: carried where it can't go). Parts: 0 the post, 1 iron, 2 gilt
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 1.3f, 0.f}, {0.48f, 1.32f, 0.48f});
      if (far > 0.05f) { d = far * u; break; }
      add(sdRoundCone(p, V3{0.f, -0.3f, 0.f}, V3{0.f, 2.05f, 0.f}, 0.07f, 0.05f) * u, 0);  // the post
      add(sdRoundCone(p, V3{0.f, 2.f, 0.f}, V3{0.f, 2.48f, 0.f}, 0.014f, 0.012f) * u, 1);  // the iron spindle
      add(sdRoundCone(p, V3{-0.3f, 2.1f, 0.f}, V3{0.3f, 2.1f, 0.f}, 0.01f, 0.01f) * u, 1);  // the compass arms
      add(sdRoundCone(p, V3{0.f, 2.1f, -0.3f}, V3{0.f, 2.1f, 0.3f}, 0.01f, 0.01f) * u, 1);
      for (int k = 0; k < 4; ++k) {  // a ball on the end of each
        const float a = 1.5707963f * float(k);
        add((len(p - V3{0.31f * sycl::cos(a), 2.1f, 0.31f * sycl::sin(a)}) - 0.025f) * u, 1);
      }
      if (sdBox(p - V3{0.f, 2.36f, 0.f}, {0.47f, 0.24f, 0.47f}) * u < d) {  // (the arrow and rooster: only when their box is nearer than what's found)
        const float wa = 0.7f + 0.35f * sycl::sin(gWorld.get().sky.cloudTime * 0.13f) + 0.08f * sycl::sin(gWorld.get().sky.cloudTime * 0.9f);  // (the wind: veering slowly)
        const float c = sycl::cos(wa), sn = sycl::sin(wa);
        const V3 r{c * p.x - sn * p.z, p.y - 2.3f, sn * p.x + c * p.z};  // the arrow's frame: along x
        add(sdRoundCone(r, V3{-0.36f, 0.f, 0.f}, V3{0.36f, 0.f, 0.f}, 0.009f, 0.009f) * u, 1);  // the arrow's shaft,
        add(sycl::fmax(sdBox(r - V3{0.38f, 0.f, 0.f}, {0.06f, 0.05f, 0.006f}), 0.8f * (r.x - 0.44f) + 0.6f * sycl::fabs(r.y)) * u, 1);  // its head,
        add(sdBox(r - V3{-0.36f, 0.f, 0.f}, {0.07f, 0.08f, 0.005f}) * u, 1);  // its tail feather
        const V3 b = r - V3{0.f, 0.15f, 0.f};  // the rooster, facing +x along it (into the wind)
        float ro = sdEllipsoid(b, {0.12f, 0.075f, 0.018f});
        ro = smin(ro, sdEllipsoid(b - V3{0.1f, 0.08f, 0.f}, {0.04f, 0.05f, 0.016f}), 0.03f);  // the neck and head
        ro = smin(ro, sdEllipsoid(b - V3{-0.12f, 0.08f, 0.f}, {0.05f, 0.11f, 0.012f}), 0.03f);  // the tail, up
        ro = sycl::fmin(ro, sdBox(b - V3{0.105f, 0.14f, 0.f}, {0.02f, 0.02f, 0.008f}));  // the comb
        ro = sycl::fmin(ro, sdRoundCone(b, V3{0.01f, -0.06f, 0.f}, V3{0.01f, -0.15f, 0.f}, 0.008f, 0.008f));  // its leg to the arrow
        add(ro * u, 2);
      }
      break;
    }
    case 65: { // a handcart: a plank bed over two iron-rimmed wheels, two handles out in front (+z) and a prop leg under them
               // (amt +2: carried where it can't go). Parts: 0 wood, 1 iron, 2 the bed's inside (darker)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.5f, 0.05f}, {0.7f, 0.52f, 1.22f});
      if (far > 0.05f) { d = far * u; break; }
      const float outer = sdBox(p - V3{0.f, 0.74f, -0.15f}, {0.48f, 0.2f, 0.66f}), inner = sdBox(p - V3{0.f, 0.82f, -0.15f}, {0.44f, 0.2f, 0.62f});
      add(sycl::fmax(outer, -inner) * u, inner < 0.02f && p.y > 0.57f ? 2 : 0);  // the bed: a floor and four sides
      for (int k = 0; k < 2; ++k) {
        const float sg = k ? 1.f : -1.f;
        add(sdRoundCone(p, V3{0.4f * sg, 0.58f, -0.75f}, V3{0.36f * sg, 0.78f, 1.15f}, 0.03f, 0.025f) * u, 0);  // a handle: a rail under the bed, out in front
        const V3 w = V3{p.z + 0.1f, p.y - 0.45f, p.x - 0.6f * sg};  // a wheel (in its own plane: y, z), at x +-0.6
        if (sdBox(w, {0.46f, 0.46f, 0.07f}) * u >= d) continue;  // (only when its box is nearer than what's found)
        const float wr = sycl::sqrt(w.x * w.x + w.y * w.y);
        add(sdTorusY(V3{w.x, w.z, w.y}, 0.42f, 0.035f) * u, 1);  // the iron rim
        add(sdTorusY(V3{w.x, w.z, w.y}, 0.38f, 0.028f) * u, 0);  // the felloe
        add(sdCyl(V3{w.x, w.z, w.y}, 0.07f, -0.06f, 0.06f) * u, 0);  // the hub
        const float a = sycl::atan2(w.y, w.x), s8 = 0.7853982f, a8 = a - s8 * sycl::round(a / s8);
        add(sdBox(V3{wr * sycl::cos(a8) - 0.22f, wr * sycl::sin(a8), w.z}, {0.16f, 0.015f, 0.015f}) * u, 0);  // eight spokes
      }
      add(sdRoundCone(p, V3{-0.66f, 0.45f, -0.1f}, V3{0.66f, 0.45f, -0.1f}, 0.025f, 0.025f) * u, 1);  // the axle
      add(sdRoundCone(p, V3{0.f, 0.f, 0.55f}, V3{0.f, 0.56f, 0.5f}, 0.03f, 0.03f) * u, 0);  // the prop leg
      break;
    }
    case 66: { // the tinker's workshop (main.cpp Shop), in meters, open in front (+z): a stone plinth, plank back and side walls, a shingle
               // roof sloping down to the front on two posts; inside a workbench along the back, a gear on the wall over it, an anvil on a
               // stump by the front and a barrel of iron rods. Parts: 0 stone, 1 wood, 2 shingles, 3 iron
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 1.15f, -0.03f}, {2.1f, 1.8f, 1.55f});
      if (far > 0.05f) { d = far * u; break; }
      add(sdBox(p - V3{0.f, -0.25f, -0.1f}, {1.92f, 0.38f, 1.32f}) * u, 0);  // the plinth (into the ground)
      const float top = 2.78f - 0.26f * (p.z + 1.3f);  // the walls' top under the roof's slope
      add(sycl::fmax(sdBox(p - V3{0.f, 1.4f, -1.3f}, {1.85f, 1.4f, 0.06f}), p.y - top) * u, 1);  // the back wall
      add(sycl::fmax(sdBox(V3{sycl::fabs(p.x) - 1.8f, p.y - 1.4f, p.z + 0.1f}, {0.06f, 1.4f, 1.2f}), p.y - top) * u, 1);  // the side walls
      add(sdBox(V3{sycl::fabs(p.x) - 1.8f, p.y - 1.07f, p.z - 1.15f}, {0.08f, 1.07f, 0.08f}) * u, 1);  // the front posts
      {
        const float sl = 0.26f, nz = 1.f / sycl::sqrt(1.f + sl * sl);  // the roof: a slab sloping down to the front, overhanging
        const float pl = (p.y - (2.85f - sl * (p.z + 1.3f))) * nz;
        add(sycl::fmax(sycl::fmax(sycl::fabs(pl) - 0.045f, sycl::fabs(p.x) - 2.05f), sycl::fabs(p.z + 0.03f) - 1.5f) * u, 2);
      }
      // (the things inside, in three groups, each only when its box is nearer than what's found: no nearer than its box)
      if (sdBox(p - V3{0.f, 0.48f, -0.98f}, {1.32f, 0.54f, 0.3f}) * u < d) {
        add(sdBox(p - V3{0.f, 0.89f, -0.98f}, {1.3f, 0.035f, 0.28f}) * u, 1);  // the bench top
        add(sdBox(V3{sycl::fabs(p.x) - 1.2f, p.y - 0.43f, p.z + 0.98f}, {0.05f, 0.43f, 0.24f}) * u, 1);  // its ends
        add(sdBox(p - V3{-0.6f, 0.97f, -1.05f}, {0.14f, 0.05f, 0.09f}) * u, 3);  // a vise on it
      }
      if (sdBox(p - V3{0.45f, 1.75f, -1.2f}, {0.34f, 0.34f, 0.03f}) * u < d) {  // a big gear on the wall over the bench
        const V3 g = p - V3{0.45f, 1.75f, -1.2f};
        const float r = sycl::sqrt(g.x * g.x + g.y * g.y), a = sycl::atan2(g.y, g.x);
        const float teeth = r - 0.3f - 0.035f * sycl::step(0.f, sycl::cos(a * 12.f));
        add(sycl::fmax(sycl::fmax(teeth, 0.17f - r), sycl::fabs(g.z) - 0.025f) * u, 3);
        const float a6 = a - 1.0471976f * sycl::round(a / 1.0471976f);
        add(sycl::fmax(sycl::fmax(sycl::fabs(r * sycl::sin(a6)) - 0.025f, r - 0.2f), sycl::fabs(g.z) - 0.02f) * u, 3);  // its spokes
      }
      if (sdBox(p - V3{1.17f, 0.36f, 0.4f}, {0.31f, 0.37f, 0.23f}) * u < d) {
        add(sdCyl(p - V3{1.15f, 0.f, 0.4f}, 0.22f, 0.f, 0.5f) * u, 1);  // the stump
        add((sdBox(p - V3{1.15f, 0.6f, 0.4f}, {0.17f, 0.1f, 0.08f}) - 0.01f) * u, 3);  // the anvil
        add(sycl::fmax(sycl::fmax(0.7f * (p.x - 1.44f) + 0.7f * sycl::fabs(p.y - 0.64f), sycl::fabs(p.z - 0.4f) - 0.05f), 1.3f - p.x) * u, 3);  // its horn
      }
      if (sdBox(p - V3{-1.4f, 0.64f, 0.55f}, {0.26f, 0.64f, 0.26f}) * u < d) {
        add(sdCyl(p - V3{-1.4f, 0.f, 0.55f}, 0.24f, 0.f, 0.7f) * u, 1);  // a barrel
        for (int k = 0; k < 3; ++k) add(sdRoundCone(p, V3{-1.45f + 0.05f * float(k), 0.5f, 0.52f + 0.04f * float(k)}, V3{-1.38f + 0.1f * float(k - 1), 1.25f, 0.6f - 0.06f * float(k)}, 0.012f, 0.012f) * u, 3);  // iron rods in it
      }
      break;
    }
    case 69: { // a crystal ball (an enchanted piece) on a turned wooden pedestal: the ball in a brass cradle on top, 0.92 m up.
               // Parts: 0 wood, 1 brass, 2 the ball (it glows: itemGlow)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.53f, 0.f}, {0.26f, 0.55f, 0.26f});
      if (far > 0.05f) { d = far * u; break; }
      add((sdCyl(p, 0.2f, 0.f, 0.035f) - 0.008f) * u, 0);                                   // the foot
      add(sdRoundCone(p, V3{0.f, 0.03f, 0.f}, V3{0.f, 0.72f, 0.f}, 0.06f, 0.035f) * u, 0);  // the turned stem
      add(sdEllipsoid(p - V3{0.f, 0.36f, 0.f}, {0.07f, 0.05f, 0.07f}) * u, 0);              // its knop
      add((sdCyl(p, 0.17f, 0.72f, 0.75f) - 0.006f) * u, 0);                                 // the top
      add(sdTorusY(p - V3{0.f, 0.8f, 0.f}, 0.085f, 0.014f) * u, 1);                         // the cradle ring
      for (int k = 0; k < 3; ++k) {
        const float a = 6.2831853f * float(k) / 3.f;
        add(sdRoundCone(p, V3{0.07f * sycl::cos(a), 0.75f, 0.07f * sycl::sin(a)}, V3{0.085f * sycl::cos(a), 0.8f, 0.085f * sycl::sin(a)}, 0.01f, 0.01f) * u, 1);
      }
      add((len(p - V3{0.f, 0.92f, 0.f}) - 0.13f) * u, 2);                                   // the ball
      break;
    }
    case 70: { // a magic mirror (an enchanted piece): a standing oval glass in a gilt frame between two posts, facing +z, its middle 1 m up.
               // Parts: 0 wood, 1 gilt, 2 the glass (a true mirror: itemShine)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.78f, 0.f}, {0.44f, 0.8f, 0.26f});
      if (far > 0.05f) { d = far * u; break; }
      for (int sd = -1; sd <= 1; sd += 2) {
        const float x = 0.38f * float(sd);
        add((sdBox(p - V3{x, 0.74f, 0.f}, {0.022f, 0.74f, 0.022f}) - 0.006f) * u, 0);       // a post
        add((sdBox(p - V3{x, 0.025f, 0.f}, {0.03f, 0.025f, 0.22f}) - 0.006f) * u, 0);       // its foot
        add(sdEllipsoid(p - V3{x, 1.5f, 0.f}, {0.035f, 0.035f, 0.035f}) * u, 1);           // a finial
        add(sdRoundCone(p, V3{x, 1.f, 0.f}, V3{0.3f * float(sd), 1.f, 0.f}, 0.014f, 0.014f) * u, 1);  // the pivot
      }
      const float ex = p.x / 0.32f, ey = (p.y - 1.f) / 0.56f, e = (sycl::sqrt(ex * ex + ey * ey) - 1.f) * 0.32f;  // the oval (about a distance)
      const float slab = sycl::fabs(p.z + 0.005f) - 0.026f;
      add((sycl::fmax(sycl::fmax(e, -(e + 0.05f)), slab) - 0.004f) * u, 1);  // the gilt frame
      add(sycl::fmax(e + 0.04f, sycl::fabs(p.z + 0.001f) - 0.005f) * u, 2);   // the glass
      add(sycl::fmax(e + 0.035f, sycl::fabs(p.z + 0.016f) - 0.011f) * u, 0);  // its wooden backing
      break;
    }
    case 71: { // the lab (main.cpp Lab), in meters, its doorway in front (+z): a white building with rounded corners on a steel plinth, a
               // band of glass along the front either side of the open doorway, a light strip over it; a flat roof with a glass dome.
               // Inside, three growth tanks along the back wall (steel base and cap, glowing liquid between) and a console by the right
               // wall; light panels in the ceiling. Parts: 0 white panels, 1 glass (a dark mirror: itemShine), 2 steel, 3 light (it glows: itemGlow)
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 1.85f, 0.4f}, {3.75f, 2.f, 3.2f});
      if (far > 0.05f) { d = far * u; break; }
      add(sdBox(p - V3{0.f, -0.2f, 0.f}, {3.7f, 0.3f, 2.7f}) * u, 2);  // the plinth (into the ground)
      const float outer = sdBox(p - V3{0.f, 1.65f, 0.f}, {3.4f, 1.55f, 2.4f}) - 0.18f;  // the shell: rounded, walls 0.16 thick
      const float inner = sdBox(p - V3{0.f, 1.6f, 0.f}, {3.25f, 1.5f, 2.25f}) - 0.18f;
      const float door = sdBox(p - V3{0.f, 1.15f, 2.5f}, {0.95f, 1.15f, 0.6f});  // the doorway
      add(sycl::fmax(sycl::fmax(outer, -inner), -door) * u, 0);
      add(sycl::fmax(sdBox(V3{sycl::fabs(p.x) - 2.25f, p.y - 1.55f, p.z - 2.58f}, {1.05f, 0.75f, 0.02f}), -door) * u, 1);  // the glass bands
      add(sdBox(p - V3{0.f, 2.48f, 2.6f}, {1.05f, 0.05f, 0.03f}) * u, 3);   // the light strip over the doorway
      add(sdBox(p - V3{0.f, 2.78f, 3.05f}, {1.35f, 0.06f, 0.75f}) * u, 0);  // the canopy over it
      add(sycl::fmax(sycl::fmax(sycl::fabs(outer + 0.01f) - 0.03f, sycl::fabs(p.y - 0.34f) - 0.04f), -door) * u, 3);  // a light band round the foot of the walls
      add(sdBox(p - V3{0.f, 0.12f, 0.f}, {3.3f, 0.02f, 2.3f}) * u, 0);  // the floor
      for (int k = -1; k <= 1; k += 2) add(sdBox(p - V3{1.6f * float(k), 3.25f, 0.f}, {1.1f, 0.03f, 1.4f}) * u, 3);  // two light panels in the ceiling
      add(sdBox(p - V3{0.f, 3.4f, 0.f}, {3.7f, 0.07f, 2.7f}) * u, 0);       // the roof slab, overhanging
      add(sycl::fmax(len(p - V3{0.f, 3.45f, -0.2f}) - 1.3f, 3.45f - p.y) * u, 1);  // the dome
      add(sdCyl(p - V3{0.f, 0.f, -0.2f}, 1.34f, 3.45f, 3.55f) * u, 2);      // its steel ring
      // inside (each group only when its box is nearer than what's found)
      if (sdBox(p - V3{0.f, 1.35f, -1.75f}, {2.4f, 1.35f, 0.55f}) * u < d) {
        for (int k = -1; k <= 1; ++k) {
          const V3 t = p - V3{1.75f * float(k), 0.f, -1.75f};
          add((sdCyl(t, 0.5f, 0.f, 0.38f) - 0.02f) * u, 2);   // a tank's base
          add((sdCyl(t, 0.5f, 2.3f, 2.62f) - 0.02f) * u, 2);  // its cap
          add(sdCyl(t, 0.42f, 0.38f, 2.3f) * u, 3);           // the liquid in its glass
          add(sdRoundCone(p, V3{1.75f * float(k), 2.62f, -1.75f}, V3{1.75f * float(k), 3.1f, -2.05f}, 0.05f, 0.05f) * u, 2);  // its pipe up
        }
      }
      if (sdBox(p - V3{2.75f, 0.7f, 0.6f}, {0.45f, 0.75f, 0.85f}) * u < d) {
        add((sdBox(p - V3{2.8f, 0.45f, 0.6f}, {0.35f, 0.45f, 0.8f}) - 0.02f) * u, 2);  // the console
        add(sdBox(p - V3{2.42f, 1.05f, 0.6f}, {0.03f, 0.3f, 0.6f}) * u, 3);  // its screen
      }
      break;
    }
    case 68: { // the village pump (main.cpp Pump), in meters: a cast-iron pump on a stone block, its spout over a stone trough to
               // +z, the handle swept back to -z. Parts: 0 stone, 1 iron (painted dark green), 2 water
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 0.68f, 0.14f}, {0.64f, 0.7f, 0.66f});
      if (far > 0.05f) { d = far * u; break; }
      add((sdBox(p - V3{0.f, 0.12f, -0.16f}, {0.2f, 0.12f, 0.18f}) - 0.015f) * u, 0);  // the block
      add(sycl::fmax(sdBox(p - V3{0.f, 0.22f, 0.42f}, {0.6f, 0.22f, 0.26f}) - 0.02f, -sdBox(p - V3{0.f, 0.36f, 0.42f}, {0.52f, 0.16f, 0.18f})) * u, 0);  // the trough
      add(sdBox(p - V3{0.f, 0.37f, 0.42f}, {0.52f, 0.01f, 0.18f}) * u, 2);  // its water
      add(sdCyl(p - V3{0.f, 0.f, -0.16f}, 0.075f, 0.22f, 1.02f) * u, 1);   // the barrel
      add(sdCyl(p - V3{0.f, 0.f, -0.16f}, 0.1f, 0.22f, 0.3f) * u, 1);      // its foot
      add(sdEllipsoid(p - V3{0.f, 1.06f, -0.16f}, {0.1f, 0.08f, 0.1f}) * u, 1);  // its cap
      add(sdRoundCone(p, V3{0.f, 0.86f, -0.12f}, V3{0.f, 0.8f, 0.2f}, 0.034f, 0.026f) * u, 1);  // the spout
      add(sdRoundCone(p, V3{0.f, 1.1f, -0.2f}, V3{0.f, 1.24f, -0.62f}, 0.022f, 0.018f) * u, 1);  // the handle
      add(sdEllipsoid(p - V3{0.f, 1.25f, -0.64f}, {0.035f, 0.035f, 0.05f}) * u, 1);  // its knob
      break;
    }
    case 67: { // the forge beside the tinker's workshop (main.cpp Shop::forge), in meters, stoked from the front (+z): a stone hearth with
               // a bed of coals, a stone hood on two piers and a chimney, leather bellows on a stand at its +x side, a quench tub at -x.
               // Parts: 0 stone, 1 wood, 2 leather, 3 coals (they glow: itemGlow), 4 iron
      const V3 p = q * kFurnScale; const float u = 1.f / kFurnScale;
      const float far = sdBox(p - V3{0.f, 1.45f, -0.02f}, {1.15f, 1.5f, 0.52f});
      if (far > 0.05f) { d = far * u; break; }
      add(sycl::fmax(sdBox(p - V3{0.f, 0.38f, 0.f}, {0.53f, 0.38f, 0.43f}) - 0.02f, -sdBox(p - V3{0.f, 0.86f, 0.06f}, {0.36f, 0.14f, 0.28f})) * u, 0);  // the hearth, its top hollowed
      {
        const float lump = 0.012f * sycl::sin(p.x * 31.f + sycl::sin(p.z * 23.f) * 2.f) * sycl::sin(p.z * 29.f - p.x * 7.f);
        add((sdBox(p - V3{0.f, 0.68f, 0.06f}, {0.35f, 0.05f, 0.27f}) + lump) * u, 3);  // the coals
      }
      if (sdBox(p - V3{0.f, 1.85f, -0.12f}, {0.56f, 1.06f, 0.46f}) * u < d) {
        add(sdBox(V3{sycl::fabs(p.x) - 0.44f, p.y - 1.07f, p.z + 0.3f}, {0.07f, 0.3f, 0.09f}) * u, 0);  // the hood's piers
        const float hy = sycl::clamp((p.y - 1.37f) / 0.5f, 0.f, 1.f);
        const float hx = 0.54f - 0.36f * hy, hz = 0.44f - 0.28f * hy;
        add(sycl::fmax(sycl::fmax(sycl::fabs(p.x) - hx, sycl::fabs(p.z + 0.12f) - hz), sycl::fabs(p.y - 1.62f) - 0.25f) * 0.8f * u, 0);  // the hood, narrowing
        add(sdBox(p - V3{0.f, 2.35f, -0.12f}, {0.17f, 0.5f, 0.15f}) * u, 0);  // the chimney
        add(sdBox(p - V3{0.f, 2.87f, -0.12f}, {0.21f, 0.04f, 0.19f}) * u, 0);  // its cap
      }
      if (sdBox(p - V3{0.84f, 0.42f, 0.04f}, {0.3f, 0.43f, 0.38f}) * u < d) {
        add(sdBox(p - V3{0.86f, 0.24f, 0.04f}, {0.07f, 0.24f, 0.07f}) * u, 1);  // the bellows' stand
        const float tz = sycl::clamp((p.z + 0.3f) / 0.62f, 0.f, 1.f);  // (wide at the back, narrowing to the nozzle at the front... toward the hearth)
        add(sdEllipsoid(p - V3{0.86f, 0.58f, 0.f}, {0.2f, 0.07f + 0.03f * (1.f - tz), 0.3f}) * u, 2);  // the leather
        add(sdBox(p - V3{0.86f, 0.66f, 0.f}, {0.21f, 0.015f, 0.32f}) * u, 1);  // the top board
        add(sdBox(p - V3{0.86f, 0.5f, 0.f}, {0.21f, 0.015f, 0.32f}) * u, 1);   // the bottom board
        add(sdRoundCone(p, V3{0.86f, 0.58f, 0.3f}, V3{0.56f, 0.6f, 0.3f}, 0.028f, 0.02f) * u, 4);  // the nozzle into the hearth's side
        add(sdRoundCone(p, V3{0.86f, 0.67f, -0.32f}, V3{0.86f, 0.82f, -0.36f}, 0.02f, 0.02f) * u, 1);  // the handle
      }
      if (sdBox(p - V3{-0.86f, 0.24f, 0.08f}, {0.27f, 0.26f, 0.27f}) * u < d) {
        add(sycl::fmax(sdCyl(p - V3{-0.86f, 0.f, 0.08f}, 0.24f, 0.f, 0.44f), -sdCyl(p - V3{-0.86f, 0.f, 0.08f}, 0.2f, 0.36f, 0.6f)) * u, 1);  // the quench tub
        add(sdCyl(p - V3{-0.86f, 0.f, 0.08f}, 0.205f, 0.3f, 0.34f) * u, 4);  // the water in it (dark)
        add(sdRoundCone(p, V3{-0.8f, 0.36f, 0.12f}, V3{-0.62f, 0.78f, 0.24f}, 0.012f, 0.012f) * u, 4);  // tongs left in it
      }
      break;
    }
    case 61: { // an outcrop: three weathered boulders half sunk in the turf, run together (kPlantScale; amt 1: iron ore, rust veins)
      const V3 p = q * kPlantScale; const float u = 1.f / kPlantScale;
      const float far = sdBox(p - V3{0.f, 0.2f, 0.f}, {0.82f, 0.4f, 0.66f});
      if (far > 0.05f) { d = far * u; break; }
      const float b = smin(sdEllipsoid(p - V3{0.f, 0.12f, 0.f}, {0.52f, 0.4f, 0.44f}),
                      smin(sdEllipsoid(p - V3{0.5f, 0.f, 0.24f}, {0.3f, 0.24f, 0.26f}), sdEllipsoid(p - V3{-0.46f, -0.02f, -0.2f}, {0.3f, 0.2f, 0.28f}), 0.12f), 0.14f);
      const float lump = 0.028f * sycl::sin(p.x * 9.f + p.z * 3.f) * sycl::sin(p.y * 11.f + p.z * 7.f) + 0.012f * sycl::sin(p.x * 23.f - p.y * 19.f);
      add((b + lump) * 0.8f * u, 0);  // (the lumps steepen it: a safe step)
      break;
    }
    case 41: { // deadwood: a fallen branch on the ground along local x, two side twigs, its broken end pale (forage, kPlantScale)
      const V3 p = q * kPlantScale; const float u = 1.f / kPlantScale;
      const float far = sdBox(p - V3{0.f, 0.08f, 0.f}, {0.6f, 0.14f, 0.34f});
      if (far > 0.05f) { d = far * u; break; }
      const float br = sdRoundCone(p, V3{-0.5f, 0.075f, -0.02f}, V3{0.48f, 0.06f, 0.04f}, 0.075f, 0.055f);
      add(br * u, p.x > 0.5f ? 1 : 0);                                                            // the branch (its broken end)
      add(sdRoundCone(p, V3{0.1f, 0.09f, 0.02f}, V3{0.34f, 0.13f, 0.3f}, 0.026f, 0.012f) * u, 0);  // twigs
      add(sdRoundCone(p, V3{-0.22f, 0.08f, -0.03f}, V3{-0.4f, 0.11f, -0.26f}, 0.022f, 0.01f) * u, 0);
      break;
    }
    default: { // book: a cloth cover around the pages
      V3 b = q - V3{0.f, 0.025f, 0.f};
      float cover = sycl::fmax(sdBox(b, {0.1f, 0.025f, 0.14f}) - 0.002f, -sdBox(b - V3{0.012f, 0.f, 0.f}, {0.1f, 0.019f, 0.133f}));
      add(cover, 0);
      add(sdBox(b - V3{0.004f, 0.f, 0.f}, {0.094f, 0.019f, 0.132f}), 1);
      break;
    }
  }
  return d;
}
static inline V3 itemLocal(const ItemState &it, V3 p) {
  V3 d = (p - it.pos) * (1.f / it.scale);
  return {it.cosY * d.x - it.sinY * d.z, d.y, it.sinY * d.x + it.cosY * d.z};
}
// Items are not part of scene(): testing even one there, only its bounding sphere,
// cost 0.3 ms per 1080p frame with no item in the world. Rays test them in kernels
// of their own (wavefront.hpp itemRays, shadowItem): the sphere around all of them,
// each one's bounding sphere, then a short march of that item alone.
static inline float itemDistance(const ItemState &it, V3 p) {
  int part;
  return itemShape(it.kind, itemLocal(it, p), it.amt, part) * it.scale;
}
// Nearest item hit before tMax (tHit, nHit, which: its index; mat 17).
static inline bool itemHit(V3 ro, V3 rd, float tMax, float &tHit, V3 &nHit, int &which) {
  const ItemsState &is = gWorld.get().items;
  if (is.n <= 0) return false;
  {
    V3 oc = ro - is.c;
    float b = dot(oc, rd), c = dot(oc, oc) - is.r * is.r;
    if (c > 0.f && (b > 0.f || b * b < c)) return false;  // misses them all
  }
  float best = tMax; which = -1;
  for (int k = 0; k < is.n; ++k) {
    const ItemState &it = is.it[k];
    V3 oc = ro - (it.pos + V3{0.f, kItemCenterU * it.scale, 0.f});
    const float rb = it.bound;
    float b = dot(oc, rd), c = dot(oc, oc) - rb * rb, disc = b * b - c;
    if (disc <= 0.f) continue;
    float sq = sycl::sqrt(disc), t = sycl::fmax(-b - sq, 0.f), t1 = sycl::fmin(-b + sq, best);
    for (int s = 0; s < 48 && t < t1; ++s) {
      float h = itemDistance(it, ro + rd * t);
      if (h < 0.0005f) { best = t; which = k; break; }
      t += h;
    }
  }
  if (which < 0) return false;
  const ItemState &it = is.it[which];
  const V3 p = ro + rd * best; const float e = 0.0008f;
  nHit = norm(V3{itemDistance(it, p + V3{e, 0, 0}) - itemDistance(it, p - V3{e, 0, 0}),
                 itemDistance(it, p + V3{0, e, 0}) - itemDistance(it, p - V3{0, e, 0}),
                 itemDistance(it, p + V3{0, 0, e}) - itemDistance(it, p - V3{0, 0, e})});
  tHit = best;
  return true;
}
static inline V3 itemAlbedoOf(V3 p, int which);
// (pieces for your yard, and the bench, carried where they don't fit: amt + 2, drawn red)
static inline V3 itemAlbedo(V3 p, int which) {
  const V3 c = itemAlbedoOf(p, which);
  const ItemsState &is = gWorld.get().items;
  if (which < 0 || which >= is.n) return c;
  const ItemState &it = is.it[which];
  return ((it.kind >= 50 && it.kind <= 54) || it.kind == 25) && it.amt >= 2.f ? c * 0.35f + V3{0.6f, 0.05f, 0.03f} : c;
}
// What glows on an item: the forge's coals (shape 67, part 3), mottled and breathing, brighter as amt (0-1: banked to roaring);
// a crystal ball's (69) mist, slowly turning
static inline V3 itemGlow(V3 p, int which) {
  const ItemsState &is = gWorld.get().items;
  if (which < 0 || which >= is.n || (is.it[which].kind != 67 && is.it[which].kind != 69 && is.it[which].kind != 71)) return {0.f, 0.f, 0.f};
  const ItemState &it = is.it[which];
  const V3 m = itemLocal(it, p) * kFurnScale;
  if (it.kind == 71) {  // the lab: the tanks' liquid (slow rising bubbles), the strip over the door, the console's screen
    int part; itemShape(71, itemLocal(it, p), it.amt, part);
    if (part == 0 && m.y > 2.6f && m.y < 3.3f && sycl::fabs(m.x) < 3.3f && sycl::fabs(m.z) < 2.3f) return V3{0.55f, 0.56f, 0.58f};  // the ceiling and the walls' tops inside, lit by the panels
    if (part != 3) return {0.f, 0.f, 0.f};
    const float t = gWorld.get().sky.cloudTime;
    if (m.y < 0.4f) return V3{0.1f, 0.9f, 0.8f} * 1.2f;  // the band round the foot
    if (m.y > 3.f && m.y < 3.3f) return V3{1.f, 0.98f, 0.95f} * 9.f;  // the ceiling's light panels
    if (m.z < -1.f) {
      const float b = 0.5f + 0.5f * sycl::sin(m.y * 9.f - t * 1.6f + sycl::sin(m.x * 13.f + m.z * 11.f) * 2.f);
      float shade = 1.f;
      if (it.amt > 0.f && sycl::fabs(m.x) < 0.45f) {  // a clone growing in the middle tank (amt: a baby 0..1, grown 1..2): its shape against the glow
        const bool grown = it.amt > 1.f;
        const float hgt = grown ? 0.75f + 0.9f * sycl::fmin(it.amt - 1.f, 1.f) : 0.16f + 0.4f * sycl::fmin(it.amt, 1.f);
        const float sc = hgt / 1.7f, x = sycl::fabs(m.x) / sc, y = (m.y - 1.34f) / sc + 0.85f;  // a 1.7 m figure's frame, its feet at 0, the tank's middle at its hips
        auto circ = [](float px, float py, float r) { return sycl::sqrt(px * px + py * py) - r; };
        auto box = [](float px, float py, float hx, float hy) { return sycl::fmax(sycl::fabs(px) - hx, sycl::fabs(py) - hy); };
        float f;
        if (grown) {  // standing, arms at its sides
          f = circ(x, y - 1.6f, 0.11f);                                                   // the head
          f = sycl::fmin(f, box(x, y - 1.2f, 0.13f - 0.06f * (1.4f - y), 0.2f) - 0.05f);  // chest and shoulders (narrowing to the waist)
          f = sycl::fmin(f, box(x, y - 0.9f, 0.12f, 0.1f) - 0.03f);                       // the hips
          f = sycl::fmin(f, box(x - 0.215f - 0.04f * (1.35f - y), y - 1.06f, 0.025f, 0.29f) - 0.015f);  // an arm, a little out from the side
          f = sycl::fmin(f, box(x - 0.08f + 0.02f * (0.8f - y), y - 0.42f, 0.045f, 0.42f) - 0.015f);    // a leg, tapering
          f = sycl::fmin(f, box(x, y - 1.45f, 0.04f, 0.06f));                             // the neck
        } else {  // curled up, as a baby grows
          f = sycl::fmin(circ(x, y - 0.72f, 0.42f), circ(x, y - 1.3f, 0.3f));
        }
        shade = 0.25f + 0.75f * sycl::clamp(f * sc * 60.f + 0.5f, 0.f, 1.f);
      }
      return V3{0.15f, 0.95f, 0.8f} * (0.55f + 0.45f * b * b) * shade;
    }
    if (m.x > 2.f) return V3{0.3f, 0.6f, 1.f} * (0.7f + 0.3f * sycl::step(0.5f, m.y * 14.f - sycl::floor(m.y * 14.f)));
    return V3{0.9f, 0.97f, 1.f} * 1.5f;
  }
  if (it.kind == 69) {
    const V3 b = m - V3{0.f, 0.92f, 0.f};
    if (len(b) > 0.135f || it.amt > 0.5f) return {0.f, 0.f, 0.f};
    const float t = gWorld.get().sky.cloudTime;
    const float n = 0.5f + 0.5f * sycl::sin(b.x * 40.f + t * 0.7f + sycl::sin(b.y * 35.f - t * 0.5f) * 2.f) * sycl::sin(b.z * 38.f - b.y * 20.f + t * 0.4f);
    return V3{0.5f, 0.28f, 1.f} * (0.25f + 0.75f * n * n);
  }
  if (m.y < 0.6f || m.y > 0.76f || sycl::fabs(m.x) > 0.37f || sycl::fabs(m.z - 0.06f) > 0.29f) return {0.f, 0.f, 0.f};
  const float t = gWorld.get().sky.cloudTime;
  const float n = 0.5f + 0.5f * sycl::sin(m.x * 37.f + sycl::sin(m.z * 29.f) * 2.f + t * 1.3f) * sycl::sin(m.z * 41.f - m.x * 11.f - t * 0.9f);
  const float k = (0.35f + 0.65f * sycl::clamp(it.amt, 0.f, 1.f)) * (0.08f + 0.92f * n * n * n);
  return V3{2.f, 0.36f, 0.05f} * k;
}
// A true mirror on an item: the magic mirror's glass (shape 70, part 2): metallic 1, else 0
static inline float itemShine(V3 p, int which) {
  const ItemsState &is = gWorld.get().items;
  if (which >= 0 && which < is.n && is.it[which].kind == 71) {  // the lab's glass: a dark half-mirror
    int part; itemShape(71, itemLocal(is.it[which], p), is.it[which].amt, part);
    return part == 1 ? 0.6f : 0.f;
  }
  if (which < 0 || which >= is.n || is.it[which].kind != 70 || is.it[which].amt > 0.5f) return 0.f;
  const V3 m = itemLocal(is.it[which], p) * kFurnScale;
  const float ex = m.x / 0.29f, ey = (m.y - 1.f) / 0.53f;
  return ex * ex + ey * ey < 1.f && m.z > -0.002f && m.z < 0.02f ? 1.f : 0.f;
}
static inline V3 itemAlbedoOf(V3 p, int which) {
  const ItemsState &is = gWorld.get().items;
  if (which < 0 || which >= is.n) return {0.7f, 0.7f, 0.7f};
  const ItemState &it = is.it[which];
  int part; const V3 lq = itemLocal(it, p); itemShape(it.kind, lq, it.amt, part);
  if ((it.kind == 52 || it.kind == 54) && part == 3) {  // the planter's and the arbor's flowers: by where they are
    const V3 m = lq * kFurnScale;
    const int k = sycl::min(sycl::max(int(sycl::floor(m.x / 0.16f + 2.5f)), 0), 7) * 2 + (m.z > 0.f) + 3 * int(m.y > 1.f) + int(m.y * 2.f);
    const V3 cols[5] = {{0.9f, 0.3f, 0.45f}, {0.95f, 0.82f, 0.2f}, {0.55f, 0.4f, 0.9f}, {0.95f, 0.95f, 0.92f}, {0.95f, 0.5f, 0.15f}};
    return cols[(k * 7 + 3) % 5];
  }
  if (it.kind == 26 && part == 3) {  // the flower bed: each flower its own color
    const V3 m = lq * kFurnScale;
    const int k = sycl::min(sycl::max(int(sycl::floor(m.x / 0.17f + 3.5f)), 0), 6) * 2 + (m.z > 0.f);
    const V3 cols[5] = {{0.9f, 0.3f, 0.45f}, {0.95f, 0.82f, 0.2f}, {0.55f, 0.4f, 0.9f}, {0.95f, 0.95f, 0.92f}, {0.95f, 0.5f, 0.15f}};
    return cols[(k * 7 + 3) % 5];
  }
  if (it.kind == 28) {  // the garden bed: the soil darker when watered; the crop's own colors
    const int crop = int(sycl::floor(it.amt * 0.25f)); const bool wet = it.amt - 4.f * float(crop) >= 2.f;
    if (part == 0) return wet ? V3{0.09f, 0.06f, 0.04f} : V3{0.2f, 0.14f, 0.09f};
    if (part == 1) return {0.4f, 0.28f, 0.16f};
    if (part == 2) return crop == 1 ? V3{0.18f, 0.4f, 0.08f} : crop == 2 ? V3{0.1f, 0.28f, 0.07f} : V3{0.12f, 0.3f, 0.08f};
    return crop == 1 ? V3{0.9f, 0.42f, 0.06f} : crop == 2 ? V3{0.75f, 0.08f, 0.05f} : V3{0.78f, 0.28f, 0.03f};
  }
  if (it.kind == 29) return part == 0 ? V3{0.8f, 0.07f, 0.05f} : part == 1 ? V3{0.92f, 0.92f, 0.88f} : part == 2 ? V3{0.015f, 0.03f, 0.04f} : V3{0.75f, 0.8f, 0.85f};  // the float, the hole, the ice
  if (it.kind == 27 && part == 3) {  // the feast table: pumpkins orange (ribbed), apples red
    const V3 m = lq * kFurnScale;
    if (m.x > 0.3f) return V3{0.85f, 0.38f, 0.05f} * (0.8f + 0.2f * sycl::cos(sycl::atan2(m.z - (m.y < 0.4f ? 0.05f : m.z > -0.06f ? 0.1f : -0.22f), m.x - (m.y < 0.4f ? 0.4f : 0.66f)) * 10.f));
    return {0.7f, 0.08f, 0.06f};
  }
  if (it.kind == 62 && part == 0) {  // the mill's stone: coursed blocks, each its own shade, in pale mortar
    const V3 m = lq * kFurnScale;
    const float row = sycl::floor(m.y / 0.32f), along = m.x + m.z + (sycl::fmod(sycl::fabs(row), 2.f) > 0.5f ? 0.27f : 0.f);
    const float col = sycl::floor(along / 0.54f), fy = m.y / 0.32f - row, fx = along / 0.54f - col;
    const float hv = sycl::sin(row * 12.9898f + col * 78.233f) * 43758.547f, hsh = hv - sycl::floor(hv);
    const bool mortar = fy < 0.08f || fx < 0.05f;
    return mortar ? V3{0.55f, 0.53f, 0.49f} : V3{0.42f, 0.4f, 0.36f} * (0.72f + 0.5f * hsh) + V3{0.03f, 0.02f, 0.f} * hsh;
  }
  if (it.kind == 57) return {0.32f, 0.22f, 0.12f};  // the stick
  if (it.kind == 58) return part == 0 ? V3{0.34f, 0.34f, 0.33f} : part == 1 ? V3{0.24f, 0.24f, 0.23f} : part == 2 ? V3{0.1f, 0.3f, 0.07f}
                          : (int(it.amt) & 1) ? V3{0.85f, 0.82f, 0.7f} : V3{0.8f, 0.55f, 0.12f};  // stone, plinth, stems, petals (white or gold)
  if (it.kind == 55 || it.kind == 56) {  // your pets: their coat (kPetCoats) and markings
    const int pi = it.kind - 55, coat = sycl::clamp(is.petLook[2 * pi], 0, 7), marks = is.petLook[2 * pi + 1];
    const V3 kCoat[8] = {{0.035f, 0.032f, 0.03f}, {0.72f, 0.62f, 0.45f}, {0.6f, 0.4f, 0.16f}, {0.66f, 0.3f, 0.08f},
                         {0.22f, 0.12f, 0.065f}, {0.33f, 0.33f, 0.34f}, {0.48f, 0.34f, 0.2f}, {0.82f, 0.81f, 0.77f}};
    const V3 white{0.84f, 0.82f, 0.77f}, c = kCoat[coat];
    const V3 m = lq * (kFurnScale / (pi ? 0.52f : 1.f));  // (in the dog's meters)
    if (part == 2) return sycl::fabs(m.x) > 0.075f && pi == 0 ? V3{0.32f, 0.22f, 0.12f} : V3{0.03f, 0.025f, 0.022f};  // the stick; nose, eyes
    const V3 pale = coat == 0 || coat == 4 ? c * 1.6f + V3{0.04f, 0.03f, 0.02f} : c + (white - c) * 0.45f;
    // the muzzle: the cat's pale; the dog's only a shade lighter (a pale round muzzle head-on, with the nose
    // in it, looks like one big eye)
    if (part == 4) return pi ? pale : coat == 0 || coat == 4 ? pale : c + (white - c) * 0.15f;
    if (marks == 1) return part == 0 ? c : white;  // socks and a white chest
    if (marks == 2) {  // patches
      const float n = sycl::sin(m.x * 9.f + 1.3f) * sycl::sin(m.y * 7.f + 0.7f) * sycl::sin(m.z * 6.f + 2.1f);
      return part == 1 || part == 3 || n > 0.12f ? white : c;
    }
    if (marks == 3) {  // stripes (a tabby's, a brindle's): darker bands across the back and legs
      if (part == 1) return pale;
      const float st = sycl::sin(m.z * 38.f + m.y * 14.f + 2.f * sycl::sin(m.x * 20.f));
      return st > 0.25f ? c * 0.45f : c;
    }
    return part == 1 ? pale : c;  // plain, a little paler underneath
  }
  if (it.kind >= 42 && it.kind <= 44) {  // the animals: coats by season (a deer greyer in winter)
    const float snow = gWorld.get().sky.snow;
    const int k = it.kind - 42;
    if (k == 1 && it.scale > kFurnScale * 1.2f) {  // a wolf (the fox's shape, bigger: creatures.hpp kWolfScale): grey, paler beneath, dark legs
      const float g = 0.9f + 0.2f * sycl::sin(lq.z * 9.f + lq.y * 5.f);
      return part == 2 ? V3{0.09f, 0.085f, 0.08f} : part == 1 ? V3{0.45f, 0.43f, 0.4f} : V3{0.33f, 0.31f, 0.29f} * g;
    }
    if (part == 2) return {0.04f, 0.035f, 0.03f};
    if (part == 1) return {0.82f, 0.78f, 0.7f};
    auto mix = [&](V3 a, V3 b) { return a + (b - a) * snow; };
    if (k == 0) return part == 3 ? mix(V3{0.3f, 0.2f, 0.12f}, V3{0.27f, 0.23f, 0.2f}) : mix(V3{0.44f, 0.27f, 0.14f}, V3{0.33f, 0.28f, 0.23f});
    if (k == 1) return {0.72f, 0.3f, 0.07f};
    return mix(V3{0.42f, 0.35f, 0.27f}, V3{0.5f, 0.46f, 0.42f});
  }
  if (it.kind == 45) {  // a market stall: wood, the awning's stripes (cream and its color), the goods
    const V3 m = lq * kFurnScale;
    const int goods = int(it.amt) % 8, col = int(it.amt) / 8 % 4;
    if (part == 0) return {0.46f, 0.32f, 0.19f};
    if (part == 1) {
      const V3 c[4] = {{0.66f, 0.13f, 0.11f}, {0.15f, 0.3f, 0.56f}, {0.2f, 0.42f, 0.2f}, {0.85f, 0.6f, 0.14f}};
      return int(sycl::floor(m.x / 0.2f + 10.f)) % 2 ? c[col] : V3{0.88f, 0.85f, 0.76f};
    }
    if (part == 2) return goods == 1 ? V3{0.6f, 0.64f, 0.66f} : goods == 2 ? V3{0.24f, 0.5f, 0.15f}
                        : goods == 3 ? (sycl::fabs(m.z) > 0.23f ? V3{0.72f, 0.56f, 0.34f} : V3{0.3f, 0.21f, 0.13f}) : V3{0.72f, 0.45f, 0.18f};
    return goods == 2 ? V3{0.9f, 0.42f, 0.06f} : V3{0.8f, 0.48f, 0.1f};  // carrots; jars of honey
  }
  if (it.kind == 63) {  // the clock: wood, brass, dark hands and glass, a cream dial (red: carried where it can't go: amt + 100)
    const V3 c = part == 0 ? V3{0.36f, 0.19f, 0.09f} : part == 1 ? V3{0.78f, 0.58f, 0.22f} : part == 2 ? V3{0.03f, 0.03f, 0.03f} : V3{0.9f, 0.86f, 0.74f};
    return it.amt >= 50.f ? c * 0.35f + V3{0.6f, 0.05f, 0.03f} : c;
  }
  if (it.kind == 64 || it.kind == 65) {  // the weathervane (post, iron, gilt) and the cart (wood, iron, the bed's inside) (red: amt >= 2)
    const V3 c = it.kind == 64 ? (part == 0 ? V3{0.38f, 0.27f, 0.16f} : part == 1 ? V3{0.06f, 0.06f, 0.065f} : V3{0.8f, 0.6f, 0.18f})
                               : (part == 0 ? V3{0.52f, 0.37f, 0.2f} : part == 1 ? V3{0.07f, 0.07f, 0.075f} : V3{0.4f, 0.28f, 0.15f});
    return it.amt >= 2.f ? c * 0.35f + V3{0.6f, 0.05f, 0.03f} : c;
  }
  if (it.kind == 68) {  // the pump: weathered stone, iron painted dark green, dark water
    if (part == 0) {
      const V3 m = lq * kFurnScale;
      const float n = 0.5f + 0.5f * sycl::sin(m.x * 13.f + m.y * 7.f) * sycl::sin(m.z * 11.f - m.y * 9.f);
      return V3{0.42f, 0.4f, 0.37f} * (0.8f + 0.25f * n);
    }
    return part == 1 ? V3{0.07f, 0.13f, 0.09f} : V3{0.05f, 0.09f, 0.11f};
  }
  if (it.kind == 67) {  // the forge: soot-dark stone (blacker up the chimney), wood, leather, coals (dark: their glow is itemGlow), iron
    if (part == 0) {  // laid in courses of blocks, each its own shade, with dark mortar between; soot up the hood and chimney
      const V3 m = lq * kFurnScale;
      const float row = sycl::floor(m.y / 0.19f), along = (sycl::fabs(m.z) > 0.42f ? m.x : m.x + m.z) / 0.27f + 0.5f * row;
      const float fy = m.y / 0.19f - row, fa = along - sycl::floor(along);
      const float h = sycl::sin(row * 12.9898f + sycl::floor(along) * 78.233f) * 43758.5453f, v = h - sycl::floor(h);
      const bool mortar = sycl::fmin(fy, 1.f - fy) < 0.07f || sycl::fmin(fa, 1.f - fa) < 0.05f;
      const V3 c = mortar ? V3{0.09f, 0.085f, 0.08f} : V3{0.2f, 0.17f, 0.15f} * (0.75f + 0.5f * v);
      return c * (m.y > 1.35f ? 0.5f : 1.f);
    }
    return part == 1 ? V3{0.4f, 0.27f, 0.15f} : part == 2 ? V3{0.32f, 0.18f, 0.1f} : part == 3 ? V3{0.06f, 0.04f, 0.035f} : V3{0.07f, 0.07f, 0.075f};
  }
  if (it.kind == 66) {  // the workshop: stone, planks (each board its own shade), shingles, iron
    if (part == 1) {
      const V3 m = lq * kFurnScale;
      const float b = sycl::floor(m.y / 0.18f + (sycl::fabs(m.z) > 1.2f ? 0.f : 0.5f));
      const float h = sycl::sin(b * 12.9898f + sycl::floor(m.x * 0.6f) * 4.1f) * 43758.5453f, v = h - sycl::floor(h);
      return V3{0.42f, 0.29f, 0.16f} * (0.82f + 0.3f * v);
    }
    return part == 0 ? V3{0.26f, 0.25f, 0.23f} : part == 2 ? V3{0.3f, 0.22f, 0.17f} : V3{0.08f, 0.08f, 0.085f};
  }
  if (it.kind == 71) {  // the lab: white panels (seams every 1.2 m), dark teal glass, brushed steel, the light (pale: the glow is itemGlow)
    if (part == 0) {
      const V3 m = lq * kFurnScale;
      const float a = sycl::fabs(m.z) > 2.3f ? m.x : m.z, sa = a / 1.2f - sycl::floor(a / 1.2f), sy = m.y / 1.05f - sycl::floor(m.y / 1.05f);
      return sycl::fmin(sycl::fmin(sa, 1.f - sa), sycl::fmin(sy, 1.f - sy)) < 0.012f ? V3{0.55f, 0.56f, 0.58f} : V3{0.86f, 0.87f, 0.88f};
    }
    return part == 1 ? V3{0.1f, 0.2f, 0.22f} : part == 2 ? V3{0.5f, 0.52f, 0.55f} : V3{0.7f, 0.9f, 0.88f};
  }
  if (it.kind == 69 || it.kind == 70) {  // the enchanted pieces: dark polished wood, brass or gilt, the ball (lilac) or the glass (silver)
    const V3 c = part == 0 ? V3{0.2f, 0.11f, 0.06f} : part == 1 ? V3{0.8f, 0.62f, 0.25f} : it.kind == 69 ? V3{0.62f, 0.52f, 0.85f} : V3{0.9f, 0.9f, 0.92f};
    return it.amt > 0.5f ? c * 0.35f + V3{0.6f, 0.05f, 0.03f} : c;
  }
  if (it.kind == 59 || it.kind == 60) {  // the inventions: wood, brass, dark (red: carried where it can't go)
    const V3 c = part == 0 ? V3{0.42f, 0.25f, 0.12f} : part == 1 ? V3{0.78f, 0.58f, 0.22f} : V3{0.05f, 0.04f, 0.03f};
    return it.amt > 0.5f ? c * 0.35f + V3{0.6f, 0.05f, 0.03f} : c;
  }
  if (it.kind == 61) {  // an outcrop: grey stone, mottled; ore: wandering rust-red veins through darker rock
    const V3 m = lq * kPlantScale;
    const float n = 0.6f * sycl::sin(m.x * 7.f + sycl::sin(m.z * 5.f) * 1.5f) * sycl::sin(m.y * 6.f + m.z * 4.f) + 0.4f * sycl::sin(m.x * 19.f - m.z * 15.f + m.y * 11.f);
    if (it.amt > 0.5f) {
      const float w = m.x * 0.7f + m.y * 1.1f + m.z * 0.4f + 0.18f * sycl::sin(m.z * 6.f + m.x * 4.f) + 0.08f * sycl::sin(m.y * 17.f);
      const float w2 = -m.x * 0.5f + m.y * 0.6f + m.z * 0.9f + 0.15f * sycl::sin(m.x * 7.f - m.y * 5.f);
      const float vein = sycl::fmin(sycl::fabs(sycl::sin(w * 7.f)), sycl::fabs(sycl::sin(w2 * 5.f) + 0.25f * sycl::sin(m.x * 13.f)));
      if (vein < 0.2f) return V3{0.5f, 0.2f, 0.08f} * (0.8f + 0.25f * n + (0.2f - vein));
      return V3{0.35f, 0.33f, 0.31f} * (0.88f + 0.12f * n);
    }
    return V3{0.44f, 0.43f, 0.4f} * (0.88f + 0.12f * n);
  }
  if (it.kind == 41) {  // deadwood: grey-brown bark in rough bands, the broken end pale
    if (part == 1) return {0.6f, 0.5f, 0.35f};
    const V3 m = lq * kPlantScale;
    return V3{0.3f, 0.24f, 0.17f} * (0.8f + 0.2f * sycl::sin(m.x * 37.f + sycl::sin(m.z * 50.f) * 1.5f));
  }
  if (it.kind >= 36 && it.kind <= 40) {  // the second stories'
    const V3 m = lq * kFurnScale;
    switch (it.kind * 8 + part) {
      case 288: return V3{0.5f, 0.38f, 0.25f} * (0.85f + 0.15f * sycl::sin(m.x * 31.f) * sycl::sin(m.z * 7.f));  // jetty: weathered planks,
      case 289: return {0.3f, 0.22f, 0.14f};                                                                   // posts,
      case 290: return {0.7f, 0.6f, 0.42f};                                                                    // rope
      case 296: return {0.42f, 0.3f, 0.18f};                                                                   // hive: stand,
      case 297: return V3{0.78f, 0.62f, 0.32f} * (0.85f + 0.15f * sycl::sin(m.y * 80.f));                      // straw,
      case 298: return {0.03f, 0.02f, 0.015f};                                                                 // door
      case 299: return {0.12f, 0.32f, 0.08f};                                                                  // flowers' stems,
      case 300: return sycl::sin(sycl::atan2(m.z, m.x) * 2.5f) > 0.f ? V3{0.55f, 0.4f, 0.9f} : V3{0.95f, 0.82f, 0.2f};
      case 304: {                                                                                              // well: stones and mortar
        const float a = sycl::atan2(m.z, m.x) * 9.f / 3.1415927f, row = sycl::floor(m.y / 0.14f);
        const float fa = a + 0.5f * row - sycl::floor(a + 0.5f * row), fy = m.y / 0.14f - row;
        const float h = sycl::sin(sycl::floor(a + 0.5f * row) * 12.9898f + row * 78.233f) * 43758.5453f;
        const float v = 0.8f + 0.3f * (h - sycl::floor(h));
        return fa < 0.06f || fy < 0.1f ? V3{0.62f, 0.6f, 0.55f} : V3{0.45f, 0.43f, 0.4f} * v;
      }
      case 305: return {0.02f, 0.035f, 0.04f};                                                                 // water,
      case 306: return {0.4f, 0.28f, 0.16f};                                                                   // wood,
      case 307: return {0.35f, 0.22f, 0.14f};                                                                  // roof shingles,
      case 308: return {0.62f, 0.55f, 0.4f};                                                                   // rope, band
      case 312: return {0.5f, 0.36f, 0.22f};                                                                   // bird table: wood,
      case 313: return {0.2f, 0.36f, 0.28f};                                                                   // green roof,
      case 314: return {0.42f, 0.3f, 0.2f};                                                                    // robin,
      case 315: return {0.8f, 0.25f, 0.08f};                                                                   // breast, berries
      case 316: return {0.05f, 0.04f, 0.035f};                                                                 // beaks
      case 317: return m.y > 1.48f ? V3{0.75f, 0.12f, 0.08f} : V3{0.55f, 0.55f, 0.2f};                         // finch
      case 318: return {0.72f, 0.6f, 0.38f};                                                                   // seed
      case 320: return V3{0.5f, 0.36f, 0.22f} * (0.94f + 0.06f * sycl::sin(m.y * 90.f + sycl::sin(m.x * 20.f) * 2.f));  // bear: carved wood,
      case 321: return {0.3f, 0.21f, 0.13f};                                                                   // stump bark,
      case 322: return {0.06f, 0.04f, 0.03f};                                                                  // eyes, nose
      default: return {0.68f, 0.52f, 0.32f};                                                                   // the fish
    }
  }
  if (it.kind == 35) return part == 0 ? V3{0.4f, 0.27f, 0.15f} : part == 1 ? V3{0.2f, 0.42f, 0.3f} : V3{0.3f, 0.2f, 0.12f};  // the signpost: wood, green paint, roof
  if (it.kind == 34) {  // a meal: glazed crockery (the teapot blue), and the food
    const float a = it.amt >= 19.5f ? it.amt - 20.f : it.amt; const int dish = sycl::min(int(a), 9);
    if (part == 0) return dish == 3 && it.amt < 19.5f ? V3{0.2f, 0.35f, 0.6f} : V3{0.86f, 0.84f, 0.78f};
    if (part == 2) return dish == 1 ? V3{0.78f, 0.52f, 0.22f} : dish == 6 ? V3{0.85f, 0.45f, 0.1f} : dish == 8 ? V3{0.82f, 0.6f, 0.28f}
                        : dish == 5 ? V3{0.85f, 0.55f, 0.08f} : dish == 3 ? V3{0.2f, 0.35f, 0.6f} : V3{0.15f, 0.4f, 0.08f};
    const V3 food[10] = {{0.45f, 0.3f, 0.16f}, {0.4f, 0.05f, 0.14f}, {0.72f, 0.5f, 0.28f}, {0.55f, 0.42f, 0.12f}, {0.55f, 0.25f, 0.08f},
                         {0.78f, 0.56f, 0.28f}, {0.85f, 0.45f, 0.1f}, {0.85f, 0.62f, 0.3f}, {0.82f, 0.6f, 0.28f}, {0.82f, 0.68f, 0.42f}};
    if (dish == 9) {  // the flatbread's herbs
      const V3 m = lq * kFurnScale;
      if (sycl::sin(m.x * 160.f) * sycl::sin(m.z * 150.f) > 0.82f) return {0.15f, 0.4f, 0.08f};
    }
    return food[dish];
  }
  if (it.kind == 33) {  // a heap of leaves (each its own color) or of snow
    if (part == 1) return {0.86f, 0.88f, 0.92f};
    const V3 m = lq * kFurnScale;
    const float hr = sycl::sin(sycl::floor(m.x * 22.f) * 12.9898f + sycl::floor(m.z * 22.f) * 78.233f + sycl::floor(m.y * 22.f) * 37.719f) * 43758.5453f;
    const float h = hr - sycl::floor(hr);
    return h < 0.35f ? V3{0.62f, 0.22f, 0.05f} : h < 0.65f ? V3{0.72f, 0.45f, 0.08f} : h < 0.85f ? V3{0.45f, 0.18f, 0.08f} : V3{0.75f, 0.62f, 0.15f};
  }
  if (it.kind >= 30 && it.kind <= 32) {  // furniture you made: wood, legs, cushion / jar; the rug's stripes
    V3 c;
    if (it.kind == 32) {
      const V3 m = lq * kFurnScale;
      const float bx = sycl::fabs(m.x), bz = sycl::fabs(m.z);
      const int band = int(sycl::floor(bx / 0.09f));
      c = part == 1 ? V3{0.85f, 0.8f, 0.66f} : bx > 0.72f || bz > 0.43f ? V3{0.45f, 0.12f, 0.1f}
        : band % 3 == 0 ? V3{0.7f, 0.2f, 0.14f} : band % 3 == 1 ? V3{0.86f, 0.74f, 0.46f} : V3{0.2f, 0.3f, 0.45f};
      if (bx < 0.2f && bz < 0.16f) c = V3{0.86f, 0.74f, 0.46f};  // a plain middle
    } else {
      c = part == 0 ? V3{0.52f, 0.36f, 0.2f} : part == 1 ? V3{0.38f, 0.25f, 0.13f}
        : it.kind == 30 ? V3{0.55f, 0.12f, 0.1f} : part == 2 ? V3{0.55f, 0.62f, 0.6f} : V3{0.92f, 0.75f, 0.25f};
    }
    return it.amt > 0.5f ? c * 0.35f + V3{0.6f, 0.05f, 0.03f} : c;
  }
  if (it.kind == 24 && part == 1 && len(lq * kFurnScale - V3{0.09f, 1.0f, 0.12f}) < 0.05f) return {0.95f, 0.85f, 0.2f};  // scarecrow's buttonhole
  switch (it.kind * 4 + part) {
    case 0: return {0.85f, 0.5f, 0.08f};  case 1: return {0.7f, 0.12f, 0.1f};  case 2: return {0.85f, 0.8f, 0.6f};   // honey
    case 4: return {0.9f, 0.88f, 0.8f};   case 5: return {0.55f, 0.35f, 0.2f};                                     // letter
    case 8: return {0.6f, 0.42f, 0.2f};   case 9: return {0.93f, 0.85f, 0.7f};                                     // eggs
    case 12: return {0.72f, 0.45f, 0.18f};                                                                         // bread
    case 16: return {0.65f, 0.12f, 0.12f}; case 17: return {0.12f, 0.3f, 0.15f};                                  // scarf
    case 20: return {0.6f, 0.5f, 0.33f};  case 21: return {0.7f, 0.08f, 0.06f}; case 22: return {0.45f, 0.3f, 0.15f}; // apples
    case 24: return {0.4f, 0.03f, 0.08f}; case 25: return {0.92f, 0.92f, 0.9f}; case 26: return {0.85f, 0.8f, 0.6f}; // jam
    case 28: return {0.15f, 0.25f, 0.55f}; case 29: return {0.93f, 0.9f, 0.8f};                                   // book
    case 32: return {0.07f, 0.2f, 0.05f}; case 33: return {0.75f, 0.6f, 0.35f}; case 34: return {0.62f, 0.38f, 0.85f}; // herbs
    case 36: return {0.5f, 0.27f, 0.12f}; case 37: return {0.88f, 0.82f, 0.68f};                                   // mushrooms
    case 40: return {0.1f, 0.25f, 0.06f}; case 42: return {0.95f, 0.85f, 0.15f}; case 43: return {0.9f, 0.9f, 0.95f}; // wildflowers
    case 44: return {0.08f, 0.22f, 0.06f}; case 45: return {0.75f, 0.04f, 0.08f}; case 46: return {0.3f, 0.2f, 0.1f}; // berries
    case 192: return {0.6f, 0.46f, 0.28f}; case 193: return {0.36f, 0.26f, 0.15f}; case 194: return {0.55f, 0.4f, 0.24f}; // bridge: planks, posts, rail
    case 196: return {0.5f, 0.36f, 0.2f}; case 197: return {0.3f, 0.2f, 0.12f}; case 198: return {0.78f, 0.62f, 0.4f};  // site: board, bark, cut ends
    case 200: return {0.86f, 0.84f, 0.78f}; case 201: return {0.8f, 0.78f, 0.72f};                          // fence: white pickets, posts and rails
    case 204: return {0.86f, 0.84f, 0.78f}; case 205: return {0.78f, 0.76f, 0.7f};                          // gate: boards, posts and rails
    case 208: return {0.5f, 0.35f, 0.2f}; case 209: return {0.16f, 0.1f, 0.06f}; case 210: return {0.12f, 0.32f, 0.08f};  // planter: box, soil, stems
    case 212: return {0.1f, 0.12f, 0.1f}; case 213: return {0.08f, 0.08f, 0.07f}; case 215: return {0.95f, 0.92f, 0.8f}; // lamp post: post, iron, candle
    case 216: return {0.62f, 0.5f, 0.34f}; case 217: return {0.55f, 0.43f, 0.28f}; case 218: return {0.15f, 0.36f, 0.1f};  // arbor: posts and ribs, slats, leaves
    case 199: return {0.9f, 0.88f, 0.8f};                                                                                 // its notices
    case 248: return {0.5f, 0.48f, 0.44f}; case 249: return {0.28f, 0.18f, 0.1f}; case 250: return {0.2f, 0.22f, 0.25f};  // mill: stone, wood, slate
    case 251: return {0.05f, 0.05f, 0.06f};                                                                               // iron, glass
    case 188: return {0.4f, 0.24f, 0.12f}; case 189: return {0.3f, 0.17f, 0.08f}; case 190: return {0.72f, 0.55f, 0.2f}; // wardrobe: wood, trim, brass
    case 184: return {0.62f, 0.08f, 0.06f}; case 185: return {0.9f, 0.86f, 0.74f};                                // ball
    case 48: return {0.07f, 0.2f, 0.05f}; case 50: return {0.62f, 0.38f, 0.85f};                                   // herbs, growing
    case 52: return {0.42f, 0.41f, 0.39f}; case 53: return {0.12f, 0.08f, 0.05f}; case 54: return {0.06f, 0.06f, 0.065f}; // fire: stones, charred logs, pot
    case 55: return {0.4f, 0.28f, 0.16f};                                                                          // tripod
    case 56: return {0.36f, 0.22f, 0.11f}; case 57: return {0.82f, 0.8f, 0.74f}; case 58: return {0.5f, 0.12f, 0.1f};  // bed: wood, linen, quilt
    case 60: return {0.42f, 0.26f, 0.12f}; case 61: return {0.1f, 0.1f, 0.11f};                                  // chest: wood, iron
    case 64: return {0.07f, 0.07f, 0.075f}; case 65: return {0.55f, 0.4f, 0.15f}; case 66: return {0.62f, 0.3f, 0.14f}; // stove: iron, brass, copper
    case 84: return {0.42f, 0.28f, 0.15f}; case 85: return {0.6f, 0.5f, 0.75f}; case 86: return {0.78f, 0.62f, 0.42f}; // shelf: wood, sachet, carved
    case 87: return {0.7f, 0.62f, 0.45f};                                                                         // twine
    case 88: return {0.1f, 0.28f, 0.08f}; case 89: return {0.95f, 0.8f, 0.2f}; case 90: return {0.9f, 0.45f, 0.6f};    // wreath: leaves, flowers
    case 91: return {0.7f, 0.08f, 0.08f};                                                                         // its bow
    case 80: return {0.55f, 0.4f, 0.24f}; case 81: return {0.3f, 0.19f, 0.1f}; case 82: return {0.45f, 0.45f, 0.47f}; // bench: top, legs, steel
    case 83: return {0.78f, 0.62f, 0.42f};                                                                        // carved wood
    case 68: return {0.12f, 0.085f, 0.06f}; case 69: return {0.12f, 0.3f, 0.08f}; case 70: return {0.48f, 0.64f, 0.3f};   // crops: soil, leaves, heads
    case 72: return {0.3f, 0.2f, 0.12f}; case 73: return {0.72f, 0.55f, 0.32f};                                  // woodpile: bark, cut wood
    case 74: return {0.42f, 0.34f, 0.24f}; case 75: return {0.15f, 0.15f, 0.16f};                                // posts and handle, axe head
    case 76: return {0.38f, 0.28f, 0.17f}; case 77: return {0.55f, 0.44f, 0.3f}; case 78: return {0.7f, 0.62f, 0.45f}; // rack: wood, fish, twine
    case 92: return {0.16f, 0.32f, 0.45f}; case 93: return {0.5f, 0.36f, 0.22f}; case 94: return {0.6f, 0.46f, 0.28f};   // boat: hull, inside, oars
    case 95: return {0.85f, 0.83f, 0.78f};                                                                        // its white band
    case 96: return {0.42f, 0.3f, 0.18f}; case 97: return {0.62f, 0.13f, 0.1f}; case 98: return {0.66f, 0.56f, 0.38f};   // scarecrow: post, shirt, sacking
    case 99: return {0.85f, 0.72f, 0.38f};                                                                        // straw
    case 100: return {0.58f, 0.43f, 0.26f}; case 101: return {0.34f, 0.23f, 0.13f};                              // bench: boards, legs
    case 108: return {0.45f, 0.3f, 0.17f}; case 109: return {0.85f, 0.8f, 0.68f}; case 110: return {0.72f, 0.45f, 0.18f}; // feast table: wood, cloth, baking
    case 104: return {0.16f, 0.1f, 0.06f}; case 105: return {0.38f, 0.27f, 0.16f}; case 106: return {0.12f, 0.32f, 0.08f}; // flower bed: soil, logs, stems
    default: return {0.7f, 0.7f, 0.7f};
  }
}

// ---- sampled lights (orbs, lamps, the red sphere) -------------------------------
// The cooking fire (orb -4): brightness 0.45-1.1 from a few unrelated sines; its flames
// burn by day too (kFireDay of their night brightness), its light only after dark. Its center wanders a few cm,
// so the shadows it casts dance. t: the animation clock.
constexpr float kFireDay = 0.3f;
static inline float fireFlicker(float t) {
  return 0.78f + 0.14f * sycl::sin(t * 9.1f) + 0.1f * sycl::sin(t * 15.7f + 1.3f) + 0.08f * sycl::sin(t * 23.3f + 2.1f);
}
static inline V3 fireWander(float t) {
  return V3{0.03f * sycl::sin(t * 7.3f + 0.4f), 0.03f * sycl::sin(t * 11.9f), 0.03f * sycl::sin(t * 8.7f + 2.2f)};
}
// Its three flame tongues: center offset from the light (m), radius, height over radius
// (an upright ellipsoid each, stretching and shrinking at its own pace).
static inline void fireTongue(int k, float t, V3 &off, float &r, float &stretch) {
  const float ph = 2.1f * k;
  off = V3{0.1f * sycl::cos(ph + 0.5f), 0.f, 0.1f * sycl::sin(ph + 0.5f)} * (k == 0 ? 0.f : 1.f);
  r = k == 0 ? 0.09f : 0.065f;
  stretch = (k == 0 ? 2.f : 1.7f) + 0.35f * sycl::sin(t * (10.f + 3.f * k) + ph) + 0.2f * sycl::sin(t * (17.f + 5.f * k) + 1.7f * ph);
  off.y = r * (stretch - 1.8f);  // (their feet stay in the logs)
}
// Sparks over the fire: kSparks of them, each on a looping flight (its own period), a new
// random direction each flight and a quarter of flights left out. Drawn as tiny streaks
// (ellipsoids stretched kSparkStretch along y) by lampsHit, as material 14.
constexpr int kSparks = 7;
constexpr float kSparkStretch = 2.4f;
static inline bool fireSpark(int k, float t, V3 &off, float &r) {
  const float s = t / (1.3f + 0.17f * k) + 0.37f * k, cyc = sycl::floor(s), u = s - cyc;  // which flight, how far
  const uint32_t h = thash(uint32_t(int(cyc)) * 9781u + uint32_t(k) * 6271u + 17u);
  if ((h & 3u) == 0u || u > 0.85f) return false;
  const float a = 6.2831853f * hashUnit(h >> 2), sp = 0.08f + 0.2f * hashUnit(h >> 9);
  const float rise = (1.4f + 0.8f * hashUnit(h >> 15)) * u * (1.f - 0.3f * u);  // slowing as it cools
  const float drift = 0.3f * u * u, wob = 0.04f * sycl::sin(t * 7.f + 2.3f * k);  // the breeze (trees sway towards +x+z)
  off = V3{sycl::cos(a) * sp * u + drift + wob, 0.3f + rise, sycl::sin(a) * sp * u + drift - wob};
  r = 0.02f * (1.f - 0.5f * u);
  return true;
}
// Light k's current center, radius and emitted radiance; false if it's gone.
static inline bool lightAt(const WorldState &w, int k, float t, V3 &c, float &rad, V3 &e) {
  const PointLight &L = w.lights[k];
  c = L.pos; rad = L.radius; e = L.emit;
  if (L.orb >= 0) {
    if (!(w.orbAlive & (1u << L.orb))) return false;
    const int hg = kOrbGrid / 2;
    c = orbCenter(L.orb / kOrbGrid - hg, L.orb % kOrbGrid - hg, t);
    rad = w.orbRadius;
  } else if (L.orb == -2) {
    c = V3{3.f * sycl::cos(t), 0.2f, 3.f * sycl::sin(t)};
  } else if (L.orb == -4) {
    c = c + fireWander(t);
    e = e * (w.sky.lamps * fireFlicker(t));  // (its light only after dark: by day it would cost every pixel's light pick for nothing)
  } else if (L.orb != -3 && L.orb != -5) {  // (-3: indoors, always lit; -5 too)
    e = e * w.sky.lamps;
  }
  return e.x + e.y + e.z > 0.f;
}
constexpr float kLightCutoff = 1.0e-3f;
constexpr float kEnchGlowMax = 1.4f;  // (an enchanted lamp's bulb: its brightest channel)
static inline float lightLum(V3 c) { return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z; }

// Lamps: a glowing bulb, optionally on a thin post. Tested analytically per ray
// (not part of scene()), so they add nothing to the march; their posts don't
// cast shadows or collide. Updates tBest/mat/n if a lamp is closer.
constexpr float kLampPostR = 0.035f;
static inline bool lampsHit(V3 ro, V3 rd, float &tBest, int &mat, V3 &n) {
  const WorldState &w = gWorld.get();
  bool hit = false;
  for (int k = w.lamp0; k < w.nLamps; ++k) {
    const PointLight &L = w.lights[k];
    if (L.orb == -4) {  // the fire: its flame tongues and sparks (ellipsoids: the same test with y squashed)
      {  // first a sphere round all of them (most rays miss it: the sines are spared)
        const V3 oc = ro - (L.pos + V3{0.f, 1.f, 0.f});
        const float b = dot(oc, rd);
        const V3 cp = oc - rd * b;
        if (dot(cp, cp) > 1.25f * 1.25f || b > 1.25f) continue;
      }
      const float t = w.sky.cloudTime;
#pragma unroll 1
      for (int f = 0; f < 3 + kSparks; ++f) {
        V3 off; float r, st;
        if (f < 3) fireTongue(f, t, off, r, st);
        else if (fireSpark(f - 3, t, off, r)) st = kSparkStretch;
        else continue;
        const V3 o2 = ro - (L.pos + off), oc{o2.x, o2.y / st, o2.z}, d2{rd.x, rd.y / st, rd.z};
        const float a = dot(d2, d2), tc = -dot(oc, d2) / a;
        const V3 cp = oc + d2 * tc;
        const float h = (r * r - dot(cp, cp)) / a;
        if (h > 0.f) {
          const float th = tc - sycl::sqrt(h);
          if (th > 0.f && th < tBest) { const V3 q = o2 + rd * th; tBest = th; mat = 14; n = norm(V3{q.x, q.y / (st * st), q.z}); hit = true; }
        }
      }
      continue;
    }
    // Both tests go via the point of closest approach: the textbook b^2 - c form
    // cancels catastrophically for rays from hundreds of meters away (false hits).
    V3 oc = ro - L.pos;
    float b = dot(oc, rd);
    V3 cp = oc - rd * b;  // closest point to the bulb's center, relative to it
    float h = L.radius * L.radius - dot(cp, cp);
    if (h > 0.f) {
      float th = -b - sycl::sqrt(h);
      if (th > 0.f && th < tBest) { tBest = th; mat = 14; n = norm(oc + rd * th); hit = true; }
    }
    if (L.postY < L.pos.y) {
      float a = rd.x * rd.x + rd.z * rd.z;
      if (a > 1e-8f) {
        float t0 = -(oc.x * rd.x + oc.z * rd.z) / a;
        float cx = oc.x + rd.x * t0, cz = oc.z + rd.z * t0;
        float hh = (kLampPostR * kLampPostR - cx * cx - cz * cz) / a;
        if (hh > 0.f) {
          float tc = t0 - sycl::sqrt(hh), y = ro.y + rd.y * tc;
          if (tc > 0.f && tc < tBest && y > L.postY && y < L.pos.y - L.radius * 0.5f) {
            tBest = tc; mat = 15; n = norm(V3{oc.x + rd.x * tc, 0.f, oc.z + rd.z * tc}); hit = true;
          }
        }
      }
    }
  }
  return hit;
}
// the lamp nearest p (for a bulb hit's color)
static inline int nearestLamp(const WorldState &w, V3 p) {
  int best = 0; float bd = 1e30f;
  for (int k = w.lamp0; k < w.nLamps; ++k) { V3 d = p - w.lights[k].pos; float dd = dot(d, d); if (dd < bd) { bd = dd; best = k; } }
  return best;
}

#ifdef PVC_STEPSTATS
// debug: total steps and rays per launch kind (0 primary, 1 bounce, 2 shadow), see wavefront.hpp
// A shared USM buffer (set by the host): [0, 6) steps and rays per kind; [6, 24) steps by the
// nearest material scene() reported, +1 (which surface limits the steps). Writing into a
// device_global array from kernels never reached the host: the counts read 0.
inline syclex::device_global<unsigned long long *> gStepBuf;
static inline void stepAdd(int k, unsigned long long v) {
  sycl::atomic_ref<unsigned long long, sycl::memory_order::relaxed, sycl::memory_scope::device> a(gStepBuf.get()[k]);
  a.fetch_add(v);
}
inline int gStepKind = 0;
#endif
// ---- open world: terrain, trees and rocks, water --------------------------------
// material ids: 8 water, 9 terrain, 10 bark, 11 leaves, 12 rock
// Capped cone along y: base radius r1 at y = -h, top radius r2 at y = +h (exact).
static inline float sdCappedCone(V3 p, float h, float r1, float r2) {
  float qx = sycl::sqrt(p.x * p.x + p.z * p.z), qy = p.y;
  float k2x = r2 - r1, k2y = 2.f * h;
  float cax = qx - sycl::fmin(qx, qy < 0.f ? r1 : r2), cay = sycl::fabs(qy) - h;
  float t = sycl::clamp(((r2 - qx) * k2x + (h - qy) * k2y) / (k2x * k2x + k2y * k2y), 0.f, 1.f);
  float cbx = qx - r2 + k2x * t, cby = qy - h + k2y * t;
  float sg = (cbx < 0.f && cay < 0.f) ? -1.f : 1.f;
  return sg * sycl::sqrt(sycl::fmin(cax * cax + cay * cay, cbx * cbx + cby * cby));
}
// Leafy surface detail: two octaves of cheap sine bumps, |value| <= amp. The bumps
// steepen the field, so they are only added (at a reduced step) near the surface;
// further out the base distance minus amp is a safe bound.
static inline float leafy(float d, V3 r, float f, float amp) {
  if (d > amp * 1.5f || amp <= 0.f) return d - amp;
  float a = sycl::sin(r.x * f) * sycl::sin(r.y * f * 1.13f + 1.f) * sycl::sin(r.z * f + 2.f);
  float g = f * 2.7f;
  float b = sycl::sin((0.8f * r.x + 0.6f * r.z) * g + 0.5f) * sycl::sin(r.y * g) * sycl::sin((0.8f * r.z - 0.6f * r.x) * g + 1.7f);
  return (d + amp * (0.72f * a + 0.28f * b)) * 0.55f;
}
// cluster layout around a crown: 6 fixed directions, the tree's random yaw turns them
constexpr float kClusterC[6] = {1.f, 0.5f, -0.5f, -1.f, -0.5f, 0.5f};
constexpr float kClusterS[6] = {0.f, 0.866f, 0.866f, 0.f, -0.866f, -0.866f};

// PVC_STEPSTATS: steps limited by an object bound rather than a surface are counted
// under material 0 (empty cells), 1 (above an object's top), 2 (an object's bounding
// shape) or 3 (the bound for other cells' objects); the real surfaces stay 10-12.
#ifdef PVC_STEPSTATS
#define STAT_MAT(x) (mat = (x))
#else
#define STAT_MAT(x) ((void)0)
#endif
// Wind: a tree bends along the wind (+x+z, as the grass), more the higher up (as the square
// of the height over objectTop), swinging at its own phase while gusts roll across the island.
// At most kSwayMax tree sizes at the top, so the shear steepens the field by under 5%
// (objectSDF scales by kSwayLip) and crowns stay inside objectReach. The clock is the
// animation's (sky.cloudTime): frozen when paused.
constexpr float kSwayMax = 0.14f, kSwayLip = 0.95f, kSwayFar = 300.f;
static inline V3 treeSway(const TerrainCell &c, V3 q) {
  if (c.type == kObjRock || c.type == kObjBush) return q;
  const float t = gWorld.get().sky.cloudTime, ph = 6.2831853f * hashUnit(c.hash >> 5);
  const float gust = 0.65f + 0.35f * sycl::sin(t * 0.45f - 0.03f * (c.x + 0.6f * c.z));  // (a breeze between the gusts)
  const float a = c.size * gust * (0.5f * kSwayMax) * (1.f + 0.6f * sycl::sin(t * 1.7f + ph) + 0.4f * sycl::sin(t * 2.9f + 1.3f * ph));
  const float hy = sycl::clamp(q.y / objectTop(c.type, c.size), 0.f, 1.f), m = a * hy * hy * 0.7071f;
  return V3{q.x - m, q.y, q.z - m};
}
// A broadleaf tree's crown lookup: which baked variant (crowns.hpp), and p in its grid's
// frame (tree sizes: turned by the tree's yaw, mirrored by a hash bit). r: the turned point (meters).
static inline int crownVariant(uint32_t h) { return int((h >> 11) % uint32_t(kCrownVariants)); }
static inline V3 crownPoint(uint32_t h, V3 r, float s) {
  V3 g = r * (1.f / s);
  if ((h >> 15) & 1u) g.z = -g.z;
  return g;
}
static inline float objectSDF(const TerrainCell &c, V3 p, int &mat) {
  const float s = c.size;
  const uint32_t h = c.hash;
  // Away from a tree, its still shape's bounds (crowns.hpp: the baked crowns' extents) less the most the wind moves it (kSwayMax)
  // are a bound too, and spare the sway's sines (most calls). Only while clearly positive.
  const V3 q0 = p - V3{c.x, c.y, c.z};
  if (c.type == kObjPine || c.type == kObjOak || c.type == kObjBirch) {
    const float b = c.type == kObjPine ? sycl::fmin(sdCappedCone(q0 - V3{0, 4.95f * s, 0}, 3.95f * s, 2.2f * s, 0.3f * s), sdCyl(q0, 0.25f * s, -0.5f, 7.6f * s))
                  : c.type == kObjOak  ? sycl::fmin(sdCyl(q0, 2.6f * s, 2.25f * s, 6.45f * s), sdCyl(q0, 0.45f * s, -0.5f, 3.1f * s))
                                       : sycl::fmin(sdCyl(q0, 2.1f * s, 2.3f * s, 8.85f * s), sdCyl(q0, 0.42f * s, -0.5f, 7.1f * s));
    if (b > 0.4f * s) { mat = 11; STAT_MAT(2); return b - kSwayMax * s; }
  }
  // (no sway beyond kSwayFar: under half a pixel there, and it costs the sun shadow map's bake
  // 0.2 ms at sunrise, its columns skimming distant woods)
  const float camD = len(p - gWorld.get().sky.cam);
  V3 q = camD > kSwayFar ? q0 : treeSway(c, q0);
  // leaf bumps fade out with distance from the camera (sub-pixel there, and costly:
  // near-surface steps shrink inside the bump band)
  const float lod = 1.f - tsmooth(25.f, 50.f, camD);
  if (c.type == kObjPine) {
    // a trunk and 5 stacked tiers of drooping, ragged branch skirts
    float trunk = sdRoundCone(q, {0, -0.5f, 0}, {0, 7.6f * s, 0}, 0.22f * s, 0.05f * s);
    // Bounding cone around all tiers (with droop and bumps): convex and containing every
    // tier's end circles, so away from the foliage it's a safe, cheap distance.
    float env = sdCappedCone(q - V3{0, 4.95f * s, 0}, 3.95f * s, 2.2f * s, 0.3f * s);
    if (env > 0.25f * s) { mat = env < trunk ? 11 : 10; STAT_MAT(2); return sycl::fmin(trunk, env) * kSwayLip; }
    const float yb = 1.4f * s, th = 1.2f * s, span = 2.1f * th;
    float rxz = sycl::sqrt(q.x * q.x + q.z * q.z);
    int i0 = sycl::clamp(int(sycl::floor((q.y - yb) / th)), 0, 4);
    float fol = 1e30f;
    // this tier, the one below (its cone reaches up here) and the one above (its drooping edge hangs down here)
#pragma unroll 1
    for (int i = sycl::max(i0 - 1, 0); i <= sycl::min(i0 + 1, 4); ++i) {
      float R = (1.95f - 0.33f * i) * s;
      // Skirt edges hang down. The droop stops growing past the skirt's edge: a
      // droop that keeps growing outside makes the field arbitrarily steep there,
      // and rays then step through the thin top tiers (the sand behind showed through).
      float rr = sycl::fmin(rxz, R) / R;
      V3 lq{q.x, q.y - (yb + i * th + 0.5f * span) + 0.18f * R * rr * rr, q.z};
      // smooth union: a sharp crease under each skirt is a narrow wedge that rays
      // creep into with ever smaller steps until they run out (drawn as sky)
      fol = smin(fol, sdCappedCone(lq, 0.5f * span, R, 0.04f * s), 0.3f * s);
    }
    fol = leafy(fol * 0.94f, q, 3.6f / s, 0.16f * s * lod);  // 0.94: the droop's slope is at most 0.36
    mat = fol < trunk ? 11 : 10;
    return sycl::fmin(trunk, fol) * kSwayLip;
  }
  float ang = hashUnit(h) * 6.2831853f, ca = sycl::cos(ang), sa = sycl::sin(ang);
  V3 r{ca * q.x - sa * q.z, q.y, sa * q.x + ca * q.z};
  if (c.type == kObjBush) {
    // three leafy blobs on the ground, no visible wood
    const V3 C{0, 0.6f * s, 0};
    float bound = len(r - C) - 1.45f * s;
    if (bound > 0.3f * s) { mat = 11; STAT_MAT(2); return bound; }
    float d = 1e30f;
#pragma unroll 1
    for (int k = 0; k < 4; ++k) {
      uint32_t hk = thash(h + uint32_t(k) * 0x27d4eb2fu);
      const float u10 = 1.f / 1023.f;
      float rho = (k == 0 ? 0.f : (0.4f + 0.3f * u10 * float(hk & 1023u))) * s, rad = (0.6f - 0.06f * k + 0.12f * u10 * float((hk >> 10) & 1023u)) * s;
      V3 P = r - V3{kClusterC[2 * k % 6] * rho, (0.5f - 0.05f * k + 0.15f * u10 * float((hk >> 20) & 1023u)) * s, kClusterS[2 * k % 6] * rho};
      d = smin(d, len(V3{P.x, P.y * 1.2f, P.z}) * 0.83f - rad * 0.83f, 0.25f * s);  // a little flattened
    }
    mat = 11;
    return leafy(d, r, 7.f / s, 0.1f * s * lod);  // amp * freq <= 0.7 keeps the bound safe
  }
  if (c.type == kObjOak) {
    // trunk, three branches up into the crown, and the baked crown (crowns.hpp)
    const V3 T{0.12f * s, 2.9f * s, 0}, C{0, 4.3f * s, 0};
    float wood = sdRoundCone(r, {0, -0.5f, 0}, T, 0.3f * s, 0.15f * s);
    const float leaves = crownDist(gWorld.get().terrain.crown, 0, crownVariant(h), crownPoint(h, r, s)) * s;
    // the branches end within 1.4 tree sizes of T: further out, that's their bound (only
    // while clearly positive: the marcher would take the sphere's surface for a hit)
    const float bt = len(r - T) - 1.55f * s;
    if (bt > 0.3f * s) wood = sycl::fmin(wood, bt);
    else if (r.y < C.y - 0.2f)  // (above that, they're buried in the leaves)
#pragma unroll 1
      for (int k = 1; k < 6; k += 2) {
        const V3 P = C + V3{kClusterC[k] * 0.95f * s, 0.f, kClusterS[k] * 0.95f * s};
        wood = sycl::fmin(wood, sdRoundCone(r, T, T + (P - T) * 0.8f, 0.12f * s, 0.04f * s));
      }
    mat = leaves < wood ? 11 : 10;
    return sycl::fmin(wood, leaves) * kSwayLip;
  }
  if (c.type == kObjBirch) {
    // slender leaning trunk; tall, airy baked crown (crowns.hpp)
    const float trunk = sdRoundCone(r, {0, -0.5f, 0}, {0.25f * s, 7.f * s, 0}, 0.16f * s, 0.05f * s);
    const float leaves = crownDist(gWorld.get().terrain.crown, 1, crownVariant(h), crownPoint(h, r, s)) * s;
    mat = leaves < trunk ? 11 : 10;
    return sycl::fmin(trunk, leaves) * kSwayLip;
  }
  // rock: a bumpy ellipsoid, partly buried
  V3 cr = r - V3{0, -0.15f * s, 0};
  V3 rad{1.3f * s, 0.9f * s, 1.0f * s};
  V3 a{cr.x / rad.x, cr.y / rad.y, cr.z / rad.z}, b{a.x / rad.x, a.y / rad.y, a.z / rad.z};
  float k0 = len(a), k1 = sycl::fmax(len(b), 1e-6f);
  float d = k0 * (k0 - 1.f) / k1;
  // facets: cut by 5 random planes, each at 70-90% of the extent along its normal
  // (max of distances stays a valid bound)
#pragma unroll 1
  for (int k = 0; k < 5; ++k) {
    uint32_t hk = thash(h ^ (0x632be5abu * uint32_t(k + 1)));
    float az = 6.2832f * hashUnit(hk), el = 0.15f + 1.2f * hashUnit(hk >> 8);  // mostly up and sideways
    V3 nk{sycl::cos(az) * sycl::cos(el), sycl::sin(el), sycl::sin(az) * sycl::cos(el)};
    float sup = sycl::sqrt(rad.x * rad.x * nk.x * nk.x + rad.y * rad.y * nk.y * nk.y + rad.z * rad.z * nk.z * nk.z);
    d = sycl::fmax(d, dot(cr, nk) - sup * (0.7f + 0.2f * hashUnit(hk >> 16)));
  }
  float is = 4.f / s;
  d += 0.05f * s * sycl::sin(cr.x * is + 1.f) * sycl::sin(cr.y * is * 1.3f) * sycl::sin(cr.z * is + 2.f);
  d += 0.012f * s * sycl::sin(cr.x * is * 3.1f + cr.y * 2.f * is) * sycl::sin(cr.z * is * 2.9f - cr.y * is);  // small chips
  mat = 12;
  return d * 0.8f;
}
// Distance to the objects: the one in p's cell exactly, the others bounded. Objects
// stay kObjMargin inside their cells, so the distance to the cell border (+ margin)
// bounds every other object; the clearance map (2 m texels) gives a better bound away
// from them: the gap to their footprints, or the height above their tops.
static inline float objectsDistance(const TerrainView &tv, V3 p, int &mat) {
  float fx = (p.x - tv.x0) / tv.ocell, fz = (p.z - tv.z0) / tv.ocell;
  float flx = sycl::floor(fx), flz = sycl::floor(fz);
  int ci = int(flx), cj = int(flz);
  mat = 11;
  if (ci < 0 || cj < 0 || ci >= tv.on || cj >= tv.on) {
    float e = float(tv.on);
    float dx = sycl::fmax(sycl::fmax(-fx, fx - e), 0.f), dz = sycl::fmax(sycl::fmax(-fz, fz - e), 0.f);
    STAT_MAT(0); return sycl::fmax(sycl::sqrt(dx * dx + dz * dz) * tv.ocell, kObjMargin);
  }
  float ux = fx - flx, uz = fz - flz;
  float border = sycl::fmin(sycl::fmin(ux, 1.f - ux), sycl::fmin(uz, 1.f - uz)) * tv.ocell + kObjMargin;
  const int cr = tv.on * kClearSub;
  const sycl::float4 cl = tv.clear[(cj * kClearSub + sycl::min(int(uz * kClearSub), kClearSub - 1)) * cr +
                                   ci * kClearSub + sycl::min(int(ux * kClearSub), kClearSub - 1)];
  // other cells' objects: within x + 8 m none reaches above y, beyond that z. The max with
  // the border bound keeps it >= kObjMargin: the marcher takes a bound near 0 as a hit,
  // and the map's bound reaches 0 on invisible footprint edges and tops.
  float others = sycl::fmax(sycl::fmin(sycl::fmax(cl.x(), p.y - cl.y()), cl.z()), border);
  // No object in this cell or the next emptyR - 1 rings: they are all further than
  // the rings in between plus the distance to this cell's border.
  if (cl.w() >= 1.f) { STAT_MAT(0); return sycl::fmax(others, border + (cl.w() - 1.f) * tv.ocell); }
  const TerrainCell c = tv.cells[cj * tv.on + ci];
  // Above the object: its top is a lower bound. Only used while clearly positive: the
  // marcher takes any distance below its tolerance as a hit, so a bound that
  // reaches 0 on an invisible plane (here: the object's top) would draw that plane.
  if (p.y > c.top + 0.5f) { STAT_MAT(1); return sycl::fmin(others, p.y - c.top); }
  float od = objectSDF(c, p, mat);
  if (others < od) STAT_MAT(3);
  return sycl::fmin(od, others);
}
// Terrain + objects. The heightfield distance is the height above the ground scaled
// by the steepest slope nearby; the coarse tiles give long steps whenever the point
// is above everything nearby.
// along: for march only, the distance left along its ray to where the ray can first
// meet the heightfield (terrainAlong), a longer terrain step than the sphere bound.
static inline float openSolid(const TerrainView &tv, V3 p, int &mat, float along = -1e30f) {
  mat = 9;
  if (p.y > tv.top + 1.f) return p.y - tv.top;  // (bounds must stay well above the hit tolerance)
  float b = terrainCoarse(tv, p);
  if (b > 1.5f) return b;
  // Height above the ground, scaled by the steepest slope nearby: 1/sqrt(1 + G^2)
  // is exact for slopes up to G. A tile's slope (dilated by r tiles) holds within r tiles
  // of p: steps up to 4 m use the 4 m tiles' slope, up to 16 m the 16 m tiles', up to
  // 64 m their 9x9 dilation, up to 128 m the 128 m tiles' (packed per 4 m tile: slopeK).
  // (A fixed x0.5 for the long steps assumed slopes below 1.7; the mountains reach 15,
  // and rays stepped through ridges.)
  float dh = p.y - terrainH(tv, p.x, p.z);
  int i0 = sycl::clamp(int((p.x - tv.x0) * (1.f / tv.t0)), 0, tv.n0 - 1), j0 = sycl::clamp(int((p.z - tv.z0) * (1.f / tv.t0)), 0, tv.n0 - 1);
  const sycl::vec<sycl::half, 4> kv = tv.slopeK[j0 * tv.n0 + i0];
  const float k0 = kv.x(), k1 = kv.y(), k4 = kv.z(), k2 = kv.w();
  float d = sycl::fmax(sycl::fmax(sycl::fmin(dh * k0, tv.t0), sycl::fmin(dh * k1, tv.t1)),
                       sycl::fmax(sycl::fmin(dh * k4, 4.f * tv.t1), sycl::fmin(dh * k2, tv.t2)));
  d = sycl::fmax(d, along);
  int om; float od = objectsDistance(tv, p, om);
  if (od < d) { d = od; mat = om; }
  // b bounds the distance from outside only: inside an object (d < 0) it would clamp
  // the field to a flat 0, whose gradient (the normal) is NaN. Distant hits land a few
  // cm inside objects (the hit tolerance grows with distance), so this mattered.
  return d < 0.f ? d : sycl::fmax(d, b);
}
static inline V3 waterNormal(V3 p, float t) {
  float gx = 0.f, gz = 0.f;
  const float W[3][4] = {{0.8f, 0.6f, 0.9f, 0.03f}, {-0.3f, 0.95f, 1.7f, 0.015f}, {0.6f, -0.8f, 3.1f, 0.008f}};
  for (int i = 0; i < 3; ++i) {
    float k = W[i][2], ph = k * (W[i][0] * p.x + W[i][1] * p.z) + t * sycl::sqrt(9.8f * k);
    float c = W[i][3] * k * sycl::cos(ph);
    gx += c * W[i][0]; gz += c * W[i][1];
  }
  return norm(V3{-gx, 1.f, -gz});
}
static inline V3 vlerp(V3 a, V3 b, float t) { return a + (b - a) * t; }
// grass cover 0..1 at p (see grassAmount below; n1, n2: terrainAlbedo's noises)
// ---- Seasons (SkyState fresh, dry, snow; errand.hpp seasonLook) ------------------
// Grass color through the year: brighter young green in spring, straw from late summer
// (v: 0..1, varies it blade to blade), duller under snow.
static inline V3 seasonGrass(V3 c, float v) {
  const SkyState &sk = gWorld.get().sky;
  c = c * (1.f + 0.25f * sk.fresh) + V3{0.02f, 0.035f, 0.f} * sk.fresh;
  c = vlerp(c, V3{0.3f, 0.26f, 0.11f} * (0.8f + 0.4f * v), sk.dry * (0.6f + 0.35f * v));
  return c * (1.f - 0.25f * sk.snow);
}
// A footprint pressed into the snow at p: how deep (0..1), and its walls' slope g (the depth's
// gradient: the wall's normal tilts by it). A shoe: the sole and the heel, two ellipses; the
// newest prints win the shared cells.
PVC_INLINE static inline float snowPrintAt(V3 p, sycl::float2 &g) {
  const SnowPrints &sp = gWorld.get().prints;
  if (sp.n <= 0) return 0.f;
  const int cx = int(sycl::floor((p.x - sp.x0) * (1.f / kPrintCell))), cz = int(sycl::floor((p.z - sp.z0) * (1.f / kPrintCell)));
  if (uint32_t(cx) >= uint32_t(kPrintN) || uint32_t(cz) >= uint32_t(kPrintN)) return 0.f;
  const uint16_t *c = sp.cell[cz * kPrintN + cx];
  float best = 0.f, gx = 0.f, gz = 0.f;
  for (int j = 0; j < kPrintSlots; ++j) {
    const uint32_t i = c[j];
    if (i >= uint32_t(kMaxPrints)) break;
    const float *q = sp.p[i];
    const float w = sycl::sqrt(q[2] * q[2] + q[3] * q[3]), iw = 1.f / w;
    const float sy = q[2] * iw, cy = q[3] * iw, dx = p.x - q[0], dz = p.z - q[1];
    const float u = dx * sy + dz * cy, v = dx * cy - dz * sy;  // along the facing, across it
    // the sole (ahead) and the heel: e < 0 inside, its gradient along (u, v)
    const float su = (u - 0.035f) * (1.f / 0.085f), sv = v * (1.f / 0.048f), hu = (u + 0.085f) * (1.f / 0.045f), hv = v * (1.f / 0.04f);
    const float ls = sycl::sqrt(su * su + sv * sv) + 1e-4f, lh = sycl::sqrt(hu * hu + hv * hv) + 1e-4f;
    const bool sole = ls < lh;
    const float e = (sole ? ls : lh) - 1.f;
    if (e > 0.05f) continue;
    const float t = sycl::clamp((e + 0.45f) * 2.f, 0.f, 1.f), d = w * (1.f - t * t * (3.f - 2.f * t));
    if (d <= best) continue;
    // depth 4 cm: its slope, d(depth)/d(u, v), turned to the world
    const float dt = -0.04f * w * 12.f * t * (1.f - t);
    const float du = dt * (sole ? su * (1.f / 0.085f) / ls : hu * (1.f / 0.045f) / lh), dv = dt * (sole ? sv * (1.f / 0.048f) / ls : hv * (1.f / 0.04f) / lh);
    best = d; gx = du * sy + dv * cy; gz = du * cy - dv * sy;
  }
  g = {gx, gz};
  return best;
}
// Snow lying on whatever faces up: ground, rocks, roofs and fences, the tops of crowns.
// Patchy as it comes and goes (noise against the cover), none under water or on lamps.
// On the ground, the footprints (snowPrintAt).
static inline void seasonSurface(SurfaceProps &s, int mat, V3 p, V3 n) {
  const SkyState &sk = gWorld.get().sky;
  if (sk.snow <= 0.f || mat == 6 || mat == 7 || mat == 8 || (mat >= 14 && mat != 15)) return;
  const WorldState &w = gWorld.get();
  if (!w.open || p.y < w.terrain.water - 0.02f) return;
  const float nz = gnoise(p.x * 1.3f + 0.5f * p.y, p.z * 1.3f, 91u) + 0.4f * gnoise(p.x * 6.f, p.z * 6.f - p.y, 92u);
  const float up = mat == 9 ? tsmooth(0.55f, 0.8f, n.y + 0.12f * nz) : tsmooth(0.25f, 0.75f, n.y + 0.25f * nz);
  float k = up * tsmooth(0.f, 0.3f, sk.snow * 1.4f - 0.4f + 0.3f * nz);
  if (mat == 13) k = sycl::fmax(k, 0.7f * sk.snow);  // blades poking through: frosted
  if (k <= 0.f) return;
  const float kp = k;  // (footprints: pressed into the cover beside the path too)
  if (mat == 9) k *= 1.f - 0.5f * (1.f - tsmooth(kPathHalfWidth - 0.4f, kPathHalfWidth + 0.3f, pathDist(w.terrain, p.x, p.z) + 0.3f * nz));  // trodden paths
  s.albedo = vlerp(s.albedo, V3{0.8f, 0.82f, 0.86f}, k);
  s.metallic *= 1.f - k; s.roughness += (0.8f - s.roughness) * k;
  if (mat == 9) {  // footprints: pressed snow, grayer and cooler (in its own shade), with a shoe's tread
    sycl::float2 g;
    const float d = snowPrintAt(p, g);
    if (d > 0.f) {
      // its walls lit as if the normal tilted: the sun's light on the slope over that on flat ground
      // (n itself stays: writing it costs every shade 0.04 ms at 1080p, snow or not, FINDINGS.md)
      const V3 L = sk.lightDir; const float ly = sycl::fmax(L.y, 0.15f);
      const float lit = sycl::clamp((g.x() * L.x + g.y() * L.z + ly) / (ly * sycl::sqrt(1.f + g.x() * g.x() + g.y() * g.y())), 0.3f, 1.4f);
      const float f = 1.f + (0.75f * lit - 0.75f) * kp;
      s.albedo = mul(s.albedo, V3{1.f, 1.f, 1.f} - V3{0.34f, 0.3f, 0.2f} * (d * kp * (0.85f + 0.15f * sycl::sin(91.f * (p.x + p.z))))) * f;
      s.albedo = vmin(s.albedo, V3{0.95f, 0.95f, 0.95f});
    }
  }
}
// Inside the player's home footprint (and a hand beyond its walls): no grass grows
// through the floor, even where a redesigned home covers meadow past its old pad.
static inline bool inHomeFoot(const WorldState &w, V3 p) {
  if (w.homeHW <= 0.f) return false;
  const V3 hp = p - w.homeC;
  const float x = dot(hp, w.homeSide), z = dot(hp, w.homeOut);
  return (sycl::fabs(x) < w.homeHW + 0.3f && sycl::fabs(z) < w.homeHD + 0.3f) ||
         (sycl::fabs(x - w.homeWX) < w.homeWHW + 0.3f && sycl::fabs(z - w.homeWZ) < w.homeWHD + 0.3f) ||
         (sycl::fabs(x - w.homePX) < w.homePHW + 0.15f && sycl::fabs(z - w.homePZ) < w.homePHD + 0.15f);
}
static inline float grassCover(const TerrainView &tv, V3 p, V3 n, float n1, float n2) {
  float a = tsmooth(0.8f, 0.9f, n.y);
  sycl::float2 wr = terrainWear(tv, p.x, p.z);
  a *= 1.f - 0.7f * tsmooth(2.5f, 8.f, wr.y() + 1.5f * n1) - 0.6f * tsmooth(2.f, 8.f, wr.x());  // fans and gullies: thin grass
  a *= tsmooth(tv.water + 1.2f, tv.water + 2.6f, p.y + 0.6f * n1);
  a *= 1.f - tsmooth(80.f, 95.f, p.y + 12.f * n1);
  a *= 1.f - 0.85f * tsmooth(0.25f, 0.6f, n2 + 0.3f * n1);
  a *= tsmooth(kPathHalfWidth - 0.1f, kPathHalfWidth + 0.5f, pathDist(tv, p.x, p.z) + 0.25f * n2);  // trodden paths
  a *= 1.f - 0.9f * gWorld.get().sky.snow;  // winter: flattened under the snow
  return a * (0.55f + 0.45f * tsmooth(-0.4f, 0.5f, n1));
}
PVC_INLINE static inline V3 terrainAlbedo(V3 p) {
  const TerrainView &tv = gWorld.get().terrain;
  V3 n = terrainNormalAt(tv, p.x, p.z);
  float n1 = gnoise(p.x * 0.12f, p.z * 0.12f, 77u), n2 = gnoise(p.x * 0.9f, p.z * 0.9f, 78u), n3 = gnoise(p.x * 0.015f, p.z * 0.015f, 79u);
  V3 c = vlerp(V3{0.09f, 0.19f, 0.04f}, V3{0.23f, 0.29f, 0.07f}, sycl::clamp(0.5f + 0.6f * n1 + 0.5f * n3, 0.f, 1.f));
  c = vlerp(c, V3{0.26f, 0.2f, 0.13f}, tsmooth(0.25f, 0.6f, n2 + 0.3f * n1) * 0.6f);  // dirt patches
  float slope = 1.f - n.y;
  // erosion: gullies expose darker, wetter rock; sediment fans are gravel and silt
  sycl::float2 wr = terrainWear(tv, p.x, p.z);
  float gully = tsmooth(1.f, 8.f, wr.x()), fan = tsmooth(2.5f, 8.f, wr.y() + 1.5f * n1 + 0.5f * n2);
  c = vlerp(c, V3{0.32f, 0.28f, 0.21f} * (0.9f + 0.2f * n2), 0.6f * fan);
  c = vlerp(c, V3{0.33f, 0.31f, 0.29f} * (0.85f + 0.3f * n2), tsmooth(0.15f, 0.3f, slope + 0.05f * n1 + 0.12f * gully));  // rock on steep slopes
  c = c * (1.f - 0.35f * gully * tsmooth(0.1f, 0.3f, slope));  // channel streaks down the rock
  // seen from afar, grass looks like a darker green: blend toward it so the ground
  // matches the blades near the camera (and soil between blades is shaded)
  c = vlerp(c, seasonGrass(V3{0.1f, 0.17f, 0.04f}, 0.5f), 0.6f * grassCover(tv, p, n, n1, n2));
  // paths: packed brown earth, small pale stones in the middle
  float pd = pathDist(tv, p.x, p.z);
  if (inHomeFoot(gWorld.get(), p)) pd = -1.f;  // bare earth under your home, whatever its size
  if (pd < kPathHalfWidth + 0.8f) {
    float pe = 1.f - tsmooth(kPathHalfWidth - 0.2f, kPathHalfWidth + 0.4f, pd + 0.2f * n2);
    float pebble = tsmooth(0.6f, 0.8f, gnoise(p.x * 9.f, p.z * 9.f, 85u) + 0.3f * (1.f - tsmooth(0.f, 0.5f, pd)));
    V3 dirt = vlerp(V3{0.17f, 0.12f, 0.075f}, V3{0.24f, 0.18f, 0.11f}, sycl::clamp(0.5f + 0.7f * n2 + 0.3f * n1, 0.f, 1.f));
    c = vlerp(c, vlerp(dirt, V3{0.38f, 0.35f, 0.31f}, 0.7f * pebble), pe);
  }
  float wl = tv.water;
  c = vlerp(c, V3{0.6f, 0.54f, 0.4f}, 1.f - tsmooth(wl + 0.8f, wl + 2.2f, p.y + 0.6f * n1));  // beaches
  c = vlerp(c, V3{0.85f, 0.87f, 0.9f}, tsmooth(100.f, 120.f, p.y + 12.f * n1) * (1.f - tsmooth(0.35f, 0.5f, slope)));  // snow
  if (p.y < wl) c = c * 0.6f;  // wet, under water
  return c;
}
static inline V3 objectAlbedo(int mat, V3 p) {
  const TerrainView &tv = gWorld.get().terrain;
  int k = objectCellIndex(tv, p);
  TerrainCell c = k >= 0 ? tv.cells[k] : TerrainCell{p.x, p.y, p.z, 0.f, kObjOak, 1.f, 0u, 0.f};
  float v = hashUnit(thash(c.hash)), hy = (p.y - c.y) / c.size;
  float nz = gnoise(p.x * 2.f, p.y * 2.f + p.z, 9u);
  if (mat == 12) {  // grey stone, lichen speckles, moss on the upper side (none near the sea)
    float g = gnoise(p.x * 3.f + p.y * 2.f, p.z * 3.f - p.y, 5u);
    float g2 = gnoise(p.x * 11.f + p.z * 3.f, p.y * 11.f - p.z * 6.f, 7u);
    V3 st = vlerp(V3{0.24f, 0.235f, 0.22f}, V3{0.33f, 0.31f, 0.27f}, v) * (0.65f + 0.3f * g + 0.25f * g2);
    st = st * (1.f - 0.35f * tsmooth(0.f, 0.2f, 0.2f - hy));  // darker, damp foot
    st = vlerp(st, V3{0.45f, 0.44f, 0.36f}, 0.45f * tsmooth(0.6f, 0.8f, gnoise(p.x * 7.f, p.z * 7.f + p.y * 7.f, 6u)));  // lichen
    float moss = tsmooth(0.45f, 0.62f, hy + 0.12f * nz + 0.1f * g) * tsmooth(tv.water + 1.f, tv.water + 3.f, c.y);
    return vlerp(st, V3{0.11f, 0.17f, 0.05f} * (0.8f + 0.4f * v), 0.85f * moss);
  }
  if (mat == 10) {
    if (c.type == kObjBirch) {  // white bark with dark horizontal marks, darker at the foot
      float mark = tsmooth(0.55f, 0.8f, gnoise(p.x * 3.f + p.z * 3.f, p.y * 9.f, 13u) + 0.3f * nz);
      V3 b = vlerp(V3{0.72f, 0.7f, 0.66f}, V3{0.08f, 0.07f, 0.06f}, mark);
      return vlerp(V3{0.18f, 0.15f, 0.12f}, b, tsmooth(0.f, 0.8f, hy));
    }
    // bark: furrows running up the trunk (noise stretched along it), darker in the cracks
    const float fur = crownNoise(V3{(p.x - c.x) * 14.f, p.y * 1.6f, (p.z - c.z) * 14.f}) + 0.5f * crownNoise(V3{(p.x - c.x) * 30.f, p.y * 4.f, (p.z - c.z) * 30.f});
    return V3{0.22f, 0.15f, 0.09f} * (0.8f + 0.3f * nz) * (0.62f + 0.45f * tsmooth(-0.5f, 0.6f, fur));
  }
  V3 col;
  if (c.type == kObjPine) col = vlerp(V3{0.04f, 0.11f, 0.05f}, V3{0.08f, 0.17f, 0.07f}, v);
  else if (c.type == kObjBush) col = vlerp(V3{0.07f, 0.15f, 0.04f}, V3{0.15f, 0.22f, 0.05f}, v);
  else if (c.type == kObjBirch) col = vlerp(V3{0.2f, 0.32f, 0.07f}, V3{0.32f, 0.38f, 0.08f}, v);
  else col = vlerp(V3{0.12f, 0.23f, 0.05f}, V3{0.24f, 0.29f, 0.06f}, v);
  // the season (SkyState): young leaves lighter in spring; a share of broadleaf trees turned,
  // golden to rust (birches yellow), going brown in winter (about 1 in 9 in summer)
  if (c.type != kObjPine) {
    const SkyState &sk = gWorld.get().sky;
    const float aut = hashUnit(thash(c.hash ^ 0xa511e9b3u));
    col = col * (1.f + 0.3f * sk.fresh) + V3{0.025f, 0.03f, 0.f} * sk.fresh;
    if (aut < sk.turn) {
      const float k = aut / sycl::fmax(sk.turn, 0.01f);
      V3 t = c.type == kObjBirch ? vlerp(V3{0.62f, 0.48f, 0.08f}, V3{0.58f, 0.36f, 0.05f}, k) : vlerp(V3{0.55f, 0.36f, 0.06f}, V3{0.5f, 0.16f, 0.04f}, k);
      col = vlerp(t, V3{0.24f, 0.15f, 0.08f}, sk.wither);
    }
  }
  if (c.type == kObjOak || c.type == kObjBirch) {
    // baked crowns (crowns.hpp): darker down in the crevices between clumps, lighter and
    // yellower on the outer tips, each clump a little different
    const V3 q = treeSway(c, p - V3{c.x, c.y, c.z});
    const float ang = hashUnit(c.hash) * 6.2831853f, ca = sycl::cos(ang), sa = sycl::sin(ang);
    const V3 r{ca * q.x - sa * q.z, q.y, sa * q.x + ca * q.z};
    const sycl::float2 sh = crownShade(tv.crownShade, c.type == kObjOak ? 0 : 1, crownVariant(c.hash), crownPoint(c.hash, r, c.size));
    const float tip = sh.x() * (0.75f + 0.25f * tsmooth(-0.5f, 0.5f, nz));
    col = col * (0.5f + 0.62f * tip) * (0.86f + 0.28f * sh.y()) + V3{0.03f, 0.035f, 0.f} * tip * sh.y();
    // leaves: light faces and dark gaps a few cm across (in the albedo: the denoiser keeps
    // it, where a bumpy normal's lighting was smoothed away), fading out with distance
    const float near = 1.f - tsmooth(15.f, 45.f, len(p - gWorld.get().sky.cam));
    if (near > 0.f) {
      const V3 lp = q + V3{37.f * hashUnit(c.hash >> 3), 0.f, 0.f};  // (on the swaying crown, so the leaves don't slide over it)
      const float lf = crownNoise(lp * 12.f) + 0.6f * crownNoise(lp * 27.f + V3{7.3f, 2.1f, 4.4f});
      col = col * (1.f + near * (0.38f * tsmooth(-0.7f, 0.7f, lf) - 0.22f));
    }
  } else {
    // sunlit outer tips are lighter and yellower than the inside of the crown
    float tip = tsmooth(-0.2f, 0.6f, nz + 0.35f * gnoise(p.x * 6.f, p.z * 6.f + p.y * 6.f, 10u));
    col = col * (0.8f + 0.35f * tip) + V3{0.025f, 0.03f, 0.f} * tip;
  }
  return col * (0.9f + 0.12f * tsmooth(2.f, 7.f, hy));
}

// ---- Grass (open world) -----------------------------------------------------
// Blades are not part of scene(): marching through millions of thin blades would
// cost many small steps per ray. Instead, near the camera, the short stretch of a
// ray inside the grass layer (kGrassH above the ground) is walked column by column
// on a kGrassCell grid (2D DDA), testing the few blades rooted in each column
// against the ray analytically (closest points of two lines; blades are thin
// tapering tubes from root to tip). Material 13.
constexpr float kGrassCell = 0.11f, kGrassH = 0.5f;
constexpr int kGrassBlades = 3, kGrassMaxCells = 48;

// How much grass grows at p (terrain normal n): 0 none .. 1 tall and dense.
// Follows terrainAlbedo: none on beaches, steep rock, snow; thin on dirt patches.
static inline float grassAmount(const TerrainView &tv, V3 p, V3 n) {
  return grassCover(tv, p, n, gnoise(p.x * 0.12f, p.z * 0.12f, 77u), gnoise(p.x * 0.9f, p.z * 0.9f, 78u));
}
// ... and faded out towards the edge of the grass radius around the camera.
static inline float grassAt(const TerrainView &tv, const SkyState &sk, V3 p, V3 n) {
  if (sk.grassR <= 0.f) return 0.f;
  float fade = 1.f - tsmooth(0.6f * sk.grassR, sk.grassR, len(p - sk.cam));
  return fade > 0.f ? fade * grassAmount(tv, p, n) : 0.f;
}

// Share of flowering columns at (x, z): patches a few meters wide, most meadow has none.
static inline float flowerPatch(float x, float z) {  // (times the season's bloom)
  return 0.6f * tsmooth(0.25f, 0.65f, gnoise(x * 0.35f, z * 0.35f, 83u) + 0.25f * gnoise(x * 1.7f, z * 1.7f, 84u));
}
// First blade hit on the ray o + d*t for t in [ta, tb], or false. amount from grassAt.
static inline bool grassTrace(const TerrainView &tv, V3 o, V3 d, float ta, float tb, float amount, float time,
                              float &tHit, V3 &nHit, bool &flower) {
  const float C = kGrassCell, inv = 1.f / C;
  V3 p = o + d * ta;
  int cx = int(sycl::floor(p.x * inv)), cz = int(sycl::floor(p.z * inv));
  const int sx = d.x > 0.f ? 1 : -1, sz = d.z > 0.f ? 1 : -1;
  const float ix = sycl::fabs(d.x) > 1e-6f ? 1.f / d.x : 1e30f, iz = sycl::fabs(d.z) > 1e-6f ? 1.f / d.z : 1e30f;
  float tx = sycl::fabs(ix) < 1e29f ? ((cx + (sx > 0)) * C - o.x) * ix : 1e30f;
  float tz = sycl::fabs(iz) < 1e29f ? ((cz + (sz > 0)) * C - o.z) * iz : 1e30f;
  const float dtx = C * sycl::fabs(ix), dtz = C * sycl::fabs(iz);
  float best = tb, enter = ta;
  const float tMin = ta > 0.f ? ta - 0.02f : 0.012f;  // rays leaving a blade must not hit it again
  bool found = false;
  flower = false;
  const float hScale = kGrassH * (0.45f + 0.55f * amount);
  const ItemsState &is = gWorld.get().items;
  const float bloom = gWorld.get().sky.bloom;
  for (int k = 0; k < kGrassMaxCells; ++k) {
    // a blade may lean out of its column: keep going a little past the first hit
    if (enter > best + 0.04f) break;
    uint32_t hc = thash(uint32_t(cx) * 73856093u ^ uint32_t(cz) * 19349663u);
    float gy = terrainH(tv, (cx + 0.5f) * C, (cz + 0.5f) * C) - 0.03f;
    // trampled around the items on the ground, so they can be seen (a bit mask near the player)
    const int mx = int(sycl::floor(((cx + 0.5f) * C - is.trampleX0) * (1.f / kTrampleTexel)));
    const int mz = int(sycl::floor(((cz + 0.5f) * C - is.trampleZ0) * (1.f / kTrampleTexel)));
    const bool trampled = uint32_t(mx) < uint32_t(kTrampleN) && uint32_t(mz) < uint32_t(kTrampleN) &&
                          (is.trample[(mz * kTrampleN + mx) >> 5] >> (mx & 31) & 1u);
    const float colAmount = trampled ? -1.f : amount;
    // wind: gusts rolling across the field along +x+z (per column: blades are 11 cm apart at most)
    const float gust = 0.5f + 0.5f * sycl::sin(time * 1.3f - 0.35f * (cx + 0.5f) * C - 0.2f * (cz + 0.5f) * C);
    for (int b = 0; b < kGrassBlades; ++b) {
      uint32_t h = thash(hc + uint32_t(b) * 0x9e3779b9u), h2 = thash(h), h3 = thash(h2);
      if (hashUnit(h3) > colAmount) continue;  // sparser grass
      // flowers: in patches, the first blade of some columns is a straight stem with a head;
      // it stays near its column's center so the head never leaves the column (the walk
      // only tests blades rooted in the columns the ray crosses)
      // (flowerPatch is at most 0.6: most columns skip its two noise lookups)
      const float fu = hashUnit(h >> 3);
      const bool isFlower = b == 0 && fu < 0.6f * bloom && fu < bloom * flowerPatch((cx + 0.5f) * C, (cz + 0.5f) * C);
      const float spread = isFlower ? 0.1f : 0.6f;
      V3 B{(cx + 0.5f - 0.5f * spread + spread * hashUnit(h)) * C, gy, (cz + 0.5f - 0.5f * spread + spread * hashUnit(h2)) * C};
      float hb = hScale * (0.45f + 0.55f * hashUnit(h3 >> 7));
      float ang = 6.2832f * hashUnit(h2 >> 5), lean = (isFlower ? 0.04f : 0.22f) * hb, ac;
      const float as = sycl::sincos(ang, &ac);
      float sway = ((0.06f + 0.1f * gust) * hb + 0.02f * hb * sycl::sin(time * 4.1f + 9.f * hashUnit(h))) * (isFlower ? 0.25f : 1.f);
      V3 u{ac * lean + 0.8f * sway, hb, as * lean + 0.6f * sway};
      V3 w0 = o - B;
      float bu = dot(d, u), cu = dot(u, u), dw = dot(d, w0), eu = dot(u, w0);
      float den = cu - bu * bu;
      float s = den > 1e-9f ? sycl::clamp((eu - bu * dw) / den, 0.f, 1.f) : 0.f;
      V3 a = B + u * s;
      float tr = dot(a - o, d);
      V3 diff = o + d * tr - a;
      float r0 = sycl::fmax(0.006f, 0.0009f * tr);  // never thinner than about a pixel
      float r = r0 * (1.f - 0.9f * s);
      if (tr > tMin && tr < best && dot(diff, diff) < r * r) {
        best = tr; found = true;
        V3 side = diff - u * (dot(diff, u) / cu);
        V3 nn = norm(side * (1.f / sycl::fmax(r, 1e-5f)) + V3{0.f, 0.6f, 0.f});
        if (dot(nn, d) > 0.f) nn = nn - d * (2.f * dot(nn, d));
        nHit = nn; flower = false;
      }
      if (isFlower) {
        {
          V3 T = B + u * 1.04f;
          float fr = sycl::fmax(0.016f + 0.01f * hashUnit(h2 >> 9), 0.0012f * tr);
          V3 oc = o - T;
          float qb = dot(oc, d), qc = dot(oc, oc) - fr * fr, disc = qb * qb - qc;
          if (disc > 0.f) {
            float th = -qb - sycl::sqrt(disc);
            if (th > tMin && th < best) {
              best = th; found = true; flower = true;
              nHit = (o + d * th - T) * (1.f / fr);
            }
          }
        }
      }
    }
    // next column
    if (tx < tz) { enter = tx; tx += dtx; cx += sx; } else { enter = tz; tz += dtz; cz += sz; }
    if (enter > tb) break;
  }
  if (found) tHit = sycl::fmax(best, 0.f);
  return found;
}
// Grass hit for a ray that hit something at tHit (mat, normal nHit): checks the
// stretch where the ray crosses the grass layer before a terrain hit, and the
// stretch where it leaves the layer if it starts inside (bounce and shadow rays).
static inline bool grassOnRay(V3 o, V3 d, float tEnd, int mat, V3 nEnd, float time, float &tHit, V3 &nHit, bool &flower) {
  flower = false;
  const WorldState &w = gWorld.get();
  if (!w.open || w.sky.grassR <= 0.f) return false;
  const TerrainView &tv = w.terrain;
  if (inHomeFoot(w, o) || inHomeFoot(w, o + d * tEnd)) return false;
  // starts inside the layer: walk out of it
  float g0 = terrainH(tv, o.x, o.z);
  if (o.y - g0 < kGrassH && len(o - w.sky.cam) < w.sky.grassR) {
    V3 n0 = terrainNormalAt(tv, o.x, o.z);
    float a = grassAt(tv, w.sky, o, n0);
    if (a > 0.f) {
      float tb = sycl::fmin(sycl::fmin(tEnd, 2.f), (kGrassH - (o.y - g0)) / sycl::fmax(d.y, 0.05f));
      if (grassTrace(tv, o, d, 0.f, tb, a, time, tHit, nHit, flower)) return true;
    }
  }
  // ends on the ground: walk the layer just before the hit
  if (mat == 9) {
    V3 p = o + d * tEnd;
    float a = grassAt(tv, w.sky, p, nEnd);
    if (a > 0.f) {
      float ta = sycl::fmax(sycl::fmax(tEnd - kGrassH / sycl::fmax(-dot(d, nEnd), 0.03f), tEnd - 4.f), 0.f);
      return grassTrace(tv, o, d, ta, tEnd, a, time, tHit, nHit, flower);
    }
  }
  return false;
}
static inline V3 grassAlbedo(V3 p) {
  const TerrainView &tv = gWorld.get().terrain;
  float s = sycl::clamp((p.y - terrainH(tv, p.x, p.z)) / kGrassH, 0.f, 1.f);  // height up the blade
  uint32_t h = thash(uint32_t(int(sycl::floor(p.x / kGrassCell))) * 73856093u ^ uint32_t(int(sycl::floor(p.z / kGrassCell))) * 19349663u);
  float v = hashUnit(h), dry = tsmooth(0.2f, 0.7f, gnoise(p.x * 0.05f, p.z * 0.05f, 81u) + 0.3f * v);
  V3 c = vlerp(V3{0.1f, 0.22f, 0.04f}, V3{0.2f, 0.32f, 0.06f}, v);
  c = seasonGrass(vlerp(c, V3{0.36f, 0.33f, 0.12f}, dry * 0.7f), v);
  return c * (0.35f + 0.65f * s);  // darker near the roots (cheap ambient occlusion)
}

// Flower heads (material 16): one color per small clump, from a meadow-flower palette.
static inline V3 flowerAlbedo(V3 p) {
  uint32_t h = thash(uint32_t(int(sycl::floor(p.x * 0.8f))) * 73856093u ^ uint32_t(int(sycl::floor(p.z * 0.8f))) * 19349663u ^ 0x2545u);
  const V3 pal[5] = {{0.85f, 0.83f, 0.75f}, {0.85f, 0.65f, 0.08f}, {0.45f, 0.22f, 0.6f}, {0.75f, 0.2f, 0.25f}, {0.25f, 0.35f, 0.75f}};
  V3 c = pal[h % 5u];
  return c * (0.85f + 0.15f * hashUnit(h >> 4));
}
// Everything solid (what the player collides with). mat = material id.
static inline float sceneSolid(V3 p, float t, int &mat, float along = -1e30f) {
  const WorldState &w = gWorld.get();
  float d;
  if (w.open) {
    d = openSolid(w.terrain, p, mat, along);
  } else {
  d = p.y + 1.0f;  // ground plane
  mat = 0;
  // repeated pillars
  V3 q{sycl::fmod(sycl::fabs(p.x), 6.f) - 3.f, p.y, sycl::fmod(sycl::fabs(p.z), 6.f) - 3.f};
  float pil = sdBox(q, {0.4f, 2.5f, 0.4f});
  if (pil < d) { d = pil; mat = 1; }
  // bobbing sphere (glossy blue)
  V3 c{0.f, 0.5f + 0.5f * sycl::sin(t * 1.5f), 0.f};
  float s = len(p - c) - 1.0f;
  if (s < d) { d = s; mat = 2; }
  // orbiting sphere (red; emissive in path-traced mode)
  V3 c2{3.f * sycl::cos(t), 0.2f, 3.f * sycl::sin(t)};
  float s2 = len(p - c2) - 0.6f;
  if (s2 < d) { d = s2; mat = 3; }
  }
  // baked mesh props (SDF grids made from triangle meshes on the GPU)
  int pi; d = propsDistance(p, d, pi);
  if (pi >= 0) mat = 5;  return d;
}

// The full rendered world: solids + collectible orbs. Returns distance; mat = material id.
static inline float scene(V3 p, float t, int &mat, float along = -1e30f) {
  float d = sceneSolid(p, t, mat, along);
  const WorldState &w = gWorld.get();
  if (w.open) {  // water: a plane at sea level (abs: also seen from below)
    float wd = sycl::fmax(sycl::fabs(p.y - w.terrain.water), along);
    if (wd < d) { d = wd; mat = 8; }
  }
  float od = orbsDistance(p, t);
  if (od < d) { d = od; mat = 6; }
  // the player character (not in sceneSolid: it doesn't collide with itself; NPCs: see npcMarch)
  if (!w.playerPass) {
    int ch; float cd = charDistance(w.character, p, d, ch);
    if (ch && cd < d) { d = cd; mat = 7; }
  }
  return d;
}

static inline V3 normalAt(V3 p, float t);
// Normal at a tree, bush or rock hit: the gradient of that one object's distance (a hit lies
// in its object's cell: objects stay kObjMargin inside), 4 samples on a tetrahedron instead
// of 6 of the whole scene. Distant woods are hit by many camera rays.
static inline V3 objectNormal(const TerrainView &tv, V3 p) {
  const int ci = sycl::clamp(int(sycl::floor((p.x - tv.x0) / tv.ocell)), 0, tv.on - 1), cj = sycl::clamp(int(sycl::floor((p.z - tv.z0) / tv.ocell)), 0, tv.on - 1);
  const TerrainCell c = tv.cells[cj * tv.on + ci];
  const float e = 0.001f;
  int m;
  const float a = objectSDF(c, p + V3{e, -e, -e}, m), b = objectSDF(c, p + V3{-e, -e, e}, m);
  const float cc = objectSDF(c, p + V3{-e, e, -e}, m), d = objectSDF(c, p + V3{e, e, e}, m);
  return norm(V3{a - b - cc + d, -a - b + cc + d, -a + b - cc + d});
}
// Normal for an SDF hit with material mat (the character has exact normals).
static inline V3 sdfNormal(V3 p, float t, int mat) {
  if (mat == 7) return characterNormal(gWorld.get().character, p);
  if (mat == 9) return terrainNormalAt(gWorld.get().terrain, p.x, p.z);
  if (mat == 8) return waterNormal(p, t);
  if (mat >= 10 && mat <= 12 && gWorld.get().open) return objectNormal(gWorld.get().terrain, p);
  return normalAt(p, t);
}

static inline V3 normalAt(V3 p, float t) {
  int m; const float e = 0.001f;
  return norm(V3{scene(p + V3{e, 0, 0}, t, m) - scene(p - V3{e, 0, 0}, t, m),
                 scene(p + V3{0, e, 0}, t, m) - scene(p - V3{0, e, 0}, t, m),
                 scene(p + V3{0, 0, e}, t, m) - scene(p - V3{0, 0, e}, t, m)});
}

#ifndef PVC_OMEGA
#define PVC_OMEGA 1.0f
#endif
#ifndef PVC_ALONG
#define PVC_ALONG 1
#endif
constexpr int kAlongSteps = 64;
// Where a ray can first meet the heightfield, found by a march of its own before the
// main one (its registers are free again by then); used for shadow rays (wavefront.hpp). Along a known ray the gap
// to the ground closes at most at (descent + G x horizontal travel) per metre, G the
// steepest slope within reach (slopeG: 4, 16, 64, 128 m), so the step is gap / that
// rate: over flat ground the gap halves or better each step, where the sphere bound
// shrinks it by only the ray's descent. Returns a distance not past the first ground hit
// (1e30: none within maxd) or the water plane. Only those: march still meets objects.
// tol: hit tolerance per metre of distance; steps: at most (then the distance reached:
// still not past the ground).
static inline float terrainAlong(V3 ro, V3 rd, float maxd, float tol = 0.0008f, int steps = kAlongSteps) {
  const WorldState &w = gWorld.get();
  if (!w.open) return -1e30f;
  const TerrainView &tv = w.terrain;
  const float hl = sycl::sqrt(rd.x * rd.x + rd.z * rd.z), desc = -rd.y;
  const float ihl = 1.f / sycl::fmax(hl, 1e-6f);
  float d = 0.f;
  for (int i = 0; i < steps; ++i) {
    V3 p = ro + rd * d;
    if (p.y > tv.top + 1.f) {  // above everything: straight to the top
      if (desc <= 0.f) return 1e30f;
      d += (p.y - tv.top) / desc;
    } else {
      float dh = p.y - sycl::fmax(terrainH(tv, p.x, p.z), tv.water);  // the water plane too (flat: no faster rate)
      if (dh < sycl::clamp(tol * d, 0.0001f, 250.f * tol)) return d;
      int i0 = sycl::clamp(int((p.x - tv.x0) * (1.f / tv.t0)), 0, tv.n0 - 1), j0 = sycl::clamp(int((p.z - tv.z0) * (1.f / tv.t0)), 0, tv.n0 - 1);
      const sycl::float4 G = tv.slopeG[j0 * tv.n0 + i0];
      // per level: gap / closing rate, but no further than the level reaches sideways
      auto lvl = [&](float g, float reach) { return sycl::fmin(0.95f * dh / sycl::fmax(desc + g * hl, 1e-6f), reach * ihl); };
      d += sycl::fmax(sycl::fmax(lvl(G.x(), tv.t0), lvl(G.y(), tv.t1)), sycl::fmax(lvl(G.z(), 4.f * tv.t1), lvl(G.w(), tv.t2)));
    }
    if (d > maxd) return 1e30f;
  }
  return d;
}

static inline float march(V3 ro, V3 rd, float t, int &mat, int steps, float maxd, int *stepsTaken = nullptr, float tAlong = -1e30f) {
  float d = 0.f;
  // above everything and climbing: nothing left to hit (open world)
  const float top = rd.y >= 0.f ? gWorld.get().sky.rayTop : 1e30f;
  // Over-relaxed sphere tracing (Keinert et al. 2014): step w*h; if the spheres at
  // the two ends no longer overlap the step may have skipped a surface, so go back
  // to the safe step from the previous point and continue unrelaxed.
  float w = PVC_OMEGA, prevH = 0.f, step = 0.f;
  for (int i = 0; i < steps; ++i) {
    V3 p = ro + rd * d;
    if (p.y > top) { mat = -1; return d; }
    float h = scene(p, t, mat, tAlong - d);
    if (stepsTaken) ++*stepsTaken;
#ifdef PVC_STEPSTATS
    if (stepsTaken) stepAdd(6 + sycl::clamp(mat + 1, 0, 17), 1ull);
#endif
    if (w > 1.f && sycl::fabs(h) + prevH < step) {
      d += prevH - step; step = prevH; w = 1.f;
      continue;
    }
    // hit tolerance grows with distance (cone tracing: about one pixel at the default
    // 1080p render scale), capped below the smallest lower bound scene() can return
    // without being at a surface (kObjMargin). Rays skimming flat ground close in on it
    // geometrically, so a pixel instead of half a pixel saves 0.4-1 ms.
    if (h < sycl::clamp(0.001f * d, 0.0002f, 0.3f)) return d;
    prevH = h; step = h * w;
    d += step;
    if (d > maxd) { mat = -1; return d; }
  }
  // Out of steps while creeping along a surface (grazing rays, concave creases):
  // call it a hit rather than letting the sky show through the object.
  if (prevH < 0.004f * d + 0.01f) return d;
  mat = -1;
  return d;
}

// material ids: 0 floor, 1 pillars, 2 blue glossy sphere, 3 red emissive sphere,
// 4 mesh (its own material comes from MeshHitInfo::mat / the MaterialSet), 5 baked prop, 6 orb, 7 character,
// open world: 8 water, 9 terrain, 10 bark, 11 leaves, 12 rock, 13 grass; 14 lamp bulb, 15 lamp post,
// 16 flowers, 17 errand item
PVC_INLINE static inline V3 albedoOf(int mat, V3 p) {
  switch (mat) {
    case 0: { int cx = (int)sycl::floor(p.x), cz = (int)sycl::floor(p.z);
              return ((cx + cz) & 1) ? V3{0.8f, 0.8f, 0.8f} : V3{0.3f, 0.3f, 0.35f}; }
    case 1: return {0.9f, 0.55f, 0.3f};
    case 2: return {0.2f, 0.6f, 1.0f};
    case 5: { int i; propsDistance(p, 1e30f, i);
              const WorldState &w = gWorld.get();
              return i >= 0 ? bakedColor(w.bakes[w.props[i].bake], propLocal(w.props[i], p)) : V3{0.7f, 0.7f, 0.7f}; }
    case 8: return {1.f, 1.f, 1.f};
    case 9: return terrainAlbedo(p);
    case 10: case 11: case 12: return objectAlbedo(mat, p);
    case 13: return grassAlbedo(p);
    case 16: return flowerAlbedo(p);
    case 14: return {1.f, 0.92f, 0.8f};
    case 15: return {0.06f, 0.055f, 0.05f};
    default: return {1.0f, 0.25f, 0.3f};
  }
}

// gallery lighting (the open world takes its light from WorldState::sky)
static const V3 kSunDir{0.48f, 0.64f, -0.32f};  // roughly normalized; normalized in use

static const V3 kSunCol{2.0f, 1.85f, 1.6f};   // sun radiance scale (includes 1/pi of Lambert BRDF)
static const V3 kEmitRed{5.0f, 0.6f, 0.35f};  // emissive orbiting sphere
// 3, not 4: the 4th bounce cost 0.9 ms at 1080p for 1-2% more light indoors (FINDINGS)
#ifndef PVC_MAX_BOUNCES
#define PVC_MAX_BOUNCES 3
#endif
static constexpr int kMaxBounces = PVC_MAX_BOUNCES;

// Sky radiance seen along rd (no sun disk: sun light comes from next-event estimation).
static inline V3 skyColor(V3 rd) {
  const SkyState &sk = gWorld.get().sky;
  if (sk.furnace) return V3{1.f, 1.f, 1.f};
  if (!sk.lut) return V3{0.55f, 0.7f, 0.95f} * (1.f - 0.5f * rd.y);
  return skyLookup(sk, rd);
}
// What only camera rays and mirror reflections see: the sun and moon disks, stars.
// (Diffuse bounces get the sun through next-event estimation instead.)
static inline V3 skyDirect(V3 rd) {
  const SkyState &sk = gWorld.get().sky;
  if (!sk.lut || sk.furnace) return {0, 0, 0};
  V3 c{0, 0, 0};
  if (dot(rd, sk.sunDir) > 0.99995f) c = c + sk.sunDisk;
  if (dot(rd, sk.moonDir) > 0.99993f) c = c + sk.moonDisk;
  if (sk.night > 0.01f && rd.y > 0.f) {
    V3 q = rd * 350.f;
    uint32_t h = thash(uint32_t(int(sycl::floor(q.x))) * 73856093u ^ uint32_t(int(sycl::floor(q.y))) * 19349663u ^
                       uint32_t(int(sycl::floor(q.z))) * 83492791u);
    if ((h & 1023u) < 4u) c = c + V3{1.f, 0.95f, 0.9f} * (sk.night * (0.2f + 1.2f * hashUnit(thash(h))) * tsmooth(0.f, 0.15f, rd.y));
  }
  return c;
}
// ---- clouds (open world) ------------------------------------------------------
// Cloud cover at (x, z): the wind-shifted map, thresholded by sky.cover. 0..1.
static inline float cloudCov(const SkyState &sk, float x, float z) {
  float fx = (x + sk.cloudOffX) / sk.cloudCell - 0.5f, fz = (z + sk.cloudOffZ) / sk.cloudCell - 0.5f;
  float ffx = sycl::floor(fx), ffz = sycl::floor(fz);
  int m = sk.cloudN - 1, i = int(ffx) & m, j = int(ffz) & m, i1 = (i + 1) & m, j1 = (j + 1) & m;
  float u = fx - ffx, v = fz - ffz;
  const float *c = sk.clouds;
  float n = tmix(tmix(c[j * sk.cloudN + i], c[j * sk.cloudN + i1], u), tmix(c[j1 * sk.cloudN + i], c[j1 * sk.cloudN + i1], u), v);
  float cv = sycl::clamp((n - (1.f - sk.cover)) * 2.2f, 0.f, 1.f);
  // heavy cover: a continuous grey deck, the map only varies its thickness
  return sycl::fmax(cv, tsmooth(0.7f, 1.f, sk.cover) * (0.55f + 0.4f * n));
}
// 3D value noise in [0, 1] (cheap: hashes only)
static inline float vnoise3(V3 p) {
  float fx = sycl::floor(p.x), fy = sycl::floor(p.y), fz = sycl::floor(p.z);
  int x = int(fx), y = int(fy), z = int(fz);
  float u = p.x - fx, v = p.y - fy, w = p.z - fz;
  u = u * u * (3.f - 2.f * u); v = v * v * (3.f - 2.f * v); w = w * w * (3.f - 2.f * w);
  auto H = [&](int i, int j, int k) { return hashUnit(thash(uint32_t(x + i) * 73856093u ^ uint32_t(y + j) * 19349663u ^ uint32_t(z + k) * 83492791u)); };
  return tmix(tmix(tmix(H(0, 0, 0), H(1, 0, 0), u), tmix(H(0, 1, 0), H(1, 1, 0), u), v),
              tmix(tmix(H(0, 0, 1), H(1, 0, 1), u), tmix(H(0, 1, 1), H(1, 1, 1), u), v), w);
}
// Cloud density at p (0 = clear air). Taller where the cover is thicker: flat
// bases, puffy tops, edges eroded by 3D noise.
static inline float cloudDensity(const SkyState &sk, V3 p) {
  float h = (p.y - kCloudBase) * (1.f / (kCloudTop - kCloudBase));
  if (h < 0.f || h > 1.f) return 0.f;
  float c = cloudCov(sk, p.x, p.z);
  float d = (c * 1.15f - h - 0.05f) * tsmooth(0.f, 0.1f, h);
  if (d <= 0.f) return 0.f;
  V3 q{(p.x + sk.cloudOffX) * 0.0022f, p.y * 0.0022f - sk.cloudTime * 0.004f, (p.z + sk.cloudOffZ) * 0.0022f};
  float e = 0.65f * vnoise3(q) + 0.35f * vnoise3(q * 2.7f);
  return sycl::fmax(d - 0.32f * e, 0.f) * 3.f;
}
static inline float hgPhase(float c, float g) {
  float k = 1.f + g * g - 2.f * g * c;
  return (1.f - g * g) / (12.566371f * k * sycl::sqrt(k));
}
// Clouds in front of the sky along a ray that hit nothing: sky radiance `sky`
// becomes sky * T + in-scattered light. `jitter` in [0, 1) hides the step banding.
// steps = 0: a cheap stand-in (one cover lookup) for diffuse bounce rays.
static inline V3 cloudsAlong(V3 ro, V3 rd, V3 sky, float jitter, int steps, float *transmit = nullptr) {
  const SkyState &sk = gWorld.get().sky;
  if (transmit) *transmit = 1.f;
  if (!sk.clouds || sk.cover <= 0.f) return sky;
  // where the ray is inside the layer
  float t0, t1;
  if (sycl::fabs(rd.y) < 1e-4f) {
    if (ro.y < kCloudBase || ro.y > kCloudTop) return sky;
    t0 = 0.f; t1 = 40e3f;
  } else {
    float ta = (kCloudBase - ro.y) / rd.y, tb = (kCloudTop - ro.y) / rd.y;
    t0 = sycl::fmax(sycl::fmin(ta, tb), 0.f); t1 = sycl::fmax(ta, tb);
  }
  if (t1 <= t0 || t0 > 60e3f) return sky;
  t1 = sycl::fmin(t1, t0 + 25e3f);
  float fade = sycl::exp(-t0 * (1.f / 45e3f));  // far clouds melt into the horizon haze
  V3 L = sk.lightDir;
  V3 amb = skyColor(V3{0.f, 1.f, 0.f}) * 1.4f + V3{0.002f, 0.002f, 0.003f};
  float ambY = 0.2126f * amb.x + 0.7152f * amb.y + 0.0722f * amb.z;
  V3 ambG = vlerp(amb, V3{ambY, ambY, ambY}, 0.6f);  // light inside clouds is mostly white
  if (steps == 0) {
    float tm = 0.5f * (t0 + t1);
    V3 pm = ro + rd * tm;
    float c = cloudCov(sk, pm.x, pm.z) * fade;
    float lit = sycl::fmax(L.y, 0.f);
    V3 cc = ambG * 0.75f + sk.lightCol * (0.25f * lit);  // matches the marched deck's underside
    if (transmit) *transmit = 1.f - 0.9f * c;
    return vlerp(sky, cc, 0.9f * c);
  }
  float dt = (t1 - t0) / steps, T = 1.f;
  V3 S{0, 0, 0};
  float cosT = dot(rd, L);
  float ph = 0.7f * hgPhase(cosT, 0.6f) + 0.3f * hgPhase(cosT, -0.25f);
  const float sigma = 0.012f;  // extinction per meter at density 1
  for (int k = 0; k < steps && T > 0.02f; ++k) {
    V3 p = ro + rd * (t0 + (k + jitter) * dt);
    float d = cloudDensity(sk, p);
    if (d <= 0.f) continue;
    // light reaching p: two samples toward the light
    float od = (cloudDensity(sk, p + L * 120.f) * 160.f + cloudDensity(sk, p + L * 420.f) * 380.f) * sigma;
    // single scattering + a softer, much less attenuated multiple-scattering term
    // (thick clouds are bright grey inside, not black)
    float Ts = sycl::exp(-od), Tms = 0.3f * sycl::exp(-od * 0.25f) + 0.25f * sycl::exp(-od * 0.05f);
    float hh = (p.y - kCloudBase) * (1.f / (kCloudTop - kCloudBase));
    V3 lum = sk.lightCol * (3.14159f * ph * Ts * 1.6f + Tms) + ambG * (0.45f + 0.55f * hh);
    float a = 1.f - sycl::exp(-d * sigma * dt);
    S = S + lum * (a * T);
    T *= 1.f - a;
  }
  T = 1.f - fade * (1.f - T);
  if (transmit) *transmit = T;
  return sky * T + S * fade;
}
// Fraction of direct light that gets through the clouds to p (ground shadows).
static inline float cloudShadow(V3 p, V3 L) {
  const SkyState &sk = gWorld.get().sky;
  if (!sk.clouds || sk.cover <= 0.f || L.y < 0.02f) return 1.f;
  float tm = (0.5f * (kCloudBase + kCloudTop) - p.y) / L.y;
  V3 q = p + L * tm;
  float c = cloudCov(sk, q.x, q.z);
  return 1.f - 0.88f * tsmooth(0.03f, 0.45f, c);
}
// Water: a Fresnel mirror over the light coming up out of the water (emissive).
// In the open world that light depends on depth: one refracted ray to the bottom
// (no marching: the bottom is the heightfield), lit by the sun through the water
// and by the sky, absorbed on the way (red first), blending into the deep body
// color. Shore foam: white diffuse bands rolling in where the water is shallow.
static inline V3 waterBody(const SkyState &sk) { return V3{0.004f, 0.014f, 0.016f} * sk.lightCol.y; }
PVC_INLINE static inline void applyWater(SurfaceProps &s, V3 p, V3 rd, V3 n, float time) {
  const WorldState &w = gWorld.get();
  const SkyState &sk = w.sky;
  float c = sycl::clamp(-dot(rd, n), 0.f, 1.f), m = 1.f - c;
  float F = 0.02f + 0.98f * m * m * m * m * m;
  V3 body = waterBody(sk);
  float foam = 0.f;
  if (w.open && rd.y < 0.f) {
    const TerrainView &tv = w.terrain;
    float d0 = tv.water - terrainH(tv, p.x, p.z);  // depth below this point
    if (d0 > 0.f && d0 < 14.f) {
      // refract (eta 1/1.33) through a calmed wave normal
      V3 nr = norm(V3{0.4f * n.x, 1.f, 0.4f * n.z});
      const float eta = 0.75f;
      float ci = -dot(rd, nr), k = sycl::fmax(1.f - eta * eta * (1.f - ci * ci), 0.f);
      V3 tr = rd * eta + nr * (eta * ci - sycl::sqrt(k));
      float iy = 1.f / sycl::fmax(-tr.y, 0.15f);
      float tb = d0 * iy;
      V3 b = p + tr * tb;
      tb = 0.5f * (tb + sycl::fmax(tv.water - terrainH(tv, b.x, b.z), 0.f) * iy);  // one refinement
      b = p + tr * tb;
      float db = sycl::fmax(p.y - b.y, 0.f);
      const V3 sig{0.42f, 0.075f, 0.055f};  // absorption per meter
      V3 L = sk.lightDir;
      float lit = sycl::fmax(L.y, 0.f), pl = db / sycl::fmax(L.y, 0.2f);
      V3 Tv{sycl::exp(-sig.x * tb), sycl::exp(-sig.y * tb), sycl::exp(-sig.z * tb)};
      V3 Tl{sycl::exp(-sig.x * pl), sycl::exp(-sig.y * pl), sycl::exp(-sig.z * pl)};
      // sunlight on the bottom: a soft caustic shimmer
      float ca = 0.75f + 0.5f * gnoise(b.x * 1.7f + time * 0.4f, b.z * 1.7f - time * 0.3f, 61u) * tsmooth(0.f, 0.6f, db);
      V3 E = mul(sk.lightCol * (lit * ca * cloudShadow(b, L)), Tl) + skyColor(V3{0.f, 1.f, 0.f}) * 0.8f;
      V3 bottom = mul(terrainAlbedo(b), E);
      body = mul(bottom, Tv) + mul(body, V3{1.f, 1.f, 1.f} - Tv);
    }
    // foam: a line at the shore and bands rolling in, broken up by noise
    if (d0 > -0.2f && d0 < 0.9f) {
      float br = gnoise(p.x * 1.3f + time * 0.15f, p.z * 1.3f, 62u) + 0.5f * gnoise(p.x * 5.f, p.z * 5.f - time * 0.3f, 63u);
      float band = tsmooth(0.55f, 0.85f, 0.5f + 0.5f * sycl::sin(d0 * 9.f + time * 1.6f + 2.f * br));
      foam = sycl::fmax(1.f - tsmooth(0.02f, 0.14f, d0 + 0.05f * br), band * (1.f - tsmooth(0.15f, 0.9f, d0)));
      foam *= tsmooth(-0.6f, 0.1f, br + 0.3f);
    }
  }
  s.albedo = vlerp(V3{0.9f, 0.95f, 1.f} * F, V3{0.82f, 0.86f, 0.88f}, foam);
  s.metallic = 1.f - foam; s.roughness = 0.015f;
  s.emissive = body * ((1.f - F) * (1.f - foam));
  // winter: ice out from the shore (further as the cold sets in), snow-dusted, a ragged edge
  if (sk.snow > 0.f && w.open) {
    const float dd = w.terrain.water - terrainH(w.terrain, p.x, p.z), nz = gnoise(p.x * 0.9f, p.z * 0.9f, 93u);
    const float ice = tsmooth(0.f, 0.2f, 1.5f * sk.snow - 0.5f) * (1.f - tsmooth(0.f, 0.3f, dd - 2.5f * sk.snow + 0.8f * nz));
    if (ice > 0.f) {
      const float dust = 0.35f + 0.4f * tsmooth(-0.6f, 0.8f, gnoise(p.x * 0.7f, p.z * 0.7f, 94u) + 0.3f * gnoise(p.x * 2.3f, p.z * 2.3f, 95u));
      s.albedo = vlerp(s.albedo, vlerp(V3{0.55f, 0.64f, 0.7f}, V3{0.8f, 0.83f, 0.87f}, dust), ice);
      s.metallic *= 1.f - 0.95f * ice; s.roughness += (0.25f - s.roughness) * ice;
      s.emissive = s.emissive * (1.f - ice);
    }
  }
}

// Surface properties for any hit: built-in SDF materials or a mesh material.
// Character surface (meshMat = which character, see characterRef): part color, plus
// wet eyes (catch lights), slightly glossy lips, a soft sheen on skin and hair.
static inline SurfaceProps characterSurface(const CharacterSDF &ch, V3 p, bool detail = true) {
  int part;
  SurfaceProps s{characterColor(ch, p, &part, detail), {0, 0, 0}, 0.f, 1.f};
  if (part == kPartWhite || part == kPartEyes || part == kPartPupil) { s.metallic = 0.f; s.roughness = 0.04f; }  // (wet: a dielectric's gloss; more and they read as glass)
  else if (part == kPartLips) { s.metallic = 0.05f; s.roughness = 0.25f; }
  else if (part == kPartTeeth) { s.metallic = 0.04f; s.roughness = 0.2f; }
  else if (part == kPartSkin) { s.metallic = 0.035f; s.roughness = 0.4f; }
  else if (part == kPartHair) { s.metallic = 0.05f; s.roughness = 0.3f; }
  else if (part == kPartMetal) { s.metallic = 0.6f; s.roughness = 0.35f; }
  return s;
}
// kChars = false: without characters and the errand item (the wavefront path tracer shades them in their own pass).
template <bool kChars = true>
static inline SurfaceProps surfaceOf(const MeshView &mesh, int mat, V3 p, float tu, float tv, int meshMat) {
  if (mat == 4) return evalMaterial(mesh.mats, meshMat, tu, tv);
  if (kChars && mat == 7) return characterSurface(characterRef(meshMat), p);
  if (kChars && mat == 17) { const float sh = itemShine(p, meshMat); return {itemAlbedo(p, meshMat), itemGlow(p, meshMat), sh, sh > 0.f ? 0.03f : 1.f}; }  // an item (meshMat: which)
  SurfaceProps s{albedoOf(mat, p), {0, 0, 0}, mat == 2 ? 1.f : 0.f, mat == 2 ? 0.08f : 1.f};
  // rain: wet ground, rock and bark get darker with a faint glossy coat
  const float wet = gWorld.get().sky.wet;
  if (wet > 0.f && (mat == 9 || mat == 10 || mat == 12 || mat == 13 || mat == 16)) {
    s.albedo = s.albedo * (1.f - 0.35f * wet);
    s.metallic = 0.12f * wet; s.roughness = 0.12f;
  }
  if (mat == 3) s.emissive = kEmitRed;
  if (mat == 6) { s.albedo = {0.3f, 1.f, 0.5f}; s.emissive = kOrbEmit; }
  if (mat == 14) {
    const WorldState &w = gWorld.get(); const PointLight &L = w.lights[nearestLamp(w, p)];
    s.emissive = L.orb == -3 || L.orb == -5 ? L.emit : L.emit * w.sky.lamps;
    if (L.orb == -5) {  // an enchanted lamp: its bulb dimmed to where its colour still shows (at the light's own strength it washes white)
      const float m5 = sycl::fmax(L.emit.x, sycl::fmax(L.emit.y, L.emit.z));
      if (m5 > kEnchGlowMax) s.emissive = L.emit * (kEnchGlowMax / m5);
    }
    if (L.orb == -4) {  // a flame: white-yellow at its foot, orange, then red at the tips
      const float t = w.sky.cloudTime, hy = sycl::clamp((p.y - L.pos.y + 0.08f) / 0.45f, 0.f, 1.f);
      const float m = sycl::fmax(L.emit.x, sycl::fmax(L.emit.y, L.emit.z)) * sycl::fmax(w.sky.lamps, kFireDay) * fireFlicker(t);
      V3 col = hy < 0.4f ? vlerp(V3{1.f, 0.85f, 0.45f}, V3{1.f, 0.5f, 0.12f}, hy / 0.4f) : vlerp(V3{1.f, 0.5f, 0.12f}, V3{0.8f, 0.18f, 0.04f}, (hy - 0.4f) / 0.6f);
      float k = 0.12f * (1.15f - 0.6f * hy);  // (as bright as the light would wash it white)
      const float sy = p.y - L.pos.y - 0.55f;
      if (sy > 0.f) { col = V3{1.f, 0.55f, 0.18f}; k = 0.22f * sycl::fmax(1.f - sy / 1.7f, 0.15f); }  // a spark: orange, fading as it rises
      s.emissive = col * (k * m);
      s.albedo = col * 0.8f;  // (not 0: the denoiser divides by the albedo and multiplies back)
    }
    // Paper lanterns (orb -3, lit on their own): the shade takes the paper's colour, dimmed,
    // so the light falling on it from the fire and the other lanterns doesn't wash it white.
    const float m = sycl::fmax(L.emit.x, sycl::fmax(L.emit.y, L.emit.z));
    if ((L.orb == -3 || L.orb == -5) && m > 0.f) s.albedo = L.emit * (0.25f / m);
  }
  if (mat == 15) { s.metallic = 0.6f; s.roughness = 0.35f; }
  return s;
}

// One scattering event, shared by both path tracers. Picks the metal lobe with
// probability `metallic` (a mixture BSDF), otherwise Lambertian diffuse with
// next-event estimation toward the sun. Updates thr; returns false if the path
// ends (direction went below the surface).
struct ScatterOut { V3 dir; bool wantShadow; V3 shadowDir; V3 shadowC; float shadowMax; bool sun; bool specular; };
// Temporal light reuse (ReSTIR DI on camera hits): a pixel's reservoir. light: -1 the sun/moon, -2 none, >= 0
// lights[]; W: its unbiased contribution weight; M: how many candidates it stands for; vis: the shadow ray found
// it unblocked (only those are reused: next frame's pixels learn which lights are hidden); pos: the surface point.
struct LightResv { V3 pos; int light; float W, M; int vis, _p; };
// A light's weight for picking at p (normal n): a cheap estimate of its unshadowed irradiance, faded where it
// gets negligible; 0 if it can't light p. fade: that fade (part of its light).
PVC_INLINE static inline float lightWeight(const WorldState &w, int k, V3 p, V3 n, float t, bool inHome, float &fade) {
  fade = 0.f;
  V3 c, e; float rad;
  if (!lightAt(w, k, t, c, rad, e)) return 0.f;
  V3 dc = c - p;
  float d2 = dot(dc, dc), inv = sycl::rsqrt(d2);
  float cs = (dot(n, dc) + rad) * inv;  // > 0: part of the sphere is above the surface
  if (cs <= 0.f) return 0.f;
  float wk = lightLum(e) * rad * rad / sycl::fmax(d2, rad * rad) * sycl::fmin(cs, 1.f);
  // Each light's reach is bounded: its light fades out smoothly where it gets
  // negligible (irradiance ~ pi*wk), so far-away orbs don't send long grazing
  // shadow rays that stall their whole SIMD group. The fade is part of the light
  // (weight and contribution both), so there is no visible edge.
  fade = tsmooth(kLightCutoff, 4.f * kLightCutoff, wk);
  if (!(fade > 0.f)) return 0.f;
  wk *= fade;
  if ((w.homeLight >= 0 && unsigned(k - w.homeLight) < 2u && !inHome) || unsigned(k - w.houseLight0) < unsigned(w.houseLightN)) wk *= 0.2f;  // (only through a window or the door)
  return wk;
}
// Lights that next-event estimation samples are pure emitters: a diffuse bounce
// that happens to hit one must not add its light again.
static inline bool isSampledLight(int mat) { return (mat == 3 || mat == 6 || mat == 14) && gWorld.get().nLights > 0; }
// Orbs and the red sphere only emit. Lamp bulbs also reflect (frosted glass, dark by day).
static inline bool endsPath(int mat) { return mat == 3 || mat == 6; }
PVC_INLINE static inline bool scatter(const SurfaceProps &s, V3 p, V3 rd, V3 n, float t, V3 &thr, Rng &r, ScatterOut &o,
                                      const LightResv *prevR = nullptr, LightResv *outR = nullptr, int maxM = 10) {
  if (outR) { outR->pos = p; outR->light = -2; outR->W = 0.f; outR->M = 0.f; outR->vis = 0; }
  o.wantShadow = false;
  o.specular = false;
  o.sun = false;
  o.shadowMax = 1e30f;
  const WorldState &w = gWorld.get();
  const SkyState &sk = w.sky;
  if (r.next() < s.metallic) {
    o.specular = true;
    o.dir = norm(reflect(rd, n) + randUnitSphere(r) * s.roughness);
    thr = mul(thr, s.albedo);
    return dot(o.dir, n) > 0.f;
  }
  // One shadow ray per bounce: toward the sun/moon or one small light, picked in
  // proportion to a cheap estimate of each one's irradiance here (weighted
  // reservoir sampling: one pass, one random number), then divided by that pick
  // probability so the estimate stays unbiased.
  V3 Ls = norm(sk.lightDir + randUnitSphere(r) * 0.03f);
  float ndl = dot(n, Ls);
  float sunW = ndl > 0.f ? lightLum(sk.lightCol) * ndl : 0.f;
  float W = sunW, selW = sunW, selFade = 1.f, u = r.next();
  int sel = sunW > 0.f ? -1 : -2;
  // Inside your home, the lights outside are behind its walls: picking them (the door lantern is
  // as close as the one inside) wasted many samples, black specks the denoiser couldn't hide on
  // a moving character. Inside, only the home's lantern is picked (the lamps' light through the
  // windows is lost, which is very little); outside, the home's lantern is picked less often.
  int k0 = w.lamp0, nk = w.nNear;
  bool inHome = false;
  if (w.homeLight >= 0) {
    const V3 hp = p - w.homeC;
    const float hx = dot(hp, w.homeSide), hz = dot(hp, w.homeOut);
    inHome = hp.y > -0.3f && hp.y < w.homeH && ((sycl::fabs(hx) < w.homeHW && sycl::fabs(hz) < w.homeHD) ||
                                                 (sycl::fabs(hx - w.homeWX) < w.homeWHW && sycl::fabs(hz - w.homeWZ) < w.homeWHD));
    if (inHome) { k0 = w.homeLight + (w.homeUpY > 0.f && hp.y > w.homeUpY - 0.2f ? 1 : 0); nk = 1; }  // (upstairs: its own lantern)
  }
  for (int j = 0; j < nk; ++j) {
    const int k = inHome ? k0 : int(w.near[j]);
    if (k < k0) continue;  // (lantern night's and the villagers' while they're out)
    float fade, wk = lightWeight(w, k, p, n, t, inHome, fade);
    if (!(wk > 0.f)) continue;
    W += wk;
    float pr = wk / W;
    if (u < pr) { sel = k; selW = wk; selFade = fade; u = u / pr; } else u = (u - pr) / (1.f - pr);
  }
  // the pick's weight: 1 / its probability (W / selW), or with reuse the merged reservoir's
  float Wsel = sel == -2 ? 0.f : W / selW;
  if (outR) {
    // this pixel's pick stands for every light considered (weight W = sum of their weights, one candidate);
    // last frame's reservoir here, if its light was seen unblocked, joins with its weight re-judged here
    float wsum = W, M = 1.f; int pick = sel; float pickW = selW;
    if (prevR && prevR->vis && prevR->W > 0.f && prevR->light != -2) {
      const int k = prevR->light; float ph = 0.f, fd = 1.f;
      if (k == -1) ph = sunW;
      else if (k < w.nLights && (inHome ? k == k0 : k >= k0)) ph = lightWeight(w, k, p, n, t, inHome, fd);
      const float m = sycl::fmin(prevR->M, float(maxM));
      const float wp = ph * prevR->W * m;
      M += m;
      if (wp > 0.f) {
        wsum += wp;
        if (r.next() * wsum < wp) { pick = k; pickW = ph; selFade = fd; }
      }
    }
    sel = pick; selW = pickW;
    Wsel = sel == -2 || !(selW > 0.f) ? 0.f : wsum / (M * selW);
    if (sel == -1 && !(ndl > 0.f)) Wsel = 0.f;
    outR->light = Wsel > 0.f ? sel : -2; outR->W = Wsel; outR->M = M;
  }
  const V3 base = mul(thr, s.albedo);
  if (sel == -1 && Wsel > 0.f) {
    o.wantShadow = true; o.sun = true; o.shadowDir = Ls;
    o.shadowC = mul(base, sk.lightCol) * (ndl * Wsel);
  } else if (sel >= 0 && Wsel > 0.f) {
    // uniform direction inside the cone the sphere subtends
    V3 c, e; float rad;
    lightAt(w, sel, t, c, rad, e);
    V3 dc = c - p;
    float d2 = dot(dc, dc), dist = sycl::sqrt(d2);
    if (dist > rad * 1.001f) {
      V3 a = dc * (1.f / dist);
      float cosMax = sycl::sqrt(sycl::fmax(1.f - rad * rad / d2, 0.f));
      float ct = 1.f - r.next() * (1.f - cosMax), st = sycl::sqrt(sycl::fmax(1.f - ct * ct, 0.f));
      float ph = 6.2831853f * r.next();
      V3 b1 = sycl::fabs(a.x) > 0.5f ? norm(cross(V3{0, 1, 0}, a)) : norm(cross(V3{1, 0, 0}, a));
      V3 b2 = cross(a, b1);
      V3 L = a * ct + b1 * (st * sycl::cos(ph)) + b2 * (st * sycl::sin(ph));
      float nl = dot(n, L);
      if (nl > 0.f) {
        // Lambert (albedo/pi) * Le * cos / pdf, pdf = 1 / (2 pi (1 - cosMax))
        o.wantShadow = true; o.shadowDir = L;
        o.shadowC = mul(base, e) * (2.f * (1.f - cosMax) * nl * selFade * Wsel);
        float tc = dist * ct, hh = rad * rad - d2 * st * st;  // distance to the sphere's near side
        // stop short of it by more than march's hit tolerance (0.001 x distance): otherwise
        // the ray can stop on the light's own SDF (orbs), depending on where its steps land
        o.shadowMax = sycl::fmax(tc - sycl::sqrt(sycl::fmax(hh, 0.f)) - 0.02f - 0.002f * tc, 0.f);
      }
    }
  }
  o.dir = cosineSample(n, r);
  thr = base;
  return true;
}

// ---- unified scene queries: SDF world + triangle meshes ----------------------
struct Hit { float t; int mat; V3 n; float tu, tv; int meshMat; };

// Closest hit. The mesh is traced first so the SDF march can stop at the mesh
// hit distance instead of marching the full range.
static inline Hit hitScene(const MeshView &mesh, V3 ro, V3 rd, float t, int steps, float maxd) {
  float tm = maxd; MeshHitInfo mh{{0, 1, 0}, 0, 0, 0};
  bool meshHit = traceMesh(mesh, ro, rd, tm, mh, false);
  int mat;
  float d = march(ro, rd, t, mat, steps, meshHit ? tm : maxd);
  Hit out{d, -1, {0, 1, 0}, 0, 0, 0};
  if (mat >= 0 && (!meshHit || d < tm)) out = {d, mat, sdfNormal(ro + rd * d, t, mat), 0, 0, 0};
  else if (meshHit) out = {tm, 4, dot(mh.n, rd) > 0.f ? -mh.n : mh.n, mh.tu, mh.tv, mh.mat};  // face the viewer
  float tl = out.mat >= 0 ? out.t : 1e30f; int ml; V3 nl;
  if (lampsHit(ro, rd, tl, ml, nl)) out = {tl, ml, nl, 0, 0, 0};
  int iw;
  if (itemHit(ro, rd, out.mat >= 0 ? out.t : maxd, tl, nl, iw)) out = {tl, 17, nl, 0, 0, iw};  // meshMat: which item
  return out;
}

static inline bool occluded(const MeshView &mesh, V3 ro, V3 rd, float t, float maxd = 40.f) {
  maxd = sycl::fmin(maxd, 40.f);
  float tm = maxd; MeshHitInfo mh;
  if (traceMesh(mesh, ro, rd, tm, mh, true)) return true;
  int m;
  march(ro, rd, t, m, 96, maxd);
  float ti; V3 ni; int iw;
  return m >= 0 || itemHit(ro, rd, maxd, ti, ni, iw);
}

// ---- mode 1: raymarch + analytic lighting ------------------------------------
static inline float softShadow(const MeshView &mesh, V3 ro, V3 rd, float t) {
  { float tm = 30.f; MeshHitInfo mh; if (traceMesh(mesh, ro, rd, tm, mh, true)) return 0.f; }  // meshes: hard shadow
  float res = 1.f, d = 0.02f; int m;
  for (int i = 0; i < 48 && d < 30.f; ++i) {
    float h = scene(ro + rd * d, t, m);
    if (h < 0.0005f) return 0.f;
    res = sycl::fmin(res, 12.f * h / d);
    d += sycl::clamp(h, 0.02f, 1.0f);
  }
  return res;
}

static inline V3 shadeRaymarch(const MeshView &mesh, V3 ro, V3 rd, float t) {
  V3 sky = skyColor(rd);
  Hit hit = hitScene(mesh, ro, rd, t, 160, 120.f);
  if (hit.mat < 0) return sky;
  float d = hit.t;
  V3 p = ro + rd * d, n = hit.n;
  V3 L = gWorld.get().sky.lightDir;
  SurfaceProps s = surfaceOf(mesh, hit.mat, p, hit.tu, hit.tv, hit.meshMat);
  seasonSurface(s, hit.mat, p, n);
  if (hit.mat == 8) applyWater(s, p, rd, n, t);
  float diff = sycl::fmax(dot(n, L), 0.f) * softShadow(mesh, p + n * 0.002f, L, t);
  V3 h = norm(L - rd);
  float spec = sycl::pow(sycl::fmax(dot(n, h), 0.f), 48.f) * diff;
  float amb = 0.5f + 0.5f * n.y;
  V3 col = mul(s.albedo, V3{1.f, 0.95f, 0.85f} * diff + V3{0.15f, 0.2f, 0.3f} * amb) + V3{1, 1, 1} * (spec * 0.5f) +
           (hit.mat == 3 ? V3{0, 0, 0} : hit.mat == 6 ? s.emissive * 0.25f : s.emissive * 0.2f);
  float fog = 1.f - sycl::exp(-0.0008f * d * d);
  return col * (1.f - fog) + sky * fog;
}

// ---- mode 2: path tracing (megakernel) ----------------------------------------
static inline V3 tracePath(const MeshView &mesh, V3 ro, V3 rd, float t, Rng &rng) {
  V3 rad{0, 0, 0}, thr{1, 1, 1};
  bool spec = true;
  for (int bounce = 0; bounce < kMaxBounces; ++bounce) {
    Hit hit = hitScene(mesh, ro, rd, t, bounce == 0 ? 160 : 96, bounce == 0 ? 120.f : 60.f);
    if (hit.mat < 0) { rad = rad + mul(thr, skyColor(rd) + (spec ? skyDirect(rd) : V3{0, 0, 0})); break; }
    V3 p = ro + rd * hit.t, n = hit.n;
    SurfaceProps s = surfaceOf(mesh, hit.mat, p, hit.tu, hit.tv, hit.meshMat);
    seasonSurface(s, hit.mat, p, n);
    if (hit.mat == 8) applyWater(s, p, rd, n, t);
    if (spec || bounce == 0 || !isSampledLight(hit.mat)) rad = rad + mul(thr, s.emissive);
    if (endsPath(hit.mat)) break;  // pure light sources
    ro = p + n * 0.003f;
    ScatterOut so;
    bool alive = scatter(s, p, rd, n, t, thr, rng, so);
    spec = so.specular;
    if (so.wantShadow && !occluded(mesh, ro, so.shadowDir, t, so.shadowMax))
      rad = rad + (so.sun ? so.shadowC * cloudShadow(p, so.shadowDir) : so.shadowC);
    if (!alive) break;
    rd = so.dir;
    // russian roulette after the 2nd bounce
    if (bounce >= 1) {
      float pr = sycl::fmin(sycl::fmax(thr.x, sycl::fmax(thr.y, thr.z)), 0.95f);
      if (rng.next() > pr) break;
      thr = thr * (1.f / pr);
    }
  }
  // clamp fireflies
  return {sycl::fmin(rad.x, 20.f), sycl::fmin(rad.y, 20.f), sycl::fmin(rad.z, 20.f)};
}

static inline V3 acesTonemap(V3 x) {
  auto f = [](float v) { return sycl::clamp((v * (2.51f * v + 0.03f)) / (v * (2.43f * v + 0.59f) + 0.14f), 0.f, 1.f); };
  return {f(x.x), f(x.y), f(x.z)};
}

// Rain: three layers of falling, slightly slanted streaks drawn over the tone-mapped
// image (screen space, sized by the image height; nearer layers are bigger and faster).
static inline V3 rainStreaks(V3 col, int x, int y, int h, float t, float amount) {
  float sc = 720.f / float(h);
  float add = 0.f;
  for (int l = 0; l < 3; ++l) {
    float cw = (5.f + 4.f * l) / sc, ch = (60.f + 50.f * l) / sc;    // cell size in pixels
    float speed = (1400.f + 900.f * l) / sc;                          // pixels per second
    float fx = x + 0.12f * y, fy = y - t * speed;                     // slant, fall
    float cx = sycl::floor(fx / cw), cy = sycl::floor(fy / ch);
    uint32_t hh = thash(uint32_t(int(cx)) * 73856093u ^ uint32_t(int(cy)) * 19349663u ^ uint32_t(l) * 83492791u);
    if (hashUnit(hh) > 0.22f * amount) continue;
    float u = fx / cw - cx - (0.2f + 0.6f * hashUnit(thash(hh)));     // across the streak
    float v = fy / ch - cy;                                           // along it
    float len = 0.35f + 0.3f * hashUnit(hh >> 8);
    float w = 0.09f + 0.05f * l;
    if (sycl::fabs(u) < w && v > 0.f && v < len)
      add += (0.06f + 0.04f * l) * (1.f - sycl::fabs(u) / w) * sycl::sin(3.14159f * v / len);
  }
  return col + V3{add, add, add * 1.1f};
}

// Snow (winter's rain): three layers of soft round flakes, falling slowly and swaying side
// to side, each on its own phase (screen space, like the rain; nearer layers bigger, faster).
static inline V3 snowFlakes(V3 col, int x, int y, int h, float t, float amount) {
  const float sc = 720.f / float(h);
  float add = 0.f;
  for (int l = 0; l < 3; ++l) {
    const float cell = (22.f + 16.f * l) / sc, speed = (45.f + 40.f * l) / sc, r = (1.1f + 0.9f * l) / sc;
    const float fy = y - t * speed, cy = sycl::floor(fy / cell);
    const float drift = 0.25f * cell * sycl::sin(t * (0.7f + 0.25f * l) + 1.7f * cy);  // (a row sways together, rows apart)
    const float fx = x + drift + 0.15f * cell * l, cx = sycl::floor(fx / cell);
    const uint32_t hh = thash(uint32_t(int(cx)) * 73856093u ^ uint32_t(int(cy)) * 19349663u ^ uint32_t(l + 7) * 83492791u);
    if (hashUnit(hh) > 0.4f * amount) continue;
    const float ox = (0.2f + 0.6f * hashUnit(thash(hh))) * cell, oy = (0.2f + 0.6f * hashUnit(hh >> 8)) * cell;
    const float dx = fx - cx * cell - ox, dy = fy - cy * cell - oy, d2 = (dx * dx + dy * dy) / (r * r);
    if (d2 < 1.f) add += (0.35f + 0.15f * l) * (1.f - d2);
  }
  return col + V3{add, add, add * 1.03f};
}

static inline V3 primaryDir(const Camera &c, float px, float py, int w, int h) {
  float u = (2.f * px - w) / h, v = (h - 2.f * py) / h;
  float cp = sycl::cos(c.pitch);
  V3 f{sycl::sin(c.yaw) * cp, sycl::sin(c.pitch), sycl::cos(c.yaw) * cp};
  V3 r = norm(cross(V3{0, 1, 0}, f)), up = cross(f, r);
  return norm(f * camFocal(c) + r * u + up * v);
}

