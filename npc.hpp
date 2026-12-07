// NPCs: groups of random people ("npc" lines in scene files) who wander around
// a spot, stop and face the player when they come close, and idle in between.
//
// Movement runs on the GPU, one work-item per NPC, against the same collision
// world as the player (terrain, rocks, trees, props): they walk on the ground,
// steer around obstacles and each other, and keep out of the water. The host
// reads the states back, poses each NPC (character.hpp) and the GPU bakes each
// pose into its own distance grid, coarser with distance, every frame.
#pragma once
#include "character.hpp"
#include "game.hpp"
#include <algorithm>
#include <functional>
#include <memory>
#include <vector>
#include <tbb/parallel_for.h>

struct NpcState {
  V3 pos; float yaw;       // feet, facing (camera convention: atan2(dir.x, dir.z))
  V3 home; float radius;   // wanders within radius of home
  V3 target; float wait;   // walking to target; wait > 0: standing for that long
  float walkSpeed, speed;  // preferred and current speed (m/s)
  uint32_t rng; int greet; // greet: 1 while facing the player
};

static inline float npcRand(uint32_t &s) { s = pcg(s); return (s >> 8) * (1.f / 16777216.f); }

// Ground height under p: march down through the collision world from about knee height.
static inline float npcGround(V3 p, float t) {
  V3 q = p + V3{0, 0.6f, 0};
  for (int k = 0; k < 32; ++k) {
    float d = collideDist(q, t);
    if (d < 0.004f) break;
    q.y -= d;
    if (q.y < p.y - 4.f) return p.y - 4.f;  // a hole or cliff: report a big drop
  }
  return q.y;
}
// Can an NPC stand at p? Not in water, not into a wall (a probe at waist height).
static inline bool npcFree(V3 p, float t) {
  const WorldState &w = gWorld.get();
  if (w.open && terrainH(w.terrain, p.x, p.z) < w.terrain.water + 0.15f) return false;
  return collideDist(p + V3{0, 0.9f, 0}, t) > 0.3f;
}

static inline sycl::event npcTick(sycl::queue &gq, NpcState *states, int n, V3 player, float dt, float t) {
  return gq.parallel_for(sycl::nd_range<1>(32, 32), [=](sycl::nd_item<1> it) {
    int i = int(it.get_global_id(0));
    if (i >= n) return;
    NpcState s = states[i];
    // others, from before this step (reads only: every work-item writes just its own state)
    V3 push{0, 0, 0};
    for (int j = 0; j < n; ++j) {
      if (j == i) continue;
      V3 d = s.pos - states[j].pos; d.y = 0.f;
      float l2 = dot(d, d);
      if (l2 < 1.f && l2 > 1e-6f) push = push + d * ((1.f - sycl::sqrt(l2)) / sycl::sqrt(l2));
    }
    V3 toP = player - s.pos; toP.y = 0.f;
    float pd = len(toP);
    auto turnTo = [&](V3 dir, float rate) {
      float want = sycl::atan2(dir.x, dir.z), d = want - s.yaw;
      while (d > 3.14159265f) d -= 6.2831853f;
      while (d < -3.14159265f) d += 6.2831853f;
      s.yaw += d * sycl::fmin(1.f, dt * rate);
    };
    auto newTarget = [&]() {
      for (int k = 0; k < 6; ++k) {
        float a = 6.2831853f * npcRand(s.rng), r = s.radius * sycl::sqrt(npcRand(s.rng));
        V3 c = s.home + V3{sycl::cos(a) * r, 0, sycl::sin(a) * r};
        c.y = npcGround(V3{c.x, s.pos.y + 2.f, c.z}, t);
        if (npcFree(c, t) && sycl::fabs(c.y - s.pos.y) < 6.f) { s.target = c; return; }
      }
      s.target = s.pos;
    };
    float want = 0.f;
    V3 dir{0, 0, 0};
    // someone close by: stop and look at them for a while
    if (pd < 2.2f && pd > 0.05f) {
      if (!s.greet) { s.greet = 1; s.wait = sycl::fmax(s.wait, 2.f + 3.f * npcRand(s.rng)); }
      turnTo(toP, 4.f);
    } else if (s.greet && pd > 3.f) {
      s.greet = 0;
    }
    if (s.wait > 0.f) {
      s.wait -= dt;
      if (s.wait <= 0.f && !s.greet) newTarget();
    } else {
      dir = s.target - s.pos; dir.y = 0.f;
      float dist = len(dir);
      if (dist < 0.4f) {
        s.wait = 1.5f + 6.f * npcRand(s.rng);  // arrived: stand around
      } else {
        dir = dir * (1.f / dist);
        // steer: straight if free, else the first free direction turning either way
        const float ang[5] = {0.f, 0.6f, -0.6f, 1.3f, -1.3f};
        bool ok = false;
        for (int k = 0; k < 5 && !ok; ++k) {
          float ca = sycl::cos(ang[k]), sa = sycl::sin(ang[k]);
          V3 dk{ca * dir.x + sa * dir.z, 0, -sa * dir.x + ca * dir.z};
          V3 ahead = s.pos + dk * 0.7f;
          ahead.y = npcGround(V3{ahead.x, s.pos.y + 0.5f, ahead.z}, t);
          if (npcFree(ahead, t) && ahead.y - s.pos.y < 0.45f && ahead.y - s.pos.y > -1.f) { dir = dk; ok = true; }
        }
        if (!ok) { s.wait = 0.5f + npcRand(s.rng); dir = {0, 0, 0}; }
        else want = s.walkSpeed;
      }
    }
    // ease the speed (no instant starts and stops), separate from the crowd, follow the ground
    s.speed += (want - s.speed) * sycl::fmin(1.f, dt * 4.f);
    V3 vel = dir * s.speed + push * 1.5f;
    V3 np = s.pos + vel * dt;
    np.y = npcGround(V3{np.x, s.pos.y + 0.5f, np.z}, t);
    if (dt > 0.f && npcFree(np, t) && np.y - s.pos.y < 0.5f) s.pos = np;
    else if (dt > 0.f) s.pos.y = npcGround(s.pos + V3{0, 0.5f, 0}, t);
    if (s.speed > 0.2f && !s.greet) turnTo(dir, 6.f);
    states[i] = s;
  });
}

// A group from an "npc" line.
struct NpcGroup { V3 home; int count; float radius; };

class NpcCrowd {
 public:
  NpcCrowd(sycl::queue &q, sycl::queue &gq, const std::vector<NpcGroup> &groups, const std::function<float(float, float)> &ground,
           uint32_t seed)
      : q_(q), gq_(gq) {
    std::vector<NpcState> init;
    uint32_t r = seed * 747796405u + 1u;
    auto rnd = [&]() { r = r * 747796405u + 2891336453u; return float((r >> 8) & 0xffffff) / 16777216.f; };
    for (const NpcGroup &g : groups)
      for (int k = 0; k < g.count && int(init.size()) < kMaxNpcs; ++k) {
        NpcState s{};
        float a = 6.2831853f * rnd(), d = g.radius * std::sqrt(rnd()) * 0.8f;
        s.pos = g.home + V3{std::cos(a) * d, 0, std::sin(a) * d};
        s.pos.y = ground ? ground(s.pos.x, s.pos.z) : g.home.y;
        s.home = g.home; s.home.y = s.pos.y; s.radius = g.radius;
        s.target = s.pos; s.wait = 4.f * rnd();
        s.yaw = 6.2831853f * rnd();
        s.rng = uint32_t(rnd() * 4294967040.f) | 1u;
        Npc npc;
        npc.params = randomCharacter((seed + 7919u * uint32_t(init.size() + 1)) * 2654435761u);
        s.walkSpeed = 1.1f + 0.35f * rnd() - 0.25f * std::fmax(npc.params.age - 55.f, 0.f) / 25.f;
        npc.anim.yaw = s.yaw;
        npc.anim.time = 10.f * rnd();  // breathing and blinking out of step
        npcs_.push_back(std::move(npc));
        init.push_back(s);
      }
    n_ = int(init.size());
    if (!n_) return;
    dev_ = sycl::malloc_device<NpcState>(n_, gq_);
    host_ = sycl::malloc_host<NpcState>(n_, gq_);
    gq_.memcpy(dev_, init.data(), sizeof(NpcState) * n_).wait();
    std::copy(init.begin(), init.end(), host_);
    grids_ = sycl::malloc_device<sycl::half>(kGridVoxels * n_, q_);
    upDev_ = sycl::malloc_device<Upload>(1, q_);
    upHost_ = sycl::malloc_host<Upload>(kRing, q_);
    worldHost_ = sycl::malloc_host<WorldPart>(kRing, q_);
  }
  ~NpcCrowd() {
    if (!dev_) return;
    gq_.wait(); q_.wait();
    sycl::free(dev_, gq_); sycl::free(host_, gq_);
    for (void *p : {(void *)grids_, (void *)upDev_, (void *)upHost_, (void *)worldHost_}) sycl::free(p, q_);
  }
  int count() const { return n_; }

  // Move everyone (GPU) and read the states back. dt 0: frozen (paused, customizer).
  void tick(float dt, V3 player, float tAnim) {
    if (!n_) return;
    npcTick(gq_, dev_, n_, player, std::fmin(dt, 0.05f), tAnim);
    gq_.memcpy(host_, dev_, sizeof(NpcState) * n_).wait();
  }

  // Pose the NPCs worth drawing (nearest first), bake them all in one kernel, and
  // hand them to the renderer (gWorld), in order with rendering on q.
  void bake(float dt, V3 cam) {
    if (!n_) return;
    const uint32_t slot = slot_++ % kRing;
    Upload &up = upHost_[slot];
    WorldPart &wp = worldHost_[slot];
    std::vector<std::pair<float, int>> order;
    for (int i = 0; i < n_; ++i) {
      const NpcState &s = host_[i];
      Npc &npc = npcs_[i];
      V3 dir{std::sin(s.yaw), 0, std::cos(s.yaw)};
      npc.anim.update(dt, s.speed, dir, true);
      npc.anim.yaw = s.yaw;  // the GPU turns them (also toward the player)
      float d = len(s.pos - cam);
      if (d < kDrawDist) order.push_back({d, i});
    }
    std::sort(order.begin(), order.end());
    const int m = int(order.size());
    // posing and grid planning are CPU work (~0.1 ms each, mostly placing the face): all cores
    tbb::parallel_for(0, m, [&](int k) {
      auto [d, i] = order[k];
      Npc &npc = npcs_[i];
      buildCharacter(npc.params, npc.anim, npc.pose);
      // grid detail falls off with distance: 6 mm up close, about one voxel per pixel further out
      float voxel = PVC_CHAR_VOXEL * std::fmin(std::fmax(d / 3.f, 1.f), 6.f);
      CharGridPlan g = planCharGrid(npc.pose, voxel, up.bounds + k * kMaxCharPrims, kGridVoxels);
      std::copy(npc.pose.prims, npc.pose.prims + npc.pose.count, up.prims + k * kMaxCharPrims);
      up.jobs[k] = {g.lo, g.voxel, g.nx, g.ny, g.nz, npc.pose.count, 0};
      const NpcState &s = host_[i];
      wp.chars[k] = charSDF(g, npc.pose, npc.params, s.yaw, s.pos, true, grids_ + size_t(k) * kGridVoxels,
                            upDev_->prims + k * kMaxCharPrims, upDev_->bounds + k * kMaxCharPrims);
    });
    long total = 0;
    V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (int k = 0; k < m; ++k) {
      up.jobs[k].start = total;
      total += long(up.jobs[k].nx) * up.jobs[k].ny * up.jobs[k].nz;
      V3 p = host_[order[k].second].pos;
      lo = vmin(lo, p); hi = vmax(hi, p + V3{0, 2.2f, 0});
    }
    wp.nb = NpcBound{};
    wp.nb.n = m;
    if (m) {
      wp.nb.c = (lo + hi) * 0.5f;
      wp.nb.r = len(hi - lo) * 0.5f + 1.2f;  // + a body's reach around its feet..head line
      q_.memcpy(upDev_, &up, sizeof(Upload));
      // one launch over every NPC's voxels (work-item -> NPC by its voxel range)
      const Upload *u = upDev_; sycl::half *grids = grids_;
      const size_t wg = 256, global = (size_t(total) + wg - 1) / wg * wg;
      q_.parallel_for(sycl::nd_range<1>(global, wg), [=](sycl::nd_item<1> it) {
        long id = long(it.get_global_id(0));
        if (id >= total) return;
        int k = 0;
        while (k + 1 < m && u->jobs[k + 1].start <= id) ++k;
        const Job j = u->jobs[k];
        long v = id - j.start;
        int x = int(v % j.nx), y = int((v / j.nx) % j.ny), z = int(v / (long(j.nx) * j.ny));
        grids[size_t(k) * kGridVoxels + size_t(v)] =
            charBakeVoxel(u->prims + k * kMaxCharPrims, u->bounds + k * kMaxCharPrims, j.count, j.lo + V3{float(x), float(y), float(z)} * j.voxel);
      });
    }
    // npcBound and npcs[] are adjacent in WorldState: one copy
    q_.memcpy(gWorld, &wp, sizeof(NpcBound) + sizeof(CharacterSDF) * m, offsetof(WorldState, npcBound));
    lastVoxels_ = total; drawn_ = m;
  }
  long lastVoxels() const { return lastVoxels_; }
  int drawn() const { return drawn_; }

 private:
  static constexpr float kDrawDist = 120.f;
  static constexpr size_t kGridVoxels = size_t(4) << 20;  // per NPC (8 MB of fp16)
  static constexpr int kRing = 8;                          // host copies stay alive until their async uploads have run
  struct Job { V3 lo; float voxel; int nx, ny, nz, count; long start; };
  struct Upload { CharPrim prims[kMaxNpcs * kMaxCharPrims]; sycl::float4 bounds[kMaxNpcs * kMaxCharPrims]; Job jobs[kMaxNpcs]; };
  struct WorldPart { NpcBound nb; CharacterSDF chars[kMaxNpcs]; };
  static_assert(offsetof(WorldState, npcs) - offsetof(WorldState, npcBound) == offsetof(WorldPart, chars), "WorldPart must match WorldState");
  struct Npc {
    CharacterParams params;
    CharacterAnim anim;
    CharPose pose;
  };
  sycl::queue &q_, &gq_;
  std::vector<Npc> npcs_;
  NpcState *dev_ = nullptr, *host_ = nullptr;
  sycl::half *grids_ = nullptr;
  Upload *upDev_ = nullptr, *upHost_ = nullptr;
  WorldPart *worldHost_ = nullptr;
  int n_ = 0;
  uint32_t slot_ = 0;
  long lastVoxels_ = 0;
  int drawn_ = 0;
};
