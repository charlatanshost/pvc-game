// Errand and village-memory logic (errand.hpp), without the game: plays conversations
// through every kind of errand and checks the state and that every written line passes
// the same checks as the language model's replies (npcCheck).
// Build and run: tests/errand_test.sh
#include "../errand.hpp"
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
  int kinds[4] = {};
  for (uint32_t seed = 1; seed <= 40; ++seed) {
    Village v; v.resize(4); c.seed = seed; c.collected = 0; c.discovered = 0;
    TalkSpecial s;
    printf("seed %u\n", seed);
    CHECK(!v.greeting(c, 0, s));          // first meeting: the plain hello
    v.mem[0].talks = 1;
    CHECK(v.secondLine(c, 0, s));          // an errand
    CHECK(say("Rosa", s));
    CHECK(v.errand.kind != kErrNone && v.errand.giver == 0);
    ++kinds[v.errand.kind];
    CHECK(!v.hudLine(c).empty());
    TalkSpecial r; CHECK(v.secondLine(c, 0, r)); CHECK(say("Rosa", r));  // asked again: a reminder
    const int kind = v.errand.kind;
    if (kind == kErrDeliver) {
      int to = v.errand.target;
      CHECK(to != 0);
      int npc, poi; v.goal(c, npc, poi); CHECK(npc == to);
      CHECK(v.greeting(c, to, s)); CHECK(say(c.names[to], s));  // delivered
    } else if (kind == kErrVisit) {
      CHECK(!v.greeting(c, 0, s) || s.must.empty() || s.must[0] != c.pois[v.errand.poi]);  // not done before going there
      CHECK(v.update(c, v.errand.poi) != "");
      c.discovered |= 1u << v.errand.poi;
      CHECK(v.greeting(c, 0, s)); CHECK(say("Rosa", s));  // told about it
    } else {
      int need = v.errand.count;
      CHECK(v.update(c, -1) == "");
      c.collected += need; c.orbsLeft -= need;
      CHECK(v.update(c, -1) != "");
      CHECK(v.greeting(c, 0, s)); CHECK(say("Rosa", s));  // shown the orbs
      c.orbsLeft += need;
    }
    CHECK(v.errand.kind == kErrNone && v.favors == 1 && v.mem[0].helped == 1);
    // the rest of the village has heard
    int other = kind == kErrDeliver ? (v.news.target == 2 ? 3 : 2) : 2;
    v.mem[other].talks = 1;
    CHECK(v.secondLine(c, other, s));
    CHECK(say(c.names[other], s));
    // ... and a second time they have something else to say (a new errand: none is active)
    CHECK(v.secondLine(c, other, s) && v.errand.giver == other);
    v.errand = Errand{};  // (that errand might be for Bram, who would take it first)
    // memory: an orb they told you about, found or not
    v.mem[1].talks = 3; v.mem[1].orbTold = 2;
    CHECK(v.greeting(c, 1, s)); CHECK(say("Bram", s)); CHECK(v.mem[1].orbTold == -1);
    c.alive &= ~(1u << 5); v.mem[1].orbTold = 5;
    CHECK(v.greeting(c, 1, s)); CHECK(say("Bram", s));
    c.alive = 0xff;
    v.mem[1].poiTold = 0; c.discovered |= 1u;
    CHECK(v.greeting(c, 1, s)); CHECK(say("Bram", s));
  }
  printf("errand kinds offered: deliver %d, visit %d, orbs %d\n", kinds[1], kinds[2], kinds[3]);
  CHECK(kinds[1] && kinds[2] && kinds[3]);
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
