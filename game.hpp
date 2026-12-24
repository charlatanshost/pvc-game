// Game logic on the GPU: player physics against the SDF world (including baked
// meshes), orb pickup, and a bitmap-font HUD drawn straight into the frame.
//
// The collision world (scene() + baked SDFs) already lives on the PVC, so the
// player is simulated there too: one small kernel per frame, on its own queue
// so it doesn't wait behind the frame being rendered. The host reads back
// 64 bytes of state for the camera and the HUD.
#pragma once
#include "scene.hpp"
#include <cstring>

struct GameState {
  V3 pos;            // feet
  V3 vel;
  int onGround;
  int collected;
  int won;
  float time;        // seconds since start (stops when won)
  V3 camPos;         // third-person camera, pulled in so it never ends up inside walls
  uint32_t alive;    // orbs not yet collected (bit per orb; mirrors WorldState::orbAlive)
  int _pad;
};

struct GameInput {
  V3 wish;           // desired horizontal move direction (unit or zero)
  float dt, tAnim;
  int jump, fly, up, down;
  float camYaw, camPitch, camDist;  // third-person orbit; camDist 0 = first person
  float speed;                      // walk (or fly) speed, m/s
  V3 spawn;                         // where a fall out of the world respawns the player
  float jumpV = 7.f, gravity = 18.f;  // a jump's speed up (m/s), and the fall (m/s^2): the featherleaf draught's lighter
  // deep water (feet kSwimDepth under the surface): swim 1 floats you, head out; 2 dives (goggles or a diving rig:
  // up and down move you through the water, and you hang where you stop)
  float water = -1e30f; int swim = 0;
};
constexpr float kSwimDepth = 1.25f;  // (the feet this far under: chest deep, swimming)


constexpr float kEyeHeight = 1.5f, kBodyRadius = 0.3f;

// Distance to the decks (a slab 0.2 m thick under each top).
static inline float deckDist(const Decks &ds, V3 p) {
  float d = 1e30f;
  for (int k = 0; k < ds.n; ++k) {
    const Deck &e = ds.d[k];
    const V3 r = p - e.c;
    d = sycl::fmin(d, sdBox(V3{r.x * e.ux + r.z * e.uz, r.y + 0.1f, r.z * e.ux - r.x * e.uz}, V3{e.hl, 0.1f, e.hw}));
  }
  return d;
}
// Distance to the solid boxes (your yard's fences and posts).
static inline float solidsDist(const Solids &ss, V3 p) {
  float d = 1e30f;
  for (int k = 0; k < ss.n; ++k) {
    const Solid &b = ss.s[k];
    const V3 r = p - b.c;
    d = sycl::fmin(d, sdBox(V3{r.x * b.ux + r.z * b.uz, r.y, r.z * b.ux - r.x * b.uz}, V3{b.hx, b.hy, b.hz}));
  }
  return d;
}
// Is p standing on a deck (feet within `edge` of its outline, near its top)?
static inline bool onDeck(const Decks &ds, V3 p, float edge = 0.2f) {
  for (int k = 0; k < ds.n; ++k) {
    const Deck &e = ds.d[k];
    const V3 r = p - e.c;
    if (sycl::fabs(r.x * e.ux + r.z * e.uz) < e.hl + edge && sycl::fabs(r.z * e.ux - r.x * e.uz) < e.hw + edge && sycl::fabs(r.y) < 0.5f) return true;
  }
  return false;
}
// Distance to the stairs' slope in your home (a slab 0.1 m thick under the line from rampA up to rampB, rampHW
// to either side; scaled by the slope, a bound, not exact).
static inline float rampDist(const WorldState &w, V3 p) {
  const V3 ab{w.rampB.x - w.rampA.x, 0.f, w.rampB.z - w.rampA.z};
  const float L = sycl::sqrt(ab.x * ab.x + ab.z * ab.z), ux = ab.x / L, uz = ab.z / L, s = (w.rampB.y - w.rampA.y) / L;
  const V3 r = p - w.rampA;
  const float a = r.x * ux + r.z * uz, b = r.z * ux - r.x * uz;
  const float y = r.y - s * sycl::clamp(a, 0.f, L) + 0.05f;
  return sdBox(V3{a - 0.5f * L, y, b}, V3{0.5f * L, 0.05f, w.rampHW}) * sycl::rsqrt(1.f + s * s);
}
// Distance to everything solid, including triangle-traced models (via their baked collision proxies).
static inline float collideDist(V3 p, float t) {
  int m;
  float d = sceneSolid(p, t, m);  // orbs are pickups, not walls
  int idx;
  d = propsDistance(p, d, idx, kPropCollide);  // triangle-traced models collide through their bakes
  const Decks &ds = gWorld.get().decks;
  if (ds.n) d = sycl::fmin(d, deckDist(ds, p));  // the jetties' decks
  const WorldState &w = gWorld.get();
  if (w.rampOn) d = sycl::fmin(d, rampDist(w, p));  // your home's stairs
  const Solids &ss = w.solids;
  return ss.n ? sycl::fmin(d, solidsDist(ss, p)) : d;  // your yard's fences
}

// Third-person camera: orbit a pivot above the player's head, and march the
// solid world from the pivot backwards so walls pull the camera in.
static inline V3 placeCamera(V3 feet, const GameInput &in) {
  V3 pivot = feet + V3{0, 1.55f, 0};
  if (in.camDist <= 0.f) return feet + V3{0, kEyeHeight, 0};
  float cp = sycl::cos(in.camPitch);
  V3 back = -V3{sycl::sin(in.camYaw) * cp, sycl::sin(in.camPitch), sycl::cos(in.camYaw) * cp};
  float t = 0.f;
  for (int i = 0; i < 48 && t < in.camDist; ++i) {
    float d = collideDist(pivot + back * t, in.tAnim);
    if (d < 0.2f) break;  // keep the near plane out of the wall
    t += d - 0.15f;
  }
  return pivot + back * sycl::fmin(sycl::fmax(t, 0.3f), in.camDist);
}

static inline void stepPlayer(GameState &g, const GameInput &in) {
  const float dt = sycl::fmin(in.dt, 0.05f);
  const float speed = in.speed;
  // horizontal: snappy acceleration toward the wish velocity
  float accel = g.onGround || in.fly ? 40.f : 10.f;
  V3 target = in.wish * speed;
  for (int a = 0; a < 3; a += 2) {
    float &v = a == 0 ? g.vel.x : g.vel.z;
    float tv = a == 0 ? target.x : target.z;
    float dv = tv - v, mx = accel * dt;
    v += sycl::clamp(dv, -mx, mx);
  }
  const float deep = in.water - g.pos.y;  // (how far under the surface the feet are)
  if (in.fly) {
    g.vel.y = (in.up ? speed : 0.f) - (in.down ? speed : 0.f);
  } else if (in.swim && deep > kSwimDepth - 0.05f) {  // swimming
    const float rise = (in.water - kSwimDepth - g.pos.y) * 4.f;  // (back up to floating, head out)
    if (in.swim == 2 && (in.down || deep > kSwimDepth + 0.3f)) {  // diving: down and up, hanging still between
      g.vel.y = in.up ? 2.5f : in.down ? -2.5f : g.vel.y * sycl::fmax(0.f, 1.f - 6.f * dt);
      if (in.up && g.vel.y > rise) g.vel.y = sycl::fmax(rise, 0.f);
    } else g.vel.y = sycl::clamp(rise, -3.f, 3.f);
  } else {
    g.vel.y -= in.gravity * dt;
    if (in.jump && g.onGround) g.vel.y = in.jumpV;
  }
  // substeps keep fast falls from tunnelling through thin geometry
  const int sub = 4;
  g.onGround = 0;
  for (int s = 0; s < sub; ++s) {
    g.pos = g.pos + g.vel * (dt / sub);
    // body = 3 spheres stacked (feet, waist, head); resolve each a few times
    for (int it = 0; it < 3; ++it)
      for (int k = 0; k < 3; ++k) {
        V3 c = g.pos + V3{0, kBodyRadius + 0.45f * k, 0};
        float d = collideDist(c, in.tAnim);
        if (d >= kBodyRadius) continue;
        const float e = 0.002f;
        V3 n = norm(V3{collideDist(c + V3{e, 0, 0}, in.tAnim) - collideDist(c - V3{e, 0, 0}, in.tAnim),
                       collideDist(c + V3{0, e, 0}, in.tAnim) - collideDist(c - V3{0, e, 0}, in.tAnim),
                       collideDist(c + V3{0, 0, e}, in.tAnim) - collideDist(c - V3{0, 0, e}, in.tAnim)});
        g.pos = g.pos + n * (kBodyRadius - d);
        float vn = dot(g.vel, n);
        if (vn < 0.f) g.vel = g.vel - n * vn;  // slide along the surface
        if (n.y > 0.6f) g.onGround = 1;
      }
  }
  // NPCs are solid too: a soft push out of a body-sized cylinder around each
  const WorldState &w = gWorld.get();
  for (int i = 0; i < w.npcBound.n; ++i) {
    V3 d = g.pos - w.npcs[i].pos; d.y = 0.f;
    float l = len(d), r = kBodyRadius + 0.22f;
    if (l < r && l > 1e-4f && sycl::fabs(g.pos.y - w.npcs[i].pos.y) < 1.7f) g.pos = g.pos + d * ((r - l) / l);
  }
  if (g.pos.y < -50.f) { g.pos = in.spawn; g.vel = {0, 0, 0}; }  // fell out of the world
}

// One work-item per orb checks pickup; the player step runs in work-item 0 first.
// (25 orbs is tiny, but the same kernel shape scales to thousands of objects.)
static inline sycl::event gameTick(sycl::queue &gq, GameState *state, GameInput in) {
  return gq.submit([&](sycl::handler &h) {
    h.parallel_for(sycl::nd_range<1>(32, 32), [=](sycl::nd_item<1> it) {
      int lid = int(it.get_local_id(0));
      if (lid == 0) {
        GameState g = *state;
        stepPlayer(g, in);
        if (!g.won) g.time += in.dt;
        g.camPos = placeCamera(g.pos, in);
        *state = g;
      }
      sycl::group_barrier(it.get_group());
      GameState g = *state;
      WorldState &w = const_cast<WorldState &>(gWorld.get());
      bool got = false;
      if (lid < kOrbs) {
        const int hg = kOrbGrid / 2;
        int i = lid / kOrbGrid - hg, j = lid % kOrbGrid - hg;
        uint32_t bit = 1u << lid;
        V3 c = orbCenter(i, j, in.tAnim);
        V3 body = g.pos + V3{0, 0.9f, 0};
        V3 dd = c - body;
        // reach: body capsule (half height 0.9) + orb + a little slack
        float dy = sycl::fmax(sycl::fabs(dd.y) - 0.9f, 0.f);
        float reach = w.orbRadius + 0.42f;
        if ((w.orbAlive & bit) && dd.x * dd.x + dd.z * dd.z + dy * dy < reach * reach) {
          sycl::atomic_ref<uint32_t, sycl::memory_order::relaxed, sycl::memory_scope::device,
                           sycl::access::address_space::global_space>(w.orbAlive).fetch_and(~bit);
          got = true;
        }
      }
      int n = sycl::reduce_over_group(it.get_group(), got ? 1 : 0, sycl::plus<int>());
      if (lid == 0 && n > 0) {
        state->collected += n;
        if (state->collected >= kOrbs) state->won = 1;
      }
      if (lid == 0) state->alive = w.orbAlive;
    });
  });
}

