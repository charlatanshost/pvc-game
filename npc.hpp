// NPCs: groups of random people ("npc" lines in scene files) who wander around
// a spot, stop and face the player when they come close, and idle in between.
// They keep a daily routine: out from their wake hour, gathering near the middle
// of their green in the evening, home at bedtime: to the porch of their house
// ("house" lines; two or so to a house), in through the doorway and out of sight
// for the night, and out the same way in the morning. Without a house nearby
// they use a spot on the edge of the green and vanish there when nobody's
// looking. Press E near one to talk (npcSay).
// Their needs (errand.hpp) change the routine: the sick keep close to their door and
// move slowly; a friend visiting someone walks over to them, and the two stand and
// talk (setNeeds). A friend calling on the player can come inside and sit on one of their
// chairs a while (setGuest).
//
// Split between CPU and GPU:
// - The routine is a script on the CPU (NpcBrain, NpcCrowd::think): schedule,
//   targets, doors, greeting and talking. Branchy decisions for a few NPCs.
// - Walking runs on the GPU (npcWalk), one work-item per NPC, because it needs the
//   collision world, which lives there (terrain, rocks, trees, props): they follow
//   the ground, steer around obstacles and each other, and keep out of the water.
//   It also checks each new target and reports back (NpcBody::targetOk, blocked).
// - The way there: a walk grid around the village (walkgrid.hpp, built once on the
//   GPU) is searched on the CPU for each new target; the GPU walks the path's
//   waypoints one after another.
// The host reads the bodies back every frame, poses each NPC (character.hpp), and
// the GPU bakes the poses into distance grids, coarser with distance.
#pragma once
#include "character.hpp"
#include "game.hpp"
#include "dialogue.hpp"
#include "walkgrid.hpp"
#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <tbb/parallel_for.h>

// What the brain tells the body each frame (host -> GPU).
enum { kNpcStand = 0, kNpcWalk = 1, kNpcAppear = 2, kNpcHidden = 3 };
struct NpcCmd {
  V3 target; int mode;        // mode: stand, walk to target, appear at target (teleport), hidden (indoors)
  V3 face; int faceOn;        // turn toward face (the player) while standing
  float walkSpeed; uint32_t serial; int _p[2];  // serial: changes with every new target, so the GPU checks it once
};
// The body, moved on the GPU (GPU -> host every frame).
struct NpcBody {
  V3 pos; float yaw;          // feet, facing (camera convention: atan2(dir.x, dir.z))
  V3 target; float speed;     // target as checked (y on the ground); current speed (m/s)
  uint32_t serial; int targetOk, blocked, hidden;  // last target checked; reachable spot?; no free step this frame; indoors
};

static inline float npcRand(uint32_t &s) { s = pcg(s); return (s >> 8) * (1.f / 16777216.f); }

static inline sycl::event npcWalk(sycl::queue &gq, NpcBody *bodies, const NpcCmd *cmds, int n, float dt, float t) {
  const size_t all = size_t((n + 31) / 32 * 32);  // (every villager: 32 to a group; it was one group of 32, and from the second village on the rest never moved)
  return gq.parallel_for(sycl::nd_range<1>(sycl::max(all, size_t(32)), 32), [=](sycl::nd_item<1> it) {
    int i = int(it.get_global_id(0));
    if (i >= n) return;
    NpcBody s = bodies[i];
    const NpcCmd c = cmds[i];
    s.hidden = c.mode == kNpcHidden;
    if (s.hidden) { s.speed = 0.f; bodies[i] = s; return; }
    if (c.serial != s.serial) {  // a new target: put it on the ground and check that one can stand there
      s.serial = c.serial;
      s.target = c.target;
      s.target.y = npcGround(V3{c.target.x, c.target.y + 1.f, c.target.z}, t);  // (from under low tree crowns: not onto them)
      s.targetOk = npcFree(s.target, t) && sycl::fabs(s.target.y - s.pos.y) < 6.f;
    }
    if (c.mode == kNpcAppear) {  // (facing what they look at, if anything)
      s.pos = s.target; s.speed = 0.f;
      V3 f = c.face - s.pos;
      if (c.faceOn && f.x * f.x + f.z * f.z > 0.01f) s.yaw = sycl::atan2(f.x, f.z);
    }
    // others, from before this step (reads only: every work-item writes just its own body)
    V3 push{0, 0, 0};
    for (int j = 0; j < n; ++j) {
      if (j == i || bodies[j].hidden) continue;
      V3 d = s.pos - bodies[j].pos; d.y = 0.f;
      float l2 = dot(d, d);
      if (l2 < 1.f && l2 > 1e-6f) push = push + d * ((1.f - sycl::sqrt(l2)) / sycl::sqrt(l2));
    }
    auto turnTo = [&](V3 dir, float rate) {
      float want = sycl::atan2(dir.x, dir.z), d = want - s.yaw;
      while (d > 3.14159265f) d -= 6.2831853f;
      while (d < -3.14159265f) d += 6.2831853f;
      s.yaw += d * sycl::fmin(1.f, dt * rate);
    };
    float want = 0.f;
    V3 dir{0, 0, 0};
    s.blocked = 0;
    if (c.mode == kNpcWalk && s.targetOk) {
      dir = s.target - s.pos; dir.y = 0.f;
      float dist = len(dir);
      if (dist > 0.3f) {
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
        if (ok) want = c.walkSpeed;
        else { s.blocked = 1; dir = {0, 0, 0}; }
      } else dir = {0, 0, 0};
    }
    if (c.faceOn) { V3 f = c.face - s.pos; f.y = 0.f; if (dot(f, f) > 0.01f) turnTo(f, 4.f); }
    // ease the speed (no instant starts and stops), separate from the crowd, follow the ground
    s.speed += (want - s.speed) * sycl::fmin(1.f, dt * 4.f);
    V3 vel = dir * s.speed + push * 1.5f;
    V3 np = s.pos + vel * dt;
    np.y = npcGround(V3{np.x, s.pos.y + 0.5f, np.z}, t);
    if (dt > 0.f && npcFree(np, t) && np.y - s.pos.y < 0.5f) s.pos = np;
    else if (dt > 0.f) s.pos.y = npcGround(s.pos + V3{0, 0.5f, 0}, t);
    if (s.speed > 0.2f && !c.faceOn && dot(dir, dir) > 0.f) turnTo(dir, 6.f);
    bodies[i] = s;
  });
}

// The routine, on the CPU: one per NPC.
enum { kNpcOut = 0, kNpcGoingHome = 1, kNpcIndoors = 2, kNpcEntering = 3, kNpcLeaving = 4, kNpcHome = 5 };
constexpr float kHomeEvening = 1.5f;  // hours at home after going in at bedtime (sitting at the table), then to bed
// A seat in a villager's house (main.cpp: its furniture): where to sit and a spot beside it to sit down from.
struct HomeSeat { V3 near, seat; float yaw, seatH; };
constexpr float kNpcHideDist = 25.f;  // they go in and come out only this far from the camera (no popping in view)
struct NpcBrain {
  V3 home; float radius;      // wanders within radius of home
  V3 door; bool doorOk;       // their porch, or without a house a spot on the edge of the green (tried until reachable)
  int house = -1;             // their house (NpcHome index), -1: none
  V3 inside;                  // a spot inside it, past the doorway
  int homeK = 0;              // at home (kNpcHome): 0 walking to beside their seat, 1 to the seat, 2 seated
  float wake, bed;            // hours they come out and go in
  float walkSpeed;
  int phase = kNpcOut;
  float wait = 0.f;           // standing for this long
  bool greet = false;         // has stopped for the player this visit
  bool farWave = false;       // has seen you from across the way this time (a wave, a blown kiss, or not)
  int fails = 0;              // targets in a row that couldn't be reached
  V3 target; uint32_t serial = 0;
  uint32_t rng;
  bool ailing = false;        // ill: stays by the door, walks slowly (errand.hpp needs)
  int visit = -1;             // spending the day with this villager
  bool calling = false;       // calling on the player: standing about on their porch (callAt)
  V3 callAt{};
  // a guest in the player's house (setGuest): the way in (outside the door, inside it, beside
  // the chair, the seat), walked straight; then seated, facing guestYaw. Leaving: back the same way.
  bool guest = false, guestOut = false, seated = false;
  V3 guestWay[8], guestSeat; int guestK = 0, guestN = 0; float guestYaw = 0.f, guestSeatH = 0.49f;
  // out for a walk with the player (setCompanion): a spot beside and a little behind them,
  // walked to (jogging, to keep up) whenever the player has moved on from it
  bool companion = false, compRight = false; float compStuck = 0.f, compGap = 1.3f;  // (gap: how far beside you; hand in hand, close)
  // work (setJob): a few spots to work at in turn during working hours, each with a point to face
  int work = kWorkNone;       // the pose at work (character.hpp)
  float workFrom = 0.f, workTo = 0.f;
  V3 workSpot[4], workFace[4]; int nWork = 0, workK = 0;
  bool workNow = false;       // working hours, and free to work (not ill, nobody to visit)
  bool toWork = false;        // the target is a work spot
  bool toPump = false;        // the target is a spot by their green's pump (setPump): they linger there, facing it
  bool atWork = false;        // standing at it, working
  bool gatherSpot = false;    // the target is a spot in a gathering's ring
  V3 dateSpot, dateFace; float dateUntil = -1.f;  // a time and place to be (setDate: a sweetheart by the fire, a wedding)
  bool toDate = false;        // the target is dateSpot
  bool talking = false;
  float progBest = 1e30f, progT = 0.f;  // walking: the closest yet to the target, and for how long no closer
  bool appear = false;                  // (test aid) put them at the target at once
  std::vector<V3> path; int pathK = 0;  // the way to finalTarget (walkgrid.hpp): waypoints, the one being walked to
  V3 finalTarget; bool viaLeg = false;  // heading for a waypoint (or a detour) first, then finalTarget
  bool noRoute = false;                 // the walk grid has no way to finalTarget (or blocked too often on the way)
  int blockedN = 0;                     // times blocked since last arriving anywhere
  int detours = 0;                      // detours tried on the way to this target
  int group = 0;                        // their village (the npc line they came from): its walk grid, gatherings, friends
  // faces (character.hpp kExpr, kGest): the mood's face (setMoodFace), and a reaction over it for a while (react)
  int moodExpr = 0, reactExpr = 0, reactGest = 0; float reactT = 0.f;
  int fond = 0;                         // how well they know the player (errand.hpp friendLevel; 4: your sweetheart): a wave hello from friends
  uint32_t reactRng = 0;                // (its own random numbers: reactions don't change the rest of their day)
  // a day out in another village (setTrip): across their green to the road, along it, a few hours
  // on the other green, and back. trip: 0 none, 1 to the road, 2 on the road there, 3 there,
  // 4 to the road home, 5 on the road home, 6 across their own green
  int trip = 0, tripTo = -1; float tripFrom = 0.f, tripUntil = 0.f;
  int at = 0;                           // the village whose walk grid they're on (-1: the road between)
  bool onRoad = false; std::vector<V3> road; int roadK = 0; float hopT = 0.f;
  // a market stall (setStall): from..to they stand behind it in village stallAt, facing stallFace
  int stallAt = -1; V3 stallSpot{}, stallFace{}; float stallFrom = 0.f, stallTo = 0.f;
  bool toStall = false, atStall = false;
  bool browse = false; V3 browseAt{};  // looking over a stall at the market (setMarket), facing browseAt
  // the fisher's boat (setBoat): moored at boatHome (bow along boatHomeYaw's +x, scene.hpp shape 23), got into
  // from boatBoard ashore; today's outing (setBoatDay) boatFrom..boatTo out to boatSpot. boatK: 0 ashore,
  // 2 stepping in, 3 rowing out, 4 fishing, 5 rowing back, 6 stepping out (toBoat: walking to boatBoard)
  bool hasBoat = false, toBoat = false, boatDone = false, boatWent = false; V3 boatHome{}, boatBoard{}, boatSpot{};
  float boatHomeYaw = 0.f, boatFrom = -1.f, boatTo = -1.f, boatFish = 1.f;
  int boatK = 0; float boatT = 0.f, boatYaw = 0.f; V3 boatP{};
  std::vector<V3> boatWay; int boatWk = 0;  // today's way out (lake.hpp: the turns, the last is boatSpot); the next turn
  V3 drawP{}; float drawYaw = 0.f;     // in the boat: where they're drawn (their body waits ashore, hidden)
  bool wading = false;                 // wading out to it, or back (drawn walking)
  // loads (setLoads, character.hpp kCarry): the day's work taken home to their door, the goods to the market
  int load = 0, stallLoad = 0, carry = 0; bool takeHome = false, fishHome = false;  // (fishHome: out of the boat, the catch home next)
  // villagers among themselves (setFriends): off to chat with a friend (meet; meetGo: on the way to
  // them, else waiting for them or talking); meetAt: when they last did (clock_), not again for a while
  int meet = -1; bool meetGo = false; float meetAt = -1e9f;
  bool babe = false;          // a baby in their arms (setBabe), when they've nothing else to carry
  bool actRun = false;        // an activity at a run (setActRun: tag, hide and seek)
  bool gone = false;          // passed on (setGone): hidden, with no day of their own
  int follow = -1;            // a little one keeping near this villager, a parent (setFollow): no chatting, just close by
  bool approach = false;               // coming over to the player (setApproach): stops beside them
  // a spirit (setSpirit): no day of its own; out only when shown, standing at spiritAt (drawn there exactly:
  // over the water, by the stove), turned to the player
  bool spirit = false, spiritShow = false; V3 spiritAt{}; float spiritReach = 0.f;  // (reach: more, or less, than anyone's)
  float faceT = 0.f;                   // turned to the player a moment (a wave from afar, your emote)
  float waveAt = -1e9f;                // (clock_) the last wave from afar
  int cueExpr = 0, cueGest = 0; float cueT = -1.f, cueSecs = 0.f;  // a reaction on its way, in cueT s (playerEmote)
  float gestSync = -1.f;               // the gesture's time, set from outside (catch: in step with yours; -1 its own)
  // something with the player (setActivity): standing at actSpot facing actFace, or sitting there (actSit)
  bool act = false, actSit = false; V3 actSpot{}, actFace{};
  float approachT = 0.f;               // (coming over: time since the way to you was last worked out)
};

// A group from an "npc" line.
struct NpcGroup { V3 home; int count; float radius; std::string name; };  // name: the village's (may be empty)
// Where a guest sits (NpcCrowd::setGuest): the way in and the seat, its height and facing; nVia: points
// between the inside of the door and beside the seat (through each doorway on the way: either side of it)
struct GuestSeat { V3 doorOut, doorIn, near, seat; float yaw, seatH; V3 via[4] = {}; int nVia = 0; };
// A house villagers can live in: the middle of its doorway (on the ground) and the outward direction.
struct NpcHome { V3 door, out; bool mine = false, vacant = false; };  // mine: the player's (nobody lives in it); vacant: empty at the start

// What the figure holds (its props: tools, the lantern), moved from its hands to a glTF model's (to: the
// model's hands, x < 0 and x > 0); each piece goes with the hand it's nearest
inline void propsToHands(CharPose &cp, const V3 to[2]) {
  V3 d[2];
  for (int k = 0; k < 2; ++k) d[k] = to[cp.hand[k].x < cp.hand[1 - k].x ? 0 : 1] - cp.hand[k];
  auto near = [&](V3 p) { return len(p - cp.hand[0]) <= len(p - cp.hand[1]) ? 0 : 1; };
  for (int i = 0; i < cp.count; ++i) {
    CharPrim &c = cp.prims[i];
    const V3 m = d[near(c.a)];
    if (c.type == kPrimRoundCone) c.b = c.b + m;
    c.a = c.a + m;
  }
  cp.lantern = cp.lantern + d[near(cp.lantern)];
  for (int k = 0; k < 2; ++k) cp.hand[k] = cp.hand[k] + d[k];
}

class NpcCrowd {
 public:
  NpcCrowd(sycl::queue &q, sycl::queue &gq, const std::vector<NpcGroup> &groups, const std::function<float(float, float)> &ground,
           uint32_t seed, const std::vector<NpcHome> &homes = {})
      : q_(q), gq_(gq), ground_(ground), seed_(seed), homes_(homes) {
    std::vector<NpcBody> init;
    uint32_t r = seed * 747796405u + 1u;
    auto rnd = [&]() { r = r * 747796405u + 2891336453u; return float((r >> 8) & 0xffffff) / 16777216.f; };
    for (const NpcGroup &g : groups) {
      const int gi = int(&g - groups.data());
      std::vector<std::pair<float, int>> near;  // houses around this green, nearest first
      for (int h = 0; h < int(homes_.size()); ++h) {
        V3 d = homes_[h].door - g.home; d.y = 0.f;
        if (!homes_[h].mine && !homes_[h].vacant && len(d) < g.radius + 25.f) near.push_back({len(d), h});
      }
      std::sort(near.begin(), near.end());
      for (int k = 0; k < g.count && int(init.size()) < kMaxVillagers; ++k) {
        NpcBody s{};
        NpcBrain b{};
        float a = 6.2831853f * rnd(), d = g.radius * std::sqrt(rnd()) * 0.8f;
        s.pos = g.home + V3{std::cos(a) * d, 0, std::sin(a) * d};
        s.pos.y = groundAt(s.pos.x, s.pos.z, g.home.y);
        b.home = g.home; b.home.y = s.pos.y; b.radius = g.radius; b.group = b.at = gi;
        s.target = b.target = s.pos; b.wait = 4.f * rnd();
        s.yaw = 6.2831853f * rnd();
        s.serial = b.serial = 0; s.targetOk = 1;
        b.rng = uint32_t(rnd() * 4294967040.f) | 1u;
        Npc npc;
        npc.params = randomCharacter((seed + 7919u * uint32_t(init.size() + 1)) * 2654435761u);
        // routine: early birds and night owls; the old turn in a little earlier
        b.wake = 5.5f + 3.f * rnd();
        b.bed = 20.f + 3.5f * rnd() - std::fmax(npc.params.age - 50.f, 0.f) / 35.f;
        static const char *kWomen[] = {"Mara", "Elin", "Rosa", "Ida", "Nora", "Hanne", "Lucia", "Greta", "Tova", "Agnes", "Maud", "Signe",
                                       "Liv", "Karin", "Britta", "Selma", "Edda", "Runa", "Hedda", "Malin", "Vera", "Dagny", "Inga", "Tilde"};
        static const char *kMen[] = {"Tomas", "Erik", "Bram", "Olav", "Pieter", "Anton", "Jonas", "Emil", "Hugo", "Leif", "Arne", "Felix",
                                     "Gustav", "Viggo", "Harald", "Sven", "Axel", "Oskar", "Ivar", "Magnus", "Torben", "Rolf", "Casper", "Lars"};
        constexpr int kNames = 24;  // (each; the first 12 as before, so the first villages keep their names)
        const bool woman = npc.params.sex > 0.5f;
        int pickN = int(rnd() * 12.f) % 12;  // (as before: the first 12 first)
        for (int k = 0; k < kNames; ++k) {  // no two with the same name
          const char *nm = (woman ? kWomen : kMen)[k < 12 ? (pickN + k) % 12 : k];
          if (std::none_of(npcs_.begin(), npcs_.end(), [&](const Npc &o) { return o.name == nm; })) { npc.name = nm; break; }
        }
        b.walkSpeed = 1.1f + 0.35f * rnd() - 0.25f * std::fmax(npc.params.age - 55.f, 0.f) / 25.f;
        if (!near.empty()) {
          b.house = near[k % near.size()].second;
          const NpcHome &hm = homes_[b.house];
          b.door = hm.door + hm.out * 1.4f;
          b.door.y = groundAt(b.door.x, b.door.z, b.home.y);
          b.inside = hm.door - hm.out * 1.7f;
          b.inside.y = hm.door.y;
          b.doorOk = false;
        } else pickDoor(b);
        npc.anim.yaw = s.yaw;
        npc.anim.time = 10.f * rnd();  // breathing and blinking out of step
        npcs_.push_back(std::move(npc));
        brains_.push_back(b);
        init.push_back(s);
      }
    }
    n_ = int(init.size());
    if (!n_) return;
    // (room for kMaxVillagers: children are added later, addNpc; kMaxNpcs grids: the nearest drawn)
    dev_ = sycl::malloc_device<NpcBody>(kMaxVillagers, gq_);
    host_ = sycl::malloc_host<NpcBody>(kMaxVillagers, gq_);
    hostNext_ = sycl::malloc_host<NpcBody>(kMaxVillagers, gq_);
    cmdDev_ = sycl::malloc_device<NpcCmd>(kMaxVillagers, gq_);
    cmdHost_ = sycl::malloc_host<NpcCmd>(kMaxVillagers, gq_);
    cmdStage_ = sycl::malloc_host<NpcCmd>(kMaxVillagers, gq_);
    base_ = n_;
    gq_.memcpy(dev_, init.data(), sizeof(NpcBody) * n_).wait();
    std::copy(init.begin(), init.end(), host_);
    std::copy(init.begin(), init.end(), hostNext_);
    for (int i = 0; i < n_; ++i) cmdHost_[i] = NpcCmd{init[i].pos, kNpcStand, init[i].pos, 0, brains_[i].walkSpeed, 0u, {0, 0}};
    walk_.resize(groups.size());
    groups_ = groups;
    if (ground_)  // a walk grid for each village: 256 m round its green (the work spots are within 125 m)
      for (size_t gi = 0; gi < groups.size(); ++gi) {
        const V3 c = groups[gi].home;
        WalkGrid &grid = walk_[gi];
        auto t0 = std::chrono::steady_clock::now();
        grid.build(q_, c.x, c.z, 128.f);
        printf("Walk grid %zu: %dx%d cells of %.1f m, %.0f%% walkable, built in %.0f ms\n", gi, grid.n, grid.n, grid.cell,
               100.f * grid.walkable() / float(grid.n * grid.n), std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count());
        float dx, dz, dr;  // PVC_WALKDUMP=x,z,r: print the walk grid there (test aid)
        if (getenv("PVC_WALKDUMP") && sscanf(getenv("PVC_WALKDUMP"), "%f,%f,%f", &dx, &dz, &dr) == 3 && grid.inside(dx, dz)) grid.dump(dx, dz, dr, c.x, c.z);
      }
    grids_ = sycl::malloc_device<sycl::half>(kGridVoxels * kMaxNpcs, q_);
    upDev_ = sycl::malloc_device<Upload>(1, q_);
    upHost_ = sycl::malloc_host<Upload>(kRing, q_);
    worldHost_ = sycl::malloc_host<WorldPart>(kRing, q_);
  }
  ~NpcCrowd() {
    if (!dev_) return;
    gq_.wait(); q_.wait();
    for (void *p : {(void *)dev_, (void *)host_, (void *)hostNext_, (void *)cmdDev_, (void *)cmdHost_, (void *)cmdStage_}) sycl::free(p, gq_);
    for (void *p : {(void *)grids_, (void *)upDev_, (void *)upHost_, (void *)worldHost_}) sycl::free(p, q_);
  }
  int count() const { return n_; }
  int baseCount() const { return base_; }  // the island's own people (the rest: children added since, addNpc)

  // A newcomer (a child): looks, name, village, house (-1: none), where they appear, their day.
  // Returns their index, or -1 when there's no room (kMaxVillagers).
  int addNpc(const CharacterParams &look, const std::string &name, int group, int house, V3 at, float wake, float bed, float walkSpeed, float yaw = 0.f) {
    if (!dev_ || n_ >= kMaxVillagers || group < 0 || size_t(group) >= groups_.size()) return -1;
    gq_.wait(); q_.wait();
    if (pending_) { readEv_.wait(); std::swap(host_, hostNext_); pending_ = false; }
    const NpcGroup &g = groups_[size_t(group)];
    NpcBody s{}; NpcBrain b{};
    s.pos = at; s.pos.y = groundAt(at.x, at.z, at.y);
    b.home = g.home; b.home.y = groundAt(g.home.x, g.home.z, g.home.y); b.radius = g.radius; b.group = b.at = group;
    s.target = b.target = s.pos; b.wait = 2.f; s.yaw = yaw; s.serial = b.serial = 0; s.targetOk = 1;
    b.rng = talkHash(seed_ + uint32_t(n_) * 0x9E3779B9u) | 1u;
    b.wake = wake; b.bed = bed; b.walkSpeed = walkSpeed;
    if (house >= 0 && size_t(house) < homes_.size()) {
      b.house = house;
      const NpcHome &hm = homes_[size_t(house)];
      b.door = hm.door + hm.out * 1.4f; b.door.y = groundAt(b.door.x, b.door.z, b.home.y);
      b.inside = hm.door - hm.out * 1.7f; b.inside.y = hm.door.y;
      b.doorOk = false;
    } else pickDoor(b);
    Npc npc; npc.name = name; npc.params = npc.summer = look;
    if (winter_) npc.params = winterClothes(look, uint32_t(n_) * 2654435761u + 0x9e3779b9u, false);
    npc.anim.time = float(n_) * 1.7f;
    npcs_.push_back(std::move(npc));
    brains_.push_back(b);
    if (friends_.size() > size_t(n_)) friends_.resize(size_t(n_) + 1);
    const int i = n_++;
    host_[i] = hostNext_[i] = s;
    cmdHost_[i] = NpcCmd{s.pos, kNpcStand, s.pos, 0, walkSpeed, 0u, {0, 0}};
    gq_.memcpy(dev_ + i, &host_[i], sizeof(NpcBody)).wait();
    return i;
  }
  // A child's looks as they grow (keeps winter clothes on in winter)
  void setLook(int i, const CharacterParams &look) {
    if (i < 0 || i >= n_) return;
    Npc &n = npcs_[size_t(i)];
    n.summer = look;
    n.params = winter_ ? winterClothes(look, uint32_t(i) * 2654435761u + 0x9e3779b9u, false) : look;
  }
  void setBabe(int i, bool on) { if (i >= 0 && i < n_) brains_[size_t(i)].babe = on; }
  bool babe(int i) const { return i >= 0 && i < n_ && brains_[size_t(i)].babe; }
  void setGone(int i, bool on) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[size_t(i)]; b.gone = on;
    if (on) { cmdHost_[i].mode = kNpcHidden; b.boatK = 0; b.hasBoat = b.toBoat = false; b.nWork = 0; b.workNow = b.atWork = b.toWork = false; }
  }
  bool gone(int i) const { return i >= 0 && i < n_ && brains_[size_t(i)].gone; }
  // Villager i is a spirit (errand.hpp kSpirits): shown at `at` (drawn exactly there), else hidden
  void setSpirit(int i, bool show, V3 at, float reach = 0.f) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[size_t(i)];
    b.spiritReach = reach;
    b.spirit = true; b.nWork = 0; b.workNow = b.atWork = b.toWork = false; b.hasBoat = b.toBoat = false; b.boatK = 0;
    const bool moved = len(V3{at.x - b.spiritAt.x, 0.f, at.z - b.spiritAt.z}) > 1.5f;
    b.spiritAt = at;
    if (show && (!b.spiritShow || moved)) { setTarget(b, at, false); NpcCmd &c = cmdHost_[i]; c.target = b.target; c.serial = b.serial; c.mode = kNpcAppear; }
    if (!show) cmdHost_[i].mode = kNpcHidden;  // (hidden at once: not only at its next think, which a paused game skips)
    b.spiritShow = show;
  }
  bool spirit(int i) const { return i >= 0 && i < n_ && brains_[size_t(i)].spirit; }
  void setDay(int i, float wake, float bed, float walkSpeed) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[size_t(i)]; b.wake = wake; b.bed = bed; b.walkSpeed = walkSpeed;
  }
  const CharacterParams &look(int i) const { return npcs_[size_t(i)].summer.height > 0.f && winter_ ? npcs_[size_t(i)].summer : npcs_[size_t(i)].params; }
  // Back to the island's own people (a new game, or before a load)
  void truncate(int n) {
    n = std::max(n, base_);
    if (n >= n_) return;
    gq_.wait(); q_.wait();
    if (pending_) { readEv_.wait(); std::swap(host_, hostNext_); pending_ = false; }
    npcs_.resize(size_t(n)); brains_.resize(size_t(n));
    if (friends_.size() > size_t(n)) friends_.resize(size_t(n));
    for (auto &f : friends_) f.erase(std::remove_if(f.begin(), f.end(), [&](int j) { return j >= n; }), f.end());
    for (NpcBrain &b : brains_) {  // (nobody waits on someone who's gone)
      if (b.visit >= n) b.visit = -1;
      if (b.follow >= n) b.follow = -1;
      if (b.meet >= n) b.meet = -1;
    }
    if (helper_ >= n) helper_ = -1;
    meets_.erase(std::remove_if(meets_.begin(), meets_.end(), [&](const std::pair<int, int> &m) { return m.first >= n || m.second >= n; }), meets_.end());
    n_ = n;
  }

  // One step: the brains decide (CPU), the bodies walk (GPU), and the bodies are
  // read back. dt 0: frozen (paused, customizer).
  // hour: time of day; talking: NPC in a conversation with the player (-1 none).
  // Pipelined: this frame uses the walk queued last frame (done long ago: it ran ahead of
  // that frame's render) and queues the next. Waiting for this frame's walk instead meant
  // waiting for the whole previous render queued before it: 14 ms with the GPU then idle
  // while the CPU posed and submitted the next frame (FINDINGS.md).
  // Winter clothes (from the first snow to the thaw): long sleeves or a hoodie, most in a
  // beanie, everyone in a scarf of their own color. Their summer clothes come back after.
  void setWinter(bool on) {
    if (on == winter_) return;
    winter_ = on;
    for (size_t i = 0; i < npcs_.size(); ++i) {
      Npc &n = npcs_[i];
      if (on) { n.summer = n.params; n.params = winterClothes(n.params, uint32_t(i) * 2654435761u + 0x9e3779b9u, false); }
      else n.params = n.summer;
    }
  }
  void tick(float dt, V3 player, V3 cam, float tAnim, float hour, int talking = -1) {
    if (!n_) return;
    if (pending_) { readEv_.wait(); std::swap(host_, hostNext_); pending_ = false; }
    dt = std::fmin(dt, 0.05f);
    clock_ += dt; hour_ = hour; player_ = player;
    if (dt > 0.f)
      for (int i = 0; i < n_; ++i) think(i, dt, player, cam, hour, i == talking);
    std::copy(cmdHost_, cmdHost_ + n_, cmdStage_);  // (the copy runs later: cmdHost_ may change meanwhile)
    gq_.memcpy(cmdDev_, cmdStage_, sizeof(NpcCmd) * n_);
    npcWalk(gq_, dev_, cmdDev_, n_, dt, tAnim);
    readEv_ = gq_.memcpy(hostNext_, dev_, sizeof(NpcBody) * n_);
    pending_ = true;
    for (int i = 0; i < n_; ++i) if (cmdHost_[i].mode == kNpcAppear) cmdHost_[i].mode = kNpcStand;  // once
  }

  // Pose the NPCs worth drawing (nearest first), bake them all in one kernel, and
  // hand them to the renderer (gWorld), in order with rendering on q.
  int testExpr = -1, testGest = kGestNone; float testGestT = 0.f;  // PVC_EXPR (test views): everyone's face and gesture
  V3 lookAt{}; bool lookOn = false;  // set by the owner: where your head is (villagers near by look at you)
  // Villager i is speaking a line for a while (the mouth moves): about 15 characters a second
  void speak(int i, size_t chars) {
    if (i >= 0 && i < n_) npcs_[size_t(i)].anim.talkT = std::fmin(0.6f + float(chars) / 15.f, 7.f);
  }
  void bake(float dt, V3 cam) {
    if (!n_) return;
    const auto tb0 = std::chrono::steady_clock::now();
    const uint32_t slot = slot_++ % kRing;
    Upload &up = upHost_[slot];
    WorldPart &wp = worldHost_[slot];
    std::vector<std::pair<float, int>> order;
    for (int i = 0; i < n_; ++i) {
      const NpcBody &s = host_[i];
      Npc &npc = npcs_[i];
      npc.anim.work = workPose(i);
      const NpcBrain &br = brains_[size_t(i)];
      const bool boat = br.boatK >= 2;  // (in the boat: drawn there, on its thwart; the body waits ashore, hidden)
      npc.anim.sit = br.seated || (boat && !br.wading && (br.boatK != 2 || br.boatT > 0.f) && br.boatK != 6) || (br.boatK == 6 && br.boatT < 0.6f);
      npc.anim.seatH = boat ? 0.23f : br.guestSeatH;
      npc.anim.carry = carrying(i);
      if (dt <= 0.f) npc.anim.sitAmt = npc.anim.sit ? 1.f : 0.f;  // (paused test views: seated at once)
      if (dt <= 0.f) npc.anim.carryAmt = npc.anim.carry ? 1.f : 0.f, npc.anim.carryKind = npc.anim.carry;
      npc.anim.lantern = lanternsOut_ && !s.hidden && !br.spirit && npc.anim.work == kWorkNone && !br.guest && br.phase != kNpcHome;  // after dark, out and about (not indoors as a guest)
      if (dt <= 0.f) npc.anim.lanternAmt = npc.anim.lantern ? 1.f : 0.f;           // (paused test views: in hand at once)
      V3 dir{std::sin(s.yaw), 0, std::cos(s.yaw)};
      if (br.wading) dir = V3{std::sin(br.drawYaw), 0.f, std::cos(br.drawYaw)};
      npc.anim.expr = br.reactT > 0.f ? br.reactExpr : br.moodExpr;
      npc.anim.gesture = br.reactT > 0.f && !br.wading && br.boatK < 2 ? br.reactGest : kGestNone;
      if (testExpr >= 0) { npc.anim.expr = testExpr; npc.anim.gesture = testGest; }
      {  // the eyes: on you while you talk, or if you're close and in front of them; else about
        npc.anim.look = false;
        if (lookOn && !s.hidden && br.boatK < 2) {
          const float cy = std::cos(s.yaw), sy = std::sin(s.yaw);
          V3 hl = npc.pose.headR > 0.f ? npc.pose.head : V3{0.f, 0.92f * npc.params.height, 0.f};
          const V3 hw = s.pos + V3{cy * hl.x + sy * hl.z, hl.y, -sy * hl.x + cy * hl.z};
          const V3 d = lookAt - hw;
          const float lx = cy * d.x - sy * d.z, lz = sy * d.x + cy * d.z, dist = len(d);
          const float ax = std::atan2(lx, lz), ay = std::atan2(d.y, std::hypot(lx, lz)) + npc.pose.headPitch;  // (a nodding head: the eyes make up for it)
          if (dist < 7.f && std::fabs(ax) < 1.f && (br.talking || dist < 3.5f)) { npc.anim.look = true; npc.anim.lookX = ax; npc.anim.lookY = ay; }
        }
      }
      npc.anim.update(dt, br.wading ? kWadeSpeed : s.speed, dir, true);
      if (dt <= 0.f) { npc.anim.snap(); if (testExpr >= 0) npc.anim.gestT = testGestT; }  // (paused test views: the face and gesture at once)
      if (br.gestSync >= 0.f) npc.anim.gestT = br.gestSync;  // (in step with the player's)
      npc.anim.yaw = s.yaw;  // the GPU turns them (also toward the player)
      float d = len((boat ? br.drawP : s.pos) - cam);
      if (d < kDrawDist && (!s.hidden || boat)) order.push_back({d, i});
    }
    std::sort(order.begin(), order.end());
    const auto tb1 = std::chrono::steady_clock::now();
    const int m = std::min(int(order.size()), kMaxNpcs);  // (the nearest: room for kMaxNpcs grids)
    // far ones posed less often (their place and turn still every frame): every 2nd frame past kLodNear,
    // every 4th past kLodFar, staggered by who they are; never-posed ones and paused test views always
    posedNow_.assign(size_t(n_), 0);
    for (int k = 0; k < m; ++k) {
      auto [d, i] = order[size_t(k)];
      const uint32_t every = !lod_ || d < kLodNear ? 1u : d < kLodFar ? 2u : 4u;
      posedNow_[size_t(i)] = every == 1u || npcs_[size_t(i)].pose.count == 0 || (slot_ + uint32_t(i)) % every == 0u;
    }
    // posing and grid planning are CPU work (~0.1 ms each, mostly placing the face): all cores
    tbb::parallel_for(0, m, [&](int k) {
      auto [d, i] = order[k];
      Npc &npc = npcs_[i];
      if (posedNow_[size_t(i)]) buildCharacter(npc.params, npc.anim, npc.pose);
      const bool human = size_t(i) < humanOf_.size() && humanOf_[size_t(i)];  // a MakeHuman body (main.cpp): the figure keeps only what's in hand
      int props = -1;
      CharPose &bp = human ? propPose_[size_t(k)] : npc.pose;
      if (human) {
        bp.count = 0;
        for (int pi = 0; pi < npc.pose.count; ++pi) {
          const int pt = npc.pose.prims[pi].part & 0xff;
          if (pt >= kPartWood && pt <= kPartLeaf && !(npc.pose.prims[pi].part >> 16)) bp.prims[bp.count++] = npc.pose.prims[pi];
        }
        props = bp.count;
        bp.hand[0] = npc.pose.hand[0]; bp.hand[1] = npc.pose.hand[1]; bp.lantern = npc.pose.lantern;
        if (props && size_t(i) < handOn_.size() && handOn_[size_t(i)]) propsToHands(bp, &handTo_[2 * size_t(i)]);  // (a glTF body: to its hands)
        if (!props) {  // (nothing in hand: a speck under the feet, its grid never marched)
          CharPrim &c = bp.prims[bp.count++];
          c = CharPrim{}; c.type = kPrimSphere; c.part = kPartWood; c.a = V3{0, -0.5f, 0}; c.ra = 0.005f; c.split = 1e9f;
        }
      }
      // grid detail falls off with distance: 6 mm up close, about one voxel per pixel further out
      float voxel = PVC_CHAR_VOXEL * std::fmin(std::fmax(d / 3.f, 1.f), 6.f);
      CharGridPlan g = planCharGrid(bp, voxel, up.bounds + k * kMaxCharPrims, kGridVoxels);
      std::copy(bp.prims, bp.prims + bp.count, up.prims + k * kMaxCharPrims);
      up.jobs[k] = {g.lo, g.voxel, g.nx, g.ny, g.nz, bp.count, 0};
      const NpcBody &s = host_[i];
      // sitting: drawn sliding onto the seat (the body stops short of it) and turned to face out
      V3 at = s.pos; float yaw = s.yaw;
      if (brains_[size_t(i)].boatK >= 2) { at = brains_[size_t(i)].drawP; yaw = brains_[size_t(i)].drawYaw; }
      else if (brains_[size_t(i)].spirit) at = brains_[size_t(i)].spiritAt;  // (over the water, by the stove: just there)
      else if (npc.anim.sitAmt > 0.f) {
        const NpcBrain &br = brains_[size_t(i)];
        const float a = npc.anim.sitAmt;
        at = at + (V3{br.guestSeat.x, s.pos.y, br.guestSeat.z} - at) * std::fmin(a * 1.5f, 1.f);
        yaw = s.yaw + std::remainder(br.guestYaw - s.yaw, 6.2831853f) * std::fmin(a * 1.5f, 1.f);
      }
      wp.chars[k] = charSDF(g, bp, npc.params, yaw, at, true, grids_ + size_t(k) * kGridVoxels,
                            upDev_->prims + k * kMaxCharPrims, upDev_->bounds + k * kMaxCharPrims);
      if (props == 0) { wp.chars[k].lo = V3{0, -0.5f, 0}; wp.chars[k].hi = wp.chars[k].lo; }  // (never met: a zero bounding sphere)
      // motion vectors: where this NPC (not this slot: slots are re-sorted every frame) was last
      // frame, if it was drawn then and didn't jump (appearing at a door, a teleport)
      CharacterSDF &c = wp.chars[k];
      Npc &n = npc;
      if (n.lastBake == slot_ - 1 && len(n.lastPos - c.pos) < 2.f) { c.prevPos = n.lastPos; c.prevCosY = n.lastCos; c.prevSinY = n.lastSin; }
      n.lastBake = slot_; n.lastPos = c.pos; n.lastCos = c.cosY; n.lastSin = c.sinY;
    });
    const auto tb2 = std::chrono::steady_clock::now();
    lanterns_.clear();  // the lit lanterns in hand, nearest first: their flames in the world
    for (int k = 0; k < m; ++k) {
      const int i = order[k].second;
      const CharPose &cp = npcs_[size_t(i)].pose; const CharacterSDF &c = wp.chars[k];
      if (!cp.lanternLit) continue;
      const V3 lq = human(i) ? propPose_[size_t(k)].lantern : cp.lantern;  // (a body's: moved to its hands, if a glTF one)
      lanterns_.push_back(c.pos + V3{c.cosY * lq.x + c.sinY * lq.z, lq.y, -c.sinY * lq.x + c.cosY * lq.z});
    }
    long total = 0;
    V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (int k = 0; k < m; ++k) {  // each NPC's voxels start on a work-group boundary (no group spans two NPCs)
      up.jobs[k].start = total;
      total += (long(up.jobs[k].nx) * up.jobs[k].ny * up.jobs[k].nz + kCharBakeWG - 1) / kCharBakeWG * kCharBakeWG;
      const V3 p = wp.chars[k].pos;  // (where they're drawn: in a boat, not their body ashore; its oars and rod reach 2 m out)
      const float o = brains_[size_t(order[k].second)].boatK >= 2 ? 1.2f : 0.f;
      lo = vmin(lo, p - V3{o, 0.f, o}); hi = vmax(hi, p + V3{o, 2.2f, o});
    }
    wp.nb = NpcBound{};
    wp.nb.n = m;
    if (m) {
      wp.nb.c = (lo + hi) * 0.5f;
      wp.nb.r = len(hi - lo) * 0.5f + 1.2f;  // + a body's reach around its feet..head line
      q_.memcpy(upDev_, &up, sizeof(Upload));
      // one launch over every NPC's voxels (work-item -> NPC by its voxel range)
      const Upload *u = upDev_; sycl::half *grids = grids_;
      // work-groups of 256 consecutive voxels (a few rows of one NPC), each culling its primitive list first
      lastEv_ = q_.submit([&](sycl::handler &h) {
        sycl::local_accessor<int, 1> list(kCharBakeWG, h);
        h.parallel_for(sycl::nd_range<1>(size_t(total), kCharBakeWG), [=](sycl::nd_item<1> it) {
          long id = long(it.get_global_id(0));
          int k = 0;
          while (k + 1 < m && u->jobs[k + 1].start <= id) ++k;
          const Job j = u->jobs[k];
          long v = id - j.start;
          const bool valid = v < long(j.nx) * j.ny * j.nz;
          int x = int(v % j.nx), y = int((v / j.nx) % j.ny), z = int(v / (long(j.nx) * j.ny));
          const V3 q = j.lo + V3{float(x), float(y), float(z)} * j.voxel;
          const CharPrim *pr = u->prims + k * kMaxCharPrims;
          const sycl::float4 *bd = u->bounds + k * kMaxCharPrims;
          int *l = list.get_multi_ptr<sycl::access::decorated::no>().get();
          int n = charCullGroup(it.get_group(), int(it.get_local_linear_id()), q, valid, pr, bd, j.count, l);
          if (valid) grids[size_t(k) * kGridVoxels + size_t(v)] = charBakeVoxelList(pr, bd, l, n, q);
        });
      });
    }
    // npcBound and npcs[] are adjacent in WorldState: one copy
    q_.memcpy(gWorld, &wp, sizeof(NpcBound) + sizeof(CharacterSDF) * m, offsetof(WorldState, npcBound));
    lastVoxels_ = total; drawn_ = m;
    {
      const auto tb3 = std::chrono::steady_clock::now();
      static double a = 0, b = 0, c = 0; static int nf = 0;
      a += std::chrono::duration<double, std::milli>(tb1 - tb0).count(); b += std::chrono::duration<double, std::milli>(tb2 - tb1).count();
      c += std::chrono::duration<double, std::milli>(tb3 - tb2).count();
      if (getenv("PVC_PROFILE") && ++nf % 120 == 0) { printf("  crowd bake: anim %.2f | pose+plan %.2f | upload+launch %.2f ms; %d of %d drawn posed this frame (LOD)\n", a / 120, b / 120, c / 120, int(std::count(posedNow_.begin(), posedNow_.end(), 1)), m); a = b = c = 0; }
    }
    drawnIdx_.resize(size_t(m));
    for (int k = 0; k < m; ++k) drawnIdx_[size_t(k)] = order[size_t(k)].second;
  }
  // After dark everyone out carries a lantern (not while working); lanterns(): the lit ones
  // drawn last bake, nearest the camera first.
  void setLanterns(bool on) { lanternsOut_ = on; }
  const std::vector<V3> &lanterns() const { return lanterns_; }
  long lastVoxels() const { return lastVoxels_; }
  sycl::event lastEvent() const { return lastEv_; }  // the last batched bake (for GPU timing)
  const NpcBody &body(int i) const { return host_[i]; }
  const NpcBrain &brain(int i) const { return brains_[i]; }
  const char *name(int i) const { return npcs_[i].name.c_str(); }
  float age(int i) const { return npcs_[i].params.age; }
  bool woman(int i) const { return npcs_[i].params.sex > 0.5f; }
  int house(int i) const { return i >= 0 && i < n_ ? brains_[size_t(i)].house : -1; }
  // Villager i moves into house h (newlyweds: errand.hpp Village::mover): home there from tonight
  void setHouse(int i, int h) {
    if (i < 0 || i >= n_ || h < 0 || h >= int(homes_.size()) || brains_[size_t(i)].house == h) return;
    NpcBrain &b = brains_[size_t(i)];
    const NpcHome &hm = homes_[size_t(h)];
    b.house = h;
    b.door = hm.door + hm.out * 1.4f;
    b.door.y = groundAt(b.door.x, b.door.z, b.home.y);
    b.inside = hm.door - hm.out * 1.7f;
    b.inside.y = hm.door.y;
    b.doorOk = false;
  }
  const char *trait(int i) const { return npcTrait(uint32_t(traitKind(i))); }
  int traitKind(int i) const {
    if (i >= 0 && size_t(i) < traitOv_.size() && traitOv_[size_t(i)] >= 0) return traitOv_[size_t(i)];  // (a child born here: a nature from their parents)
    return int(talkHash(uint32_t(i) * 7919u + seed_) % 10u);
  }
  void setTrait(int i, int k) { if (i < 0) return; if (traitOv_.size() <= size_t(i)) traitOv_.resize(size_t(i) + 1, -1); traitOv_[size_t(i)] = k; }  // (npcTrait's index: errand.hpp kTrait)
  // the nearest NPC out of doors within maxDist of p (-1: nobody)
  int nearest(V3 p, float maxDist) const {
    int best = -1; float bd = maxDist;
    for (int i = 0; i < n_; ++i) {
      if (host_[i].hidden) continue;
      const bool sp = brains_[size_t(i)].spirit;
      V3 d = (sp ? brains_[size_t(i)].spiritAt : host_[i].pos) - p; d.y *= 0.5f;
      float l = len(d) - (sp ? brains_[size_t(i)].spiritReach : 0.f);  // (a spirit keeps its place: in reach from further off the shore, or only close by the stove)
      if (l < bd) { bd = l; best = i; }
    }
    return best;
  }
  int indoors() const { int k = 0; for (int i = 0; i < n_; ++i) k += brains_[i].phase == kNpcIndoors; return k; }
  // Is anyone in house h at home and awake (lamps lit)? The first 1.5 hours after
  // bedtime, and from an hour before waking until they're out of the door.
  bool lampsOn(int h, float hour) const {
    for (int i = 0; i < n_; ++i) {
      const NpcBrain &b = brains_[i];
      if (b.house != h || b.gone) continue;
      if (b.phase == kNpcHome) return true;  // (up, at the table)
      if (b.phase != kNpcIndoors) continue;
      if (std::fmod(hour - b.bed + 48.f, 24.f) < 1.5f || std::fmod(b.wake - hour + 48.f, 24.f) < 1.f) return true;
    }
    return false;
  }
  int drawn() const { return drawn_; }
  // MakeHuman bodies (main.cpp) for the nearest n drawn: their figures keep only what's in hand
  // which villagers are drawn as MakeHuman bodies (set before bake: their figures keep only what's in hand)
  void setHuman(int i, bool on) {
    if (humanOf_.size() < npcs_.size()) { humanOf_.resize(npcs_.size(), 0); handOn_.resize(npcs_.size(), 0); handTo_.resize(2 * npcs_.size()); }
    humanOf_[size_t(i)] = on; propPose_.resize(size_t(kMaxNpcs));
  }
  void clearHuman() { std::fill(humanOf_.begin(), humanOf_.end(), char(0)); }
  // a glTF body's hands (character space, x < 0 and x > 0), from its last pose: what's in the figure's hands goes there
  // (call after setHuman; safe from several threads for different villagers)
  void setHands(int i, const V3 h[2]) { if (size_t(i) < handOn_.size()) { handTo_[2 * size_t(i)] = h[0]; handTo_[2 * size_t(i) + 1] = h[1]; handOn_[size_t(i)] = 1; } }
  void clearHands(int i) { if (size_t(i) < handOn_.size()) handOn_[size_t(i)] = 0; }
  const CharacterAnim &anim(int i) const { return npcs_[size_t(i)].anim; }
  bool human(int i) const { return size_t(i) < humanOf_.size() && humanOf_[size_t(i)]; }
  bool posedNow(int i) const { return size_t(i) < posedNow_.size() && posedNow_[size_t(i)]; }  // posed this bake (far ones: not every frame)
  void setLod(bool on) { lod_ = on; }
  int drawnIndex(int k) const { return drawnIdx_[size_t(k)]; }  // the villager in drawn slot k (last bake)
  const CharPose &pose(int i) const { return npcs_[size_t(i)].pose; }
  const CharacterParams &params(int i) const { return npcs_[size_t(i)].params; }
  // From the village's needs (errand.hpp): villager i is ill; visits villager `visit` today (-1: nobody).
  void setNeeds(int i, bool ailing, int visit) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[i];
    if (b.visit != visit && b.phase == kNpcOut) b.wait = std::fmin(b.wait, 0.5f);  // off at once
    b.ailing = ailing; b.visit = visit >= 0 && visit < n_ && visit != i && brains_[size_t(visit)].group == b.group ? visit : -1;  // (in their own village)
  }
  // A little one (i) keeps near villager p (-1: on their own again); off at once when p is 3 m away
  void setFollow(int i, int p) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[size_t(i)];
    b.follow = p >= 0 && p < n_ && p != i && brains_[size_t(p)].group == b.group ? p : -1;
    if (b.follow >= 0 && b.phase == kNpcOut && !b.talking && len(host_[b.follow].pos - host_[i].pos) > 3.f) b.wait = std::fmin(b.wait, 0.3f);
  }
  // Villager i calls on the player: stands about near `porch` (nullptr: done, back to the day).
  void setCall(int i, const V3 *porch) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[i];
    if (b.calling != (porch != nullptr) && b.phase == kNpcOut) b.wait = std::fmin(b.wait, 0.5f);  // off at once
    b.calling = porch != nullptr;
    if (porch) b.callAt = *porch;
  }
  // Villager i comes into the player's house and sits on the seat g (nullptr: gets up and leaves,
  // back the way they came). Only someone out and about starts; a new seat while in is ignored.
  // now: already in and seated (test aid; also with the clock paused).
  void setGuest(int i, const GuestSeat *g, bool now = false) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[i];
    if (g && !b.guest && b.phase == kNpcOut) {
      b.guest = true; b.guestOut = b.seated = false;
      int n = 0;
      b.guestWay[n++] = g->doorOut; b.guestWay[n++] = g->doorIn;
      for (int v = 0; v < std::min(g->nVia, 4); ++v) b.guestWay[n++] = g->via[v];
      b.guestWay[n++] = g->near; b.guestWay[n++] = g->seat;
      b.guestSeat = g->seat; b.guestN = n; b.guestK = 0; b.guestYaw = g->yaw; b.guestSeatH = g->seatH; b.wait = 0.f;
      setTarget(b, b.guestWay[0], false);
      if (now) {
        setTarget(b, g->near, false);
        b.guestK = b.guestN; b.seated = b.appear = true;
        cmdHost_[i] = NpcCmd{g->near, kNpcAppear, g->seat + V3{std::sin(g->yaw), 0.f, std::cos(g->yaw)} * 3.f, 1, b.walkSpeed, b.serial, {0, 0}};
      }
    } else if (!g && b.guest && !b.guestOut) {  // the way out: the points passed, in reverse (not the seat)
      const int passed = std::min(b.seated ? b.guestN - 1 : b.guestK, b.guestN - 1);
      if (passed == 0) { b.guest = false; b.wait = 0.5f; return; }  // (not in yet)
      V3 way[7];
      for (int k = 0; k < passed; ++k) way[k] = b.guestWay[passed - 1 - k];
      for (int k = 0; k < passed; ++k) b.guestWay[k] = way[k];
      b.guestN = passed; b.guestK = 0; b.guestOut = true;
      b.wait = b.seated ? 1.f : 0.f;  // (getting up first)
      b.seated = false;
      setTarget(b, b.guestWay[0], false);
    }
  }
  // Villager i comes along with the player on a walk (false: back to their day, from where they are).
  // Only someone out and about (not a guest) starts.
  // now (test aid; also with the clock paused): already at their spot beside the player at `at`.
  void setCompanion(int i, bool on, const V3 *now = nullptr) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[i];
    if (on && !b.companion && b.phase == kNpcOut && !b.guest) {
      b.companion = true; b.compStuck = 0.f; b.wait = 0.f; b.calling = false;
      setTarget(b, host_[i].pos, false);
      if (now) {
        const V3 f = playerFwd_, right{f.z, 0.f, -f.x};
        V3 p = *now - right * 1.3f - f * 0.5f; p.y = groundAt(p.x, p.z, now->y);
        setTarget(b, p, false); b.appear = true;
        cmdHost_[i] = NpcCmd{p, kNpcAppear, p + f * 3.f, 1, b.walkSpeed, b.serial, {0, 0}};
      }
    } else if (!on && b.companion) {
      b.companion = false; b.wait = 1.f + npcRand(b.rng); b.compGap = 1.3f;
      setTarget(b, host_[i].pos, false);
    }
  }
  bool companion(int i) const { return i >= 0 && i < n_ && brains_[i].companion; }
  // hand in hand (close beside you, level with you) or a walk's arm's length; which side of you they're on
  void setCompanionGap(int i, float gap) { if (i >= 0 && i < n_) brains_[i].compGap = gap; }
  bool companionRight(int i) const { return i >= 0 && i < n_ && brains_[i].compRight; }
  // Where the player is heading (unit, horizontal; set each frame while someone walks with them).
  // speed: theirs (m/s); ashore: false while they're in the water (a companion waits on the shore).
  void setPlayerHeading(V3 fwd, bool moving, float speed = 0.f, bool ashore = true) {
    if (moving) playerFwd_ = fwd;
    playerMoving_ = moving; playerSpeed_ = speed; playerAshore_ = ashore;
  }
  bool seated(int i) const { return i >= 0 && i < n_ && brains_[i].seated; }
  bool guest(int i) const { return i >= 0 && i < n_ && brains_[i].guest; }
  // Villager i's work: the pose, the hours (from..to), up to 4 spots to stand at in turn and
  // the point each faces (the water, a tree, along the furrow). n 0: no work.
  void setJob(int i, int pose, float from, float to, const V3 *spots, const V3 *faces, int n) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[i];
    b.work = pose; b.workFrom = from; b.workTo = to; b.nWork = std::min(std::max(n, 0), 4); b.workK = 0;
    for (int k = 0; k < b.nWork; ++k) { b.workSpot[k] = spots[k]; b.workFace[k] = faces[k]; }
    if (b.nWork && getenv("PVC_ATWORK")) startAtWork(i, 0);
  }
  // (test aid, PVC_ATWORK) villager i at work spot k at once, already working (also with the clock paused)
  void startAtWork(int i, int k) {
    NpcBrain &b = brains_[i];
    setTarget(b, b.workSpot[k], false);
    b.workK = k; b.toWork = b.atWork = b.appear = true; b.wait = 25.f + 35.f * npcRand(b.rng);
    cmdHost_[i] = NpcCmd{b.target, kNpcAppear, b.workFace[k], 1, b.walkSpeed, b.serial, {0, 0}};
    CharacterAnim &an = npcs_[i].anim;
    an.workKind = b.work; an.workAmt = 1.f; an.workT = 1.f;  // (mid-swing: the tool shows well in test views)
  }
  // The pose villager i is working in now (kWorkNone: not working, or turned to the player).
  int workPose(int i) const {
    const NpcBrain &b = brains_[i];
    if (b.boatK == 3 || b.boatK == 5) return kWorkRow;  // (in the boat: rowing, or fishing over the stern)
    if (b.boatK == 4) return kWorkFish;
    return b.atWork && b.wait > 0.f && !b.greet && !b.talking ? b.work : kWorkNone;
  }
  bool atWork(int i) const { return brains_[i].atWork; }
  int workKind(int i) const { return brains_[i].work; }  // the pose of their work (kWorkNone: no job)
  V3 workFaceNow(int i) const { const NpcBrain &b = brains_[i]; return b.nWork > 0 ? b.workFace[b.workK] : host_[i].pos; }  // what they work at
  // You lending villager i a hand (-1: nobody): they keep at their work beside you instead of stopping to greet you.
  void setHelper(int i) { helper_ = i; }
  // Faces: the one their mood shows (kExpr), how well they know you (friendLevel), and a reaction
  // (an expression and a gesture, kGest) for secs, over the mood's face
  void setMoodFace(int i, int expr, int fond) {
    if (i < 0 || i >= n_) return;
    brains_[size_t(i)].moodExpr = expr; brains_[size_t(i)].fond = fond;
  }
  void react(int i, int expr, int gest, float secs) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[size_t(i)];
    b.reactExpr = expr; b.reactGest = gest; b.reactT = secs;
  }
  int faceNow(int i) const { const NpcBrain &b = brains_[size_t(i)]; return b.reactT > 0.f ? b.reactExpr : b.moodExpr; }
  int gestureNow(int i) const { const NpcBrain &b = brains_[size_t(i)]; return b.reactT > 0.f ? b.reactGest : kGestNone; }
  // ---- villagers among themselves, and coming to you ----
  // Villager i's friends among the villagers (errand.hpp Village::friendsOf): now and then, out and
  // about, they go over to one who's standing about nearby and the two stop to talk.
  void setFriends(int i, const std::vector<int> &f) {
    if (i < 0 || i >= n_) return;
    if (friends_.size() < size_t(n_)) friends_.resize(size_t(n_));
    friends_[size_t(i)] = f;
  }
  // The chats begun since the last call (main.cpp asks the village how each goes: meetResult)
  void takeMeets(std::vector<std::pair<int, int>> &out) { out.swap(meets_); meets_.clear(); }
  // Who just waved at you (or blew you a kiss), to wave back to (-1: nobody since the last call)
  int takeGreeting() { const int g = greeted_; greeted_ = -1; return g; }
  // How it went: a quarrel (both cross, jabbing fingers, then off their separate ways) or fine (a wave hello)
  void meetResult(int i, int j, bool quarrel) {
    if (i < 0 || j < 0 || i >= n_ || j >= n_) return;
    for (int k : {i, j}) {
      NpcBrain &b = brains_[size_t(k)];
      if (quarrel) { react(k, kExprCross, kGestArgue, 3.f); b.wait = std::fmin(b.wait, 3.4f); }
    }
    if (!quarrel) react(i, kExprHappy, kGestWave, 1.4f);
  }
  bool meeting(int i) const { return i >= 0 && i < n_ && brains_[size_t(i)].meet >= 0; }
  // The friend villager i stands chatting with now (both arrived, close together), -1 none
  int chatPartner(int i) const {
    if (i < 0 || i >= n_) return -1;
    const NpcBrain &b = brains_[size_t(i)];
    const int j = b.meet;
    if (j < 0 || j >= n_ || brains_[size_t(j)].meet != i || b.meetGo || brains_[size_t(j)].meetGo) return -1;
    return len(host_[size_t(j)].pos - host_[size_t(i)].pos) < 2.6f ? j : -1;
  }
  // (test aid) villager i stands at p, waiting there a while
  void placeAt(int i, V3 p) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[size_t(i)];
    p.y = groundAt(p.x, p.z, host_[i].pos.y);
    host_[i].pos = p; setTarget(b, p, false); b.wait = 60.f; b.appear = true;
    cmdHost_[i] = NpcCmd{p, kNpcAppear, p, 0, b.walkSpeed, b.serial, {0, 0}};  // (the GPU copy moves there too)
  }
  // (test aid, PVC_MEET) villager i appears beside j, and the two stop to talk (with the clock running)
  void startMeet(int i, int j) {
    if (i < 0 || j < 0 || i >= n_ || j >= n_ || i == j) return;
    NpcBrain &b = brains_[size_t(i)], &o = brains_[size_t(j)];
    endMeet(i); endMeet(j);
    V3 c = host_[j].pos + V3{1.15f, 0.f, 0.f};
    c.y = groundAt(c.x, c.z, host_[j].pos.y);
    setTarget(b, c, false); b.appear = true; b.wait = 0.f;
    b.meet = j; b.meetGo = true;
    o.meet = i; o.meetGo = false; o.wait = std::fmax(o.wait, 20.f);
  }
  // Is villager i free to come over to you (out and about, not busy with anything)?
  bool isFree(int i) const {
    if (i < 0 || i >= n_) return false;
    const NpcBrain &b = brains_[size_t(i)];
    return !b.gone && b.phase == kNpcOut && !b.talking && !b.atWork && !b.toWork && !b.workNow && !b.trip && !b.guest && !b.companion && !b.calling &&
           !b.atStall && !b.toStall && b.boatK == 0 && !b.toBoat && b.visit < 0 && b.meet < 0 && !b.act && !b.ailing && !b.takeHome && !b.approach;
  }
  // Could villager i come when called (the come hither spell): out, and not at work, a stall, a boat or with
  // someone (a chat with a friend, or a visit, they'd leave for it)
  bool canCome(int i) const {
    if (i < 0 || i >= n_) return false;
    const NpcBrain &b = brains_[size_t(i)];
    return !b.gone && b.phase == kNpcOut && !b.talking && !b.atWork && !b.toWork && !b.workNow && !b.trip && !b.guest && !b.companion && !b.calling &&
           !b.atStall && !b.toStall && b.boatK == 0 && !b.toBoat && !b.act && !b.ailing && !b.takeHome && !b.approach;
  }
  // Villager i comes over to you (false: back to their day)
  void setApproach(int i, bool on) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[size_t(i)];
    if (b.approach == on) return;
    endMeet(i);
    b.approach = on;
    if (on) { b.wait = 0.f; b.greet = false; newTarget(b, false); }
    else b.wait = std::fmin(b.wait, 1.f);
  }
  bool approaching(int i) const { return i >= 0 && i < n_ && brains_[size_t(i)].approach; }
  // ... and has got to you (beside you, facing you)
  bool approached(int i) const {
    if (!approaching(i)) return false;
    V3 d = host_[i].pos - player_; d.y = 0.f;
    return len(d) < 2.2f;
  }
  // Something with the player: villager i goes to `spot` (a step or two) and stands there facing
  // `face`, or sits on the ground there (sit); off: back to their day.
  void setActRun(int i, bool on) { if (i >= 0 && i < n_) brains_[size_t(i)].actRun = on; }  // (an activity at a run: the children's games)
  void setActivity(int i, bool on, V3 spot = {}, V3 face = {}, bool sit = false) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[size_t(i)];
    endMeet(i);
    b.approach = false;
    if (on) {
      b.act = true; b.actSpot = spot; b.actFace = face; b.actSit = sit;
      setTarget(b, spot, false);
      if (sit) {
        V3 f = face - spot; f.y = 0.f;
        b.guestSeat = spot; b.guestYaw = std::atan2(f.x, f.z); b.guestSeatH = 0.02f;
      }
    } else if (b.act) {
      b.act = false; b.actSit = false; b.seated = false; b.guestSeatH = 0.49f; b.gestSync = -1.f; b.actRun = false;
      b.wait = 1.f + npcRand(b.rng);
    }
  }
  // Villager i is to be at spot, facing face, until the hour `until` (a date by the fire, their wedding);
  // on: false, free again. They stay out past bedtime for it, and put work aside.
  void setDate(int i, bool on, V3 spot = {}, V3 face = {}, float until = -1.f) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[size_t(i)];
    if (on) {
      spot.y = groundAt(spot.x, spot.z, b.home.y);
      const bool moved = b.dateUntil < 0.f || len(b.dateSpot - spot) > 0.3f;
      b.dateSpot = spot; b.dateFace = face; b.dateUntil = until;
      if (moved && b.phase == kNpcOut && !b.talking) { b.toDate = false; b.wait = std::fmin(b.wait, 0.5f); }
    } else if (b.dateUntil >= 0.f) {
      b.dateUntil = -1.f;
      if (b.toDate) b.wait = std::fmin(b.wait, 1.f);
    }
  }
  bool dated(int i) const { return i >= 0 && i < n_ && brains_[size_t(i)].dateUntil >= 0.f; }
  // there (standing at the spot)
  bool atDate(int i) const {
    if (!dated(i)) return false;
    V3 d = brains_[size_t(i)].dateSpot - host_[i].pos; d.y = 0.f;
    return len(d) < 0.8f;
  }
  bool inActivity(int i) const { return i >= 0 && i < n_ && brains_[size_t(i)].act; }
  // Villager i's gesture time from outside (a game of catch: in step with yours; < 0: their own)
  void setGestT(int i, float t) { if (i >= 0 && i < n_) brains_[size_t(i)].gestSync = t; }
  // Where villager i's palm is (side 0 left, 1 right) in the world, as last drawn (false: not drawn)
  bool handAt(int i, int side, V3 &p) const {
    if (i < 0 || i >= n_) return false;
    const Npc &n = npcs_[size_t(i)];
    if (n.lastBake + 1 < slot_) return false;
    const V3 h = n.pose.hand[side ? 1 : 0];
    p = n.lastPos + V3{n.lastCos * h.x + n.lastSin * h.z, h.y, -n.lastSin * h.x + n.lastCos * h.z};
    return true;
  }
  // You did something (an emote, expr.hpp kGest) where the villagers can see: those near look over,
  // and those who know you join in or answer it (festive: a gathering on, everyone's game). How many did.
  int playerEmote(int gest, V3 at, bool festive, float reach = 12.f) {  // reach: how far off they see (or hear) it
    int n = 0;
    for (int i = 0; i < n_; ++i) {
      NpcBrain &b = brains_[size_t(i)];
      V3 d = host_[i].pos - at; d.y = 0.f;
      if (b.phase != kNpcOut || host_[i].hidden || len(d) > reach || b.talking || b.boatK >= 2 || b.act || b.companion) continue;
      const float r = npcRand(b.reactRng), dl = 0.25f + 0.6f * npcRand(b.reactRng);
      const bool cross = b.moodExpr == kExprCross, fond = b.fond >= 1 && !cross;
      int e = kExprNeutral, g = kGestNone; float t = 2.f;
      switch (gest) {
        case kGestWave: if (fond || r < 0.5f) { e = kExprHappy; g = fond ? kGestWave : kGestNod; t = 1.8f; } break;
        case kGestCheer: if (fond || festive) { e = kExprLaugh; g = r < 0.5f ? kGestCheer : kGestClap; t = 2.2f; } break;
        case kGestDance:
          if ((b.fond >= 2 || festive) && !cross && !b.atWork && r < 0.8f) { e = kExprLaugh; g = kGestDance; t = 5.f + 2.f * npcRand(b.reactRng); }
          else if (fond || r < 0.4f) { e = kExprHappy; g = r < 0.7f ? kGestClap : kGestLaugh; t = 3.f; }
          break;
        case kGestClap: if (fond) { e = kExprHappy; g = kGestBow; t = 2.f; } break;
        case kGestLaugh: if (fond && r < 0.7f) { e = kExprLaugh; g = kGestLaugh; t = 1.8f; } break;
        case kGestBow: if (fond || r < 0.6f) { e = kExprHappy; g = kGestBow; t = 2.f; } break;
        case kGestShrug: if (fond && r < 0.6f) { e = kExprNeutral; g = kGestShrug; t = 1.8f; } break;
        case kGestKiss:  // a blown kiss: your sweetheart blows one back; friends giggle; the rest are taken aback
          if (b.fond >= 4 && !cross) { e = kExprShy; g = kGestKiss; t = 2.f; }
          else if (b.fond >= 2 && r < 0.6f) { e = kExprShy; g = kGestLaugh; t = 1.6f; }
          else if (r < 0.5f) { e = kExprSurprised; g = kGestNone; t = 1.5f; }
          break;
        case kGestNod: if (fond || r < 0.4f) { e = kExprNeutral; g = kGestNod; t = 1.2f; } break;
        case kGestBeckon: if (fond && r < 0.5f) { e = kExprHappy; g = kGestNod; t = 1.2f; } break;  // (main.cpp: one comes over)
        case kGestArgue:  // a shaken fist: the cross (and some who don't know you) shake one back; the rest are startled
          if (cross || (b.fond == 0 && r < 0.3f)) { e = kExprCross; g = kGestArgue; t = 2.f; }
          else { e = kExprSurprised; g = r < 0.5f ? kGestShrug : kGestNone; t = 1.5f; }
          break;
        case kGestSing:  // a song: friends (and everyone, at a gathering) sing along
          if ((fond || festive) && !cross && !b.atWork && r < 0.75f) { e = kExprHappy; g = kGestSing; t = 6.f + 3.f * npcRand(b.reactRng); }
          break;
        default: break;
      }
      if (b.atWork && g != kGestNone && g != kGestWave && g != kGestNod) g = kGestNone;  // (at work: a look, a wave)
      if (g == kGestNone && e == kExprNeutral) { b.faceT = std::fmax(b.faceT, 1.5f); continue; }  // (a look)
      b.cueExpr = e; b.cueGest = g; b.cueT = dl; b.cueSecs = t;
      ++n;
    }
    return n;
  }
  // At home at their table: 0 no, 1 of an evening, 2 at breakfast (before they wake for the day).
  // villager i's front door (no house: where they are)
  V3 homeDoor(int i) const { const int h = house(i); return h >= 0 && size_t(h) < homes_.size() ? homes_[size_t(h)].door : host_[size_t(i)].pos; }
  int atHome(int i, float hour) const {
    const NpcBrain &b = brains_[i];
    if (b.phase != kNpcHome) return 0;
    return std::fmod(b.wake - hour + 48.f, 24.f) < 1.f ? 2 : 1;
  }
  // The seats in house h, for its residents in turn (the first resident the first seat...).
  void setHomeSeats(int h, const std::vector<HomeSeat> &seats) {
    if (h < 0) return;
    if (int(homeSeats_.size()) <= h) homeSeats_.resize(size_t(h) + 1);
    homeSeats_[size_t(h)] = seats;
  }
  // (test aid, PVC_ATHOME) everyone with a seat at home: seated there now (also with the clock paused)
  void startAtHome() {
    for (int i = 0; i < n_; ++i) {
      const HomeSeat *hs = homeSeat(i);
      if (!hs) continue;
      NpcBrain &b = brains_[i];
      b.phase = kNpcHome; b.homeK = 2; sitDown(b, *hs);
      setTarget(b, hs->near, false); b.appear = true;
      cmdHost_[i] = NpcCmd{hs->near, kNpcAppear, hs->seat + V3{std::sin(hs->yaw), 0.f, std::cos(hs->yaw)} * 3.f, 1, b.walkSpeed, b.serial, {0, 0}};
    }
  }
  // A deck to walk on (a jetty): onto the walk grid (the collision world has it already, gWorld.decks).
  // Would a villager standing at `from` get onto deck e (on a copy of the walk grid with it added)?
  bool deckJoins(const Deck &e, V3 from) const {
    const WalkGrid *w = gridAt(e.c.x, e.c.z);
    if (!w) return true;
    WalkGrid g = *w; g.deck(e);
    return g.reachable(from, e.c);
  }
  // Can a villager of village g walk from a to b? (On its walk grid; off it: yes.)
  bool canWalk(int g, V3 a, V3 b) { return g < 0 || size_t(g) >= walk_.size() || !walk_[size_t(g)].ok() || walk_[size_t(g)].reachable(a, b); }
  void clearDecks() { for (WalkGrid &g : walk_) g.clearDecks(); }
  // House h's door moved (your home, rebuilt): its residents' way in and out, and the walk grids round it
  void setHomeDoor(int h, V3 door, V3 out, float gridR) {
    if (h < 0 || h >= int(homes_.size())) return;
    homes_[size_t(h)].door = door; homes_[size_t(h)].out = out;
    for (int i = 0; i < n_; ++i)
      if (brains_[size_t(i)].house == h) {
        NpcBrain &b = brains_[size_t(i)];
        b.door = door + out * 1.4f; b.door.y = groundAt(b.door.x, b.door.z, b.home.y);
        b.inside = door - out * 1.7f; b.inside.y = door.y;
        b.doorOk = false;
      }
    for (WalkGrid &g : walk_) g.rebuildBox(q_, door.x, door.z, gridR);
  }
  void setYard(const std::vector<WalkGrid::Block> &bs) {  // your yard's solid things
    for (size_t gi = 0; gi < walk_.size(); ++gi) {
      walk_[gi].yard(bs);
      float dx, dz, dr;  // (PVC_WALKDUMP: the grid again with the yard in it)
      if (getenv("PVC_WALKDUMP") && sscanf(getenv("PVC_WALKDUMP"), "%f,%f,%f", &dx, &dz, &dr) == 3 && walk_[gi].inside(dx, dz)) {
        printf("walk grid %zu with your yard:\n", gi); walk_[gi].dump(dx, dz, dr, groups_[gi].home.x, groups_[gi].home.z);
      }
    }
  }
  // Villager i no longer works at `spot` (their jetty's gone: a new game).
  void removeWorkSpot(int i, V3 spot) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[i];
    for (int k = 0; k < b.nWork; ++k)
      if (std::fabs(b.workSpot[k].x - spot.x) < 0.01f && std::fabs(b.workSpot[k].z - spot.z) < 0.01f && b.nWork > 1) {
        for (int m = k; m + 1 < b.nWork; ++m) { b.workSpot[m] = b.workSpot[m + 1]; b.workFace[m] = b.workFace[m + 1]; }
        --b.nWork; b.workK = 0;
        if (b.toWork || b.atWork) { b.wait = 0.f; newTarget(b, false); }  // (on their way there, or at it: off somewhere else)
        return;
      }
  }
  void addDeck(const Deck &e) {
    for (WalkGrid &g : walk_) {
      if (!g.inside(e.c.x, e.c.z)) continue;
      g.deck(e);
      if (getenv("PVC_DECKDUMP")) { printf("walk grid round the deck:\n"); g.dump(e.c.x, e.c.z, 5.f, e.c.x, e.c.z); }  // (test aid)
    }
  }
  // One more place for villager i to work (the end of their jetty), the next one they go to; the last one is
  // replaced if all 4 are taken.
  void addWorkSpot(int i, V3 spot, V3 face) {
    if (i < 0 || i >= n_ || brains_[i].nWork <= 0) return;
    NpcBrain &b = brains_[i];
    const int k = std::min(b.nWork, 3);
    b.workSpot[k] = spot; b.workFace[k] = face; b.nWork = k + 1;
    if (!b.atWork) b.workK = k;  // (the next spell there: a new jetty is tried out at once)
    if (getenv("PVC_ATWORK")) startAtWork(i, k);  // (test views: out on it already)
  }
  // Somewhere not to wander into (the cooking fire, the woodpile): no target within r of p.
  void setAvoid(V3 p, float r) {
    avoid_.push_back({p.x, p.z, r});
    for (WalkGrid &g : walk_) g.block(p, r);
    for (int i = 0; i < n_; ++i) {  // anyone who starts there steps out of it (appears beside it)
      V3 d = host_[i].pos - p; d.y = 0.f;
      if (len(d) >= r) continue;
      d = len(d) > 1e-3f ? norm(d) : V3{1, 0, 0};
      V3 q = p + d * (r + 0.6f);
      q.y = groundAt(q.x, q.z, host_[i].pos.y);
      host_[i].pos = q;
      NpcBrain &b = brains_[i];
      setTarget(b, q, false); b.appear = true;  // (think() keeps the appearance; with the clock paused, the command does)
      cmdHost_[i] = NpcCmd{q, kNpcAppear, q, 0, b.walkSpeed, b.serial, {0, 0}};
    }
  }
  bool workHours(int i) const { return brains_[i].workNow; }
  // A gathering (lantern night, main.cpp): while on, everyone up stays out till `until` (the
  // early sleepers come out again) and mills about 3.5-6 m round their village's c, facing it
  // (c[g]: village g's fire; villages without one don't gather).
  // The roads between villages: the scene's footpaths as a graph (points that meet, or a path's end on
  // another path, join), and the shortest way along them from the node nearest each green to each
  // other green's (roads_[a][b], empty: no way). Villagers walk them straight, node to node.
  void setRoads(const std::vector<std::vector<V3>> &paths) {
    const int G = int(groups_.size());
    roads_.assign(size_t(G), std::vector<std::vector<V3>>(size_t(G)));
    std::vector<V3> node; std::vector<std::vector<std::pair<int, float>>> adj;
    auto add = [&](V3 p) { for (size_t k = 0; k < node.size(); ++k) if (std::hypot(node[k].x - p.x, node[k].z - p.z) < 2.f) return int(k);
                           node.push_back(p); adj.emplace_back(); return int(node.size()) - 1; };
    auto link = [&](int a, int b) { if (a == b) return; const float d = std::hypot(node[size_t(a)].x - node[size_t(b)].x, node[size_t(a)].z - node[size_t(b)].z);
                                    adj[size_t(a)].push_back({b, d}); adj[size_t(b)].push_back({a, d}); };
    std::vector<std::vector<int>> ids;
    for (const auto &pl : paths) { std::vector<int> v; for (const V3 &p : pl) v.push_back(add(p)); for (size_t k = 1; k < v.size(); ++k) link(v[k - 1], v[k]); ids.push_back(v); }
    for (size_t a = 0; a < paths.size(); ++a)  // a path's ends on another path's legs
      for (int e : {ids[a].front(), ids[a].back()})
        for (size_t b = 0; b < paths.size(); ++b) {
          if (a == b) continue;
          for (size_t k = 0; k + 1 < ids[b].size(); ++k) {
            const V3 p = node[size_t(e)], u = node[size_t(ids[b][k])], v = node[size_t(ids[b][k + 1])];
            const float ux = v.x - u.x, uz = v.z - u.z, l2 = std::max(ux * ux + uz * uz, 1e-6f);
            const float t = std::clamp(((p.x - u.x) * ux + (p.z - u.z) * uz) / l2, 0.f, 1.f);
            if (std::hypot(p.x - u.x - ux * t, p.z - u.z - uz * t) < 2.f) { link(e, ids[b][k]); link(e, ids[b][k + 1]); }
          }
        }
    std::vector<int> start(size_t(G), -1);  // the node nearest each green (within 40 m)
    for (int g = 0; g < G; ++g) {
      float bd = 40.f;
      for (size_t k = 0; k < node.size(); ++k) { const float d = std::hypot(node[k].x - groups_[size_t(g)].home.x, node[k].z - groups_[size_t(g)].home.z); if (d < bd) { bd = d; start[size_t(g)] = int(k); } }
    }
    for (int a = 0; a < G; ++a) {
      if (start[size_t(a)] < 0) continue;
      std::vector<float> dist(node.size(), 1e30f); std::vector<int> prev(node.size(), -1);
      std::vector<char> done(node.size(), 0);
      dist[size_t(start[size_t(a)])] = 0.f;
      for (;;) {  // (a few dozen nodes: no heap needed)
        int u = -1; for (size_t k = 0; k < node.size(); ++k) if (!done[k] && dist[k] < 1e29f && (u < 0 || dist[k] < dist[size_t(u)])) u = int(k);
        if (u < 0) break;
        done[size_t(u)] = 1;
        for (auto [v, w] : adj[size_t(u)]) if (dist[size_t(u)] + w < dist[size_t(v)]) { dist[size_t(v)] = dist[size_t(u)] + w; prev[size_t(v)] = u; }
      }
      for (int b = 0; b < G; ++b) {
        if (b == a || start[size_t(b)] < 0 || dist[size_t(start[size_t(b)])] > 1e29f) continue;
        std::vector<V3> r;
        for (int k = start[size_t(b)]; k >= 0; k = prev[size_t(k)]) r.push_back(node[size_t(k)]);
        std::reverse(r.begin(), r.end());
        for (V3 &p : r) p.y = groundAt(p.x, p.z, 0.f);
        roads_[size_t(a)][size_t(b)] = r;
        printf("Road %d -> %d: %zu nodes, %.0f m\n", a, b, r.size(), dist[size_t(start[size_t(b)])]);
      }
    }
  }
  // Villager i spends hours from..until today in village `to` (-1: no trip); taken up when they're out and free.
  void setTrip(int i, int to, float from, float until) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[size_t(i)];
    if (b.trip) return;  // (already on one)
    b.tripTo = to >= 0 && to != b.group && to < int(groups_.size()) ? to : -1; b.tripFrom = from; b.tripUntil = until;
  }
  // Villager i keeps a market stall in village `at` (-1: none) from..to: standing at spot, facing face.
  void setStall(int i, int at, V3 spot, V3 face, float from, float to) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[size_t(i)];
    b.stallAt = at; b.stallSpot = spot; b.stallFace = face; b.stallFrom = from; b.stallTo = to;
    if (at < 0) b.toStall = b.atStall = false;
  }
  // (test aid, PVC_MARKET) villager i at their stall at once (from another village: there for the day)
  void startAtStall(int i) {
    NpcBrain &b = brains_[size_t(i)];
    if (b.stallAt < 0) return;
    if (b.stallAt != b.group) { b.trip = 3; b.tripTo = b.stallAt; b.at = b.stallAt; b.onRoad = false; b.tripUntil = b.stallTo + 0.3f; }
    b.phase = kNpcOut;
    setTarget(b, b.stallSpot, false);
    b.toStall = b.atStall = b.appear = true; b.wait = 30.f + 30.f * npcRand(b.rng);
    cmdHost_[i] = NpcCmd{b.target, kNpcAppear, b.stallFace, 1, b.walkSpeed, b.serial, {0, 0}};
  }
  bool atStall(int i) const { return i >= 0 && i < n_ && brains_[size_t(i)].atStall; }
  // The market in village `at` (-1: none) from..to: those out on its green look over the stalls,
  // standing at a front (fronts[k]) facing its stall (stalls[k]).
  // A pump on group g's green (on: built): by day, some of the time, they stroll over to it and linger
  void setPump(int g, V3 at, bool on, V3 fwd = V3{0.f, 0.f, 1.f}) {
    if (g < 0) return;
    if (size_t(g) >= pumps_.size()) pumps_.resize(size_t(g) + 1, V3{0.f, -1e9f, 0.f});
    pumps_[size_t(g)] = on ? at : V3{0.f, -1e9f, 0.f};
    if (!on || !getenv("PVC_ATPUMP")) return;
    // (test aid, PVC_ATPUMP) three of the green's grown-ups there at once: by the trough's corners and at one side, facing it
    const V3 sd{fwd.z, 0.f, -fwd.x};
    const float spots[3][2] = {{1.15f, 1.0f}, {-1.2f, 0.95f}, {-1.45f, -0.35f}};  // (side, forward)
    int k = 0;
    for (int i = 0; i < n_ && k < 3; ++i) {
      NpcBrain &b = brains_[size_t(i)];
      if (b.group != g || b.phase != kNpcOut || b.atWork || b.follow >= 0 || b.spirit || b.ailing) continue;
      V3 c = at + sd * spots[k][0] + fwd * spots[k][1];
      c.y = groundAt(c.x, c.z, at.y);
      setTarget(b, c, false);
      b.toPump = b.appear = true; b.wait = 60.f;
      cmdHost_[i] = NpcCmd{b.target, kNpcAppear, at, 1, b.walkSpeed, b.serial, {0, 0}};
      ++k;
    }
  }
  bool pumpOn(int g) const { return g >= 0 && size_t(g) < pumps_.size() && pumps_[size_t(g)].y > -1e8f; }
  void setMarket(int at, const std::vector<V3> &fronts, const std::vector<V3> &stalls, float from, float to) {
    marketAt_ = at; marketFronts_ = fronts; marketStalls_ = stalls; marketFrom_ = from; marketTo_ = to;
  }
  // Villager i's boat (scene.hpp shape 23), moored at home facing yaw (its +x), got into from board ashore
  // (has false: none, or not yet built).
  void setBoat(int i, bool has, V3 home, float yaw, V3 board) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[size_t(i)];
    b.hasBoat = has; b.boatHome = home; b.boatHomeYaw = yaw; b.boatBoard = board;
    if (!has && b.boatK) { b.boatK = 0; cmdHost_[i].mode = kNpcStand; }
    if (!has) b.toBoat = false;
  }
  // Today's outing in it: setting off from `from` until `latest` (from < 0: none), out along way (the turns; the last:
  // where they fish), fishing for `fish` hours. (Once they're in: back by boatTo, the rowing and fishing from then.)
  void setBoatDay(int i, float from, float latest, float fish, const std::vector<V3> &way) {
    if (i < 0 || i >= n_) return;
    NpcBrain &b = brains_[size_t(i)];
    if (b.boatK >= 3 && b.boatK <= 5) return;  // (still out from yesterday: thinkBoat brings them in)
    b.boatFrom = way.empty() ? -1.f : from; b.boatTo = latest + 1.f; b.boatFish = fish; b.boatWay = way; b.boatDone = b.boatWent = false;
    if (!way.empty()) b.boatSpot = way.back();
  }
  // (test aid, PVC_BOAT) villager i out in their boat at once: k 3 rowing out (frac of the way), 4 fishing
  void startBoat(int i, int k, float frac) {
    NpcBrain &b = brains_[size_t(i)];
    if (!b.hasBoat || b.boatFrom < 0.f) return;
    setTarget(b, b.boatBoard, false); b.phase = kNpcOut; b.wait = 0.f;
    cmdHost_[i] = NpcCmd{b.target, kNpcAppear, b.boatHome, 1, b.walkSpeed, b.serial, {0, 0}};
    b.boatK = k; b.boatT = 0.f;
    const int nw = int(b.boatWay.size());
    b.boatWk = k == 4 ? nw - 1 : std::min(int(float(nw) * frac), nw - 1);  // (rowing: on a leg partway out)
    const V3 a = b.boatWk > 0 ? b.boatWay[size_t(b.boatWk - 1)] : b.boatHome, e = b.boatWay[size_t(b.boatWk)], d = e - a;
    b.boatYaw = std::atan2(-d.z, d.x);
    b.boatP = k == 4 ? e : a + d * 0.5f;
    b.boatP.y = b.boatHome.y;
    b.drawP = boatSeat(b); b.drawYaw = std::atan2(-bowOf(b.boatYaw).x, -bowOf(b.boatYaw).z);
    npcs_[size_t(i)].anim.sitAmt = 1.f;
    CharacterAnim &an = npcs_[size_t(i)].anim;
    an.workKind = k == 4 ? kWorkFish : kWorkRow; an.workAmt = 1.f; an.workT = 0.6f;
  }
  // Where villager i's boat is now (false: moored at home); rowing: its oars are out (drawn with the rower).
  bool boatOut(int i, V3 &p, float &yaw, bool &rowing) const {
    if (i < 0 || i >= n_) return false;
    const NpcBrain &b = brains_[size_t(i)];
    if (b.boatK < 3 || b.boatK > 5) return false;
    p = b.boatP; yaw = b.boatYaw; rowing = b.boatK != 4;
    return true;
  }
  int boatStage(int i) const { return i >= 0 && i < n_ ? brains_[size_t(i)].boatK : 0; }
  bool boatedToday(int i) const { return i >= 0 && i < n_ && brains_[size_t(i)].boatWent; }
  // What villager i carries home from work, and to their market stall (character.hpp kCarry).
  void setLoads(int i, int load, int stallLoad) {
    if (i < 0 || i >= n_) return;
    brains_[size_t(i)].load = load; brains_[size_t(i)].stallLoad = stallLoad;
  }
  // (test aid, PVC_CARRY) villager i at their work, off home with their load (force: that load instead, kCarry)
  void carryHome(int i, int force = 0) {
    NpcBrain &b = brains_[size_t(i)];
    const int load = force ? (b.nWork ? force : 0) : b.load;
    if (!load || !b.nWork) return;
    setTarget(b, b.workSpot[0], false);
    cmdHost_[i] = NpcCmd{b.target, kNpcAppear, b.door, 1, b.walkSpeed, b.serial, {0, 0}};
    b.takeHome = true; b.carry = load; b.wait = 0.f;
  }
  int carrying(int i) const {
    const NpcBrain &b = brains_[size_t(i)];
    if (b.takeHome || b.fishHome) return b.carry;
    if ((b.toStall && !b.atStall) || (b.stallAt >= 0 && b.stallAt != b.group && (b.trip == 1 || b.trip == 2) && b.tripTo == b.stallAt)) return b.stallLoad;
    if (b.babe && !b.seated && b.boatK == 0) return kCarryBaby;
    return 0;
  }
  // The camera's horizontal forward direction (travellers hop along the road where it isn't looking).
  void setView(V3 fwd) { fwd.y = 0.f; camFwd_ = len(fwd) > 1e-4f ? norm(fwd) : V3{0, 0, 1}; }
  bool hasRoad(int a, int b) const { return size_t(a) < roads_.size() && size_t(b) < roads_.size() && !roads_[size_t(a)][size_t(b)].empty(); }
  // Where villager i is today: their village, or the one they're visiting (on the road there: that one; home: theirs)
  int awayIn(int i) const { const NpcBrain &b = brains_[size_t(i)]; return b.trip >= 1 && b.trip <= 3 ? b.tripTo : -1; }
  int tripLeg(int i) const { return brains_[size_t(i)].trip; }
  void setGather(bool on, const std::vector<V3> &c, float until) {
    gatherOn_ = on; gatherUntil_ = until;
    gatherC_.assign(walk_.size(), V3{0, -1e9f, 0});
    for (size_t g = 0; g < walk_.size() && g < c.size(); ++g) gatherC_[g] = c[g];
  }
  bool gathering() const { return gatherOn_; }
  // Your party (errand.hpp Village::invite): the guests gather in a ring at c (your yard) until `until`
  void setParty(bool on, V3 c, const std::vector<int> &guests, float until) {
    partyOn_ = on; partyC_ = c; partyUntil_ = until;
    partyGuest_.assign(size_t(n_), 0);
    for (int i : guests) if (i >= 0 && i < n_) partyGuest_[size_t(i)] = 1;
    if (!on) for (int i = 0; i < n_; ++i) if (brains_[size_t(i)].gatherSpot && !gathers(brains_[size_t(i)])) brains_[size_t(i)].wait = std::fmin(brains_[size_t(i)].wait, 1.f);
  }
  bool partyGuest(int i) const { return partyOn_ && size_t(i) < partyGuest_.size() && partyGuest_[size_t(i)]; }
  // The spells of work finished since the last call: who, and at which spot.
  void takeWorkDone(std::vector<std::pair<int, V3>> &out) { out.swap(workDone_); workDone_.clear(); }
  // Can one walk from a to b (the walk grid; outside it, or without one: yes)?
  // (the grid of the village that a is in)
  bool reachable(V3 a, V3 b) const { const WalkGrid *g = gridAt(a.x, a.z); return !g || g->reachable(a, b); }
  const WalkGrid &walkGrid(int group = 0) const { return walk_[size_t(std::clamp(group, 0, int(walk_.size()) - 1))]; }
  // The walk grid round (x, z), the nearest village's where they overlap (null: none)
  const WalkGrid *gridAt(float x, float z) const {
    const WalkGrid *best = nullptr; float bd = 1e30f;
    for (size_t g = 0; g < walk_.size(); ++g) {
      if (!walk_[g].inside(x, z)) continue;
      const float d = std::hypot(x - groups_[g].home.x, z - groups_[g].home.z);
      if (d < bd) { bd = d; best = &walk_[g]; }
    }
    return best;
  }
  int groups() const { return int(groups_.size()); }
  const NpcGroup &group(int g) const { return groups_[size_t(g)]; }
  int groupOf(int i) const { return i >= 0 && i < n_ ? brains_[size_t(i)].group : 0; }
  void pathStats(long &n, float &total, float &longest) {
    n = 0; total = longest = 0.f;
    for (WalkGrid &g : walk_) { long a; float b, c; g.takeStats(a, b, c); n += a; total += b; longest = std::max(longest, c); }
  }

 private:
  float groundAt(float x, float z, float fallback) const { return ground_ ? ground_(x, z) : fallback; }
  void pickDoor(NpcBrain &b) {  // a spot on the edge of their green; the GPU says whether it's reachable
    float a = 6.2831853f * npcRand(b.rng), r = b.radius * (0.85f + 0.25f * npcRand(b.rng));
    b.door = b.home + V3{std::cos(a) * r, 0, std::sin(a) * r};
    b.door.y = groundAt(b.door.x, b.door.z, b.home.y);
    b.doorOk = false;
  }
  // A new target. route: find the way there on the walk grid (false: straight, e.g. appearing).
  void setTarget(NpcBrain &b, V3 p, bool route = true) {
    if (route) routeTo(b, p);
    else { b.target = b.finalTarget = p; b.viaLeg = b.noRoute = false; b.path.clear(); b.pathK = 0; ++b.serial; b.progBest = 1e30f; b.progT = 0.f; }
    b.toWork = b.atWork = b.gatherSpot = b.toStall = b.atStall = b.browse = b.toBoat = b.takeHome = b.toDate = b.toPump = false; b.detours = 0;
  }
  // The way to p from where they stand (keeps why they're going: work, home...).
  void routeTo(NpcBrain &b, V3 p) {
    if (b.onRoad && !b.road.empty()) {  // on the road: on along it from the next node (after a way round)
      b.finalTarget = b.road.back(); b.path = b.road; b.pathK = std::min(b.roadK, int(b.road.size()) - 1);
      b.target = b.path[size_t(b.pathK)]; b.viaLeg = b.pathK + 1 < int(b.path.size()); b.noRoute = false;
      ++b.serial; b.progBest = 1e30f; b.progT = 0.f;
      return;
    }
    b.finalTarget = b.target = p; b.viaLeg = b.noRoute = false; b.pathK = 0;
    const int r = walk_.empty() || b.at < 0 ? -1 : walk_[size_t(b.at)].route(host_[&b - brains_.data()].pos, p, b.path);
    if (r == 0) b.noRoute = true;
    if (r == 1 && b.path.size() > 1) { b.target = b.path[0]; b.viaLeg = true; }
    if (r != 1) b.path.clear();
    ++b.serial; b.progBest = 1e30f; b.progT = 0.f;
  }
  // Stuck on the way (a wall, a corner): a few steps aside, left then right, farther each time,
  // then on again. false: tried enough.
  bool detour(NpcBrain &b, const NpcBody &s) {
    if (b.detours >= 3) return false;
    V3 d = b.finalTarget - s.pos; d.y = 0.f;
    const float l = len(d);
    d = l > 1e-3f ? d * (1.f / l) : V3{1, 0, 0};
    const float side = (b.detours & 1) ? -1.f : 1.f, w = 3.5f + 1.5f * b.detours;
    ++b.detours;
    V3 p = s.pos + V3{-d.z, 0, d.x} * (side * w) + d * 1.f;
    p.y = groundAt(p.x, p.z, s.pos.y);
    b.target = p; b.viaLeg = true; b.path.clear(); b.pathK = 0; ++b.serial; b.progBest = 1e30f; b.progT = 0.f;
    return true;
  }
  void dropWorkSpot(NpcBrain &b, int i, const char *why) {  // can't get there: work at the others
    if (b.nWork <= 0) return;
    fprintf(stderr, "npc %d: work spot %d %s\n", i, b.workK, why);
    for (int k = b.workK; k + 1 < b.nWork; ++k) { b.workSpot[k] = b.workSpot[k + 1]; b.workFace[k] = b.workFace[k + 1]; }
    --b.nWork; b.workK = 0;
  }
  // Is i's friend out (not indoors, not going home), to be visited?
  bool friendOut(const NpcBrain &b) const { return b.visit >= 0 && !b.trip && !brains_[b.visit].trip && brains_[b.visit].phase == kNpcOut; }
  // A chat with a friend over (or given up): both back to their day
  void endMeet(int i) {
    NpcBrain &b = brains_[size_t(i)];
    if (b.meet < 0) return;
    const int j = b.meet;
    b.meet = -1; b.meetGo = false;
    if (j >= 0 && j < n_ && brains_[size_t(j)].meet == i) {
      NpcBrain &o = brains_[size_t(j)];
      o.meet = -1; o.meetGo = false;
      o.wait = std::fmin(o.wait, 1.f + npcRand(o.rng));
    }
  }
  // Now and then, out on their own green: over to a friend standing about near by for a chat (true: off to them)
  bool tryMeet(NpcBrain &b) {
    const int i = int(&b - brains_.data());
    if (size_t(i) >= friends_.size() || friends_[size_t(i)].empty() || b.phase != kNpcOut || b.trip || b.ailing || b.approach || b.act ||
        b.visit >= 0 || b.calling || clock_ - b.meetAt < 45.f || npcRand(b.rng) > 0.22f)
      return false;
    const std::vector<int> &f = friends_[size_t(i)];
    const size_t k0 = size_t(npcRand(b.rng) * float(f.size())) % f.size();
    for (size_t k = 0; k < f.size(); ++k) {
      const int j = f[(k0 + k) % f.size()];
      if (j < 0 || j >= n_ || j == i || j == helper_) continue;
      NpcBrain &o = brains_[size_t(j)];
      V3 d = host_[i].pos - host_[j].pos; d.y = 0.f;
      if (!isFree(j) || o.group != b.group || len(d) > 30.f || len(d) < 0.5f || clock_ - o.meetAt < 45.f || gathers(o)) continue;
      V3 c = host_[j].pos + norm(d) * 1.15f;
      c.y = groundAt(c.x, c.z, host_[j].pos.y);
      setTarget(b, c);
      b.meet = j; b.meetGo = true;
      o.meet = i; o.meetGo = false; o.wait = std::fmax(o.wait, 20.f);  // (waits for them)
      if (getenv("PVC_NPCLOG")) printf("meet: %s goes over to %s\n", name(i), name(j));
      return true;
    }
    return false;
  }
  void newTarget(NpcBrain &b, bool evening) {
    endMeet(int(&b - brains_.data()));  // (whatever they were doing, a new start)
    // (in and out of a house: straight along the doorway, from the porch in front of it)
    if (b.phase == kNpcGoingHome || b.phase == kNpcLeaving) { setTarget(b, b.door, b.phase == kNpcGoingHome); return; }
    if (b.phase == kNpcEntering) { setTarget(b, b.inside, false); return; }
    if (b.approach && b.phase == kNpcOut) {  // coming over to the player: to just in front of them
      const int i = int(&b - brains_.data());
      V3 d = host_[i].pos - player_; d.y = 0.f;
      V3 c = player_ + (len(d) > 1e-3f ? norm(d) : V3{0, 0, 1}) * 1.4f;
      c.y = groundAt(c.x, c.z, player_.y);
      setTarget(b, c);
      return;
    }
    if (dating(b) && b.phase == kNpcOut) {  // somewhere to be: there, and wait
      setTarget(b, b.dateSpot);
      b.toDate = true;
      return;
    }
    if (b.follow >= 0 && brains_[size_t(b.follow)].phase == kNpcOut && !brains_[size_t(b.follow)].trip) {  // a little one: close by a parent
      const NpcBody &f = host_[b.follow];
      const float a = 6.2831853f * npcRand(b.rng);
      V3 c = f.pos + V3{std::cos(a) * 0.9f, 0, std::sin(a) * 0.9f};
      c.y = groundAt(c.x, c.z, f.pos.y);
      setTarget(b, c);
      return;
    }
    if (friendOut(b)) {  // visiting: a spot beside the friend
      const NpcBody &f = host_[b.visit];
      float a = 6.2831853f * npcRand(b.rng);
      V3 c = f.pos + V3{std::cos(a) * 1.3f, 0, std::sin(a) * 1.3f};
      c.y = groundAt(c.x, c.z, f.pos.y);
      setTarget(b, c);
      return;
    }
    if (b.phase == kNpcOut && tripTarget(b)) return;  // a day out: the next leg
    if (stallNow(b)) {  // market day: behind their stall
      setTarget(b, b.stallSpot);
      b.toStall = true;
      return;
    }
    if (boatDue(b)) {  // out in the boat: to the shore beside it
      setTarget(b, b.boatBoard);
      b.toBoat = true;
      return;
    }
    if (b.calling && b.phase == kNpcOut) {  // on the player's porch: a spot near it
      float a = 6.2831853f * npcRand(b.rng), r = 1.2f * std::sqrt(npcRand(b.rng));
      V3 c = b.callAt + V3{std::cos(a) * r, 0, std::sin(a) * r};
      c.y = groundAt(c.x, c.z, b.callAt.y);
      setTarget(b, c);
      return;
    }
    if (b.workNow && b.phase == kNpcOut && npcRand(b.rng) < 0.88f) {  // to work (now and then a break first)
      setTarget(b, b.workSpot[b.workK]);
      b.toWork = true;
      return;
    }
    if (gathers(b) && b.phase == kNpcOut && !b.ailing) {  // a gathering: a spot in the ring round it
      V3 c;
      const V3 gc = gatherCenter(b);
      for (int t = 0; t < 8; ++t) {
        const float a = 6.2831853f * npcRand(b.rng), r = 3.5f + 2.5f * npcRand(b.rng);
        c = gc + V3{std::cos(a) * r, 0, std::sin(a) * r};
        bool clear = true;
        for (const V3 &v : avoid_) clear = clear && std::hypot(c.x - v.x, c.z - v.y) > v.z;
        if (clear) break;
      }
      c.y = groundAt(c.x, c.z, gc.y);
      setTarget(b, c);
      b.gatherSpot = true;
      return;
    }
    if (b.ailing && b.phase == kNpcOut) {  // ill: a few steps around the door
      float a = 6.2831853f * npcRand(b.rng), r = 2.5f * std::sqrt(npcRand(b.rng));
      V3 c = b.door + V3{std::cos(a) * r, 0, std::sin(a) * r};
      c.y = groundAt(c.x, c.z, b.door.y);
      setTarget(b, c);
      return;
    }
    const float rad = b.radius * (evening ? 0.35f : 1.f);  // evenings: together near the middle, under the lamps
    const V3 green = b.trip == 3 ? groups_[size_t(b.tripTo)].home : b.home;  // (away for the day: round the other green)
    const int here = b.trip == 3 ? b.tripTo : b.group;
    if (here == marketAt_ && !evening && hour_ >= marketFrom_ && hour_ < marketTo_ && !marketFronts_.empty() && !b.ailing && npcRand(b.rng) < 0.7f) {
      const size_t k = size_t(npcRand(b.rng) * float(marketFronts_.size())) % marketFronts_.size();  // the market: at a stall
      const float a = 6.2831853f * npcRand(b.rng), r = 0.5f * npcRand(b.rng);
      V3 c = marketFronts_[k] + V3{std::cos(a) * r, 0.f, std::sin(a) * r};
      c.y = groundAt(c.x, c.z, green.y);
      setTarget(b, c);
      b.browse = true; b.browseAt = marketStalls_[k];
      return;
    }
    if (here == b.group && !evening && pumpOn(here) && !b.ailing && hour_ >= 7.f && hour_ < 19.f && npcRand(b.rng) < 0.4f) {  // to the pump
      const V3 pc = pumps_[size_t(here)];
      for (int t = 0; t < 6; ++t) {  // (round its front and sides, not behind the handle)
        const float a = 6.2831853f * npcRand(b.rng), r = 1.3f + 0.6f * npcRand(b.rng);
        V3 c = pc + V3{std::cos(a) * r, 0.f, std::sin(a) * r};
        bool clear = true;
        for (const V3 &v : avoid_) clear = clear && std::hypot(c.x - v.x, c.z - v.y) > v.z;
        if (!clear) continue;
        c.y = groundAt(c.x, c.z, pc.y);
        setTarget(b, c);
        b.toPump = true;
        if (getenv("PVC_NPCLOG")) printf("pump: %s goes to the pump\n", name(int(&b - brains_.data())));
        return;
      }
    }
    if (here == b.group && !gathers(b) && tryMeet(b)) return;  // over to a friend for a chat
    V3 c;
    for (int t = 0; t < 6; ++t) {  // (not into the fire)
      float a = 6.2831853f * npcRand(b.rng), r = rad * std::sqrt(npcRand(b.rng));
      c = green + V3{std::cos(a) * r, 0, std::sin(a) * r};
      bool clear = true;
      for (const V3 &a : avoid_) clear = clear && std::hypot(c.x - a.x, c.z - a.y) > a.z;
      if (clear) break;
    }
    c.y = groundAt(c.x, c.z, green.y);
    setTarget(b, c);
  }
  // ---- a day out (setTrip) ----
  // Out of the camera's sight: beyond drawing, or more than 25 m off and outside a cone wider than the view.
  bool unseen(V3 p, V3 cam) const {
    V3 d = p - cam; d.y = 0.f;
    const float l = len(d);
    return l > kDrawDist + 20.f || (l > 25.f && dot(d, camFwd_) < 0.45f * l);
  }
  bool tripDue(const NpcBrain &b, float hour) const {
    return b.trip == 0 && b.tripTo >= 0 && hour >= b.tripFrom && hour < b.tripUntil - 1.f && b.phase == kNpcOut && !b.ailing && !b.calling &&
           !b.guest && !b.companion && b.visit < 0 && size_t(b.group) < roads_.size() && !roads_[size_t(b.group)][size_t(b.tripTo)].empty();
  }
  void startRoad(NpcBrain &b, const std::vector<V3> &road) {
    b.road = road; b.roadK = 0; b.onRoad = true; b.at = -1; b.hopT = 0.f;
    routeTo(b, road.back());
    b.toWork = b.atWork = b.gatherSpot = b.toPump = false; b.detours = 0;
  }
  // The trip's next leg, if one is due or under way (false: an ordinary target).
  bool tripTarget(NpcBrain &b) {
    const float hour = hour_;
    if (b.trip == 0 && tripDue(b, hour)) {  // off: across the green to the road
      b.trip = 1; b.at = b.group; b.wait = 0.f;
      setTarget(b, roads_[size_t(b.group)][size_t(b.tripTo)].front());
      return true;
    }
    if (b.trip == 3 && hour >= b.tripUntil) {  // time to go home: to the road's end on this green
      b.trip = 4;
      setTarget(b, roads_[size_t(b.tripTo)][size_t(b.group)].front());
      return true;
    }
    if (b.trip == 1 || b.trip == 2 || b.trip == 4 || b.trip == 5 || b.trip == 6) {  // (on the way: carry on to the same place)
      if (b.onRoad) routeTo(b, b.road.back());
      else setTarget(b, b.finalTarget);
      return true;
    }
    return false;
  }
  // Arrived at the end of a leg: the next one (false: not on a trip).
  bool tripArrived(NpcBrain &b) {
    switch (b.trip) {
      case 1: startRoad(b, roads_[size_t(b.group)][size_t(b.tripTo)]); b.trip = 2; return true;
      case 2: {  // into the other village: a spot on its green
        b.onRoad = false; b.at = b.tripTo; b.trip = 3;
        b.tripUntil = std::max(b.tripUntil, hour_ + 1.5f);  // (a good while there, however long the way took)
        const V3 g = groups_[size_t(b.tripTo)].home;
        setTarget(b, V3{g.x + 2.f * (npcRand(b.rng) - 0.5f), groundAt(g.x, g.z, g.y), g.z + 2.f * (npcRand(b.rng) - 0.5f)});
        return true;
      }
      case 4: startRoad(b, roads_[size_t(b.tripTo)][size_t(b.group)]); b.trip = 5; return true;
      case 5: b.onRoad = false; b.at = b.group; b.trip = 6; setTarget(b, b.home); return true;
      case 6: endTrip(b); b.wait = 1.f + 2.f * npcRand(b.rng); return false;  // home again: an ordinary day
      default: return false;
    }
  }
  void endTrip(NpcBrain &b) { b.trip = 0; b.tripTo = -1; b.onRoad = false; b.road.clear(); b.at = b.group; }

  // Villager i's seat at home (nullptr: none: no house, or more residents than seats).
  const HomeSeat *homeSeat(int i) const {
    const NpcBrain &b = brains_[i];
    if (b.house < 0 || b.house >= int(homeSeats_.size())) return nullptr;
    int k = 0;
    for (int j = 0; j < i; ++j) k += brains_[j].house == b.house;
    const std::vector<HomeSeat> &v = homeSeats_[size_t(b.house)];
    return k < int(v.size()) ? &v[size_t(k)] : nullptr;
  }
  void sitDown(NpcBrain &b, const HomeSeat &hs) {
    b.seated = true; b.guestSeat = hs.seat; b.guestYaw = hs.yaw; b.guestSeatH = hs.seatH;
  }
  // An evening (or early morning) at home: walk from inside the door to beside their seat and sit,
  // facing the table, while the lantern's lit; then to bed (out of sight, the lantern out with the
  // last one), or in the morning up and out of the door. Talking to the player, they stay seated.
  void thinkHome(int i, float dt, float hour, float bed, bool night, bool talking) {
    NpcBrain &b = brains_[i];
    const NpcBody &s = host_[i];
    NpcCmd &c = cmdHost_[i];
    const HomeSeat *hs = homeSeat(i);
    c.walkSpeed = b.walkSpeed * 0.6f; c.faceOn = 0;
    const bool evening = std::fmod(hour - bed + 48.f, 24.f) < kHomeEvening, morning = std::fmod(b.wake - hour + 48.f, 24.f) < 1.f;
    if (!hs || !night || (!evening && !morning)) {
      b.seated = false;
      if (!night) {  // morning: up from the table and out of the door
        b.phase = kNpcLeaving; b.wait = 0.f; b.greet = false;  // (to inside the door first: straight, in the room;
        setTarget(b, b.inside, false);                          // from there the way out, as every morning)
        c.mode = kNpcWalk;
      } else {        // bedtime
        b.phase = kNpcIndoors; c.mode = kNpcHidden;
      }
      c.target = b.target; c.serial = b.serial;
      return;
    }
    const V3 front{std::sin(hs->yaw), 0.f, std::cos(hs->yaw)};
    if (b.homeK == 2) {
      c.mode = kNpcStand; c.face = hs->seat + front * 3.f; c.faceOn = 1;
    } else {
      const bool checked = s.serial == b.serial;
      V3 d = b.target - s.pos; d.y = 0.f;
      bool there = checked && len(d) < (b.homeK == 1 ? 0.45f : 0.35f);
      if (checked && !s.targetOk) there = true;  // (by the table: sat on from beside it)
      if (!there && checked) {
        if (len(d) < b.progBest - 0.1f) { b.progBest = len(d); b.progT = 0.f; }
        else if ((b.progT += dt) > 3.f) there = true;
      }
      c.mode = kNpcWalk;
      if (there && b.homeK == 0) { b.homeK = 1; setTarget(b, hs->seat, false); }
      else if (there) { b.homeK = 2; sitDown(b, *hs); c.mode = kNpcStand; c.face = hs->seat + front * 3.f; c.faceOn = 1; }
    }
    (void)talking;
    c.target = b.target; c.serial = b.serial;
    if (b.appear) { c.mode = kNpcAppear; b.appear = false; }
  }

  // A guest's step (setGuest): straight from point to point of the way in (or out), slowly
  // indoors; stuck there, they're put at the point (indoors, out of the way of the walk grid).
  // Talking to the player before they're in: they stand and finish the conversation first.
  void thinkGuest(int i, float dt, V3 player, bool talking) {
    NpcBrain &b = brains_[i];
    const NpcBody &s = host_[i];
    NpcCmd &c = cmdHost_[i];
    c.walkSpeed = b.walkSpeed * (b.guestK > 0 || b.guestOut ? 0.6f : 1.f); c.faceOn = 0;
    const V3 front{std::sin(b.guestYaw), 0.f, std::cos(b.guestYaw)};
    if (b.seated) {
      c.mode = kNpcStand; c.face = b.guestSeat + front * 3.f; c.faceOn = 1;
    } else if (talking && b.guestK == 0 && !b.guestOut) {
      c.mode = kNpcStand; c.face = player; c.faceOn = 1;
    } else if (b.wait > 0.f) {
      b.wait -= dt; c.mode = kNpcStand;
    } else {
      const bool checked = s.serial == b.serial, seat = !b.guestOut && b.guestK == b.guestN - 1;
      V3 d = b.target - s.pos; d.y = 0.f;
      bool there = checked && len(d) < (seat ? 0.45f : 0.35f);
      if (checked && !s.targetOk && seat) there = true;  // (a seat by the wall: sat on from beside it)
      bool stuck = checked && !s.targetOk;
      if (!there && checked && !stuck) {  // no closer for a while: stuck
        if (len(d) < b.progBest - 0.1f) { b.progBest = len(d); b.progT = 0.f; }
        else stuck = (b.progT += dt) > 3.f;
      }
      if (!there && stuck) {
        if (seat) there = true;
        else { b.appear = true; b.progBest = 1e30f; b.progT = 0.f; }  // (put there; on from there next step)
      }
      c.mode = kNpcWalk;
      if (there) {
        if (++b.guestK < b.guestN) setTarget(b, b.guestWay[b.guestK], false);
        else if (b.guestOut) {  // out of the door again: back to the day
          b.guest = b.guestOut = false; b.wait = 1.f + npcRand(b.rng); c.mode = kNpcStand;
        } else { b.seated = true; c.mode = kNpcStand; c.face = b.guestSeat + front * 3.f; c.faceOn = 1; }
      }
    }
    c.target = b.target; c.serial = b.serial;
    if (b.appear) { c.mode = kNpcAppear; b.appear = false; }
  }

  // A companion's step (setCompanion): their spot is 1.3 m to the player's left and 0.5 m back
  // (beside them on screen, not between them and the camera; the right if the left can't be stood
  // on). The target moves when the player has moved on 1 m from it; walked straight, the GPU
  // steering round what's in the way, faster the farther behind (up to a jog, 6 m/s). Left far
  // behind (running, a cliff, water), they catch up from out of view: 6 m behind the player,
  // behind the camera. Standing by: they face the player now and then, or the way they're heading.
  void thinkCompanion(int i, float dt, V3 player, V3 cam, bool talking) {
    NpcBrain &b = brains_[i];
    const NpcBody &s = host_[i];
    NpcCmd &c = cmdHost_[i];
    const V3 f = playerFwd_, right{f.z, 0.f, -f.x};  // (camera convention: forward (sin y, cos y), right (cos y, -sin y))
    const bool useRight = b.compRight;
    auto spotAt = [&](float side) { V3 p = player + right * (side * b.compGap) - f * (b.compGap < 1.f ? 0.f : 0.5f); p.y = groundAt(p.x, p.z, player.y); return p; };
    const float side = useRight ? 1.f : -1.f;
    V3 toP = player - s.pos; toP.y = 0.f;
    const float pd = len(toP);
    const bool checked = s.serial == b.serial;
    // far behind: catch up from out of view
    V3 behind = player - f * 6.f; behind.y = groundAt(behind.x, behind.z, player.y);
    V3 toB = behind - cam; toB.y = 0.f;
    const V3 camF = player - cam;
    const bool behindHidden = dot(toB, V3{camF.x, 0.f, camF.z}) < 0.f;  // (behind the camera)
    if ((pd > 30.f || b.compStuck > 4.f) && behindHidden && playerAshore_) {
      setTarget(b, behind, false); b.appear = true; b.compStuck = 0.f;
    }
    V3 want = spotAt(side);
    if (playerMoving_) want = want + f * 1.f;  // (a step ahead of the spot while you walk: they keep level, not trailing)
    if (checked && !s.targetOk && len(V3{b.target.x - want.x, 0.f, b.target.z - want.z}) < 0.05f) {
      b.compRight = !b.compRight;  // that side can't be stood on: the other side from now on
      want = spotAt(-side);
    }
    V3 dT = want - b.target; dT.y = 0.f;
    if (!b.appear && len(dT) > (playerMoving_ ? 0.7f : 1.6f) && playerAshore_) setTarget(b, want, false);  // (stopped: not a step back for the lead)  // (you in the water: they wait on the shore)
    V3 d = b.target - s.pos; d.y = 0.f;
    const float dist = len(d);
    c.walkSpeed = std::fmin(std::fmax(b.walkSpeed, playerSpeed_ + 1.2f * std::fmax(pd - 1.5f, 0.f)), 7.f);  // your pace, faster when behind
    c.mode = dist > 0.5f && !talking && playerAshore_ ? kNpcWalk : kNpcStand;
    // stuck: no closer while the player is far
    if (c.mode == kNpcWalk && checked && pd > 4.f) {
      if (dist < b.progBest - 0.2f) { b.progBest = dist; b.progT = 0.f; }
      else b.compStuck += dt;
    } else b.compStuck = 0.f;
    c.faceOn = 0;
    if (c.mode == kNpcStand) {
      // standing by: now and then a look at the player, else the way you're both facing
      const float ph = std::fmod(float(i) * 3.7f + clock_, 9.f);
      c.face = talking || ph < 3.f ? player : s.pos + f * 3.f; c.faceOn = 1;
    }
    c.target = b.target; c.serial = b.serial;
    if (b.appear) { c.mode = kNpcAppear; b.appear = false; c.face = player; c.faceOn = 1; }
  }

  // The routine of NPC i for one step. Writes its command for the GPU.
  // ---- out in the boat (setBoat): stepping in, rowing out, fishing, rowing back, stepping out
  bool boatDue(const NpcBrain &b) const {
    return b.hasBoat && !b.boatDone && b.boatK == 0 && b.boatFrom >= 0.f && hour_ >= b.boatFrom && hour_ < b.boatTo - 1.f && b.phase == kNpcOut &&
           !b.ailing && !b.calling && !b.guest && !b.companion && b.visit < 0 && b.trip == 0 && b.stallAt < 0 && !gathers(b);
  }
  static V3 bowOf(float yaw) { return V3{std::cos(yaw), 0.f, -std::sin(yaw)}; }  // (the item's +x: scene.hpp shape 23's bow)
  static constexpr float kRowSpeed = 1.1f, kWadeSpeed = 0.7f;  // m/s
  static constexpr const char *kBoatStage[7] = {"ashore", "-", "getting in", "rowing out", "fishing", "rowing back", "getting out"};
  public:
  static inline float secPerHour = 30.f;  // real seconds per game hour (main.cpp sets it from the day length)
  private:
  static float rowHours(const NpcBrain &b) {  // along the way, one way (and turning), in game hours
    float way = 0.f; V3 a = b.boatHome;
    for (const V3 &w : b.boatWay) { way += std::hypot(w.x - a.x, w.z - a.z); a = w; }
    return way * 1.15f / kRowSpeed / secPerHour;
  }
  V3 boatSeat(const NpcBrain &b) const {  // on the forward thwart, facing the stern (rowers face back)
    const V3 f = bowOf(b.boatYaw);
    return V3{b.boatP.x + f.x * 0.38f, b.boatP.y + 0.04f, b.boatP.z + f.z * 0.38f};
  }
  void thinkBoat(int i, float dt, float hour) {
    NpcBrain &b = brains_[i];
    NpcCmd &c = cmdHost_[i];
    c.mode = kNpcHidden; c.faceOn = 0;
    auto sm = [](float x) { x = std::clamp(x, 0.f, 1.f); return x * x * (3.f - 2.f * x); };
    static const bool log = getenv("PVC_NPCLOG") || getenv("PVC_TALKLOG");
    const int k0 = b.boatK;
    struct Log { const NpcCrowd *c; int i, k0; const NpcBrain &b; float hour; bool on;
      ~Log() { if (on && b.boatK != k0) printf("boat: %s %s at %.2f (%.1f %.1f)\n", c->name(i), kBoatStage[b.boatK], hour, b.boatP.x, b.boatP.z); } } lg{this, i, k0, b, hour, log};
    if (b.boatK >= 3 && b.boatK <= 5 && (hour >= b.boatTo + 0.5f || hour < b.boatFrom - 0.25f)) {  // (slept through it, a new day): moored again
      b.boatP = b.boatHome; b.boatYaw = b.boatHomeYaw; b.boatK = 6; b.boatT = 1.f;
    }
    b.boatT += dt;
    if (b.boatK == 3 || b.boatK == 5) {  // rowing: turn toward the next turn of the way, on as the bow comes round
      const int nw = int(b.boatWay.size());
      const bool last = b.boatK == 3 ? b.boatWk >= nw - 1 : b.boatWk < 0;
      const V3 to = b.boatWk >= 0 && b.boatWk < nw ? b.boatWay[size_t(b.boatWk)] : b.boatHome;
      if (!last) {  // (a turn on the way: on to the next once close, without stopping)
        if (std::hypot(to.x - b.boatP.x, to.z - b.boatP.z) < 1.2f) b.boatWk += b.boatK == 3 ? 1 : -1;
      }
      const float dx = to.x - b.boatP.x, dz = to.z - b.boatP.z, dist = std::hypot(dx, dz);
      const float want = dist > 0.6f || b.boatK == 3 ? std::atan2(-dz, dx) : b.boatHomeYaw, dy = std::remainder(want - b.boatYaw, 6.2831853f);
      b.boatYaw += std::clamp(dy, -0.5f * dt, 0.5f * dt);
      const float sp = dist > 0.6f ? kRowSpeed * std::max(0.f, std::cos(dy)) * (last ? std::min(1.f, 0.3f + dist / 3.f) : 1.f) : 0.f;
      const V3 f = bowOf(b.boatYaw);
      b.boatP.x += f.x * sp * dt; b.boatP.z += f.z * sp * dt;
      if (last && dist <= 0.6f && (b.boatK == 3 || std::fabs(dy) < 0.05f)) {
        if (b.boatK == 3) { b.boatK = 4; b.boatT = 0.f; }
        else { b.boatP = b.boatHome; b.boatYaw = b.boatHomeYaw; b.boatK = 6; b.boatT = 0.f; }
      }
    } else if (b.boatK == 4) {  // fishing, the boat drifting round a little; back in time to tie up by boatTo
      b.boatYaw += 0.04f * std::sin(clock_ * 0.15f + float(i)) * dt;
      const float back = rowHours(b) + 0.05f;
      if (hour >= b.boatTo - back) { b.boatK = 5; b.boatT = 0.f; b.boatWk = int(b.boatWay.size()) - 2; }
    }
    b.boatP.y = b.boatHome.y + 0.012f * std::sin(clock_ * 1.3f + float(i));  // (bobbing)
    const V3 seat = boatSeat(b), stern = bowOf(b.boatYaw) * -1.f;
    const float sternYaw = std::atan2(stern.x, stern.z);
    const V3 shore = b.boatBoard;
    // wading out to it (the lakes shelve: it's moored a few meters off), in over the side and down onto the thwart
    const float wade = std::hypot(seat.x - shore.x, seat.z - shore.z), wadeT = wade / kWadeSpeed, inT = wadeT + 1.2f;
    if (b.boatK == 2) {
      const float t = std::min(b.boatT / wadeT, 1.f);
      b.drawP = shore + (seat - shore) * t;
      b.drawP.y = shore.y + (seat.y - shore.y) * sm(t * 1.6f);  // (down into the water near the bank)
      const V3 d = seat - shore;
      const float yawTo = b.boatT < wadeT ? std::atan2(d.x, d.z) : sternYaw;  // (facing the way they wade, then turning to sit)
      b.drawYaw = b.drawYaw + std::remainder(yawTo - b.drawYaw, 6.2831853f) * std::min(1.f, dt * 4.f);
      b.wading = b.boatT < wadeT;
      if (b.boatT >= inT) { b.boatK = 3; b.boatT = 0.f; }
    } else if (b.boatK == 6) {  // up, over the side, and wading back
      const float t = std::clamp((b.boatT - 1.f) / wadeT, 0.f, 1.f);
      b.drawP = seat + (shore - seat) * t;
      b.drawP.y = seat.y + (shore.y - seat.y) * sm((t - 0.4f) * 1.6f);
      const V3 d = shore - seat;
      const float yawTo = b.boatT > 1.f ? std::atan2(d.x, d.z) : sternYaw;
      b.drawYaw = b.drawYaw + std::remainder(yawTo - b.drawYaw, 6.2831853f) * std::min(1.f, dt * 4.f);
      b.wading = b.boatT > 1.f;
      if (b.boatT >= inT) {  // ashore: the catch taken home
        b.boatK = 0; b.boatDone = b.boatWent = true; b.boatWk = 0; b.wading = false; b.guestSeat = shore; b.guestYaw = sternYaw;
        setTarget(b, shore, false); b.wait = 0.8f;
        if (b.load && b.house >= 0) { b.fishHome = true; b.carry = b.load; }
        c.mode = kNpcAppear; c.target = b.target; c.serial = b.serial; c.face = shore + stern; c.faceOn = 1;
        return;
      }
    } else { b.drawP = seat; b.drawYaw = sternYaw; b.wading = false; }
    c.target = b.target; c.serial = b.serial;
  }
  // Something with the player (setActivity): to the spot, then standing (or sitting) there facing them
  void thinkAct(int i) {
    NpcBrain &b = brains_[size_t(i)];
    const NpcBody &s = host_[i];
    NpcCmd &c = cmdHost_[i];
    V3 d = b.actSpot - s.pos; d.y = 0.f;
    const bool there = len(d) < 0.3f || (s.serial == b.serial && (!s.targetOk || s.blocked));
    c.mode = there ? kNpcStand : kNpcWalk;
    c.face = b.actFace; c.faceOn = there;
    b.seated = b.actSit && there;
    if (b.seated) b.guestSeat = V3{s.pos.x, s.pos.y, s.pos.z};  // (sits where they got to)
    b.wait = 0.f; b.greet = true;
    c.target = b.target; c.serial = b.serial;
    if (b.actRun) c.walkSpeed = std::fmax(b.walkSpeed, 1.f) * 2.6f;
  }
  void think(int i, float dt, V3 player, V3 cam, float hour, bool talking) {
    NpcBrain &b = brains_[i];
    const NpcBody &s = host_[i];
    NpcCmd &c = cmdHost_[i];
    if (b.gone) { c.mode = kNpcHidden; b.phase = kNpcIndoors; b.talking = false; return; }
    if (b.spirit) {  // (a spirit: where it's put, or nowhere)
      b.talking = talking; c.faceOn = 1; c.face = player;
      b.reactT = std::fmax(b.reactT - dt, 0.f); b.faceT = std::fmax(b.faceT - dt, 0.f);
      if (!b.spiritShow) { c.mode = kNpcHidden; b.phase = kNpcIndoors; return; }
      b.phase = kNpcOut;
      if (c.mode == kNpcHidden || c.mode == kNpcWalk) { c.mode = kNpcAppear; c.target = b.target; c.serial = b.serial; }
      return;
    }
    if (b.dateUntil >= 0.f && hour >= b.dateUntil) b.dateUntil = -1.f;  // (over)
    const float bed = std::fmax(gathers(b) ? std::fmax(b.bed, atParty(b) ? partyUntil_ : gatherUntil_) : b.bed, b.dateUntil);  // (a gathering, a date: up late)
    const bool night = hour >= bed || hour < b.wake;
    const bool evening = !night && hour >= bed - 2.5f;
    const bool checked = s.serial == b.serial;  // the GPU has looked at the current target
    c.walkSpeed = b.walkSpeed * (b.ailing ? 0.55f : 1.f); c.faceOn = 0; c.face = player;
    b.talking = talking;
    b.reactT = std::fmax(b.reactT - dt, 0.f);  // (a reaction wears off whatever they're doing: guests and companions too)
    b.faceT = std::fmax(b.faceT - dt, 0.f);
    if (b.cueT >= 0.f && (b.cueT -= dt) < 0.f) {  // a reaction to you, after a moment: and a look your way meanwhile
      b.reactExpr = b.cueExpr; b.reactGest = b.cueGest; b.reactT = b.cueSecs; b.faceT = std::fmax(b.faceT, b.cueSecs);
      if (b.phase == kNpcOut && !b.atWork && !b.atStall && !b.guest && !b.companion) b.wait = std::fmax(b.wait, b.cueSecs);  // (they stop to)
    }
    if (b.boatK >= 2) { thinkBoat(i, dt, hour); return; }
    if (b.act) { thinkAct(i); return; }
    {
      const bool w = b.nWork > 0 && !night && hour >= b.workFrom && hour < b.workTo && !b.ailing && b.visit < 0 && !b.calling && !b.trip && !tripDue(b, hour) &&
                     !gathers(b) && !dating(b) &&
                     !(b.stallAt >= 0 && hour < b.stallTo);  // (market day: the stall, not the work)
      if (w && !b.workNow && b.phase == kNpcOut && !b.toWork) b.wait = std::fmin(b.wait, 0.5f);  // time for work: off at once
      b.workNow = w;
      if (b.toWork && !w && b.phase == kNpcOut) newTarget(b, evening);  // work's over before they got there
    }
    {
      const bool sn = stallNow(b);
      if (sn && !b.toStall && !b.atStall && b.phase == kNpcOut && !b.greet) b.wait = std::fmin(b.wait, 0.5f);  // to the stall
      if (!sn && (b.toStall || b.atStall) && b.phase == kNpcOut) {  // the market's over: off
        if (b.toStall && !b.atStall) newTarget(b, evening);
        else b.wait = std::fmin(b.wait, 1.f);
      }
    }
    if (boatDue(b) && !b.toBoat && b.phase == kNpcOut && !b.greet) b.wait = std::fmin(b.wait, 0.5f);  // out in the boat: off to it
    if (gathers(b) && !b.gatherSpot && b.phase == kNpcOut && !b.ailing && !b.calling && b.visit < 0 && !b.greet)
      b.wait = std::fmin(b.wait, 0.5f);  // a gathering: off to it soon
    if (dating(b) && !b.toDate && b.phase == kNpcOut && !b.greet) b.wait = std::fmin(b.wait, 0.5f);  // somewhere to be: off
    if (b.guest) { thinkGuest(i, dt, player, talking); return; }
    if (b.companion) { thinkCompanion(i, dt, player, cam, talking); return; }
    if (b.phase == kNpcHome) { thinkHome(i, dt, hour, bed, night, talking); return; }
    if (b.phase == kNpcIndoors) {  // asleep; out again in the morning, when nobody is watching the door
      c.mode = kNpcHidden;
      const HomeSeat *hs = homeSeat(i);
      if (hs && night && std::fmod(b.wake - hour + 48.f, 24.f) < 1.f && len(cam - hs->seat) > 6.f) {  // up an hour before
        b.phase = kNpcHome; b.homeK = 2; sitDown(b, *hs); b.greet = false;                           // going out: breakfast
        setTarget(b, hs->near, false); c.mode = kNpcAppear;
        c.face = hs->seat + V3{std::sin(hs->yaw), 0.f, std::cos(hs->yaw)} * 3.f; c.faceOn = 1;
        c.target = b.target; c.serial = b.serial;
        return;
      }
      if (!night && b.house >= 0 && len(cam - b.inside) > 5.f) {  // from inside the house, out through the door
        b.phase = kNpcLeaving; b.wait = 0.5f + npcRand(b.rng); b.greet = false;
        setTarget(b, b.inside, false); c.mode = kNpcAppear;
      } else if (!night && b.house < 0 && len(cam - b.door) > kNpcHideDist) {
        b.phase = kNpcOut; b.wait = 1.f; b.greet = false;
        setTarget(b, b.door, false); c.mode = kNpcAppear;
      }
      c.target = b.target; c.serial = b.serial;
      return;
    }
    if (b.trip && b.phase == kNpcOut) {
      // away after dark (or very late): home at once, if nobody's watching them or their green
      if ((night || hour >= b.tripUntil + 2.f) && unseen(s.pos, cam) && len(cam - s.pos) > 40.f && len(cam - b.home) > 60.f) {
        endTrip(b); setTarget(b, V3{b.home.x, groundAt(b.home.x, b.home.z, b.home.y), b.home.z}, false); b.appear = true; b.wait = 0.f;
      } else if (b.trip == 3 && night) b.wait = std::fmin(b.wait, 0.5f);  // (seen: they set off home now)
      // on the way out of sight (and so is the next node or waypoint): on to it at once
      const bool going = b.onRoad || b.trip == 1 || b.trip == 4 || b.trip == 6;
      // seen but far off: brisker the farther (1x within 30 m, 4x from 90 m), so a walk watched end to end takes hours, not most of the day
      if (going) c.walkSpeed *= std::clamp(1.f + (len(cam - s.pos) - 30.f) / 20.f, 1.f, 4.f);
      if (going && (b.hopT += dt) > 0.5f && unseen(s.pos, cam) && unseen(b.target, cam)) {
        b.hopT = 0.f; b.appear = true; b.wait = 0.f;
      }
    }
    if (night && b.phase == kNpcOut && !b.trip) { b.phase = kNpcGoingHome; setTarget(b, b.door); b.wait = std::fmin(b.wait, 0.5f); }
    if (!night && b.phase == kNpcGoingHome) { b.phase = kNpcOut; b.wait = 0.5f; }
    // the GPU found the target unreachable: another one (or another door)
    if (checked && !s.targetOk && b.viaLeg && !b.noRoute && detour(b, s)) {
      // (a waypoint or way round that can't be stood on: another way round)
    } else if ((checked && !s.targetOk) || b.noRoute) {  // (no way there on the walk grid: the same, at once)
      b.noRoute = false;
      const bool porch = b.finalTarget.x == b.door.x && b.finalTarget.z == b.door.z;
      const bool in = b.house >= 0 && b.finalTarget.x == b.inside.x && b.finalTarget.z == b.inside.z;
      if (in && b.phase != kNpcLeaving) {  // can't get into the house: live like the houseless (vanish unseen)
        fprintf(stderr, "npc %d: house %d can't be entered, using a spot on the green\n", i, b.house);
        b.house = -1; b.phase = kNpcGoingHome; pickDoor(b);
      } else if (in) {  // appeared somewhere odd: just walk out
        b.house = -1; b.phase = kNpcOut;
      } else if (porch) {
        if (b.house >= 0) { fprintf(stderr, "npc %d: porch of house %d unreachable\n", i, b.house); b.house = -1; }
        pickDoor(b);
      } else if (b.toWork) dropWorkSpot(b, i, "unreachable");
      else if (b.toBoat) { b.boatDone = true; fprintf(stderr, "npc %d: can't get to the boat\n", i); }
      if (++b.fails > 8) { setTarget(b, s.pos); b.fails = 0; }  // nowhere to go: stay put a while
      else newTarget(b, evening);
    } else if (checked && !b.viaLeg && b.target.x == b.door.x && b.target.z == b.door.z) b.doorOk = true;
    // someone close by: stop and look at them for a while (once per visit), longer while talking
    V3 toP = player - s.pos; toP.y = 0.f;
    const float pd = len(toP);
    if (i == helper_ && b.atWork && !talking) { b.greet = false; if (b.workNow) b.wait = std::fmax(b.wait, 1.f); }  // you're helping: on with the work
    else if (pd < 2.2f && !b.greet && !b.meetGo) {  // (on the way to a friend: on to them)
      b.greet = true; b.wait = std::fmax(b.wait, 2.f + 3.f * npcRand(b.rng));
      if (b.reactT <= 0.f && !b.atWork && !b.seated) {  // hello: close friends and your sweetheart light up, friends wave, the rest nod
        const bool glad = b.moodExpr != kExprCross && b.moodExpr != kExprSad;
        if (b.fond >= 3 && glad) { b.reactExpr = kExprLaugh; b.reactGest = kGestCheer; b.reactT = 2.2f; greeted_ = i; }
        else if (b.fond >= 1 && glad) { b.reactExpr = kExprHappy; b.reactGest = kGestWave; b.reactT = 1.8f; greeted_ = i; }
        else { b.reactExpr = b.moodExpr; b.reactGest = kGestNod; b.reactT = 0.9f; }
      }
    }
    else if (b.greet && pd > 3.f) b.greet = false;
    if (!b.farWave && pd > 5.f && pd < 14.f && b.fond >= 2 && b.phase == kNpcOut && !talking && !b.atWork && !b.seated && !b.act && b.reactT <= 0.f) {
      b.farWave = true;  // you, across the way: friends wave, now and then; your sweetheart may blow you a kiss
      if (npcRand(b.reactRng) < 0.4f && b.moodExpr != kExprCross) {
        const bool kiss = b.fond >= 4 && npcRand(b.reactRng) < 0.5f;
        b.reactExpr = kiss ? kExprShy : kExprHappy; b.reactGest = kiss ? kGestKiss : kGestWave; b.reactT = 2.f;
        b.faceT = std::fmax(b.faceT, 2.5f);
        greeted_ = i;
      }
    } else if (b.farWave && pd > 22.f) b.farWave = false;
    if (b.approach && b.phase == kNpcOut && !talking) {  // coming over to you: beside you, facing you; after you if you move on
      c.walkSpeed *= 1.15f;
      b.approachT += dt;
      if (pd < 2.f) { b.wait = std::fmax(b.wait, 0.5f); b.faceT = std::fmax(b.faceT, 0.3f); }
      else if (b.wait > 0.02f) b.wait = 0.01f;
      else if (b.approachT > 1.f) {
        V3 e = b.finalTarget - player_; e.y = 0.f;
        b.approachT = 0.f;
        if (len(e) > 1.8f) newTarget(b, evening);
      }
    }
    if (talking) b.wait = std::fmax(b.wait, 0.5f);
    // a friend come to visit (or the friend being visited) close by: stand and talk
    int chat = -1;
    if (friendOut(b) && len(host_[b.visit].pos - s.pos) < 2.6f) chat = b.visit;
    for (int j = 0; j < n_ && chat < 0; ++j)
      if (brains_[j].visit == i && brains_[j].phase == kNpcOut && len(host_[j].pos - s.pos) < 2.6f) chat = j;
    if (chat < 0 && b.meet >= 0 && !b.meetGo && brains_[size_t(b.meet)].meet == i && len(host_[b.meet].pos - s.pos) < 2.6f) chat = b.meet;  // with a friend
    if (chat >= 0 && b.phase == kNpcOut && b.wait <= 0.f) b.wait = 6.f + 8.f * npcRand(b.rng);
    if (!b.reactRng) b.reactRng = b.rng ^ 0x9E3779B9u ^ uint32_t(i) * 2654435761u;
    // a friend standing about a little way off: now and then a wave across to you
    if (b.fond >= 2 && pd > 4.f && pd < 15.f && b.wait > 0.5f && !talking && !b.atWork && !b.atStall && b.reactT <= 0.f && chat < 0 && !b.seated &&
        b.phase == kNpcOut && clock_ - b.waveAt > 120.f && b.moodExpr != kExprCross && npcRand(b.reactRng) < dt * 0.05f) {
      b.reactExpr = kExprHappy; b.reactGest = kGestWave; b.reactT = 2.f; b.faceT = 2.2f; b.waveAt = clock_; greeted_ = i;
      b.wait = std::fmax(b.wait, 2.2f);
    }
    if (b.reactT <= 0.f && b.wait > 0.f && !talking && !b.atWork) {  // with company: a laugh, a nod, a shrug now and then
      const float r = npcRand(b.reactRng);
      if (chat >= 0 && r < dt * 0.35f) {
        const float k = npcRand(b.reactRng);
        if (k < 0.35f) { b.reactExpr = kExprLaugh; b.reactGest = kGestLaugh; b.reactT = 1.6f; }
        else if (k < 0.6f) { b.reactExpr = kExprHappy; b.reactGest = kGestNod; b.reactT = 1.2f; }
        else if (k < 0.8f) { b.reactExpr = kExprNeutral; b.reactGest = kGestShrug; b.reactT = 1.6f; }
        else { b.reactExpr = kExprNeutral; b.reactGest = kGestThink; b.reactT = 2.5f; }
      } else if (gathers(b) && b.gatherSpot && !b.ailing && r < dt * 0.06f) {  // a gathering: dancing, clapping along
        const float k = npcRand(b.reactRng);
        b.reactExpr = k < 0.6f ? kExprLaugh : kExprHappy; b.reactGest = k < 0.6f ? kGestDance : kGestClap; b.reactT = 4.f + 4.f * npcRand(b.reactRng);
      } else if (b.browse && r < dt * 0.1f) { b.reactExpr = kExprNeutral; b.reactGest = kGestThink; b.reactT = 2.f; }  // weighing up a stall's goods
    }
    c.faceOn = (b.greet || b.faceT > 0.f) && b.wait > 0.f;
    if (!c.faceOn && chat >= 0 && b.wait > 0.f) { c.face = host_[chat].pos; c.faceOn = 1; }
    if (b.atWork && b.wait > 0.f && !b.workNow) b.wait = std::fmin(b.wait, 1.f);  // work's over: put the tool away
    if (!c.faceOn && b.atWork && b.wait > 0.f) { c.face = b.workFace[b.workK]; c.faceOn = 1; }  // facing the work
    if (!c.faceOn && gathers(b) && b.gatherSpot && b.wait > 0.f) { c.face = gatherCenter(b); c.faceOn = 1; }  // in the ring, facing in
    if (b.toDate && b.wait > 0.f) { c.face = b.dateFace; c.faceOn = 1; }  // (facing their sweetheart, over the reaction's look)
    if (!c.faceOn && b.atStall && b.wait > 0.f) { c.face = b.stallFace; c.faceOn = 1; }  // behind the stall, facing out
    if (!c.faceOn && b.browse && b.wait > 0.f) { c.face = b.browseAt; c.faceOn = 1; }  // looking over a stall
    if (!c.faceOn && b.toPump && b.wait > 0.f && pumpOn(b.group)) { c.face = pumps_[size_t(b.group)]; c.faceOn = 1; }  // by the pump, facing it
    if (b.wait > 0.f) {
      b.wait -= dt;
      if (b.wait <= 0.f) {
        const bool spell = b.atWork && b.nWork > 0;
        if (spell) {
          workDone_.push_back({i, b.workSpot[b.workK]});  // a spell of work done there (main.cpp shows it: crops, logs, fish)
          b.workK = (b.workK + 1) % b.nWork;              // the next spot (along the furrow, round the green)
        }
        // the work taken home to their door: at the end of the day's, and now and then between spells
        if (spell && b.load && b.house >= 0 && b.phase == kNpcOut && !b.trip && !gathers(b) && (!b.workNow || npcRand(b.rng) < 0.2f)) {
          setTarget(b, b.door); b.takeHome = true; b.carry = b.load;
        } else if (b.fishHome) {
          b.fishHome = false; setTarget(b, b.door); b.takeHome = true;
        } else if (!b.takeHome) newTarget(b, evening);  // (stopped on the way home with a load: on with it)
      }
      c.mode = kNpcStand;
    } else {
      V3 d = b.target - s.pos; d.y = 0.f;
      if (checked && len(d) < 0.7f && b.viaLeg) {  // at a waypoint: on to the next (without stopping)
        if (b.pathK + 1 < int(b.path.size())) {
          b.target = b.path[size_t(++b.pathK)]; b.viaLeg = b.pathK + 1 < int(b.path.size());
          if (b.onRoad) b.roadK = b.pathK;
          ++b.serial; b.progBest = 1e30f; b.progT = 0.f;
        } else routeTo(b, b.finalTarget);  // past a way round: the way on from here
        c.mode = kNpcWalk;
      } else if (checked && len(d) < 0.4f) {
        b.fails = b.blockedN = 0;
        if (b.trip && b.phase == kNpcOut && tripArrived(b)) {  // the end of a leg of a day out: the next
          c.mode = kNpcWalk; c.target = b.target; c.serial = b.serial;
          if (b.appear) { c.mode = kNpcAppear; b.appear = false; }
          return;
        }
        if (b.phase == kNpcGoingHome && b.house >= 0) {          // on the porch: in through the doorway
          b.phase = kNpcEntering; setTarget(b, b.inside, false); c.mode = kNpcWalk; c.target = b.target; c.serial = b.serial;
          return;
        } else if (b.phase == kNpcEntering) {
          const HomeSeat *hs = homeSeat(i);                         // inside: an evening at the table, if it's still early
          if (hs && night && std::fmod(hour - bed + 48.f, 24.f) < kHomeEvening - 0.1f) {
            b.phase = kNpcHome; b.homeK = 0; setTarget(b, hs->near, false);
            c.mode = kNpcWalk; c.target = b.target; c.serial = b.serial;
            return;
          }
          b.phase = kNpcIndoors;                                    // else out of sight for the night
        } else if (b.phase == kNpcLeaving) {
          b.phase = kNpcOut; b.wait = 0.5f + 2.f * npcRand(b.rng);  // out of the door: a look at the day, then off
        } else if (b.phase == kNpcGoingHome) {
          if (len(cam - s.pos) > kNpcHideDist) b.phase = kNpcIndoors;  // home: in through the door
          else b.wait = 1.f + npcRand(b.rng);                           // someone's watching: linger on the doorstep
        } else if (b.takeHome) {                                    // at their door: the load put down inside
          if (getenv("PVC_NPCLOG")) printf("load: %s puts down load %d at their door at %.2f\n", name(i), b.carry, hour);
          b.takeHome = false; b.wait = 1.5f + 2.f * npcRand(b.rng);
        } else if (b.toBoat) {                                      // beside the boat: in, and off
          if (getenv("PVC_NPCLOG") || getenv("PVC_TALKLOG")) printf("boat: %s getting in at %.2f\n", name(i), hour);
          b.toBoat = false; b.boatK = 2; b.boatT = 0.f; b.boatWk = 0;
          b.boatP = b.boatHome; b.boatYaw = b.boatHomeYaw; b.drawP = s.pos; b.drawYaw = s.yaw;
          b.boatTo = hour + 2.f * rowHours(b) + b.boatFish + 0.15f;  // (back in: out there, fishing, back)
          c.mode = kNpcHidden; c.target = b.target; c.serial = b.serial;
          return;
        } else if (b.meetGo) {                                      // beside the friend: a good chat (the village says how it goes)
          b.meetGo = false;
          const int j = b.meet;
          if (j >= 0 && j < n_ && brains_[size_t(j)].meet == i) {
            b.wait = 8.f + 7.f * npcRand(b.rng);
            brains_[size_t(j)].wait = b.wait + 0.3f;
            b.meetAt = brains_[size_t(j)].meetAt = clock_;
            if (meets_.size() < 64) meets_.push_back({i, j});
            if (getenv("PVC_NPCLOG")) printf("meet: %s and %s stop to talk\n", name(i), name(j));
          } else b.wait = 1.f + npcRand(b.rng);
        } else if (b.toWork) {                                      // at work: a good long while at this spot
          b.atWork = true; b.wait = 25.f + 35.f * npcRand(b.rng);
        } else if (b.toStall) {                                     // at the stall: a good long while
          b.atStall = true; b.wait = 30.f + 30.f * npcRand(b.rng);
        } else if (b.browse) b.wait = 5.f + 9.f * npcRand(b.rng);  // looking over the goods
        else if (b.gatherSpot && gathers(b)) b.wait = 8.f + 14.f * npcRand(b.rng);  // in the ring: a good while, then another spot
        else if (b.toDate) b.wait = dating(b) ? 20.f : 1.f;                         // where they're to be: there till it's over
        else if (b.toPump) b.wait = 10.f + 16.f * npcRand(b.rng);                   // by the pump: filling a bucket, a word with whoever's there
        else b.wait = (b.ailing ? 6.f : 1.5f) + (b.ailing ? 10.f : 6.f) * npcRand(b.rng);  // arrived: stand around (the ill, longer)
        c.mode = b.phase == kNpcIndoors ? kNpcHidden : kNpcStand;
      } else if (s.blocked) {
        b.wait = 0.5f + npcRand(b.rng);  // stuck: pause, then try somewhere else
        if (++b.blockedN > 8) { b.blockedN = 0; b.noRoute = true; }  // (again and again: there's no getting there)
        c.mode = kNpcStand;
      } else if (len(d) < b.progBest - 0.3f) {
        b.progBest = len(d); b.progT = 0.f;
        c.mode = kNpcWalk;
      } else if ((b.progT += dt) > 4.f) {  // no closer for a while (walked into a corner): a way round, else give up on it
        if (detour(b, s)) c.mode = kNpcWalk;
        else {
          if (b.toWork) dropWorkSpot(b, i, "can't be walked to");
          if (b.toBoat) b.boatDone = true;
          b.progBest = 1e30f; b.progT = 0.f;
          b.wait = 0.5f + npcRand(b.rng);
          c.mode = kNpcStand;
        }
      } else c.mode = kNpcWalk;
    }
    c.target = b.target; c.serial = b.serial;
    if (b.appear) { c.mode = kNpcAppear; b.appear = false; }
  }

  static constexpr float kDrawDist = 120.f;
  static constexpr float kLodNear = 20.f, kLodFar = 40.f;  // past these, posed every 2nd / 4th frame
  bool lod_ = true;
  std::vector<char> posedNow_;
  static constexpr size_t kGridVoxels = size_t(4) << 20;  // per NPC (8 MB of fp16)
  static constexpr int kRing = 8;                          // host copies stay alive until their async uploads have run
  struct Job { V3 lo; float voxel; int nx, ny, nz, count; long start; };
  struct Upload { CharPrim prims[kMaxNpcs * kMaxCharPrims]; sycl::float4 bounds[kMaxNpcs * kMaxCharPrims]; Job jobs[kMaxNpcs]; };
  struct WorldPart { NpcBound nb; CharacterSDF chars[kMaxNpcs]; };
  static_assert(offsetof(WorldState, npcs) - offsetof(WorldState, npcBound) == offsetof(WorldPart, chars), "WorldPart must match WorldState");
  struct Npc {
    std::string name;
    CharacterParams params, summer;  // summer: their clothes while the winter ones are on (setWinter)
    CharacterAnim anim;
    CharPose pose;
    uint32_t lastBake = ~0u;  // bake() call it was last drawn in, and its transform then (motion vectors)
    V3 lastPos{0, 0, 0}; float lastCos = 1.f, lastSin = 0.f;
  };
  sycl::queue &q_, &gq_;
  std::vector<Npc> npcs_;
  bool winter_ = false;
  std::vector<NpcBrain> brains_;
  std::function<float(float, float)> ground_;
  uint32_t seed_ = 0;
  std::vector<NpcHome> homes_;
  NpcBody *dev_ = nullptr, *host_ = nullptr, *hostNext_ = nullptr;  // hostNext_: the walk in flight's readback
  NpcCmd *cmdDev_ = nullptr, *cmdHost_ = nullptr, *cmdStage_ = nullptr;
  sycl::event readEv_; bool pending_ = false;
  sycl::half *grids_ = nullptr;
  Upload *upDev_ = nullptr, *upHost_ = nullptr;
  WorldPart *worldHost_ = nullptr;
  int n_ = 0, base_ = 0;
  uint32_t slot_ = 0;
  long lastVoxels_ = 0;
  int drawn_ = 0;
  std::vector<char> humanOf_, handOn_; std::vector<V3> handTo_; std::vector<int> drawnIdx_; std::vector<CharPose> propPose_;
  std::vector<V3> avoid_;  // (x, z, r)
  bool gatherOn_ = false; std::vector<V3> gatherC_; float gatherUntil_ = 0.f;  // gatherC_[village] (y -1e9: none there)
  bool dating(const NpcBrain &b) const { return b.dateUntil >= 0.f && !b.trip && !b.ailing; }
  bool gathers(const NpcBrain &b) const {
    if (atParty(b)) return true;
    return gatherOn_ && !b.gone && !b.trip && size_t(b.group) < gatherC_.size() && gatherC_[size_t(b.group)].y > -1e8f;
  }
  bool atParty(const NpcBrain &b) const { const long i = &b - brains_.data(); return partyOn_ && !b.gone && !b.trip && size_t(i) < partyGuest_.size() && partyGuest_[size_t(i)]; }
  V3 gatherCenter(const NpcBrain &b) const { return atParty(b) ? partyC_ : gatherC_[size_t(b.group)]; }  // (your party's guests: your yard)
  bool partyOn_ = false; V3 partyC_{}; float partyUntil_ = 0.f; std::vector<char> partyGuest_;
  V3 playerFwd_{0, 0, 1}; bool playerMoving_ = false, playerAshore_ = true; float playerSpeed_ = 0.f, clock_ = 0.f;  // (companions: the player's heading; a clock for glances)
  bool lanternsOut_ = false; std::vector<V3> lanterns_;
  std::vector<std::pair<int, V3>> workDone_;
  std::vector<WalkGrid> walk_;  // one per village (group)
  std::vector<std::vector<std::vector<V3>>> roads_;  // roads_[from][to]: footpath nodes from one green to the other
  float hour_ = 12.f; V3 camFwd_{0, 0, 1};
  int marketAt_ = -1; std::vector<V3> marketFronts_, marketStalls_; float marketFrom_ = 0.f, marketTo_ = 0.f;
  std::vector<V3> pumps_;  // (per group: its green's pump, y -1e9: none)
  bool stallNow(const NpcBrain &b) const {  // at their stall's village, in its hours, free
    return b.stallAt >= 0 && hour_ >= b.stallFrom && hour_ < b.stallTo && b.phase == kNpcOut && !b.ailing && !b.calling && !b.guest &&
           !b.companion && b.at == b.stallAt && (b.trip == 0 || b.trip == 3);
  }
  std::vector<NpcGroup> groups_;
  std::vector<std::vector<HomeSeat>> homeSeats_;  // per house: its seats (setHomeSeats)
  int helper_ = -1;  // setHelper
  V3 player_{};      // where the player is (tick)
  std::vector<std::vector<int>> friends_;          // setFriends
  std::vector<std::pair<int, int>> meets_;         // chats begun (takeMeets)
  std::vector<int> traitOv_;                       // natures set (setTrait), -1: the hashed one
  int greeted_ = -1;                               // the last to wave (or blow a kiss) at you, since takeGreeting
  sycl::event lastEv_;
};
