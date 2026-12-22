// Your pets (host only): a dog and a cat, each a stray at first. Feed a stray on kPetTrust days and
// it's yours: it follows you, sits when you stop, lies down and sleeps when you stay put; tell it to
// stay, or to go home (the dog sleeps before the stove, the cat on your bed). Pet it, feed it, play
// with it (the dog fetches a stick, the cat pounces); a pet left hungry, unplayed-with or unpetted
// grows lonely, then sulks (Pet::happy, PetPack::newDay).
// Following walks your own footsteps (PetPack::trail: where you've walked, on the ground), so a pet
// goes through doors and round whatever you went round; across open ground it cuts straight
// (PetWorld::clear). It waits at the shore rather than swim, and catches up out of sight.
// Drawn as items (scene.hpp petShape, shapes 55 dog, 56 cat, 57 the stick). No GPU work of its own.
#pragma once
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

enum PetKind { kPetDog = 0, kPetCat = 1, kPets = 2 };
enum PetMode { kPetStray = 0, kPetFollow = 1, kPetStay = 2, kPetHome = 3 };
enum PetAct { kPaNone = 0, kPaEat, kPaPetted, kPaFetchOut, kPaFetchGrab, kPaFetchBack, kPaCrouch, kPaLeap, kPaGreet };
enum PetPost { kPoStand = 0, kPoSit = 1, kPoLie = 2, kPoBow = 3, kPoLeap = 4 };
constexpr int kPetCoats = 8, kPetMarks = 4;
static const char *kPetCoatName[kPetCoats] = {"BLACK", "CREAM", "GOLDEN", "GINGER", "CHOCOLATE", "GREY", "TAN", "WHITE"};
static const char *kPetMarkName[kPetMarks] = {"PLAIN", "WHITE SOCKS", "PATCHES", "STRIPES"};
static const char *kPetKindName[kPets] = {"DOG", "CAT"};
constexpr int kPetTrust = 3;      // days you've fed a stray before it's yours
constexpr int kPetNameMax = 10;   // letters in a name
constexpr float kPetReach = 2.4f; // E: the pet within this in front of you (PetPack::near)
// A name as typed or saved: letters only, upper case, at most kPetNameMax
static inline std::string petName(const std::string &in) {
  std::string o;
  for (char ch : in) if (std::isalpha((unsigned char)ch) && o.size() < size_t(kPetNameMax)) o += char(std::toupper((unsigned char)ch));
  return o;
}

// What the pets know of the world (main.cpp fills it).
struct PetWorld {
  std::function<float(float, float)> ground;       // the terrain's height
  std::function<bool(float, float)> wet;           // open water here (not a deck or a bridge)
  std::function<bool(float, float, float)> clear;  // outdoors, room for a body of radius r (CreatureWorld::walkable)
  std::function<bool(float, float)> inHouse;       // inside your house's walls
  std::function<bool(float, float, float)> seen;   // in the camera's view
  bool home = false;                               // you have a house
  float homeX = 0.f, homeZ = 0.f, homeR = 13.f;    // its middle; your yard reaches this far
  float bedX[kPets] = {}, bedY[kPets] = {}, bedZ[kPets] = {}, bedYaw[kPets] = {};  // where each sleeps at home
};

struct TrailPt { float x, y, z; double s; bool wet; };  // where you walked (feet), how far along

struct Pet {
  // saved
  int kind = kPetDog, mode = kPetStray;
  std::string name;
  int coat = 2, marks = 1, ears = 1;           // kPetCoats, kPetMarks; the dog's ears: 0 pricked, 1 floppy
  float x = 0.f, y = 0.f, z = 0.f, yaw = 0.f;
  float spotX = 0.f, spotY = 0.f, spotZ = 0.f;  // a stray's haunt; where it was told to stay
  int trust = 0;                                // a stray: days you've fed it
  int fedDay = -99, playDay = -99, pettedDay = -99, moodDay = -1;
  float happy = 60.f;                           // 0..100 (moodWord)
  int plays = 0, fedDays = 0;                   // played with, fed on so many days (yours)
  int joy = 0;                                  // it's been overjoyed
  // the moment (not saved)
  int post = kPoSit, postGoal = kPoSit; float postB = 1.f;  // posture, and how far into it
  float speed = 0.f, phase = 0.f, head = 0.f, headGoal = 0.f;
  bool wag = false, stick = false;
  int act = kPaNone; float actT = 0.f;
  float idle = 0.f;                // seconds caught up and still
  double cur = -1.0;               // how far along your trail (-1: off it)
  bool free = false;               // cutting straight across (not on the trail)
  bool beside = false;             // gone round to sit at your side while you stand still
  float side = 1.f;                // which side (kept, so it doesn't swap as it crosses behind you)
  float hop = 0.f;                 // a leap's height
  float tx = 0.f, tz = 0.f;        // where it's going (fetching, leaping)
  float sniffT = 0.f;
  uint32_t rng = 1u;

  bool yours() const { return mode != kPetStray; }
  const char *word() const { return kPetKindName[kind]; }
  std::string title() const { return yours() && !name.empty() ? name : std::string("THE STRAY ") + word(); }
  const char *moodWord() const {
    return happy >= 85.f ? "OVERJOYED" : happy >= 60.f ? "HAPPY" : happy >= 40.f ? "CONTENT" : happy >= 20.f ? "LONELY" : "SULKING";
  }
  bool sulking() const { return yours() && happy < 20.f; }
  float walk() const { return kind == kPetDog ? 1.4f : 1.f; }
  float trot() const { return kind == kPetDog ? 3.2f : 2.4f; }
  float run() const { return kind == kPetDog ? 8.5f : 7.f; }
  // scene.hpp petShape's pose
  float pose() const {
    const int gait = speed < 0.05f ? 0 : speed < 1.15f * trot() ? 1 : 2;
    const int hl = std::clamp(int(std::lround(head * 7.f)), 0, 7);
    const int code = std::clamp(post, 0, 4) * 4 + std::clamp(int(std::lround(postB * 3.f)), 0, 3);
    const int bits = 2 * gait + 8 * hl + 64 * code + (kind == kPetDog && ears ? 2048 : 0) + (stick ? 4096 : 0) + (wag ? 8192 : 0);
    return std::min(phase, 0.999f) + float(bits);
  }
};

class PetPack {
 public:
  Pet pets[kPets];
  std::deque<TrailPt> trail;
  // a thrown stick: in the air (flyT < flyDur), then on the ground till the dog has it
  bool stickOut = false; float stickX = 0.f, stickY = 0.f, stickZ = 0.f, stickYaw = 0.f;
  float stick0X = 0.f, stick0Y = 0.f, stick0Z = 0.f, stick1X = 0.f, stick1Y = 0.f, stick1Z = 0.f, flyT = 0.f;
  static constexpr float flyDur = 0.75f;
  std::vector<std::string> said;  // what happened, for the HUD (main.cpp says it)

  static uint32_t hash(uint32_t x) { x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16; return x; }
  static float rnd(uint32_t &s) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return float(s >> 8) * (1.f / 16777216.f); }

  // The strays at their haunts (a new game).
  void strays(float dx, float dy, float dz, float cx, float cy, float cz) {
    Pet &d = pets[kPetDog], &c = pets[kPetCat];
    d = Pet{}; c = Pet{};
    d.kind = kPetDog; d.coat = 2; d.marks = 1; d.ears = 1;
    c.kind = kPetCat; c.coat = 5; c.marks = 3; c.ears = 0;
    d.spotX = d.x = dx; d.spotY = d.y = dy; d.spotZ = d.z = dz; d.rng = 0x9E3779B1u;
    c.spotX = c.x = cx; c.spotY = c.y = cy; c.spotZ = c.z = cz; c.rng = 0x85EBCA77u;
    d.yaw = 0.6f; c.yaw = 2.4f;
    trail.clear(); stickOut = false;
  }

  // Your feet, each frame: a point every 0.35 m while you're on the ground.
  void record(float px, float py, float pz, bool onGround, const PetWorld &w) {
    if (!onGround) return;
    if (!trail.empty()) {
      const TrailPt &b = trail.back();
      const float d = std::hypot(px - b.x, pz - b.z);
      if (d < 0.35f && std::fabs(py - b.y) < 0.5f) return;
      if (d > 6.f) trail.clear();  // (a jump across the world: a new trail)
    }
    const double s = trail.empty() ? 0.0 : trail.back().s + std::hypot(px - trail.back().x, pz - trail.back().z);
    trail.push_back({px, py, pz, s, w.wet ? w.wet(px, pz) : false});
    while (trail.size() > 160) trail.pop_front();
  }

  // ---- what you do (each returns what the HUD says) ----
  // Food from the bag: the dog any dish, fish or eggs; the cat fish, eggs or a dish. The bag item used,
  // or -1 (in `item`).
  static int foodFor(int kind, const std::vector<int> &bag) {
    auto has = [&](int k) { return k >= 0 && k < int(bag.size()) && bag[size_t(k)] > 0; };
    const int dogOrder[] = {17, 15, 16, 18, 19, 12, 2}, catOrder[] = {12, 17, 2, 15, 16, 18, 19};  // (17 grilled fish, 12 fish, 2 eggs)
    for (int k : kind == kPetDog ? dogOrder : catOrder) if (has(k)) return k;
    return -1;
  }
  std::string feed(int i, std::vector<int> &bag, int day, const std::function<std::string(int)> &itemWord, bool &adopted) {
    Pet &p = pets[i]; adopted = false;
    if (p.fedDay == day) return p.yours() ? p.title() + " ISN'T HUNGRY - ONCE A DAY IS PLENTY" : "IT'S EATEN TODAY - COME BACK TOMORROW";
    const int f = foodFor(p.kind, bag);
    if (f < 0) return p.kind == kPetDog ? "NOTHING IN YOUR BAG FOR A DOG: A DISH, FISH OR EGGS" : "NOTHING IN YOUR BAG FOR A CAT: FISH, EGGS OR A DISH";
    --bag[size_t(f)];
    p.fedDay = day; p.act = kPaEat; p.actT = 2.4f; p.speed = 0.f; p.postGoal = kPoStand;
    const std::string w = itemWord(f);
    if (!p.yours()) {
      ++p.trust;
      if (p.trust >= kPetTrust) {
        p.mode = kPetFollow; p.happy = 70.f; p.moodDay = day; p.fedDays = 1; p.cur = -1.0; p.free = true;
        adopted = true;
        return "THE " + std::string(p.word()) + " FOLLOWS YOU NOW - IT'S YOURS";
      }
      if (p.trust == 1) return "THE STRAY " + std::string(p.word()) + " GULPS DOWN THE " + w + " AND WATCHES YOU, WARY";
      return p.kind == kPetDog ? "THE STRAY DOG EATS THE " + w + ", THEN SNIFFS YOUR HAND AND WAGS"
                               : "THE STRAY CAT EATS THE " + w + ", THEN RUBS AGAINST YOUR LEGS";
    }
    ++p.fedDays;
    p.happy = std::min(100.f, p.happy + 15.f);
    return p.title() + (p.kind == kPetDog ? " WOLFS DOWN THE " : " EATS THE ") + w;
  }
  std::string pat(int i, int day) {
    Pet &p = pets[i];
    if (!p.yours()) {
      if (p.trust == 0) { backOff(p); return "THE STRAY " + std::string(p.word()) + " BACKS AWAY - IT'S HUNGRY AND WARY"; }
      p.act = kPaPetted; p.actT = 2.f; p.wag = true;
      return p.kind == kPetDog ? "THE STRAY DOG LETS YOU SCRATCH BEHIND ITS EARS" : "THE STRAY CAT LETS YOU STROKE IT, ONCE";
    }
    p.happy = std::min(100.f, p.happy + (p.pettedDay == day ? 3.f : 10.f));
    p.pettedDay = day; p.act = kPaPetted; p.actT = 2.2f; p.speed = 0.f;
    p.postGoal = p.kind == kPetDog ? kPoSit : kPoStand;
    return p.kind == kPetDog ? p.title() + " LEANS INTO YOUR HAND, TAIL GOING" : p.title() + " PURRS AND PUSHES ITS HEAD INTO YOUR HAND";
  }
  // Play: the dog fetches a stick thrown ahead of you (fx, fz: where it lands, checked by main.cpp; fy its
  // ground); the cat pounces at a grass stalk you wave.
  std::string play(int i, int day, float px, float py, float pz, float fx, float fy, float fz, bool room) {
    Pet &p = pets[i];
    if (!p.yours()) return "THE STRAY ISN'T SURE OF YOU YET";
    if (p.act != kPaNone && p.act != kPaPetted) return p.title() + " IS BUSY";
    if (p.sulking()) { p.headGoal = 0.6f; return p.title() + " TURNS AWAY - FEED AND PET THEM FIRST"; }
    if (p.kind == kPetDog) {
      if (!room) return "NO ROOM TO THROW THE STICK HERE";
      stickOut = true; flyT = 0.f;
      stick0X = px; stick0Y = py + 1.4f; stick0Z = pz; stick1X = fx; stick1Y = fy; stick1Z = fz;
      stickX = px; stickY = stick0Y; stickZ = pz; stickYaw = std::atan2(fx - px, fz - pz);
      p.act = kPaFetchOut; p.actT = 12.f; p.tx = fx; p.tz = fz; p.postGoal = kPoStand; p.free = true; p.cur = -1.0;
      (void)day;
      return "YOU THROW THE STICK - " + p.title() + " BOUNDS AFTER IT";
    }
    p.act = kPaCrouch; p.actT = 1.3f; p.postGoal = kPoBow; p.speed = 0.f;
    p.tx = fx; p.tz = fz;  // (where the leap lands)
    return "YOU WAVE A GRASS STALK - " + p.title() + " CROUCHES, TAIL TWITCHING";
  }
  // Stay here, come along, or go home.
  std::string setMode(int i, int mode, const PetWorld &w) {
    Pet &p = pets[i];
    if (!p.yours()) return "";
    if (mode == kPetHome && !w.home) return "YOU HAVE NO HOME TO SEND " + p.title() + " TO";
    if (mode == p.mode) return "";
    p.mode = mode;
    if (mode == kPetStay) { p.spotX = p.x; p.spotY = p.y; p.spotZ = p.z; p.postGoal = kPoSit; return p.title() + " SITS AND STAYS"; }
    if (mode == kPetHome) { p.idle = 0.f; return p.title() + " TROTS OFF HOME"; }
    p.cur = -1.0; p.free = true; p.act = kPaNone; p.wag = true;
    return p.title() + (p.kind == kPetDog ? " JUMPS UP, READY TO GO" : " STRETCHES AND COMES ALONG");
  }

  // A new day (each one since the last, up to a week): a pet you didn't feed, play with or pet yesterday
  // is the less happy for it; one you did all three for is happier.
  void newDay(int day) {
    for (Pet &p : pets) {
      if (!p.yours()) continue;
      if (p.moodDay < 0) p.moodDay = day;
      for (int d = std::max(p.moodDay + 1, day - 7); d <= day; ++d) {
        const int y = d - 1;
        const bool f = p.fedDay == y, pl = p.playDay == y, pt = p.pettedDay == y;  // (only the last of each is known)
        p.happy += (f ? 0.f : -25.f) + (pl ? 0.f : -10.f) + (pt ? 0.f : -10.f) + (f && pl && pt ? 5.f : 0.f);
        p.happy = std::clamp(p.happy, 0.f, 100.f);
      }
      p.moodDay = std::max(p.moodDay, day);
    }
  }

  // ---- each frame ----
  // px..pz: your feet; moving: you're walking; hour: the clock.
  // yaw: the way you face.
  void update(float dt, float px, float py, float pz, float yaw, bool moving, float hour, int day, const PetWorld &w) {
    if (dt <= 0.f) return;
    dt = std::min(dt, 0.1f);
    if (stickOut && flyT < flyDur) {  // the stick in the air
      flyT = std::min(flyT + dt, flyDur);
      const float t = flyT / flyDur;
      stickX = stick0X + (stick1X - stick0X) * t; stickZ = stick0Z + (stick1Z - stick0Z) * t;
      stickY = stick0Y + (stick1Y - stick0Y) * t + 2.2f * t * (1.f - t);
      stickYaw += 9.f * dt;
    }
    const bool night = hour >= 21.5f || hour < 6.f;
    int following = 0;
    for (int i = 0; i < kPets; ++i) {
      Pet &p = pets[i];
      const float dx = px - p.x, dz = pz - p.z, dist = std::hypot(dx, dz);
      // at home by night (you in the yard or the house): to its bed, whether it came with you or was sent home
      const bool bedtime = night && w.home && inYard(w, px, pz) && (p.mode == kPetFollow || p.mode == kPetHome);
      const bool trails = !bedtime && (p.mode == kPetFollow || (p.mode == kPetHome && w.home && inYard(w, px, pz)));
      if (p.act != kPaNone) actStep(p, dt, px, py, pz, day, w);
      else if (p.mode == kPetStray) strayStep(p, dt, dist, dx, dz, night, w);
      else if (trails) followStep(p, dt, px, py, pz, yaw, moving, night, following++, w);
      else if (p.mode == kPetStay) stayStep(p, dt, dist, dx, dz, night);
      else homeStep(p, dt, dist, dx, dz, night, w);
      // posture: out of the old one, into the new
      if (p.post != p.postGoal) { p.postB -= 3.f * dt; if (p.postB <= 0.f) { p.postB = 0.f; p.post = p.postGoal; } }
      else if (p.post != kPoStand) p.postB = std::min(1.f, p.postB + 2.5f * dt);
      else p.postB = 0.f;
      p.head += std::clamp(p.headGoal - p.head, -2.f * dt, 2.f * dt);
      if (p.yours() && p.happy >= 85.f) p.joy = 1;
      const float stride = p.speed > 1.15f * p.trot() ? (p.kind == kPetDog ? 1.7f : 1.1f) : (p.kind == kPetDog ? 0.9f : 0.55f);
      p.phase = std::fmod(p.phase + (p.speed > 0.05f ? p.speed / stride : p.wag ? (p.kind == kPetDog ? 3.f : 0.5f) : 0.f) * dt, 1.f);
    }
  }

  // Pet i is near enough to you to press E: within kPetReach in front of you, or right at your feet
  // (not one sitting at your side: turn to it).
  int near(float px, float pz, float fx, float fz) const {
    int best = -1; float bd = 1e9f;
    for (int i = 0; i < kPets; ++i) {
      const Pet &p = pets[i];
      const float dx = p.x - px, dz = p.z - pz, d = std::hypot(dx, dz);
      const bool ahead = d < kPetReach && (dx * fx + dz * fz) > 0.4f * d;
      if ((ahead || d < 0.6f) && d < bd) { bd = d; best = i; }
    }
    return best;
  }

  static bool inYard(const PetWorld &w, float x, float z) { return w.home && std::hypot(x - w.homeX, z - w.homeZ) < w.homeR + 1.f; }

 private:
  static void turnTo(Pet &p, float goalYaw, float dt, float rate) {
    const float dy = std::remainder(goalYaw - p.yaw, 6.2831853f);
    p.yaw += std::clamp(dy, -rate * dt, rate * dt);
  }
  static void faceYou(Pet &p, float dx, float dz, float dt) { if (std::hypot(dx, dz) > 0.2f) turnTo(p, std::atan2(dx, dz), dt, 3.f); }
  static void accel(Pet &p, float goal, float dt) { p.speed += std::clamp(goal - p.speed, -10.f * dt, 8.f * dt); }
  static bool standing(const Pet &p) { return p.post == kPoStand || p.postB < 0.15f; }
  void backOff(Pet &p) { p.act = kPaNone; p.tx = p.x; p.tz = p.z; p.speed = 0.f; p.idle = -1.5f; }
  // a straight walk from a to b: inside the house, or across open dry ground
  static bool lineOk(const PetWorld &w, float ax, float az, float bx, float bz) {
    const bool ia = w.inHouse && w.inHouse(ax, az), ib = w.inHouse && w.inHouse(bx, bz);
    if (ia || ib) return ia && ib;
    const float L = std::hypot(bx - ax, bz - az);
    const int n = std::max(1, int(L / 0.4f));
    for (int k = 1; k <= n; ++k) {
      const float t = float(k) / float(n), x = ax + (bx - ax) * t, z = az + (bz - az) * t;
      if ((w.clear && !w.clear(x, z, 0.22f)) || (w.wet && w.wet(x, z))) return false;
    }
    return true;
  }
  float groundAt(const PetWorld &w, const Pet &p, float x, float z) const {
    if (w.inHouse && w.inHouse(x, z)) return p.y;  // (the floor's level: where it came in)
    return w.ground ? w.ground(x, z) : p.y;
  }
  // a straight step toward (tx, tz) at speed (its own height from the ground)
  void stepTo(Pet &p, float tx, float tz, float goalSpeed, float dt, const PetWorld &w) {
    const float ex = tx - p.x, ez = tz - p.z, d = std::hypot(ex, ez);
    if (d > 0.05f) turnTo(p, std::atan2(ex, ez), dt, goalSpeed > p.trot() ? 7.f : 4.f);
    accel(p, standing(p) ? goalSpeed : 0.f, dt);
    const float step = std::min(p.speed * dt, d);
    if (step > 0.f && d > 0.f) { p.x += ex / d * step; p.z += ez / d * step; p.y = groundAt(w, p, p.x, p.z); }
  }
  // the point s along the trail
  bool trailAt(double s, float &x, float &y, float &z, size_t &k) const {
    if (trail.empty()) return false;
    if (s <= trail.front().s) { x = trail.front().x; y = trail.front().y; z = trail.front().z; k = 0; return true; }
    size_t lo = 0, hi = trail.size() - 1;
    if (s >= trail[hi].s) { x = trail[hi].x; y = trail[hi].y; z = trail[hi].z; k = hi; return true; }
    while (hi - lo > 1) { const size_t m = (lo + hi) / 2; (trail[m].s <= s ? lo : hi) = m; }
    const TrailPt &a = trail[lo], &b = trail[hi];
    const float t = b.s > a.s ? float((s - a.s) / (b.s - a.s)) : 0.f;
    x = a.x + (b.x - a.x) * t; y = a.y + (b.y - a.y) * t; z = a.z + (b.z - a.z) * t; k = lo;
    return true;
  }
  // the trail point nearest the pet, among the recent ones (-1: none within r)
  double joinAt(const Pet &p, float r) const {
    double best = -1.0; float bd = r;
    for (size_t k = trail.size(); k-- > 0 && trail.size() - k < 120;) {
      const float d = std::hypot(trail[k].x - p.x, trail[k].z - p.z);
      if (d < bd && std::fabs(trail[k].y - p.y) < 0.6f) { bd = d; best = trail[k].s; }
    }
    return best;
  }
  void idleStep(Pet &p, float dt, float dx, float dz, bool night, bool hum) {
    p.idle += dt; accel(p, 0.f, dt);
    faceYou(p, dx, dz, dt);
    const float near = std::hypot(dx, dz);
    p.postGoal = p.idle > (night ? 15.f : 25.f) ? kPoLie : p.idle > 1.2f ? kPoSit : kPoStand;
    const bool asleep = p.post == kPoLie && p.idle > (night ? 25.f : 70.f);
    p.sniffT -= dt;
    if (p.sniffT < -6.f - 6.f * rnd(p.rng)) p.sniffT = 1.5f;
    p.headGoal = asleep ? 1.f : p.postGoal == kPoStand && p.sniffT > 0.f ? 0.8f : 0.f;
    p.wag = hum && !asleep && p.happy >= 40.f && near < 3.5f && p.idle < 12.f;
  }
  void followStep(Pet &p, float dt, float px, float py, float pz, float yaw, bool moving, bool night, int nth, const PetWorld &w) {
    const float dx = px - p.x, dz = pz - p.z;
    // you've stopped: round to your side (the side it's on; the second pet the other) to sit, out of the view behind you
    if (p.beside || (!moving && p.idle > 0.6f && !p.free && std::hypot(dx, dz) < 6.f)) {
      if (moving) { p.beside = false; p.free = true; p.cur = -1.0; }
      else {
        const float rx = std::cos(yaw), rz = -std::sin(yaw), fx = std::sin(yaw), fz = std::cos(yaw);
        if (!p.beside) { p.side = (-dx * rx - dz * rz) >= 0.f ? 1.f : -1.f; if (nth > 0) p.side = -p.side; }
        const float sg = p.side;
        const bool inside = w.inHouse && w.inHouse(px, pz);
        float sx = 0.f, sz = 0.f; bool ok = false;
        const float cand[4][2] = {{sg * 1.05f, -0.25f}, {sg * 1.f, -0.9f}, {-sg * 1.05f, -0.25f}, {-sg * 1.f, -0.9f}};
        for (int c = 0; c < 4 && !ok; ++c) {  // (beside you, or a little back; this side first)
          sx = px + rx * cand[c][0] + fx * cand[c][1]; sz = pz + rz * cand[c][0] + fz * cand[c][1];
          ok = !inside ? (lineOk(w, p.x, p.z, sx, sz) && w.clear && w.clear(sx, sz, 0.25f)) : (w.inHouse(sx, sz) && w.inHouse(p.x, p.z));
        }
        const float sd = std::hypot(sx - p.x, sz - p.z);
        if (sd > 0.2f && ok && (p.beside || sd < 5.5f)) {
          p.beside = true; p.postGoal = kPoStand; p.wag = false;
          // still on your other side: round behind you first, not through your legs
          const float lat = -dx * rx - dz * rz, fwd = -dx * fx - dz * fz, sl = (sx - px) * rx + (sz - pz) * rz;
          if (lat * sl < 0.f && std::fabs(lat) > 0.05f && fwd > -1.2f && !inside) {
            const float wx = px - fx * 1.3f, wz = pz - fz * 1.3f;
            if (lineOk(w, p.x, p.z, wx, wz)) { stepTo(p, wx, wz, p.walk(), dt, w); return; }
          }
          stepTo(p, sx, sz, p.walk(), dt, w);
          return;
        }
        if (p.beside) { idleStep(p, dt, dx, dz, night, true); return; }  // (sitting there, looking up at you)
      }
    }
    const float back = (p.kind == kPetDog ? 1.8f : 2.6f) + (nth > 0 ? 1.2f : 0.f) + (p.sulking() ? 2.f : 0.f);
    const double sEnd = trail.empty() ? 0.0 : trail.back().s;
    const double sGoal = std::max(trail.empty() ? 0.0 : trail.front().s, sEnd - back);
    float gx = px, gy = py, gz = pz; size_t gk = 0;
    if (!trailAt(sGoal, gx, gy, gz, gk)) { gx = px; gy = py; gz = pz; }
    const bool inHome = p.mode == kPetHome;
    if (inHome && !inYard(w, gx, gz)) { idleStep(p, dt, dx, dz, night, true); return; }  // (not past the yard)
    // off the trail: join it where it passes, or cut across to it, or catch up out of sight
    if (p.cur < 0.0 || trail.empty() || p.cur < trail.front().s) {
      const double j = trail.empty() ? -1.0 : joinAt(p, 1.0f);
      if (j >= 0.0) { p.cur = j; p.free = false; }
      else p.free = true;
    }
    const float gd = std::hypot(gx - p.x, gz - p.z);
    if (p.free) {
      if (gd < 0.35f) { p.free = false; p.cur = sGoal; }
      else if (lineOk(w, p.x, p.z, gx, gz)) {
        p.idle = 0.f; p.postGoal = kPoStand; p.headGoal = 0.1f; p.wag = false;
        stepTo(p, gx, gz, std::min(p.run(), 0.6f + 2.2f * gd), dt, w);  // (as fast as the gap asks)
        if (!(w.inHouse && w.inHouse(p.x, p.z))) p.y = groundAt(w, p, p.x, p.z);
        return;
      } else if (!w.seen || !w.seen(p.x, p.y, p.z) || gd > 60.f) {  // out of sight: there already
        if (!inHome || inYard(w, gx, gz)) {
          if (!(w.wet && w.wet(gx, gz))) { p.x = gx; p.y = gy; p.z = gz; p.cur = sGoal; p.free = false; p.speed = 0.f; }
        }
        return;
      } else { idleStep(p, dt, dx, dz, night, true); return; }  // (in sight, no way across: it waits)
    }
    // on the trail: walk it up to the goal, not into the water; cut across where that's shorter and clear
    double gap = sGoal - p.cur;
    if (gap > 3.0 && gd < 0.6 * gap && lineOk(w, p.x, p.z, gx, gz)) { p.free = true; return; }
    if (gap > 35.0 && (!w.seen || !w.seen(p.x, p.y, p.z))) { p.cur = std::max(trail.front().s, sGoal - 3.0); gap = sGoal - p.cur; }
    if (gap > 0.03) {
      p.idle = 0.f; p.postGoal = kPoStand; p.wag = false; p.headGoal = p.sulking() ? 0.5f : 0.1f;
      const float goal = std::min(p.run(), 0.6f + 2.2f * float(gap));  // (keeping pace with you: faster as it falls behind)
      accel(p, standing(p) ? goal * (p.sulking() ? 0.6f : 1.f) : 0.f, dt);
      double ns = std::min(sGoal, p.cur + double(p.speed * dt));
      float nx, ny, nz; size_t k;
      trailAt(ns, nx, ny, nz, k);
      if (k + 1 < trail.size() && trail[k + 1].wet) {  // the shore: it waits here
        ns = std::max(p.cur, trail[k].s); trailAt(ns, nx, ny, nz, k); p.speed = 0.f;
        idleStep(p, dt, dx, dz, night, true);
      }
      if (std::hypot(nx - p.x, nz - p.z) > 0.01f) turnTo(p, std::atan2(nx - p.x, nz - p.z), dt, 8.f);
      p.x = nx; p.y = ny; p.z = nz; p.cur = ns;
    } else idleStep(p, dt, dx, dz, night, true);
  }
  void stayStep(Pet &p, float dt, float dist, float dx, float dz, bool night) {
    accel(p, 0.f, dt);
    if (dist < 3.f && p.idle > 3.f) p.idle = 1.3f;  // you came back: up, wagging
    idleStep(p, dt, dx, dz, night, dist < 8.f);
    if (dist > 8.f) p.headGoal = p.post == kPoLie ? p.headGoal : 0.f;
  }
  void homeStep(Pet &p, float dt, float dist, float dx, float dz, bool night, const PetWorld &w) {
    const int i = p.kind;
    const float bx = w.bedX[i], bz = w.bedZ[i];
    const float bd = std::hypot(bx - p.x, bz - p.z);
    if (bd > 0.3f) {  // not in its bed: walks there if it can, else goes when you're not looking
      if (lineOk(w, p.x, p.z, bx, bz) && bd < 25.f) { p.postGoal = kPoStand; stepTo(p, bx, bz, p.trot(), dt, w); return; }
      if (!w.seen || !w.seen(p.x, p.y, p.z)) { p.x = bx; p.y = w.bedY[i]; p.z = bz; p.yaw = w.bedYaw[i]; p.idle = 30.f; p.speed = 0.f; p.cur = -1.0; }
      else idleStep(p, dt, dx, dz, night, dist < 6.f);
      return;
    }
    p.y = w.bedY[i];
    accel(p, 0.f, dt);
    p.idle += dt;
    p.postGoal = dist < 4.f && p.idle < 8.f ? kPoSit : kPoLie;
    p.headGoal = p.postGoal == kPoLie && (night || p.idle > 40.f) ? 1.f : 0.f;
    if (dist < 6.f && p.postGoal == kPoSit) faceYou(p, dx, dz, dt);
    else if (p.post == kPoLie) turnTo(p, w.bedYaw[i], dt, 1.5f);  // (lying down: settled along its bed)
  }
  void strayStep(Pet &p, float dt, float dist, float dx, float dz, bool night, const PetWorld &w) {
    // a step or two away from you while it doesn't trust you; back to its haunt after
    const float hx = p.idle < 0.f ? p.x - dx / std::max(dist, 0.1f) * 1.5f : p.spotX, hz = p.idle < 0.f ? p.z - dz / std::max(dist, 0.1f) * 1.5f : p.spotZ;
    if (p.idle < 0.f) {
      p.idle += dt;
      if (lineOk(w, p.x, p.z, hx, hz)) { p.postGoal = kPoStand; stepTo(p, hx, hz, p.walk() * 1.5f, dt, w); return; }
      p.idle = 0.f;
    }
    if (std::hypot(p.spotX - p.x, p.spotZ - p.z) > 0.3f && dist > 4.f) { p.postGoal = kPoStand; stepTo(p, p.spotX, p.spotZ, p.walk(), dt, w); return; }
    if (p.trust == 0 && dist < 1.1f) { backOff(p); return; }
    accel(p, 0.f, dt);
    p.idle = std::max(p.idle, 0.f) + dt;
    const bool watching = dist < 7.f;
    p.postGoal = night && !watching ? kPoLie : watching || p.kind == kPetCat ? kPoSit : kPoLie;
    p.headGoal = night && !watching ? 1.f : 0.f;
    p.wag = p.trust > 0 && dist < 4.f && p.kind == kPetDog;
    if (watching) faceYou(p, dx, dz, dt);
  }
  void actStep(Pet &p, float dt, float px, float py, float pz, int day, const PetWorld &w) {
    p.actT -= dt;
    const float dx = px - p.x, dz = pz - p.z;
    switch (p.act) {
      case kPaEat:  // head down to the food
        accel(p, 0.f, dt); p.postGoal = kPoStand; p.headGoal = 1.f; p.wag = p.kind == kPetDog;
        if (p.actT <= 0.f) { p.act = kPaNone; p.headGoal = 0.f; p.idle = 1.f; }
        break;
      case kPaPetted:
        accel(p, 0.f, dt); faceYou(p, dx, dz, dt); p.headGoal = 0.f; p.wag = true;
        if (p.actT <= 0.f) { p.act = kPaNone; p.idle = 2.f; }
        break;
      case kPaFetchOut: {  // after the stick; picks it up once it's down
        const float d = std::hypot(p.tx - p.x, p.tz - p.z);
        p.postGoal = kPoStand; p.headGoal = 0.f; p.wag = false;
        if (d > 0.45f) stepTo(p, p.tx, p.tz, p.run(), dt, w);
        else { accel(p, 0.f, dt); if (flyT >= flyDur) { p.act = kPaFetchGrab; p.actT = 0.5f; } }
        if (p.actT <= 0.f) { p.act = kPaNone; stickOut = false; }  // (couldn't get there)
        break;
      }
      case kPaFetchGrab:
        accel(p, 0.f, dt); p.headGoal = 1.f;
        if (p.actT <= 0.f) { p.stick = true; stickOut = false; p.act = kPaFetchBack; p.actT = 12.f; p.headGoal = 0.f; }
        break;
      case kPaFetchBack: {  // back to your feet with it
        const float d = std::hypot(dx, dz);
        p.postGoal = kPoStand; p.wag = true;
        if (d > 1.0f) stepTo(p, px, pz, d > 4.f ? p.run() : p.trot(), dt, w);
        if (d <= 1.0f || p.actT <= 0.f) {
          p.stick = false; p.act = kPaGreet; p.actT = 1.8f; p.speed = 0.f;
          p.happy = std::min(100.f, p.happy + (p.playDay == day ? 3.f : 8.f)); ++p.plays; p.playDay = day;  // (the first game of the day counts most)
          said.push_back(p.title() + " DROPS THE STICK AT YOUR FEET");
        }
        break;
      }
      case kPaCrouch:  // the cat, low, wiggling; then the leap
        accel(p, 0.f, dt); p.postGoal = kPoBow; p.headGoal = 0.3f; p.wag = true;
        turnTo(p, std::atan2(p.tx - p.x, p.tz - p.z), dt, 4.f);
        if (p.actT <= 0.f) { p.act = kPaLeap; p.actT = 0.45f; p.post = kPoLeap; p.postGoal = kPoLeap; p.postB = 1.f; p.wag = false; }
        break;
      case kPaLeap: {
        const float t = 1.f - std::max(p.actT, 0.f) / 0.45f;
        p.hop = 0.28f * 4.f * t * (1.f - t);
        const float ex = p.tx - p.x, ez = p.tz - p.z, d = std::hypot(ex, ez);
        if (d > 0.02f) { const float st = std::min(d, 2.4f * dt); p.x += ex / d * st; p.z += ez / d * st; p.y = groundAt(w, p, p.x, p.z); }
        if (p.actT <= 0.f) {
          p.hop = 0.f; p.act = kPaGreet; p.actT = 1.f; p.post = kPoStand; p.postB = 0.f; p.postGoal = kPoSit;
          p.happy = std::min(100.f, p.happy + (p.playDay == day ? 3.f : 8.f)); ++p.plays; p.playDay = day;  // (the first game of the day counts most)
          said.push_back(p.title() + " POUNCES - AND LOOKS VERY PLEASED");
        }
        break;
      }
      case kPaGreet:
        accel(p, 0.f, dt); faceYou(p, dx, dz, dt); p.wag = true; p.headGoal = 0.f;
        if (p.actT <= 0.f) { p.act = kPaNone; p.idle = 1.3f; p.cur = -1.0; p.free = true; }
        break;
      default: p.act = kPaNone;
    }
    (void)py;
  }
};

// What a pet says under the speak-with-animals spell (main.cpp): by kind, whether it's yours, and
// how happy it is; h picks among them.
static inline const char *petSpeaks(const Pet &p, uint32_t h) {
  static const char *kDog[] = {"Is that a stick? It's a stick! Throw it. Please throw it.",
                               "You're back! You were gone for AGES.", "I smelled a fox today. I didn't chase it. I wanted to.",
                               "Best day. Every day is the best day.", "I love you. Also, is there supper?"};
  static const char *kCat[] = {"I suppose you may stay. For now.", "The last fish was adequate. Adequate.",
                               "I was not asleep. I was thinking.", "You may scratch my ears. Not there. There.",
                               "I caught a moth. You're welcome."};
  if (!p.yours()) return p.kind == kPetDog ? "You smell of supper. Are you friendly? You seem friendly." : "I am watching you. Bring fish.";
  if (p.happy < 35.f) return p.kind == kPetDog ? "You haven't played with me in a while..." : "My bowl has been empty an unreasonable time.";
  return p.kind == kPetDog ? kDog[h % 5u] : kCat[h % 5u];
}
