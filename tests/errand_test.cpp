// Errand and village-memory logic (errand.hpp), without the game: plays conversations
// through every kind of errand and checks the state and that every written line passes
// the same checks as the language model's replies (npcCheck).
// Build and run: tests/errand_test.sh
#include "../errand.hpp"
#include <cmath>
#include <cstdio>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)

static bool say(const char *who, const TalkSpecial &s) {
  TalkInfo t{}; t.name = who; t.age = 40; t.trait = "kind"; t.special = true; t.sp = s;
  bool ok = npcCheck(t, s.written);
  printf("  %-6s %s%s\n", who, s.written.c_str(), ok ? "" : "   <- FAILS ITS OWN CHECK");
  return ok;
}

int main() {
  VillageCtx c;
  c.names = {"Rosa", "Bram", "Ida", "Olav"};
  c.pois = {titleCase("NORTH CAPE"), titleCase("GREY CRAGS")};
  c.alive = 0xff; c.collected = 0; c.orbsLeft = 8;
  c.poiX = {0.f, 300.f}; c.poiZ = {200.f, -50.f};
  c.npcX = {10.f, 20.f, 30.f, 40.f}; c.npcZ = {0.f, 0.f, 5.f, 5.f};
  int spots = 0;
  c.clearSpot = [&](float x, float z) { ++spots; return (int(std::floor(x)) + int(std::floor(z))) % 3 == 0; };  // most spots blocked
  static const char *kNeedName[] = {"none", "gift", "borrow", "lost", "sick", "lonely", "curious", "orbs"};
  // every need, played through: offer, reminder, the steps, thanks, gossip
  int done[kNeedKinds] = {};
  for (uint32_t seed = 1; seed <= 24; ++seed)
    for (int need = 1; need < kNeedKinds; ++need) {
      Village v; v.resize(4); c.seed = seed; c.collected = 0; c.discovered = 0; c.day = 0; c.px = c.pz = 0.f;
      v.needDay = 0;  // no daily roll in this part
      NpcNeed nd; nd.kind = need; nd.other = 1 + int(seed % 3u); nd.item = need == kNeedBorrow ? kFoodItems[seed % 5u] : need == kNeedLonely ? 1 : int(seed % 8u);
      v.needs[0] = nd;
      TalkSpecial s;
      printf("seed %u, need %s\n", seed, kNeedName[need]);
      CHECK(!v.greeting(c, 0, s));  // first meeting: the plain hello
      v.mem[0].talks = 1;
      if (need == kNeedSick) { CHECK(v.ailing(0)); }
      CHECK(v.secondLine(c, 0, s)); CHECK(say("Rosa", s));  // the errand
      const Errand e = v.errand;
      CHECK(e.giver == 0 && e.need == need);
      static const int kKind[] = {0, kErrDeliver, kErrBorrow, kErrFetch, kErrFetch, kErrDeliver, kErrVisit, kErrOrbs};
      CHECK(e.kind == kKind[need]);
      CHECK(!v.hudLine(c).empty());
      TalkSpecial r; CHECK(v.secondLine(c, 0, r)); CHECK(say("Rosa", r));  // asked again: a reminder
      int npc, poi; bool item;
      if (e.kind == kErrDeliver) {
        CHECK(e.target == nd.other);
        v.goal(c, npc, poi, item); CHECK(npc == e.target && !item);
        CHECK(v.greeting(c, e.target, s)); CHECK(say(c.names[e.target], s));  // delivered
        if (need == kNeedLonely) {
          int a, b; CHECK(v.meeting(c.day, a, b) && a == e.target && b == 0);  // the friend goes to see them
          CHECK(!v.meeting(c.day + 1, a, b));
          CHECK(v.greeting(c, 0, s)); CHECK(say("Rosa", s)); CHECK(v.mem[0].metFriend == -1);  // "they came to see me"
        }
      } else if (e.kind == kErrBorrow) {
        v.goal(c, npc, poi, item); CHECK(npc == e.target);
        CHECK(!v.greeting(c, 0, s) || s.must.empty() || s.must[0] != kErrandItems[e.item][1]);  // no thanks before asking
        CHECK(v.greeting(c, e.target, s)); CHECK(say(c.names[e.target], s));  // the neighbor hands it over
        CHECK(v.errand.reached == 1 && v.errand.kind == kErrBorrow);
        v.goal(c, npc, poi, item); CHECK(npc == 0);
        CHECK(v.greeting(c, 0, s)); CHECK(say("Rosa", s));  // brought back
      } else if (e.kind == kErrVisit) {
        CHECK(!v.greeting(c, 0, s) || s.must.empty() || s.must[0] != c.pois[e.poi]);  // not done before going there
        CHECK(v.update(c, e.poi) != "");
        c.discovered |= 1u << e.poi;
        CHECK(v.greeting(c, 0, s)); CHECK(say("Rosa", s));  // told about it
      } else if (e.kind == kErrFetch) {
        CHECK(e.poi >= 0 && e.poi < 2);
        CHECK(need == kNeedSick ? e.item == kItemHerbs : e.item < kErrandItemCount);
        float dx = e.ix - c.poiX[e.poi], dz = e.iz - c.poiZ[e.poi], rr = std::sqrt(dx * dx + dz * dz);
        CHECK(rr >= 4.9f && rr <= 18.f);  // near the place
        CHECK((int(std::floor(e.ix)) + int(std::floor(e.iz))) % 3 == 0);  // in a clear spot
        float x, z; int it; CHECK(v.itemInWorld(x, z, it) && x == e.ix && it == e.item);
        v.goal(c, npc, poi, item); CHECK(item && npc < 0);
        c.px = e.ix + 3.f; c.pz = e.iz;
        CHECK(v.update(c, -1) == "");  // not close enough
        c.px = e.ix + 1.f;
        CHECK(v.update(c, -1) != "");  // picked up
        CHECK(!v.itemInWorld(x, z, it));
        v.goal(c, npc, poi, item); CHECK(npc == 0 && !item);
        CHECK(v.hudLine(c).find("BRING") != std::string::npos);
        CHECK(v.greeting(c, 0, s)); CHECK(say("Rosa", s));  // brought back
      } else {
        CHECK(v.update(c, -1) == "");
        c.collected += e.count; c.orbsLeft -= e.count;
        CHECK(v.update(c, -1) != "");
        CHECK(v.greeting(c, 0, s)); CHECK(say("Rosa", s));  // shown the orbs
        c.orbsLeft += e.count;
      }
      CHECK(v.errand.kind == kErrNone && v.favors == 1 && v.mem[0].helped == 1);
      CHECK(v.needs[0].kind == kNeedNone && !v.ailing(0));  // met
      ++done[need];
      // the rest of the village has heard
      int other = 1;
      while (other == e.target) ++other;
      v.mem[other].talks = 1;
      CHECK(v.secondLine(c, other, s)); CHECK(say(c.names[other], s));
      // no need: no errand from them
      CHECK(!v.secondLine(c, other, s) && v.errand.kind == kErrNone);
    }
  for (int k = 1; k < kNeedKinds; ++k) CHECK(done[k] == 24);
  {  // hints: someone without a need tells you about someone with one, once
    Village v; v.resize(4); c.day = 0; v.needDay = 0;
    v.needs[2] = NpcNeed{kNeedSick, -1, 0, 0, 0};
    v.mem[1].talks = 1; TalkSpecial s;
    CHECK(v.secondLine(c, 1, s)); CHECK(say("Bram", s)); CHECK(s.must.size() == 1 && s.must[0] == "Ida");
    CHECK(v.needs[2].hinted == 1);
    CHECK(!v.secondLine(c, 1, s));
    v.mem[2].talks = 1;
    CHECK(v.greeting(c, 2, s)); CHECK(say("Ida", s));  // poorly
  }
  {  // the daily roll: about half get a need, every kind comes up, at most one ill, needs fade
    int kinds[kNeedKinds] = {}, total = 0, days = 0;
    for (uint32_t seed = 1; seed <= 30; ++seed) {
      Village v; v.resize(4); c.seed = seed;
      for (int d = 0; d < 12; ++d) {
        c.day = d; v.newDay(c); ++days;
        int sick = 0;
        for (int i = 0; i < 4; ++i) {
          const NpcNeed &n = v.needs[size_t(i)];
          if (n.kind == kNeedNone) continue;
          sick += n.kind == kNeedSick;
          CHECK(d - n.day < kNeedDays);
          if (n.day == d) { ++kinds[n.kind]; ++total; }
          if (n.kind == kNeedGift || n.kind == kNeedBorrow || n.kind == kNeedLonely) CHECK(n.other >= 0 && n.other < 4 && n.other != i);
        }
        CHECK(sick <= 1);
        v.newDay(c);  // the same day again: nothing changes
      }
    }
    printf("needs per villager-day %.2f:", float(total) / float(days * 4));
    for (int k = 1; k < kNeedKinds; ++k) printf(" %s %d", kNeedName[k], kinds[k]);
    printf("\n");
    for (int k = 1; k < kNeedKinds; ++k) CHECK(kinds[k] > 0);
  }
  {  // nowhere clear: the lost thing can't be placed, so no errand (the need stays)
    VillageCtx b = c; b.clearSpot = [](float, float) { return false; };
    Village v; v.resize(4); v.needDay = 0; v.needs[0] = NpcNeed{kNeedLost, -1, 0, 0, 0}; v.mem[0].talks = 1; TalkSpecial s;
    v.secondLine(b, 0, s);
    CHECK(v.errand.kind == kErrNone && v.needs[0].kind == kNeedLost);
  }
  {  // memories
    Village v; v.resize(4); v.needDay = 0; TalkSpecial s;
    v.mem[1].talks = 3; v.mem[1].orbTold = 2;
    CHECK(v.greeting(c, 1, s)); CHECK(say("Bram", s)); CHECK(v.mem[1].orbTold == -1);
    c.alive &= ~(1u << 5); v.mem[1].orbTold = 5;
    CHECK(v.greeting(c, 1, s)); CHECK(say("Bram", s));
    c.alive = 0xff;
    v.mem[1].poiTold = 0; c.discovered |= 1u;
    CHECK(v.greeting(c, 1, s)); CHECK(say("Bram", s));
  }
  // the checks catch what they should
  {
    TalkInfo t{}; t.name = "Rosa"; t.special = true;
    t.sp = {"", "", {"honey", "Bram"}, -1};
    CHECK(npcCheck(t, "Take this honey to Bram, will you?"));
    CHECK(!npcCheck(t, "Take this jam to Bram, will you?"));          // wrong item
    CHECK(!npcCheck(t, "Take this honey to Bram, he lives north."));  // invented direction
    CHECK(!npcCheck(t, "Take this honey to Bram, 200 m away."));      // invented number
    t.sp = {"", "", {"North Cape"}, -1};
    CHECK(npcCheck(t, "Would you go and see North Cape for me?"));     // a name with a direction in it
    t.sp = {"", "", {"orb"}, 3};
    CHECK(npcCheck(t, "Find 3 more orbs and come show me!"));
    CHECK(!npcCheck(t, "Find 4 more orbs and come show me!"));
  }
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails ? 1 : 0;
}
