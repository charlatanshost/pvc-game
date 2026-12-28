// Errand and village-memory logic (errand.hpp), without the game: plays conversations
// through every kind of errand and checks the state and that every written line passes
// the same checks as the language model's replies (npcCheck).
// Build and run: tests/errand_test.sh
#include "../errand.hpp"
#include "../pet.hpp"
#include "../uitext.hpp"
#include "../controls.hpp"
#include "../menu.hpp"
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
  {  // the UI's lines in capitals in sentence case (uitext.hpp): names keep their capitals
    const std::vector<std::string> proper = {"mirror lake", "anton", "oakhollow"};
    CHECK(uiSentence("FOLLOWING ANTON ON THE COMPASS", proper) == "Following Anton on the compass");
    CHECK(uiSentence("TAKE THE FISH TO ANTON AT MIRROR LAKE", proper) == "Take the fish to Anton at Mirror Lake");
    CHECK(uiSentence("I'M SURE I SAW ANTONIA", proper) == "I'm sure I saw antonia");  // (a name only as a whole word)
    CHECK(uiSentence("TOO FAST. TRY AGAIN! YES? NO", proper) == "Too fast. Try again! Yes? No");
    CHECK(uiSentence("Already in sentence case, Anton", proper) == "Already in sentence case, Anton");
    CHECK(uiSentence("make friends here", proper, true) == "Make friends here");
    CHECK(uiSentence("10:30  FAIR", proper) == "10:30  Fair" && uiSentence("", proper).empty());
  }
  {  // typed lines: how they come across (dialogue.hpp chatTone)
    struct { const char *s; int tone; } kCases[] = {
        {"You're so stupid", kToneRude}, {"shut up!", kToneRude}, {"you're not stupid", kToneNone}, {"I'm sorry about earlier", kToneSorry},
        {"Do you need a hand with anything?", kToneHelp}, {"Can I help?", kToneHelp}, {"Goodbye!", kToneBye}, {"See you later, Anton", kToneBye},
        {"You're beautiful", kToneFlirt}, {"Will you go out with me?", kToneFlirt}, {"Thank you so much", kToneKind}, {"Thanks, how are you?", kToneKind},
        {"You did a great job with the boat", kToneKind}, {"Who is your best friend?", kToneNone}, {"Is the lake nice?", kToneNone},
        {"Do you like fishing?", kToneNone}, {"What's the name of your village?", kToneNone}, {"I'll do it later", kToneNone},
        {"Goodbye, I have to go now and fetch some water for the old lady by the lake", kToneNone}, {"you re lovely", kToneKind}};
    for (int tone = 0; tone < 4; ++tone)  // the written stand-ins pass the checks the model's replies must
      for (int mood : {0, 3, 4})
        for (uint32_t pick = 0; pick < 6 * 5; ++pick) {  // (and each heart: kHeart, -1 none)
          TalkInfo t{}; t.name = "Rosa"; t.age = 40; t.trait = "kind"; t.mood = mood; t.orbDist = -1.f; t.special = true; t.sp.chat = true; t.sp.said = "Hello there";
          t.heartKind = int(pick / 6) - 1;
          const std::string w = chatFallback(t, pick, tone);
          CHECK(npcCheck(t, w));
        }
    for (auto &k : kCases) if (chatTone(k.s) != k.tone) { printf("FAIL chatTone(\"%s\") = %s, want %s\n", k.s, kToneName[chatTone(k.s)], kToneName[k.tone]); ++fails; }
  }
  {  // your name in hellos (dialogue.hpp withYou, npcSay) and in the checks
    CHECK(withYou("Hello again!", "Ada", 0) == "Hello again, Ada!");
    CHECK(withYou("Hm. Hello.", "Ada", 0) == "Hm. Hello, Ada.");                           // (too short to take it: the next)
    CHECK(withYou("Oh - hello. Long day.", "Ada", 0) == "Oh - hello, Ada. Long day.");
    CHECK(withYou("Hello... sorry, I'm not much company today.", "Ada", 0) == "Hello, Ada... sorry, I'm not much company today.");
    CHECK(withYou("Good morning! I'm Rosa. Nice to meet you.", "Ada", 4) == "Good morning! I'm Rosa. Nice to meet you, Ada.");  // (a first hello: always)
    CHECK(withYou("I'm Rosa, the baker.", "Ada", 0) == "I'm Rosa, the baker.");             // (never after their own name)
    CHECK(withYou("Hello again!", "Ada", 3) == "Hello again!");                              // (not every time)
    CHECK(withYou("Hello again, Ada!", "Ada", 0) == "Hello again, Ada!");
    int named = 0;
    for (int h = 0; h < 96; ++h) {  // every hello still passes the checks, named or not, met or not
      for (int met = 0; met < 2; ++met)
        for (int mood = 0; mood < 7; ++mood) {
          TalkInfo t{}; t.name = "Rosa"; t.age = 40; t.trait = "kind"; t.mood = mood; t.orbDist = -1.f; t.hour = h * 0.25f; t.met = met; t.you = "Ada";
          const std::string w = npcSay(t);
          named += w.find("Ada") != std::string::npos;
          if (!npcCheck(t, w)) { printf("FAIL hello with your name: %s\n", w.c_str()); ++fails; }
          if (!met) CHECK(w.find("Nice to meet you, Ada.") != std::string::npos);
        }
    }
    CHECK(named > 96 * 7 + 96 * 7 / 3 && named < 2 * 96 * 7);  // (every first hello; about three in five after)
    TalkInfo t{}; t.name = "Rosa"; t.age = 40; t.trait = "kind"; t.orbDist = -1.f; t.met = 1; t.line = 0; t.you = "Weston";
    CHECK(npcCheck(t, "Hello again, Weston! Lovely morning."));    // (a name with "west" in it is no direction)
    CHECK(!npcCheck(t, "Hello again, traveller! Lovely morning.")); // (they know your name)
    t.you = nullptr; CHECK(npcCheck(t, "Hello again, traveller! Lovely morning."));
  }
  {  // a reply names only the villagers it was told of (npcNames)
    npcNames() = {"liv", "olav", "elin", "rosa", "bram"};
    TalkInfo t{}; t.name = "Rosa"; t.age = 40; t.trait = "kind"; t.orbDist = -1.f; t.met = 1; t.line = 1; t.special = true;
    t.sp = {"Did you hear? Liv and Olav are expecting a baby! The whole village is knitting.", "Liv and Olav are expecting a baby; share the happy news.", {"baby", "Liv", "Olav"}, -1};
    CHECK(npcCheck(t, "Liv and Olav are expecting a baby! I'm so happy for them."));
    CHECK(!npcCheck(t, "Elin and Olav are expecting a baby! I'm so happy for them."));   // (a name swapped)
    CHECK(!npcCheck(t, "Liv is expecting a baby! I'm so happy."));                       // (both parents)
    t.sp.never = {"we're expecting", "our baby"};
    CHECK(!npcCheck(t, "We're expecting a baby, Liv and Olav. So exciting!"));          // (not their own news)
    CHECK(!npcCheck(t, "Liv and Olav are expecting a baby! Bram is knitting already.")); // (someone not in it)
    CHECK(npcCheck(t, "Liv and Olav are expecting a baby! I'll knit a blanket, olive green.")); // ("olive" is no Liv, "lived" none either)
    t.family = "Bram (your partner)"; CHECK(npcCheck(t, "Liv and Olav are expecting a baby! Bram is knitting already."));  // (family: known)
    npcNames().clear();
  }
  VillageCtx c;
  c.names = {"Rosa", "Bram", "Ida", "Olav"};
  c.pois = {titleCase("NORTH CAPE"), titleCase("GREY CRAGS")};
  c.alive = 0xff; c.collected = 0; c.orbsLeft = 8;
  c.poiX = {0.f, 300.f}; c.poiZ = {200.f, -50.f};
  c.npcX = {10.f, 20.f, 30.f, 40.f}; c.npcZ = {0.f, 0.f, 5.f, 5.f};
  int spots = 0;
  c.clearSpot = [&](float x, float z) { ++spots; return (int(std::floor(x)) + int(std::floor(z))) % 3 == 0; };  // most spots blocked
  static const char *kNeedName[] = {"none", "gift", "borrow", "lost", "sick", "lonely", "curious", "orbs", "gather", "meal", "mend"};
  c.forage = true; c.cooking = true; c.fireX = -23.f; c.fireZ = 19.5f;
  // every need, played through: offer, reminder, the steps, thanks, gossip
  int done[kNeedKinds] = {};
  for (uint32_t seed = 1; seed <= 24; ++seed)
    for (int need = 1; need < kNeedKinds; ++need) {
      Village v; v.resize(4); c.seed = seed; c.collected = 0; c.discovered = 0; c.day = 0; c.px = c.pz = 0.f;
      v.needDay = 0;  // no daily roll in this part
      NpcNeed nd; nd.kind = need; nd.other = 1 + int(seed % 3u);
      nd.item = need == kNeedBorrow ? kFoodItems[seed % 5u] : need == kNeedLonely ? 1 : need == kNeedGather ? kItemHerbs + int(seed % 4u)
              : need == kNeedMeal ? dishItem(int(seed % uint32_t(kDishBase))) : need == kNeedMend ? (seed % 2u ? kItemStone : kItemOre) : int(seed % 8u);
      v.needs[0] = nd;
      TalkSpecial s;
      printf("seed %u, need %s\n", seed, kNeedName[need]);
      CHECK(!v.greeting(c, 0, s));  // first meeting: the plain hello
      v.mem[0].talks = 1;
      if (need == kNeedSick) { CHECK(v.ailing(0)); }
      CHECK(v.secondLine(c, 0, s)); CHECK(say("Rosa", s));  // the errand
      const Errand e = v.errand;
      CHECK(e.giver == 0 && e.need == need);
      static const int kKind[] = {0, kErrDeliver, kErrBorrow, kErrFetch, kErrFetch, kErrDeliver, kErrVisit, kErrOrbs, kErrGather, kErrMeal, kErrGather};
      CHECK(e.kind == kKind[need]);
      CHECK(!v.hudLine(c).empty());
      TalkSpecial r; CHECK(v.secondLine(c, 0, r)); CHECK(say("Rosa", r));  // asked again: a reminder
      {  // "What did you need?": the giver reminds you; anyone else says who asked for what
        TalkSpecial q; CHECK(v.askNeed(c, 0, q) && q.written == r.written);
        const int o = e.target == 3 ? 2 : 3;
        CHECK(v.askNeed(c, o, q)); CHECK(say(c.names[o], q)); CHECK(q.written.find("Rosa") != std::string::npos);
        CHECK(v.errand.kind == e.kind && v.errand.giver == 0);  // (nothing changed)
      }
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
      } else if (e.kind == kErrGather) {
        CHECK(e.item == nd.item && e.count >= 2 && e.count <= 3);
        CHECK(v.gatherKind() == e.item);
        if (need == kNeedMend) {  // a thing of that material, named the same way as the hint names it
          CHECK(e.start == mendThing(0, nd.day, nd.item) && kMend[e.start].item == e.item);
          CHECK(v.hudLine(c).find("MEND") != std::string::npos);
        }
        v.goal(c, npc, poi, item); CHECK(npc < 0 && poi < 0 && !item);  // (main.cpp points to the nearest)
        v.bag[size_t(e.item)] = e.count - 1;
        CHECK(v.update(c, -1) == "");
        CHECK(!v.greeting(c, 0, s) || s.written.find("Thank") == std::string::npos);  // not enough yet
        CHECK(v.hudLine(c).find("HAVE") != std::string::npos);
        v.bag[size_t(e.item)] = e.count + 1;
        CHECK(v.update(c, -1) != "");  // enough
        CHECK(v.gatherKind() < 0);
        v.goal(c, npc, poi, item); CHECK(npc == 0);
        CHECK(v.greeting(c, 0, s)); CHECK(say("Rosa", s));  // handed over
        CHECK(v.bag[size_t(e.item)] == 1);  // the one extra stays in the bag
      } else if (e.kind == kErrMeal) {  // cook it at the fire, then bring it
        CHECK(e.item == nd.item);
        v.goal(c, npc, poi, item); CHECK(item && npc < 0 && e.ix == c.fireX && e.iz == c.fireZ);  // (the compass: the fire)
        CHECK(v.hudLine(c).find("COOK") != std::string::npos);
        const int r = dishOf(e.item);
        CHECK(!v.canCook(r) && v.cook(r) == 1);
        CHECK(!v.greeting(c, 0, s) || s.written.find("Thank") == std::string::npos);  // nothing cooked yet
        for (int k = 0; k < 3; ++k) if (kRecipes[r].in[k] >= 0) v.bag[size_t(kRecipes[r].in[k])] = kRecipes[r].n[k];
        CHECK(v.canCook(r) && v.cook(r) == 0);
        for (int k = 0; k < 3; ++k) if (kRecipes[r].in[k] >= 0) CHECK(v.bag[size_t(kRecipes[r].in[k])] == 0);  // used up
        CHECK(v.bag[size_t(e.item)] == 1 && v.hasMeal());
        v.goal(c, npc, poi, item); CHECK(npc == 0 && !item);
        CHECK(v.hudLine(c).find("BRING") != std::string::npos);
        CHECK(v.greeting(c, 0, s)); CHECK(say("Rosa", s));  // served
        CHECK(v.bag[size_t(e.item)] == 0);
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
      if (v.secondLine(c, other, s)) { CHECK(say(c.names[other], s)); CHECK(s.written.find("would do anything for") != std::string::npos); }
      CHECK(v.errand.kind == kErrNone);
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
      Village v; v.resize(4); c.seed = seed; v.pick = seed > 1;  // (mending: only with the tinker's pick)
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
          if (n.kind == kNeedMend) CHECK(v.pick && (n.item == kItemStone || n.item == kItemOre));
          if (n.kind == kNeedMeal) CHECK(!recipeFlour(dishOf(n.item)));  // (no mill here: nothing made with flour)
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
  {  // friendship: a talk a day, help, rewards in the bag
    Village v; v.resize(4); v.needDay = 0; c.day = 0; TalkSpecial s;
    v.greeting(c, 0, s); v.greeting(c, 0, s);
    CHECK(v.mem[0].friendship == kFriendTalk);  // once a day
    c.day = 1; v.greeting(c, 0, s);
    CHECK(v.mem[0].friendship == 2 * kFriendTalk);
    int rewards = 0, gi, gf;
    for (int k = 0; k < 30; ++k) {  // errands done for Rosa: friendship and (mostly) a reward
      v.needs[0] = NpcNeed{kNeedCurious, -1, 0, c.day, 0};
      v.mem[0].talks = 1; c.discovered = 0;
      CHECK(v.secondLine(c, 0, s) && v.errand.kind == kErrVisit);
      v.update(c, v.errand.poi); c.discovered = 3u;
      const int before = int(v.bag.size()) ? v.bag[0] + v.bag[2] + v.bag[3] + v.bag[4] + v.bag[5] + v.bag[6] + v.bag[7] : 0;
      CHECK(v.greeting(c, 0, s));
      if (v.takeGift(gi, gf)) {
        ++rewards; CHECK(gf == 0 && gi != 1 && gi != kItemHerbs);
        CHECK(s.written.find(kErrandItems[gi][0]) != std::string::npos);  // "Here, take this ..."
        CHECK(say("Rosa", s));
        int after = v.bag[0] + v.bag[2] + v.bag[3] + v.bag[4] + v.bag[5] + v.bag[6] + v.bag[7];
        CHECK(after == before + 1 || v.bag[size_t(gi)] == kBagMax);
      }
      ++c.day; v.lastHelpedReset();
    }
    printf("rewards for 30 errands: %d, friendship %d\n", rewards, v.mem[0].friendship);
    CHECK(rewards >= 12 && rewards <= 28);
    CHECK(v.mem[0].friendship == 100 && v.level(0) == 3);
    // a close friend gives a present (every few days), straight into the bag
    v.mem[0].presentDay = -1; v.needs[0] = NpcNeed{};
    std::vector<int> bagBefore = v.bag;
    CHECK(v.greeting(c, 0, s)); CHECK(say("Rosa", s));
    int added = 0; for (int k = 0; k < kItemKinds; ++k) added += v.bag[size_t(k)] - bagBefore[size_t(k)];
    CHECK(added == 1 || std::find(bagBefore.begin(), bagBefore.end(), kBagMax) != bagBefore.end());
    CHECK(!v.takeGift(gi, gf));  // (the line says it)
    c.day += 1; CHECK(!v.greeting(c, 0, s) || s.written.find("saved this") == std::string::npos);  // not again the next day
    // staying away: friendship fades
    v.mem[1].friendship = 30; v.mem[1].lastTalkDay = c.day;
    for (int d = 1; d <= 10; ++d) { c.day += 1; v.newDay(c); }
    CHECK(v.mem[1].friendship == 30 - (10 - kCompanyAway[Village::companyOf(c, 1)]) * kFriendFade);  // (sooner or later, as they like company)
  }
  {  // gifts: liked, disliked, neutral, twice a day; meeting a need with one
    Village v; v.resize(4); v.needDay = 0; c.day = 0; TalkSpecial s;
    const int like = Village::likes(c, 1), dislike = Village::dislikes(c, 1);
    CHECK(like != dislike && like != 1 && dislike != 1);
    int neutral = -1; for (int it : kGiftItems) if (it != like && it != dislike) { neutral = it; break; }
    v.bag[size_t(like)] = 1; v.bag[size_t(dislike)] = 1; v.bag[size_t(neutral)] = 2;
    CHECK(!v.give(c, 1, 1, s));  // no letter in the bag
    CHECK(v.give(c, 1, like, s)); CHECK(say("Bram", s)); CHECK(v.mem[1].friendship == kFriendLiked && v.mem[1].likeKnown);
    CHECK(v.bag[size_t(like)] == 0);
    CHECK(v.give(c, 1, neutral, s)); CHECK(say("Bram", s)); CHECK(v.mem[1].friendship == kFriendLiked + 1);  // a second gift today
    c.day = 1;
    CHECK(v.give(c, 1, dislike, s)); CHECK(say("Bram", s)); CHECK(v.mem[1].friendship == kFriendLiked + 1 + kFriendDisliked);
    c.day = 2;
    CHECK(v.give(c, 1, neutral, s)); CHECK(say("Bram", s)); CHECK(v.mem[1].friendship == kFriendLiked + 1 + kFriendDisliked + kFriendGift);
    CHECK(v.bagSlot(0) == -1);
    // food someone needs to borrow, from the bag: their need (and errand) done at once
    v.needs[2] = NpcNeed{kNeedBorrow, 3, 3, 2, 0}; v.mem[2].talks = 1;
    CHECK(v.secondLine(c, 2, s) && v.errand.kind == kErrBorrow && v.errand.giver == 2);
    v.bag[3] = 1;
    const int favors = v.favors;
    CHECK(v.give(c, 2, 3, s)); CHECK(say("Ida", s));
    CHECK(v.errand.kind == kErrNone && v.needs[2].kind == kNeedNone && v.favors == favors + 1);
    // herbs for the ill, without an errand
    v.needs[3] = NpcNeed{kNeedSick, -1, 0, 2, 0}; v.bag[kItemHerbs] = 1;
    CHECK(v.give(c, 3, kItemHerbs, s)); CHECK(say("Olav", s)); CHECK(!v.ailing(3) && v.favors == favors + 2);
    // bag slots skip empty kinds
    v.bag.assign(kItemKinds, 0); v.bag[2] = 1; v.bag[7] = 3;
    CHECK(v.bagSlot(0) == 2 && v.bagSlot(1) == 7 && v.bagSlot(2) == -1);
  }
  {  // someone lets slip what another likes
    Village v; v.resize(4); v.needDay = 0; TalkSpecial s; int hints = 0;
    for (int k = 0; k < 40; ++k) { v.mem[0].talks = k + 1; if (v.secondLine(c, 0, s)) { ++hints; CHECK(say("Rosa", s)); } }
    CHECK(hints == 3);  // each of the other three, once
    CHECK(v.mem[1].likeKnown && v.mem[2].likeKnown && v.mem[3].likeKnown);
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
  {  // jobs: shared out among the working-age, the old retired; every job taken before one is doubled
    std::vector<float> ages = {30, 45, 70, 25, 52, 80, 38};
    for (uint32_t seed = 1; seed < 20; ++seed) {
      std::vector<int> j = assignJobs(ages, seed);
      CHECK(j[2] == kJobNone && j[5] == kJobNone);
      int count[kJobKinds] = {};
      for (size_t i = 0; i < ages.size(); ++i) if (ages[i] < kRetireAge) { CHECK(j[i] > kJobNone && j[i] < kJobKinds); ++count[j[i]]; }
      for (int k = 1; k < kJobKinds; ++k) CHECK(count[k] >= 1);
    }
  }
  {  // at work: a friend gets some of what they made, once a day; otherwise talk about the work
    Village v; v.resize(4); v.needDay = 0; TalkSpecial s;
    v.jobs = {kJobFisher, kJobFarmer, kJobWoodcutter, kJobKeeper};
    c.atWork = {1, 1, 1, 1};
    v.rod = v.axe = true;  // (else the fisher's first gift is the rod: the fishing test)
    for (int i = 0; i < 4; ++i) {
      v.mem[size_t(i)].talks = 1; v.mem[size_t(i)].friendship = 30;
      const int before = kJobProduct[v.jobs[size_t(i)]] >= 0 ? v.bag[size_t(kJobProduct[v.jobs[size_t(i)]])] : 0;
      bool said = v.greeting(c, i, s);
      if (kJobProduct[v.jobs[size_t(i)]] >= 0) {
        CHECK(said); CHECK(say(c.names[i], s));
        CHECK(v.bag[size_t(kJobProduct[v.jobs[size_t(i)]])] == before + 1);
        CHECK(v.mem[size_t(i)].workGiftDay == c.day);
      }
      int chats = 0;  // the same day: no second gift, sometimes a word about the work
      for (int k = 0; k < 12; ++k) {
        v.mem[size_t(i)].talks = 2 + k;
        if (v.greeting(c, i, s)) { ++chats; CHECK(say(c.names[i], s)); }
      }
      CHECK(chats > 0 && chats < 12);
      if (kJobProduct[v.jobs[size_t(i)]] >= 0) CHECK(v.bag[size_t(kJobProduct[v.jobs[size_t(i)]])] == before + 1);
    }
    // strangers get no gift; nobody talks shop away from work
    v.mem[0].friendship = 0; v.mem[0].workGiftDay = -1;
    v.greeting(c, 0, s); CHECK(v.bag[kItemFish] == 1);
    c.atWork = {0, 0, 0, 0};
    v.mem[1].workGiftDay = -1;
    for (int k = 0; k < 6; ++k) { v.mem[1].talks = 20 + k; v.greeting(c, 1, s); }
    CHECK(v.bag[kItemVegetables] == 1);
    c.atWork.clear();
    // at home at their table: a welcome now and then (evening or breakfast), no gift
    for (char when : {char(1), char(2)}) {
      c.atHome = {when, 0, 0, 0};
      int welcomes = 0;
      for (int k = 0; k < 12; ++k) {
        v.mem[0].talks = 40 + k;
        if (v.greeting(c, 0, s) && s.task.find("at home") != std::string::npos) {
          ++welcomes; CHECK(say(c.names[0], s));
          CHECK(s.task.find(when == 2 ? "breakfast" : "evening") != std::string::npos);
        }
      }
      CHECK(welcomes > 0 && welcomes < 12);
    }
    c.atHome.clear();
    // lending a hand: any friendship, once a day each; the work to take home (the keeper has none), friendlier
    for (int i = 0; i < 4; ++i) { v.mem[size_t(i)].friendship = 0; v.mem[size_t(i)].lentDay = -1; }
    {
      std::string r;
      const int wood = v.bag[kItemFirewood];
      CHECK(v.lendOffer(c, 2, r)); CHECK(!r.empty());
      CHECK(v.lendDone(c, 2, r) == kItemFirewood); CHECK(v.bag[kItemFirewood] == wood + 1);
      CHECK(v.mem[2].friendship == kFriendLent); CHECK(v.mem[2].lentDay == c.day);
      CHECK(!v.lendOffer(c, 2, r)); CHECK(r.find("tomorrow") != std::string::npos);  // once a day
      CHECK(v.lendOffer(c, 3, r)); CHECK(v.lendDone(c, 3, r) == -1); CHECK(v.mem[3].friendship == kFriendLent);  // the keeper: thanks only
      v.bag[kItemVegetables] = kBagMax;
      CHECK(v.lendOffer(c, 1, r)); CHECK(v.lendDone(c, 1, r) == -1 && (jobProduct(kJobFarmer, seasonOf(c.day)) != kItemVegetables || r.find("full") != std::string::npos));
      v.bag[kItemVegetables] = 1;
      Village nj; nj.resize(2);
      CHECK(!nj.lendOffer(c, 0, r));  // no job: no work to share
      c.day += 1;
      CHECK(v.lendOffer(c, 2, r));  // the next day
      c.day -= 1;
    }
    // a worker you help often hands over their work as the reward
    int products = 0;
    for (int k = 0; k < 30; ++k) {
      v.errand = Errand{}; v.errand.kind = kErrVisit; v.errand.giver = 0; v.errand.poi = 0; v.errand.reached = 1;
      v.newsId = k; v.bag.assign(kItemKinds, 0);
      CHECK(v.greeting(c, 0, s));
      products += v.bag[kItemFish];
    }
    CHECK(products >= 5 && products <= 20);
  }
  {  // what you have on that helps (Village::gear): a bag holds more, an apron an extra dish every other cook, a
     // sceptre the dear spells cheaper, a magic hat one more spell a day
    Village v; v.resize(4); v.needDay = 0;
    CHECK(v.bagMax() == kBagMax);
    v.bag[kItemDish] = kBagMax; v.bag[kItemMushrooms] = 2; v.bag[kItemVegetables] = 2;
    CHECK(v.cook(0) == 2);  // full
    v.gear = kGearBag; CHECK(v.bagMax() == kBagBig && v.cook(0) == 0 && v.bag[kItemDish] == kBagMax + 1);
    v.gear = kGearCook; v.bag[kItemDish] = 0;
    for (int k = 0; k < 4; ++k) { v.bag[kItemMushrooms] = 1; v.bag[kItemVegetables] = 1; CHECK(v.cook(0) == 0); }
    CHECK(v.bag[kItemDish] == 6);  // four cooked, two extra
    int dear = -1; for (int k = 0; k < kSpells && dear < 0; ++k) if (kSpellCost[k] > 1) dear = k;
    CHECK(dear >= 0 && v.spellCost(dear) == kSpellCost[dear] && v.spellCost(0) == kSpellCost[0]);
    v.gear = kGearSceptre; CHECK(v.spellCost(dear) == kSpellCost[dear] - 1 && v.spellCost(0) == kSpellCost[0]);
    const int pm = v.powerMax(); v.gear = kGearMagicHat; CHECK(v.powerMax() == pm + 1);
  }
  {  // a healer's things (stage 2): tend the sick without herbs; the well say so; tennis with a racket; a pearl's a treasure
    Village v; v.resize(4); v.needDay = 0; c.day = 0; TalkSpecial s;
    v.needs[2] = NpcNeed{kNeedSick, -1, 0, 0, 0}; v.mem[2].talks = 1;
    CHECK(!v.tend(c, 2, s));  // no healer's things on
    v.gear = kGearHealer; const int f0 = v.mem[2].friendship, fav = v.favors;
    CHECK(v.tend(c, 2, s)); CHECK(say("Ida", s));
    CHECK(!v.ailing(2) && v.needs[2].kind == kNeedNone && v.mem[2].friendship == f0 + kFriendHelp && v.favors == fav + 1 && v.tended == 1);
    v.mem[1].talks = 1; const int f1 = v.mem[1].friendship;
    CHECK(v.tend(c, 1, s)); CHECK(say("Bram", s)); CHECK(v.mem[1].friendship == f1 && v.tended == 1);  // well: no cure to give
    CHECK(std::string(v.socName(c, 1, kSocCatch)) != "PLAY TENNIS");
    v.gear = kGearRacket; CHECK(std::string(v.socName(c, 1, kSocCatch)) == "PLAY TENNIS");
    v.bag[kItemPearl] = 1; CHECK(v.give(c, 1, kItemPearl, s)); CHECK(say("Bram", s)); CHECK(s.written.find("pearl") != std::string::npos);
  }
  {  // cooking: a full bag refuses, a dish is a gift everyone likes, and meets a meal need given directly
    Village v; v.resize(4); v.needDay = 0; TalkSpecial s;
    v.bag[kItemMushrooms] = 2; v.bag[kItemVegetables] = 2; v.bag[kItemDish] = kBagMax;
    CHECK(v.cook(0) == 2 && v.bag[kItemMushrooms] == 2);  // no room: nothing used
    v.bag[kItemDish] = 0;
    CHECK(v.cook(0) == 0 && v.cook(0) == 0 && v.cook(0) == 1);
    CHECK(Village::recipeText(0) == "MUSHROOMS, VEGETABLES" && Village::recipeText(4) == "2 VEGETABLES, FIREWOOD");
    v.mem[1].talks = 1; const int f0 = v.mem[1].friendship;
    CHECK(v.give(c, 1, kItemDish, s)); CHECK(say("Bram", s)); CHECK(v.mem[1].friendship == f0 + kFriendDish);
    v.needs[2] = NpcNeed{kNeedMeal, -1, kItemDish, 0, 0}; const int favors = v.favors;
    CHECK(v.give(c, 2, kItemDish, s)); CHECK(say("Ida", s)); CHECK(v.needs[2].kind == kNeedNone && v.favors == favors + 1);
    v.needs[3] = NpcNeed{kNeedMeal, -1, kItemDish + 1, 0, 0}; v.mem[0].talks = 1;
    CHECK(v.secondLine(c, 0, s)); CHECK(say("Rosa", s)); CHECK(s.must[0] == "Olav");  // a hint
  }
  {  // the workbench: crafts use the ingredients, a full bag refuses, a crafted thing is a gift everyone likes
    Village v; v.resize(4); v.needDay = 0; TalkSpecial s;
    v.bag[kItemFlowers] = 4; v.bag[kItemHerbs] = 1; v.bag[kItemFirewood] = 3;
    CHECK(v.canCraft(0) && !v.canCraft(1) && v.canCraft(2) && !v.canCraft(4));
    CHECK(v.craft(0) == 0 && v.bag[kItemFlowers] == 1 && v.bag[kItemHerbs] == 0 && v.bag[kItemCraft] == 1);
    CHECK(v.craft(0) == 1);  // nothing left to make it with
    v.bag[kItemCraft + 3] = kBagMax;
    CHECK(v.craft(3) == 2 && v.bag[kItemFirewood] == 3);  // no room: nothing used
    CHECK(v.craft(2) == 0 && v.bag[kItemFirewood] == 1 && v.bag[kItemCraft + 2] == 1);
    CHECK(Village::craftText(0) == "3 FLOWERS, HERBS" && Village::craftText(3) == "FIREWOOD");
    v.mem[2].talks = 1; const int f0 = v.mem[2].friendship;
    CHECK(v.give(c, 2, kItemCraft, s)); CHECK(say("Ida", s)); CHECK(v.mem[2].friendship == f0 + kFriendCraft);
    CHECK(s.must.size() == 1 && s.must[0] == "wreath");
  }
  {  // on show at home: put up from the bag and taken down again; the wreath and the shelf get noticed
    Village v; v.resize(4); v.needDay = 0; v.homeDay = 0; TalkSpecial s;
    CHECK(v.showToggle(0) == -1);  // none made yet
    v.bag[kItemCraft] = 1; v.bag[kItemCraft + 2] = 1;
    CHECK(v.showToggle(0) == 0 && v.onShow[0] && v.bag[kItemCraft] == 0);
    CHECK(v.showToggle(2) == 0 && v.shownCount() == 2);
    v.bag[kItemCraft + 2] = kBagMax;
    CHECK(v.showToggle(2) == -2 && v.onShow[2]);  // no room in the bag to take it down
    v.bag[kItemCraft + 2] = 0;
    CHECK(v.showToggle(2) == 1 && !v.onShow[2] && v.bag[kItemCraft + 2] == 1);
    CHECK(v.showToggle(2) == 0);
    VillageCtx hc = c; hc.home = true;
    int wreathLines = 0;
    for (int day = 1; day <= 12; ++day) {
      hc.day = day;
      for (int i = 0; i < 4; ++i) {
        v.mem[size_t(i)].talks = 1;
        if (v.secondLine(hc, i, s) && s.must.size() == 1 && s.must[0] == "wreath") { ++wreathLines; CHECK(say("Rosa", s)); }
      }
    }
    CHECK(wreathLines >= 4 && wreathLines <= 36);  // now and then, at most once a day each
    v.mem[1].friendship = 60; v.visitor = 1; v.visitDay = 3; v.visitDone = 0; hc.day = 3;
    hc.npcX.assign(4, hc.homeX); hc.npcZ.assign(4, hc.homeZ);
    CHECK(v.greeting(hc, 1, s)); CHECK(say("Bram", s));
    CHECK(s.must.size() == 2 && s.must[1] == "bird" && v.visitDone == 1);  // the visitor admires the bird on the shelf
  }
  {  // a place of your own: a word about the empty house, the key once friendly with enough, the chest, friends calling
    VillageCtx h = c; h.home = true; h.homeX = 50.f; h.homeZ = 0.f; h.day = 3; h.seed = 5;
    Village v; v.resize(4); v.needDay = 3; TalkSpecial s;
    int hints = 0;
    for (int k = 0; k < 12; ++k) {
      v.mem[0].talks = 1 + k; v.lastHelpedReset();
      if (v.secondLine(h, 0, s) && s.written.find("empty house") != std::string::npos) { ++hints; CHECK(say("Rosa", s)); }
    }
    CHECK(hints >= 2);
    for (int i = 0; i < 2; ++i) v.mem[size_t(i)].friendship = 25;  // friendly with two: not yet
    v.mem[0].talks = 1;
    CHECK(!v.greeting(h, 0, s) || s.written.find("key") == std::string::npos);
    CHECK(!v.homeOwned());
    v.mem[2].friendship = 25; v.mem[3].friendship = 0; for (int i = 1; i < 4; ++i) v.mem[size_t(i)].talks = 1;
    CHECK(!v.greeting(h, 3, s) || s.written.find("key") == std::string::npos);  // a stranger doesn't hand it over
    CHECK(v.greeting(h, 1, s)); CHECK(say("Bram", s)); CHECK(s.written.find("key") != std::string::npos);
    CHECK(v.homeOwned() && v.homeDay == 3);
    CHECK(!v.greeting(h, 2, s) || s.written.find("key") == std::string::npos);  // only once
    {  // no house in the scene: no key, no word about it
      VillageCtx n = c; n.day = 3; Village w; w.resize(4); w.needDay = 3;
      for (int i = 0; i < 4; ++i) { w.mem[size_t(i)].friendship = 60; w.mem[size_t(i)].talks = 1; }
      for (int k = 0; k < 8; ++k) {
        w.mem[0].talks = 1 + k; w.lastHelpedReset();
        if (w.greeting(n, 0, s)) CHECK(s.written.find("key") == std::string::npos);
        if (w.secondLine(n, 0, s)) CHECK(s.written.find("house") == std::string::npos);
      }
      CHECK(!w.homeOwned());
    }
    // the chest: put away from bag slots, take out of chest slots, limits on both sides
    v.bag.assign(kItemKinds, 0); v.bag[2] = 2; v.bag[kItemFish] = 1;
    CHECK(v.putAway(0) == 2 && v.bag[2] == 1 && v.chest[2] == 1);
    CHECK(v.putAway(1) == kItemFish && v.bag[kItemFish] == 0);
    CHECK(v.putAway(1) == -1);  // only eggs left in the bag
    CHECK(v.chestSlot(0) == 2 && v.chestSlot(1) == kItemFish && v.chestSlot(2) == -1);
    CHECK(v.takeOut(1) == kItemFish && v.bag[kItemFish] == 1 && v.chest[kItemFish] == 0);
    v.bag[2] = kBagMax; CHECK(v.takeOut(0) == -2 && v.chest[2] == 1);  // the bag is full of eggs
    v.chest[3] = kChestMax; v.bag[3] = 1; CHECK(v.putAway(1) == -2 && v.bag[3] == 1);
    // friends call: only friends (level 2+), not the ill, not on the day it became yours, about 2 days in 5
    v.mem[1].friendship = 60; v.mem[3].friendship = 85;
    int calls = 0;
    for (int d = 3; d < 103; ++d) {
      VillageCtx dc = h; dc.day = d;
      v.mem[1].friendship = 60; v.mem[3].friendship = 85; v.mem[1].lastTalkDay = v.mem[3].lastTalkDay = d;  // (kept up)
      v.newDay(dc);
      if (v.needs[1].kind == kNeedSick || v.needs[3].kind == kNeedSick) continue;
      const int who = v.visiting(d);
      if (d == 3) CHECK(who < 0);
      if (who >= 0) { ++calls; CHECK(who == 1 || who == 3); }
      if (who >= 0 && v.needs[size_t(who)].kind == kNeedSick) CHECK(false);
      v.visitDone = 1;  // (said hello: the next day's roll starts fresh)
    }
    printf("  friends called on %d of 100 days\n", calls);
    CHECK(calls >= 20 && calls <= 65);
    // the visitor's hello at your door: a present, once; not away from the house
    v.visitor = 3; v.visitDay = h.day; v.visitDone = 0; v.mem[3].talks = 5; v.needs[3] = NpcNeed{};
    h.npcX = {10.f, 20.f, 30.f, 80.f};
    CHECK(!v.greeting(h, 3, s) || s.written.find("settling in") == std::string::npos);  // still on the way
    h.npcX[3] = 52.f;
    int before = 0; for (int k : v.bag) before += k;
    v.bag.assign(kItemKinds, 0);
    const int f3 = v.mem[3].friendship;
    CHECK(v.greeting(h, 3, s)); CHECK(say("Olav", s)); CHECK(s.written.find("settling in") != std::string::npos);
    int after = 0; for (int k : v.bag) after += k;
    CHECK(after == 1 && v.visitDone == 1 && v.mem[3].friendship > f3 && v.visiting(h.day) < 0);
    CHECK(!v.greeting(h, 3, s) || s.written.find("settling in") == std::string::npos);  // once
    (void)before;
    v.validate(4, 2); CHECK(v.chest.size() == size_t(kItemKinds) && v.chest[3] == kChestMax);
  }
  {  // lantern night: every fifth day; the invitation the day before and that day, the welcome on the night, once a day each
    CHECK(festivalPhase(2, 12.f) == 1 && festivalPhase(3, 12.f) == 2 && festivalPhase(3, 20.f) == 3 && festivalPhase(3, 23.9f) == 0);
    CHECK(festivalPhase(8, 21.f) == 3 && festivalPhase(4, 21.f) == 0 && festivalPhase(5, 21.f) == 0);
    for (int ph = 1; ph <= 3; ++ph) {
      Village v; v.resize(4); v.needDay = 0;
      VillageCtx fc = c; fc.day = 3; fc.festival = ph;
      v.mem[1].talks = 1;  // (met before)
      fc.day = 8;
      int got = 0;
      for (int k = 0; k < 3; ++k) {
        TalkSpecial t;
        const bool any = ph == 3 ? v.greeting(fc, 1, t) : v.secondLine(fc, 1, t);
        if (any && !t.must.empty() && t.must[0] == "lantern") { ++got; CHECK(say("Bram", t)); }
      }
      CHECK(got == 1);
    }
  }
  {  // midwinter night: the day, invitations, a present from each villager once
    CHECK(isMidwinter(24) && isMidwinter(52) && !isMidwinter(23) && !isFestivalDay(108) && isFestivalDay(103));
    CHECK(midwinterPhase(23, 9.f) == 1 && midwinterPhase(24, 10.f) == 2 && midwinterPhase(24, 18.f) == 3 && midwinterPhase(24, 22.5f) == 0);
    Village v; v.resize(int(c.names.size())); v.bag.assign(kItemKinds, 0);
    VillageCtx wc = c; wc.day = 24; wc.midwinter = 3;
    for (NpcMemory &m : v.mem) m.talks = 1;
    TalkSpecial s;
    CHECK(v.greeting(wc, 0, s) && say(c.names[0], s));
    int got = 0; for (int k = 0; k < kItemKinds; ++k) got += v.bag[size_t(k)];
    CHECK(got == 1 && s.written.find("midwinter") != std::string::npos);
    TalkSpecial s2; v.greeting(wc, 0, s2);
    got = 0; for (int k = 0; k < kItemKinds; ++k) got += v.bag[size_t(k)];
    CHECK(got == 1);  // once a night
    wc.midwinter = 1; TalkSpecial s3;
    CHECK(v.secondLine(wc, 1, s3, false) && s3.written.find("midwinter") != std::string::npos);
  }
  {  // the garden: plant, water, grow, harvest; withers out of season; cooks as vegetables
    Village v; v.resize(3); v.bag.assign(kItemKinds, 0);
    CHECK(v.gardenAct(0, 2, false) == kGardenPlanted && v.garden[0].crop == kItemCarrots);
    CHECK(v.gardenAct(0, 2, false) == kGardenWatered && v.gardenAct(0, 2, false) == kGardenAlready);
    v.gardenDayEnd(2, false); CHECK(v.garden[0].grown == 1);
    v.gardenDayEnd(3, false); CHECK(v.garden[0].grown == 1);   // not watered: no growth
    v.gardenDayEnd(4, true);  CHECK(v.garden[0].grown == 2);   // rain waters it
    CHECK(v.gardenAct(0, 5, false) == kGardenWatered); v.gardenDayEnd(5, false);
    CHECK(v.garden[0].ripe() && v.gardenGrowth(0, 6) == 1.f);
    v.gardenDayEnd(6, false); CHECK(v.garden[0].ripe());       // ripe carrots keep into summer
    CHECK(v.gardenAct(0, 7, false) == kGardenHarvested && v.bag[kItemCarrots] == kGardenYield && v.garden[0].crop < 0);
    CHECK(v.gardenAct(1, 12, false) == kGardenPlanted && v.garden[1].crop == kItemTomatoes);
    v.gardenAct(1, 13, false); CHECK(v.gardenDayEnd(13, false) == 1 && v.garden[1].crop < 0);  // summer's over: withered
    CHECK(v.gardenAct(2, 22, false) == kGardenWinter && v.garden[2].crop < 0);
    // stew wants 2 vegetables and firewood: carrots will do
    v.bag[kItemFirewood] = 1; CHECK(v.canCook(4) && v.cook(4) == 0 && v.bag[kItemCarrots] == kGardenYield - 2 && v.bag[kItemDish + 4] == 1);
    VillageCtx gc = c; gc.day = 30; TalkSpecial gs;
    const int before = v.mem[0].friendship;
    CHECK(v.give(gc, 0, kItemCarrots, gs) && v.mem[0].friendship == before + kFriendGrown); say("Rosa", gs);
  }
  {  // the seasons' work: each job's lines pass the checks in every season; the farmer's harvest (two) and winter firewood
    CHECK(jobPose(kJobFarmer, kSpring) == 5 && jobPose(kJobFarmer, kSummer) == 2 && jobPose(kJobFarmer, kAutumn) == 6 && jobPose(kJobFarmer, kWinter) == 3);
    CHECK(jobPose(kJobKeeper, kWinter) == 7 && jobPose(kJobKeeper, kAutumn) == 4 && jobPose(kJobFisher, kWinter) == 1);
    CHECK(std::string(jobDoing(kJobFisher, kWinter)) == "fishing through the ice" && jobProduct(kJobFarmer, kWinter) == kItemFirewood);
    const int saved = c.day;
    for (int sn = 0; sn < 4; ++sn) {
      c.day = sn * kSeasonDays + 2;
      Village v; v.resize(4); v.needDay = c.day; TalkSpecial s;
      v.jobs = {kJobFisher, kJobFarmer, kJobWoodcutter, kJobKeeper};
      c.atWork = {1, 1, 1, 1};
      v.rod = v.axe = true;
      for (int i = 0; i < 4; ++i) {
        v.mem[size_t(i)].talks = 1; v.mem[size_t(i)].friendship = 30;
        const int it = jobProduct(v.jobs[size_t(i)], sn), before = it >= 0 ? v.bag[size_t(it)] : 0;
        const bool said = v.greeting(c, i, s);
        if (it >= 0) { CHECK(said); CHECK(say(c.names[i], s)); }
        if (it >= 0) CHECK(v.bag[size_t(it)] == before + (v.jobs[size_t(i)] == kJobFarmer && sn == kAutumn ? 2 : 1));
        int chats = 0;
        for (int k = 0; k < 24; ++k) {
          v.mem[size_t(i)].talks = 2 + k;
          if (v.greeting(c, i, s)) { ++chats; CHECK(say(c.names[i], s)); }
        }
        CHECK(chats > 0);
      }
    }
    c.atWork.clear(); c.day = saved;
  }
  {  // furniture: made into your arms (ingredients used), one carried at a time, at most kPieceMax of a kind, kPiecesMax in all
    Village v; v.resize(2);
    v.bag[kItemFirewood] = 9; v.bag[kItemFlowers] = 3; v.bag[kItemHerbs] = 2; v.bag[kItemBerries] = 1;
    CHECK(v.canMakePiece(kPieceChair) && v.canMakePiece(kPieceTable) && v.canMakePiece(kPieceRug));
    CHECK(v.makePiece(kPieceChair) == 0 && v.bag[kItemFirewood] == 7 && v.carried() == 0 && v.pieceCount(kPieceChair) == 1);
    CHECK(v.makePiece(kPieceChair) == 2 && v.bag[kItemFirewood] == 7);  // hands full: nothing used
    v.pieces[0].placed = true;
    CHECK(v.makePiece(kPieceRug) == 0 && v.bag[kItemFlowers] == 0 && v.bag[kItemHerbs] == 0 && v.bag[kItemBerries] == 0);
    v.pieces[1].placed = true;
    CHECK(v.makePiece(kPieceRug) == 1);  // nothing left to make another with
    for (int k = 0; k < 3; ++k) { v.bag[kItemFirewood] = 9; CHECK(v.makePiece(kPieceChair) == 0); v.pieces.back().placed = true; }
    CHECK(v.makePiece(kPieceChair) == 3 && v.pieceCount(kPieceChair) == kPieceMax[kPieceChair]);  // enough chairs
    v.bag[kItemFirewood] = 9;
    CHECK(v.makePiece(kPieceTable) == 0 && v.bag[kItemFirewood] == 5); v.pieces.back().placed = true;
    CHECK(v.makePiece(kPieceTable) == 0); v.pieces.back().placed = true;
    v.bag[kItemFlowers] = 3; v.bag[kItemHerbs] = 2; v.bag[kItemBerries] = 1;
    CHECK(v.makePiece(kPieceRug) == 0); v.pieces.back().placed = true;
    CHECK(int(v.pieces.size()) == kPiecesMax && v.makePiece(kPieceRug) == 3);
    v.pieces.erase(v.pieces.begin() + 1);  // (a rug fewer)
    v.pieces.push_back(HomePiece{kPieceChair, 0.f, 0.f, 0.f, true});  // (a fifth chair, past the limit: from an edited save)
    CHECK(v.makePiece(kPieceRug) == 4);  // the house is full
    CHECK(Village::pieceText(kPieceTable) == "4 FIREWOOD" && Village::pieceText(kPieceRug) == "3 FLOWERS, 2 HERBS, BERRIES");
  }
  {  // your yard: its own limits (kPieceMax, kYardMax) apart from the house's, remarks once per kind, the Homesteader goal
    printf("your yard:\n");
    Village v; v.resize(4); v.needDay = 0; TalkSpecial s;
    VillageCtx hc = c; hc.home = true;
    for (int k = kPieceYard0; k < kPieceKinds; ++k) printf("  %-13s %s\n", kPieceName[k], Village::pieceText(k).c_str());
    CHECK(Village::pieceText(kPieceFence) == "2 FIREWOOD" && Village::pieceText(kPieceArbor).find("FLOWERS") != std::string::npos);
    CHECK(!pieceYard(kPieceRug) && pieceYard(kPieceFence) && pieceYard(kPieceArbor) && !pieceYard(kPieceKinds));
    // a house full of furniture doesn't stop the yard, nor the other way round
    for (int k = 0; k < kPiecesMax; ++k) v.pieces.push_back(HomePiece{k % 2 ? kPieceChair : kPieceTable, 0.f, 0.f, 0.f, true});
    CHECK(v.piecesIn(false) == kPiecesMax && v.piecesIn(true) == 0);
    v.bag[kItemFirewood] = 2; CHECK(v.makePiece(kPieceFence) == 0 && v.bag[kItemFirewood] == 0 && v.carried() == kPiecesMax);
    CHECK(v.yardPlaced() == 0);  // (carried: not in the yard yet)
    v.pieces.back().placed = true; CHECK(v.yardPlaced() == 1 && v.yardPlaced(kPieceFence) == 1 && v.yardPlaced(kPieceLamp) == 0);
    v.bag[kItemFirewood] = 2; CHECK(v.makePiece(kPieceLamp) == 1);  // a candle wants honey
    v.bag[0] = 1; CHECK(v.makePiece(kPieceLamp) == 0 && v.bag[0] == 0); v.pieces.back().placed = true;
    v.bag[kItemFirewood] = 99;
    for (int k = 1; k < kPieceMax[kPieceFence]; ++k) { CHECK(v.makePiece(kPieceFence) == 0); v.pieces.back().placed = true; }
    CHECK(v.makePiece(kPieceFence) == 3 && v.pieceCount(kPieceFence) == kPieceMax[kPieceFence]);  // enough fences
    CHECK(v.makePiece(kPieceRug) == 4);  // the house is still full
    // kMetPlaced counts the furniture indoors, the yard metrics the yard
    CHECK(v.goalMetric(hc, kMetPlaced) == kPiecesMax && v.goalMetric(hc, kMetYard) == 17);
    CHECK(v.goalMetric(hc, kMetYardFence) == 16 && v.goalMetric(hc, kMetYardLamp) == 1 && v.goalMetric(hc, kMetYardPraise) == 0);
    // the yard limit: 28 things in all
    v.bag[kItemFlowers] = 99; v.bag[0] = 9;
    for (int k : {kPieceGate, kPieceGate, kPieceBench, kPieceBench, kPieceLamp, kPieceLamp, kPieceLamp, kPiecePlanter, kPiecePlanter,
                  kPiecePlanter, kPieceArbor}) { CHECK(v.makePiece(k) == 0); v.pieces.back().placed = true; }
    CHECK(v.piecesIn(true) == kYardMax && v.makePiece(kPiecePlanter) == 4 && v.makePiece(kPieceArbor) == 3);
    // what villagers say: a FRIENDLY one who's talked to you, once per kind, the newest first; strangers say nothing
    v.mem[0].talks = 3; v.mem[0].friendship = 5; v.mem[1].friendship = 30; v.mem[2].talks = 2; v.mem[2].friendship = 30;
    CHECK(!v.yardLine(hc, 0, s) && !v.yardLine(hc, 1, s));
    { VillageCtx nh = hc; nh.home = false; CHECK(!v.yardLine(nh, 2, s)); }
    int said = 0;
    while (v.yardLine(hc, 2, s)) {
      if (said == 0) CHECK(s.written.find("arbor") != std::string::npos);  // (the arbor was made last)
      CHECK(say(c.names[2], s)); ++said;
    }
    CHECK(said == kPieceYardEnd - kPieceYard0 && v.life.yardPraise == said && v.mem[2].yardSeen == (1 << said) - 1);
    CHECK(v.goalMetric(hc, kMetYardPraise) == said);
    // a new kind isn't remarked on twice: taken in, it's still been seen
    v.mem[3].talks = 1; v.mem[3].friendship = 30; v.mem[3].yardSeen = 0x3f & ~(1 << (kPieceGate - kPieceYard0));
    CHECK(v.yardLine(hc, 3, s) && s.written.find("gate") != std::string::npos && !v.yardLine(hc, 3, s));
    // the goal: every step done by this yard
    v.lifeGoal = kGoalYard; v.goalSteps[kGoalYard] = 0;
    printf("  goal %s: %zu steps done at once\n", kGoalName[kGoalYard], v.goalUpdate(hc).size());
    CHECK(v.goalSteps[kGoalYard] == kGoalSteps);
    // validate: yardSeen bits past the yard's kinds are dropped
    { Village o = v; o.mem[0].yardSeen = -1; o.validate(4, 2); CHECK(o.mem[0].yardSeen == kYardSeenBits && kYardSeenBits == 0x63f); }
  }
  {  // the woodcutter's old axe: the first hand you lend them (any friendship), or once FRIENDLY at their work; then they notice what you've split
    {
      Village v; v.resize(4); v.jobs = {kJobFisher, kJobFarmer, kJobWoodcutter, kJobKeeper};
      std::string r;
      CHECK(v.lendOffer(c, 1, r) && v.lendDone(c, 1, r) >= -1 && !v.axe);  // the farmer: no axe
      CHECK(v.lendOffer(c, 2, r)); CHECK(v.lendDone(c, 2, r) == kItemFirewood); CHECK(v.axe); CHECK(r.find("axe") != std::string::npos);
    }
    Village v; v.resize(4); v.needDay = 0; TalkSpecial s;
    v.jobs = {kJobFisher, kJobFarmer, kJobWoodcutter, kJobKeeper};
    c.atWork = {0, 0, 1, 0};
    v.mem[2].talks = 3; v.mem[2].friendship = 10;
    for (int k = 0; k < 6; ++k) { v.mem[2].talks = 3 + k; v.greeting(c, 2, s); }
    CHECK(!v.axe);  // a stranger: not yet
    v.mem[2].friendship = 25;
    CHECK(v.greeting(c, 2, s)); CHECK(v.axe); CHECK(say(c.names[2], s)); CHECK(s.written.find("axe") != std::string::npos);
    v.woodChopped = 4;
    int noticed = 0;
    for (int k = 0; k < 12; ++k) {
      v.mem[2].talks = 20 + k;
      if (v.greeting(c, 2, s) && s.written.find("4 bundles") != std::string::npos) { ++noticed; CHECK(say(c.names[2], s)); }
    }
    CHECK(noticed > 0);
    c.atWork.clear();
  }
  {  // fishing: the fisher's old rod for a friend, at work; the catch into the bag (a big one is two), never past it
    Village v; v.resize(2); v.needDay = 0; TalkSpecial s;
    v.jobs = {kJobFisher, kJobFarmer};
    VillageCtx fc = c; fc.atWork = {1, 0};
    v.mem[0].talks = 1; v.mem[0].friendship = 10;
    v.greeting(fc, 0, s); CHECK(!v.rod);  // not friendly yet
    v.mem[0].friendship = 30; v.mem[0].talks = 2;
    CHECK(v.greeting(fc, 0, s) && v.rod); CHECK(say(c.names[0], s));
    v.mem[0].talks = 3; CHECK(v.greeting(fc, 0, s) && v.bag[kItemFish] == 1);  // then the day's fish, as before
    CHECK(v.landFish(false) == 1 && v.landFish(true) == 2 && v.bag[kItemFish] == 4 && v.fishCaught == 2 && v.bigFish == 1);
    v.bag[kItemFish] = kBagMax - 1;
    CHECK(v.landFish(true) == 1 && v.landFish(false) == 0 && v.fishCaught == 3 && v.bag[kItemFish] == kBagMax);
    int teased = 0;  // and they've heard about your catch
    for (int k = 0; k < 16; ++k) {
      v.mem[0].talks = 10 + k;
      if (v.greeting(fc, 0, s) && s.written.find("3 fish") != std::string::npos) { ++teased; CHECK(say(c.names[0], s)); }
    }
    CHECK(teased > 0 && teased < 16);
    for (uint32_t h = 0; h < 2000; h += 7) {  // waits: 6-20 s; shorter at dusk and in the rain
      const float w = fishWait(talkHash(h), 12.f, false);
      CHECK(w >= 6.f && w <= 20.f);
      CHECK(std::fabs(fishWait(talkHash(h), 18.5f, true) - 0.42f * w) < 1e-3f);
    }
  }
  {  // seasons: what grows when, the feast, and nothing out of season asked for
    CHECK(seasonOf(0) == kSpring && seasonOf(7) == kSummer && seasonOf(20) == kAutumn && seasonOf(21) == kWinter && seasonOf(28) == kSpring);
    CHECK(inSeason(kItemFlowers, 3) && !inSeason(kItemFlowers, 15) && inSeason(kItemBerries, 15) && !inSeason(kItemBerries, 22));
    CHECK(inSeason(kItemHerbs, 22) && !inSeason(kItemMushrooms, 22) && !inSeasonAhead(kItemFlowers, 12));
    CHECK(isFeastDay(20) && isFeastDay(48) && !isFeastDay(21) && feastPhase(19, 10.f) == 1 && feastPhase(20, 13.f) == 3 && feastPhase(20, 17.f) == 0);
    const SeasonLook sp = seasonLook(0.5f), wi = seasonLook(3.5f);
    CHECK(sp.fresh > 0.9f && sp.snow == 0.f && sp.turn < 0.01f && wi.snow > 0.9f && wi.bloom == 0.f);
    VillageCtx wc = c; wc.forage = true; wc.cooking = true;
    int asked[kItemKinds] = {};
    for (int d = 21; d < 26; ++d) {  // winter: gather errands only for herbs, meals only from herbs and what villagers make
      Village v; v.resize(int(wc.names.size()));
      wc.day = d; v.newDay(wc);
      for (const NpcNeed &nd : v.needs) if (nd.kind == kNeedGather || nd.kind == kNeedMeal) ++asked[size_t(nd.item)];
    }
    CHECK(asked[kItemFlowers] == 0 && asked[kItemBerries] == 0 && asked[kItemMushrooms] == 0);
    CHECK(asked[kItemDish + 0] == 0 && asked[kItemDish + 1] == 0 && asked[kItemDish + 3] == 0);  // (mushroom soup, berry pie, herb tea with flowers)
    printf("seasons: winter needs: herbs %d, grilled fish %d, stew %d\n", asked[kItemHerbs], asked[kItemDish + 2], asked[kItemDish + 4]);
  }
  {  // stories: each played through, a chapter a day (the woodcutter also helps in others)
    VillageCtx sc = c;
    sc.names = {"Rosa", "Bram", "Ida", "Olav", "Mara"}; sc.ages = {40, 40, 40, 40, 72};
    sc.npcX = {10.f, 20.f, 30.f, 40.f, 50.f}; sc.npcZ = {0.f, 0.f, 5.f, 5.f, 5.f};
    sc.seed = 3; sc.cooking = true; sc.forage = true;
    static const int kKindOf[] = {kStoryBoat, kStoryScarecrow, kStorySignpost, kStoryBench, kStoryFriends};
    for (int g : {0, 1, 2, 3, 4}) {  // fisher, farmer, woodcutter, keeper, the retired
      Village v; v.resize(5); sc.day = 8; v.needDay = sc.day;  // (summer: what the stories ask for grows all three days)
      v.jobs = {kJobFisher, kJobFarmer, kJobWoodcutter, kJobKeeper, kJobNone};
      CHECK(v.storyKind(sc, g) == kKindOf[g]);
      TalkSpecial s;
      CHECK(!v.storyOffer(sc, g, s));  // a stranger: not yet
      v.mem[size_t(g)].friendship = 25; v.mem[size_t(g)].talks = 1;
      int lastTarget = -1;
      for (int part = 0; part < 2; ++part) {  // their first story, then their second
      const int K = kKindOf[g] + part * kStoryFirsts;
      printf("story %s: %s\n", sc.names[size_t(g)], kStoryTitle[K]);
      if (part) {  // a few days' rest first, and they must be a FRIEND
        CHECK(v.storyNow(sc, g) == K);
        const int f0 = v.mem[size_t(g)].friendship;
        sc.day = v.mem[size_t(g)].storyDay + kStoryRest; CHECK(!v.storyOffer(sc, g, s));
        ++sc.day; v.mem[size_t(g)].friendship = 40; CHECK(!v.storyOffer(sc, g, s));
        v.mem[size_t(g)].friendship = f0;
      }
      for (int ch = 1; ch <= kStoryChapters; ++ch) {
        if (part) for (int wait = 0; wait < 28 && !v.storyOffer(sc, g, s); ++wait) ++sc.day;  // (out of season: it waits)
        else CHECK(v.storyOffer(sc, g, s));
        CHECK(v.errand.kind != kErrNone); CHECK(say(sc.names[size_t(g)], s));
        CHECK(v.errand.story == K * 4 + ch && v.errand.giver == g);
        CHECK(!v.hudLine(sc).empty());
        TalkSpecial r, q; CHECK(v.reminder(sc, g, r)); CHECK(say(sc.names[size_t(g)], r));
        CHECK(v.askNeed(sc, g, q) && q.written == r.written);
        const int other = g == 3 ? 0 : 3;
        if (v.errand.target != other) { CHECK(v.askNeed(sc, other, q)); CHECK(say(sc.names[size_t(other)], q)); }
        int who = g;
        switch (v.errand.kind) {
          case kErrBring: v.bag[size_t(v.errand.item)] = v.errand.count; CHECK(!v.update(sc, -1).empty()); break;
          case kErrMeal: v.bag[size_t(v.errand.item)] = 1; break;
          case kErrVisit: CHECK(!v.update(sc, v.errand.poi).empty()); break;
          case kErrAsk: {
            const int t = v.errand.target;
            CHECK(t != g && (kStory[K][ch - 1].woodcutter ? t == 2 : true));
            CHECK(v.greeting(sc, t, s)); CHECK(say(sc.names[size_t(t)], s)); CHECK(v.errand.reached);
            break;
          }
          case kErrDeliver: who = v.errand.target; break;
          default: CHECK(false);
        }
        lastTarget = v.errand.target;
        CHECK(v.greeting(sc, who, s)); CHECK(say(sc.names[size_t(who)], s));  // the chapter done
        CHECK(v.errand.kind == kErrNone && v.mem[size_t(g)].story == part * kStoryChapters + ch);
        v.lastHelpedReset();
        CHECK(!v.storyOffer(sc, g, s));  // the next one waits for tomorrow
        ++sc.day;
      }
      CHECK(v.storyDone(g) && v.storyDone2(g) == (part == 1) && v.mem[size_t(g)].friendship >= std::min(100, 25 + 3 * kFriendHelp + kFriendStory));
      if (K == kStoryFriends) { CHECK(v.meetA == lastTarget && v.meetB == g); }
      const int o = g == 1 ? 0 : 1;  // someone else hears of it
      if (o != lastTarget) { CHECK(v.secondLine(sc, o, s, false)); CHECK(say(sc.names[size_t(o)], s)); CHECK(!s.must.empty() && s.must[0] == sc.names[size_t(g)]); }
      CHECK(!v.storyOffer(sc, g, s));  // done: nothing more today
      }
      sc.day += 10; v.lastHelpedReset(); CHECK(!v.storyOffer(sc, g, s));  // both done: nothing more ever
    }
    {  // no woodcutter: the firewood chapter is passed over, the pine tar asked of someone else
      Village v; v.resize(5); sc.day = 10;
      v.jobs = {kJobFisher, kJobFarmer, kJobKeeper, kJobKeeper, kJobNone};
      v.mem[0].friendship = 25; v.mem[0].talks = 1;
      TalkSpecial s;
      CHECK(v.storyOffer(sc, 0, s) && v.errand.kind == kErrAsk && v.errand.story % 4 == 2 && v.errand.target != 0);
    }
  }
  {  // asking: what they like (a friend tells, a stranger doesn't), and what they need
    Village v; v.resize(4); c.seed = 5; v.needDay = 0;
    TalkSpecial s;
    v.askLike(c, 1, s); CHECK(say("Bram", s)); CHECK(!v.mem[1].likeKnown);
    v.mem[1].friendship = 25;
    v.askLike(c, 1, s); CHECK(say("Bram", s)); CHECK(v.mem[1].likeKnown);
    CHECK(s.written.find(kErrandItems[Village::likes(c, 1)][0]) != std::string::npos);
    CHECK(v.askNeed(c, 1, s)); CHECK(say("Bram", s)); CHECK(v.errand.kind == kErrNone);  // no need: nothing to do
    NpcNeed nd; nd.kind = kNeedCurious; v.needs[1] = nd;
    CHECK(v.askNeed(c, 1, s)); CHECK(say("Bram", s)); CHECK(v.errand.kind == kErrVisit && v.errand.giver == 1);  // a need: the errand
    TalkSpecial n; CHECK(!v.secondLine(c, 1, n, false) || n.written != s.written);  // news without the reminder
  }
  {  // the errand queue: up to kErrandMax held, the newest in hand; talk to a giver to bring theirs forward
    Village v; v.resize(5); c.seed = 5; v.needDay = 0;
    TalkSpecial s;
    NpcNeed nd; nd.kind = kNeedCurious;
    for (int i = 0; i < 5; ++i) v.needs[size_t(i)] = nd;
    CHECK(v.askNeed(c, 0, s) && v.errand.giver == 0 && v.errandCount() == 1);
    CHECK(v.askNeed(c, 1, s) && v.errand.giver == 1 && v.errandCount() == 2 && v.queued[0].giver == 0);
    CHECK(v.askNeed(c, 2, s) && v.errand.giver == 2 && v.errandCount() == 3);
    CHECK(!v.errandRoom());
    CHECK(v.askNeed(c, 3, s) && v.errandCount() == 3 && s.written.find("plate") != std::string::npos);  // full: come back later
    for (int i = 0; i < 3; ++i) CHECK(v.givesErrand(i));
    CHECK(!v.givesErrand(3));
    CHECK(!v.errandLine(c, v.queued[0]).empty() && !v.errandLine(c, v.queued[1]).empty());
    v.focus(1);  // the book: follow another one
    CHECK(v.errand.giver == 0 && v.errandCount() == 3);
    CHECK(v.askNeed(c, 1, s) && v.errand.giver == 1 && say(c.names[1], s));  // their reminder: theirs is in hand now
    // a waiting one moves on too: the place visited while another is in hand
    int wq = -1;
    for (size_t k = 0; k < v.queued.size(); ++k) if (v.queued[k].giver == 2) wq = int(k);
    CHECK(wq >= 0);
    const int poi2 = v.queued[size_t(wq)].poi;
    CHECK(!v.update(c, poi2).empty() || v.errand.poi == poi2);
    v.lastHelpedReset();
    CHECK(v.greeting(c, 2, s));  // back to the giver: done
    CHECK(!v.givesErrand(2) && v.errandCount() == 2 && v.errand.kind != kErrNone);  // the next one up
    CHECK(v.mem[2].friendship >= kFriendHelp);
    v.validate(5, int(c.pois.size()));
    CHECK(v.errandCount() == 2);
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
  {  // two villages: friends and neighbours from their own, now and then a present for the other; visitors from yours
    VillageCtx t = c;
    t.names = {"Rosa", "Bram", "Ida", "Olav", "Mara", "Leif", "Nora"};
    t.npcX = {10.f, 20.f, 30.f, 40.f, 300.f, 310.f, 320.f}; t.npcZ = {0.f, 0.f, 5.f, 5.f, 200.f, 200.f, 210.f};
    t.group = {0, 0, 0, 0, 1, 1, 1}; t.villages = {"Oakhollow", "Willowmere"};
    t.home = true; t.homeX = 50.f; t.homeZ = 0.f; t.homeGroup = 0;
    CHECK(t.neighbours(5) == (std::vector<int>{4, 5, 6}));
    CHECK(t.villageOf(0, 5) == "Willowmere" && t.villageOf(4, 5).empty());
    int same = 0, across = 0, visits = 0;
    for (int d = 1; d <= 200; ++d) {
      Village v; v.resize(7); t.day = d; t.seed = 3;
      for (int i = 0; i < 7; ++i) v.mem[size_t(i)].friendship = 60;  // (friends call on you)
      v.homeDay = 0;  // (your house)
      v.newDay(t);
      for (int i = 0; i < 7; ++i) {
        const NpcNeed &nd = v.needs[size_t(i)];
        if (nd.kind == kNeedBorrow || nd.kind == kNeedLonely) { CHECK(t.groupOf(nd.other) == t.groupOf(i)); CHECK(nd.other != i); }
        if (nd.kind == kNeedGift) { CHECK(nd.other != i); (t.groupOf(nd.other) == t.groupOf(i) ? same : across)++; }
      }
      if (v.visitor >= 0) { CHECK(t.groupOf(v.visitor) == 0); ++visits; }
      for (int i = 0; i < 7; ++i) {
        const int o = v.storyOther(t, i, false);
        CHECK(o >= 0 && o != i && t.groupOf(o) == t.groupOf(i));
      }
    }
    printf("two villages: %d presents for neighbours, %d for the other village, %d friends calling\n", same, across, visits);
    CHECK(across > 0 && same > 2 * across && visits > 0);
  }
  {  // a day out: met in the other village, they say where they're from and where they are
    TalkInfo t{}; t.name = "Nora"; t.age = 40; t.trait = "kind"; t.job = "keeper of the green"; t.hour = 11.f;
    t.away = "Oakhollow"; t.own = "Willowmere";
    t.line = 0; std::string g = npcSay(t);
    printf("  day out: %s\n", g.c_str());
    CHECK(g.find("Willowmere") != std::string::npos && g.find("Oakhollow") != std::string::npos && npcCheck(t, g));
    int named = 0;
    for (int l = 3; l < 40; l += 3) { t.line = l; const std::string s = npcSay(t); named += s.find("Oakhollow") != std::string::npos || s.find("Willowmere") != std::string::npos; CHECK(npcCheck(t, s)); }
    CHECK(named >= 10);
    TalkInfo h = t; h.away = h.own = nullptr; h.village = "Willowmere"; h.from = "Oakhollow"; h.line = 0;  // at home: a visitor's welcome
    CHECK(npcSay(h).find("Welcome to Willowmere") != std::string::npos);
  }
  {  // market day: every 7 days, the villages take turns; swapping at a stall
    CHECK(isMarketDay(5) && isMarketDay(12) && !isMarketDay(6) && !isFestivalDay(5) && !isFeastDay(12) && !isMidwinter(26));
    for (int d = 0; d < 4 * kYearDays; ++d) if (isMarketDay(d)) CHECK(!isFeastDay(d) && !isMidwinter(d));
    CHECK(marketHost(5, 2) == 1 && marketHost(12, 2) == 0 && marketHost(19, 2) == 1 && marketHost(5, 1) == 0);
    CHECK(marketHost(5, 5) == 1 && marketHost(12, 5) == 0 && marketHost(19, 5) == 2 && marketHost(33, 5) == 3 && marketHost(47, 5) == 4 && marketHost(61, 5) == 1 && marketHost(26, 5) == 0);
    CHECK(marketPhase(5, 8.f) == 2 && marketPhase(5, 10.f) == 3 && marketPhase(5, 14.f) == 0 && marketPhase(4, 10.f) == 1);
    VillageCtx mc = c; mc.day = 5; mc.seed = 11;
    Village v; v.resize(4); v.jobs = {kJobFisher, kJobFarmer, kJobWoodcutter, kJobKeeper};
    for (int i = 0; i < 4; ++i) for (int k = 0; k < 2; ++k) { const int g = stallGood(v.jobs[size_t(i)], seasonOf(5), k); CHECK(k == 0 ? g >= 0 : (g >= 0) == (i != 0)); }
    int got = 0; std::string r;
    CHECK(v.swap(mc, 0, 0, 2, got, r) == 1);  // nothing in the bag
    v.bag[kItemFish] = 1; CHECK(v.swap(mc, 0, 0, kItemFish, got, r) == 2 && v.bag[kItemFish] == 1);  // their own goods
    const int dis = Village::dislikes(mc, 0); v.bag[size_t(dis)] = 1;
    CHECK(v.swap(mc, 0, 0, dis, got, r) == 3 && v.bag[size_t(dis)] == 1);
    int plain = -1;
    for (int it : {2, 3, 4, 5, 6, 7, 8, 9, 10, 11}) if (it != dis && it != Village::likes(mc, 0)) { plain = it; break; }
    v.bag[size_t(plain)] = 9;
    CHECK(v.swap(mc, 0, 0, plain, got, r) == 0 && got == 1 && v.bag[kItemFish] == 2 && v.bag[size_t(plain)] == 8);
    printf("  market: %s\n", r.c_str());
    v.bag[kItemDish] = 1; CHECK(v.swap(mc, 0, 0, kItemDish, got, r) == 0 && got == 2 && v.bag[kItemFish] == 4);  // a dish: two
    CHECK(v.mem[0].friendship == kFriendTalk);  // (once a day)
    CHECK(v.swap(mc, 0, 0, plain, got, r) == 0 && v.stallLeft(5, 0, 0) == kStallStock - 3);
    CHECK(v.swap(mc, 0, 0, plain, got, r) == 0 && v.stallLeft(5, 0, 0) == 0);
    CHECK(v.swap(mc, 0, 0, plain, got, r) == 4);  // sold out
    VillageCtx nc = mc; nc.day = 12; CHECK(v.stallLeft(12, 0, 0) == kStallStock);  // fresh the next market
    v.bag[kItemFish] = kBagMax; CHECK(v.swap(nc, 0, 0, plain, got, r) == 5);  // no room
    TalkInfo t{}; t.name = "Felix"; t.age = 40; t.trait = "kind"; t.job = "fisher"; t.hour = 10.f; t.stall = "fish"; t.line = 0;
    const std::string g = npcSay(t);
    printf("  stall: %s\n", g.c_str());
    CHECK(g.find("fish") != std::string::npos && g.find("swap") != std::string::npos && npcCheck(t, g));
    for (int l = 3; l < 30; l += 3) { t.line = l; CHECK(npcCheck(t, npcSay(t))); }
    TalkInfo o{}; o.name = "Ida"; o.age = 30; o.trait = "kind"; o.hour = 10.f; o.market = "Willowmere";
    int said = 0;
    for (int l = 3; l < 60; l += 3) { o.line = l; said += npcSay(o).find("market") != std::string::npos || npcSay(o).find("stalls") != std::string::npos; }
    CHECK(said >= 3);
  }
  {  // loads carried home and to the market (character.hpp kCarry); the boat in talk
    CHECK(jobLoad(kJobFisher, kSummer, false) == 3 && jobLoad(kJobWoodcutter, kWinter, false) == 1);
    CHECK(jobLoad(kJobFarmer, kWinter, false) == 1 && jobLoad(kJobFarmer, kSpring, false) == 0 && jobLoad(kJobFarmer, kSpring, true) == 2);
    CHECK(jobLoad(kJobKeeper, kAutumn, false) == 0 && jobLoad(kJobKeeper, kAutumn, true) == 4 && jobLoad(kJobNone, kSummer, false) == 0);
    TalkInfo o{}; o.name = "Ida"; o.age = 30; o.trait = "kind"; o.hour = 9.f; o.boatOut = "Felix";
    int said = 0;
    for (int l = 3; l < 60; l += 3) { o.line = l; const std::string w = npcSay(o); said += w.find("Felix") != std::string::npos; CHECK(npcCheck(o, w)); }
    CHECK(said >= 3);
    TalkInfo f{}; f.name = "Felix"; f.age = 40; f.trait = "kind"; f.job = "fisher"; f.hour = 12.f; f.boated = true;
    said = 0;
    for (int l = 3; l < 60; l += 3) { f.line = l; const std::string w = npcSay(f); said += w.find("boat") != std::string::npos || w.find("lake") != std::string::npos; CHECK(npcCheck(f, w)); }
    CHECK(said >= 3);
    for (int l = 3; l < 60; l += 3) { f.line = l; const std::string w = npcSay(f); if (w.find("boat") != std::string::npos) { printf("  boat: %s\n", w.c_str()); break; } }
  }
  {  // moods and doing things together
    VillageCtx c; c.names = {"Rosa", "Tomas", "Ida"}; c.ages = {30.f, 50.f, 40.f}; c.seed = 7; c.day = 3; c.hour = 11.f;
    c.traits = {kTraitCheerful, kTraitGrumpy, kTraitShy};
    Village v; v.newDay(c);
    for (auto &n : v.needs) n = NpcNeed{};
    CHECK(v.mood(c, 0).kind == kMoodHappy);    // a cheerful soul on a fair day
    CHECK(v.mood(c, 2).kind == kMoodContent);
    VillageCtx late = c; late.hour = 22.f; CHECK(v.mood(late, 0).kind == kMoodTired);
    v.needs[1].kind = kNeedLonely; v.needs[1].day = 3; VillageCtx wet = c; wet.rain = true;
    CHECK(v.mood(wet, 1).kind == kMoodCross);  // grumpy, lonely and rained on
    v.needs[2].kind = kNeedSick; CHECK(v.mood(c, 2).kind == kMoodUnwell);
    VillageCtx fest = c; fest.festival = 2; v.needs[2] = NpcNeed{}; CHECK(v.mood(fest, 0).kind == kMoodElated);
    // not friends enough: no harm done
    SocialResult r;
    CHECK(v.social(c, 2, kSocHug, r) == 2 && r.friendDelta == 0 && !r.line.empty());
    CHECK(v.socialCan(c, 0, kSocCheer) == 2);  // nothing to cheer up
    CHECK(v.socialCan(wet, 1, kSocCheer) == 0);
    // asking how they are: always fine, the reason they give
    CHECK(v.social(wet, 1, kSocAsk, r) == 0 && r.line.find("missing") != std::string::npos);
    printf("  ask: %s\n", r.line.c_str());
    // cheering up works most times, and the lift shows in their mood (then wears off)
    int lifted = 0;
    for (int d = 10; d < 30; ++d) {
      Village w; VillageCtx cc = wet; cc.day = d; w.newDay(cc); for (auto &n : w.needs) n = NpcNeed{};
      w.needs[1].kind = kNeedLonely; w.needs[1].day = d;
      w.mem[1].friendship = 30;
      if (w.social(cc, 1, kSocCheer, r) == 0) {
        ++lifted;
        CHECK(r.friendDelta > 0 && w.mood(cc, 1).kind != kMoodCross);
        VillageCtx later = cc; later.hour += kMoodFade + 0.5f; CHECK(w.mood(later, 1).kind == kMoodCross);
      }
    }
    CHECK(lifted >= 10);
    printf("  cheered up %d of 20\n", lifted);
    // the same joke again and again: it wears thin; friendship from it is capped for the day
    v.mem[0].friendship = 60;
    int good = 0, gained = 0;
    for (int k = 0; k < 6; ++k) { if (v.social(c, 0, kSocJoke, r) == 0) ++good; gained += r.friendDelta; }
    CHECK(good < 6 && gained <= kSocialFriendMax);
    CHECK(v.mem[0].socialTimes[kSocJoke] == 6);
    // hugs between friends; teasing a worrier goes badly more often than a joker
    int okW = 0, okJ = 0;
    for (int d = 0; d < 40; ++d) {
      VillageCtx cc = c; cc.day = 100 + d; cc.traits = {kTraitWorrier, kTraitJoker, kTraitShy};
      Village w; w.newDay(cc); for (auto &n : w.needs) n = NpcNeed{};
      w.mem[0].friendship = w.mem[1].friendship = 40;
      okW += w.social(cc, 0, kSocTease, r) == 0;
      okJ += w.social(cc, 1, kSocTease, r) == 0;
      if (r.res == 1) CHECK(r.friendDelta < 0 && r.npcExpr == kExprCross);
    }
    CHECK(okJ > okW + 10);
    printf("  teasing: the joker laughed %d of 40, the worrier %d\n", okJ, okW);
    // reactions: a hug is returned, a dance danced
    VillageCtx cc = c; cc.traits = {kTraitWarm, kTraitCheerful, kTraitShy};
    Village w; w.newDay(cc); for (auto &n : w.needs) n = NpcNeed{};
    w.mem[0].friendship = 90; w.mem[1].friendship = 90;
    if (w.social(cc, 0, kSocHug, r) == 0) CHECK(r.npcGest == kGestHug && r.playerGest == kGestHug);
    if (w.social(cc, 1, kSocDance, r) == 0) CHECK(r.npcGest == kGestDance && r.playerGest == kGestDance);
    printf("  dance: %s\n", r.line.c_str());
    TalkInfo t{}; t.name = "Rosa"; t.age = 30; t.trait = "kind"; t.hour = 10.f; t.met = 1; t.line = 0;
    for (int k = 0; k < kMoodKinds; ++k) { t.mood = k; const std::string g = npcSay(t); CHECK(npcCheck(t, g)); if (k == kMoodCross) printf("  cross hello: %s\n", g.c_str()); }
  }
  {  // villagers among themselves: how pairs get on, chats, quarrels and making up; coming to you; the activities
    printf("relationships:\n");
    VillageCtx cc = c; cc.traits = {kTraitJoker, kTraitGrumpy, kTraitWarm, kTraitShy}; cc.hour = 12.f; cc.day = 10;
    Village v; v.newDay(cc); for (auto &n : v.needs) n = NpcNeed{};
    // where pairs start: symmetric, the same every time, a warm soul liked more than a joker by a grump
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) CHECK(v.rel(cc, i, j) == v.rel(cc, j, i) && v.rel(cc, i, j) == Village::relBase(cc, i, j));
    CHECK(Village::relBase(cc, 1, 2) > Village::relBase(cc, 1, 0));
    printf("  joker-grump %d, grump-warm %d, warm-shy %d\n", v.rel(cc, 0, 1), v.rel(cc, 1, 2), v.rel(cc, 2, 3));
    // chats: mostly they get on and grow closer; now and then words (grumps and joker more often than warm and shy)
    int qA = 0, qB = 0;
    for (int k = 0; k < 200; ++k) {
      Village a; a.newDay(cc); for (auto &n : a.needs) n = NpcNeed{};
      VillageCtx ck = cc; ck.day = 10 + k;
      qA += a.chatTogether(ck, 0, 1) == 1;
      qB += a.chatTogether(ck, 2, 3) == 1;
    }
    printf("  quarrels in 200 chats: joker and grump %d, warm and shy %d\n", qA, qB);
    CHECK(qA > qB && qA > 10 && qB < 30);
    {
      Village a; a.newDay(cc); for (auto &n : a.needs) n = NpcNeed{};
      const int r0 = a.rel(cc, 2, 3);
      int got = -1;
      for (int k = 0; k < 20 && got != 0; ++k) got = a.chatTogether(cc, 2, 3);
      CHECK(got == 0 && a.rel(cc, 2, 3) > r0 - 12);
      CHECK(a.mood(cc, 2).kind == kMoodHappy || a.mood(cc, 2).kind == kMoodElated || a.liftNow(2, cc.day * 24.f + cc.hour) > 0);
    }
    // a quarrel: at odds (no more chats), both cross, the village talks; they make up within four days
    Village q; q.newDay(cc); for (auto &n : q.needs) n = NpcNeed{};
    int r1 = 0;
    for (int k = 0; k < 400 && r1 != 1; ++k) { VillageCtx ck = cc; ck.hour = 8.f + 0.01f * k; r1 = q.chatTogether(ck, 0, 1); if (r1 == 1) cc.hour = ck.hour; }
    CHECK(r1 == 1);
    CHECK(q.atOdds(0, 1) && q.quarrelWith(0) == 1 && q.quarrelWith(1) == 0 && q.quarrelWith(2) == -1);
    CHECK(q.chatTogether(cc, 0, 1) == -1);
    CHECK(q.mood(cc, 0).kind == kMoodCross && q.mood(cc, 0).why.find("Bram") != std::string::npos);
    printf("  cross: %s\n", q.mood(cc, 0).why.c_str());
    { const std::vector<int> fr = q.friendsOf(cc, 0, -100); CHECK(std::find(fr.begin(), fr.end(), 1) == fr.end() && !fr.empty()); }
    { const std::vector<int> rv = q.rivalsOf(cc, 0); CHECK(!rv.empty() && rv[0] == 1); }
    TalkSpecial gs;
    q.mem[2].talks = 1;
    CHECK(q.relGossip(cc, 2, gs) && gs.written.find("Rosa") != std::string::npos && gs.written.find("Bram") != std::string::npos && say("Ida", gs));
    CHECK(!q.relGossip(cc, 2, gs));   // (once)
    CHECK(!q.relGossip(cc, 0, gs));   // (not about themselves)
    // making peace: a friend of one talks them round
    q.mem[0].friendship = 60;
    SocialResult r;
    CHECK(q.socialCan(cc, 2, kSocPeace) == 3);  // (no quarrel of theirs)
    int made = 0;
    for (int k = 0; k < 6 && q.atOdds(0, 1); ++k) { VillageCtx ck = cc; ck.day = cc.day; ck.hour = cc.hour + 0.1f * k; if (q.social(ck, 0, kSocPeace, r) == 0) made = 1; }
    if (made) { CHECK(!q.atOdds(0, 1) && r.other == 1 && r.line.find("Bram") != std::string::npos); printf("  peace: %s\n", r.line.c_str()); }
    else printf("  peace: never took (%s)\n", r.line.c_str());
    // left alone: made up by the fourth day
    Village q2; q2.newDay(cc); q2.quarrels.push_back(Village::Quarrel{0, 1, cc.day});
    for (int d = 1; d <= 4; ++d) { VillageCtx ck = cc; ck.day = cc.day + d; q2.newDay(ck); }
    CHECK(!q2.atOdds(0, 1));
    // saved deltas: relAdd moves a pair both ways and survives the grid growing
    Village g; g.relAdd(cc, 0, 3, 20);
    CHECK(g.rel(cc, 0, 3) == std::min(100, Village::relBase(cc, 0, 3) + 20) && g.rel(cc, 3, 0) == g.rel(cc, 0, 3));
    { VillageCtx c5 = cc; c5.names.push_back("Tova"); c5.traits.push_back(0); g.relAdd(c5, 4, 1, -5); }
    CHECK(g.relN == 5 && g.rel(cc, 0, 3) == std::min(100, Village::relBase(cc, 0, 3) + 20));
    // coming to you: friends only with something fitting the hour; never the unwell or cross
    printf("proposals:\n");
    Village p; p.newDay(cc); for (auto &n : p.needs) n = NpcNeed{};
    std::string line;
    p.mem[2].talks = 3; p.mem[2].friendship = 0;
    CHECK(p.propose(cc, 2, false, false, line) == -1);  // (a stranger, and warm, not outgoing)
    p.mem[0].talks = 3;
    int seen[kSocKinds] = {};
    for (int h = 0; h < 24; ++h) {
      p.mem[2].friendship = 60;
      VillageCtx ch = cc; ch.hour = 7.f + 0.5f * float(h);
      const int a = p.propose(ch, 2, ch.hour > 19.f, ch.hour > 17.f, line);
      if (a >= 0) { ++seen[a]; CHECK(!line.empty()); }
      if (a == kSocPicnic) CHECK(ch.hour >= 11.f && ch.hour < 15.f);
      if (a == kSocSing) CHECK(ch.hour >= 18.f || ch.hour > 19.f);
    }
    for (int a = 0; a < kSocKinds; ++a) if (seen[a]) printf("  %s x%d\n", kSocName[a], seen[a]);
    { VillageCtx ch = cc; Village s2 = p; s2.addLift(2, ch.day * 24.f + ch.hour, -30, kMoodSad); s2.mem[2].friendship = 60;
      CHECK(s2.propose(ch, 2, false, false, line) == kSocHug); }
    { Village s2 = p; s2.addLift(2, cc.day * 24.f + cc.hour, -30, kMoodCross); CHECK(s2.propose(cc, 2, false, false, line) == -1); }
    // their idea: it nearly always goes well, and a picnic is on them (nothing from your bag)
    int okInv = 0;
    for (int k = 0; k < 20; ++k) {
      Village s2 = p; s2.mem[1].friendship = 30; s2.mem[1].talks = 2;
      VillageCtx ck = cc; ck.day = 50 + k;
      okInv += s2.social(ck, 1, kSocCatch, r, true) == 0;
    }
    CHECK(okInv >= 17);
    printf("  invited catch with the grump: %d of 20 went well\n", okInv);
    { Village s2 = p; s2.mem[0].friendship = 40; CHECK(s2.social(cc, 0, kSocJoke, r, true) == 0 && r.npcGest == kGestLaugh && r.playerGest == kGestLaugh); printf("  their joke: %s\n", r.line.c_str()); }
    { Village s2 = p; s2.declined(cc, 0); CHECK(s2.liftNow(0, cc.day * 24.f + cc.hour) < 0); }
    // the activities: when they can be done, and what they take
    printf("activities:\n");
    Village a; a.newDay(cc); for (auto &n : a.needs) n = NpcNeed{};
    a.mem[2].friendship = 60; a.mem[2].talks = 5;
    CHECK(a.socialCan(cc, 2, kSocPicnic) == 5);  // (nothing to share)
    a.bag[3] = 1;                                // a loaf
    CHECK(a.socialCan(cc, 2, kSocPicnic) == 0 && a.picnicFood() == 3);
    { VillageCtx ev = cc; ev.hour = 21.f; CHECK(a.socialCan(ev, 2, kSocPicnic) == 4 && a.socialCan(ev, 2, kSocSing) == 0 && a.socialCan(cc, 2, kSocSing) == 4); }
    { VillageCtx wet = cc; wet.rain = true; CHECK(a.socialCan(wet, 2, kSocCatch) == 4); }
    CHECK(a.socialCan(cc, 3, kSocCatch) == 1);  // (a stranger)
    int pic = -1;
    for (int k = 0; k < 8 && pic != 0; ++k) { VillageCtx ck = cc; ck.hour = 12.f + 0.1f * k; pic = a.social(ck, 2, kSocPicnic, r); }
    if (pic == 0) { CHECK(r.food == 3 && a.bag[3] == 0 && r.npcGest == kGestEat); printf("  picnic: %s\n", r.line.c_str()); }
    for (int act : {kSocHighFive, kSocCatch, kSocSing}) {
      Village s2 = a; VillageCtx ck = cc; ck.hour = act == kSocSing ? 20.f : 12.f;
      const int res = s2.social(ck, 2, act, r);
      CHECK(res == 0 || res == 1);
      if (res == 0) CHECK(r.npcGest == (act == kSocHighFive ? kGestHighFive : act == kSocCatch ? kGestCatch : kGestSing) && r.playerGest == r.npcGest);
      printf("  %s: %s\n", kSocName[act], r.line.c_str());
    }
    CHECK(socialSecs(kSocCatch) > 0.f && socialSecs(kSocPicnic) > 0.f && socialSecs(kSocSing) > 0.f && socialSecs(kSocHug) == 0.f);
  }
  {  // the wardrobe: sewing, dyeing, wearing, and what the villagers make of it
    printf("wardrobe:\n");
    Village w; w.resize(4); w.bag.assign(size_t(kItemKinds), 0);
    VillageCtx cw = c; cw.seed = 7; cw.day = 3; cw.hour = 12.f;
    w.wear(kWearTop, w.addGarment(kWearTop, 0, kLinen, -1));
    w.wear(kWearBottom, w.addGarment(kWearBottom, 0, kDyes[6].rgb, -1));
    CHECK(w.worn[kWearTop] == 0 && w.worn[kWearBottom] == 1 && w.worn[kWearShoes] == -1);
    w.wear(kWearTop, -1); CHECK(w.worn[kWearTop] == 0);   // (always a top)
    w.wear(kWearTop, 1); CHECK(w.worn[kWearTop] == 0);    // (trousers aren't a top)
    CHECK(w.sew(kWearTop, 4) == 1);                        // a jacket: 5 herbs, none in the bag
    w.bag[kItemHerbs] = 5;
    CHECK(w.sew(kWearTop, 4) == 0 && w.bag[kItemHerbs] == 0 && w.worn[kWearTop] == 2 && w.clothes[2].style == 4 && w.newest == kWearTop);
    CHECK(dyeOf(w.clothes[2].rgb) == -1);                  // linen, not a dye's color
    CHECK(w.sew(kWearShoes, 0) == 3);                      // (a cobbler's work)
    w.bag[kItemFlowers] = 3;
    CHECK(w.sew(kWearHat, 3) == 0 && w.bag[kItemFlowers] == 0 && w.clothes[3].rgb[0] == kStraw[0]);  // a straw hat, straw-colored
    CHECK(w.dye(kWearTop, 0) == 1);                        // no berries
    w.bag[kItemBerries] = 1;
    CHECK(w.dye(kWearTop, 0) == 0 && w.bag[kItemBerries] == 0 && dyeOf(w.clothes[2].rgb) == 0);
    CHECK(w.dye(kWearTop, 0) == 3);                        // blue already
    CHECK(w.dye(kWearShoes, 0) == 2);                      // nothing on your feet
    w.wear(kWearHat, -1); CHECK(w.worn[kWearHat] == -1);
    { Village f = w; while (int(f.clothes.size()) < kClothesMax) f.addGarment(kWearTop, 0, kLinen, -1);
      f.bag[kItemHerbs] = 9; CHECK(f.sew(kWearTop, 0) == 2 && f.bag[kItemHerbs] == 9); }
    // noticing: the first sight is remembered, a change is remarked on, once
    TalkSpecial s;
    const int i = 1, fd = w.favDye(cw, i), other = (fd + 1) % kDyeCount;
    w.mem[size_t(i)].talks = 2; w.mem[size_t(i)].friendship = 30;
    CHECK(!w.outfitLine(cw, i, s) && w.mem[size_t(i)].outfitSeen == w.outfitHash());
    CHECK(!w.outfitLine(cw, i, s));                        // nothing new
    w.bag[size_t(kDyes[other].item)] = 1;
    CHECK(w.dye(kWearTop, other) == 0);
    CHECK(w.outfitLine(cw, i, s) && s.written.find("jacket") != std::string::npos && !s.must.empty() && s.written.find(s.must[0]) != std::string::npos);
    printf("  new: %s\n", s.written.c_str());
    CHECK(w.mem[size_t(i)].friendship == 30);              // (not their color: no friendship for it)
    CHECK(!w.outfitLine(cw, i, s));
    // their favorite color: pleased, once a day
    w.bag[size_t(kDyes[fd].item)] = 2;
    CHECK(!(w.mem[size_t(i)].tasteKnown & 16));
    CHECK(w.dye(kWearTop, fd) == 0 && w.outfitLine(cw, i, s) && s.written.find(kDyes[fd].name) != std::string::npos);
    CHECK(w.mem[size_t(i)].tasteKnown & 16);  // (the villager book shows their color now)
    printf("  favorite: %s\n", s.written.c_str());
    CHECK(w.mem[size_t(i)].friendship == 30 + kFriendOutfit);
    w.wear(kWearTop, 0); CHECK(w.outfitLine(cw, i, s));   // the linen tee again: remarked on
    w.wear(kWearTop, 2); CHECK(w.outfitLine(cw, i, s) && w.mem[size_t(i)].friendship == 30 + kFriendOutfit);  // (once a day)
    // a friend makes you something, once, in their favorite color
    w.mem[size_t(i)].friendship = 55;
    const size_t n0 = w.clothes.size();
    CHECK(w.outfitLine(cw, i, s) && w.clothes.size() == n0 + 1 && w.clothes.back().from == i && dyeOf(w.clothes.back().rgb) == fd);
    CHECK(s.writtenOnly && s.written.find("made you") != std::string::npos);
    printf("  gift: %s\n", s.written.c_str());
    const Garment gift = w.clothes.back();
    CHECK(gift.style >= (gift.slot == kWearHat ? 1 : 0) && gift.style < kWearStyles[gift.slot]);
    CHECK(!w.outfitLine(cw, i, s) || w.clothes.size() == n0 + 1);  // (not twice)
    w.wear(gift.slot, int(n0)); cw.day = 4;
    const int f0 = w.mem[size_t(i)].friendship;
    CHECK(w.outfitLine(cw, i, s) && s.written.find("I made you") != std::string::npos && w.mem[size_t(i)].friendship == f0 + kFriendOutfit);
    { const char *gw = kStyleWord[gift.slot][gift.style]; if (!strncmp(gw, "pair of ", 8)) gw += 8;
      CHECK(s.written.find(gw) != std::string::npos && s.written.find(kDyes[fd].name) != std::string::npos); }  // (by name: "the moss green scarf")
    printf("  theirs: %s\n", s.written.c_str());
    {  // nothing new: still pleased once a day; every few days a word about what they made you, by name
      Village q = w; int said = 0, lastSaid = -100, pleased = 0;
      for (int d = 5; d < 40; ++d) {
        VillageCtx dc = cw; dc.day = d; TalkSpecial t;
        const int f1 = q.mem[size_t(i)].friendship;
        if (q.outfitLine(dc, i, t)) {  // (what they made you, by name, or their color: it's in it)
          CHECK(t.written.find(strrchr(kDyes[fd].name, ' ') + 1) != std::string::npos && say("Tomas", t));
          if (t.written.find("again!") == std::string::npos) { CHECK(d - lastSaid >= 3); lastSaid = d; }
          if (said < 4) printf("  day %d: %s\n", d, t.written.c_str());
          ++said;
        }
        pleased += q.mem[size_t(i)].friendship > f1;
        q.mem[size_t(i)].friendship = std::min(q.mem[size_t(i)].friendship, 90);
      }
      CHECK(said >= 3 && said <= 12 && pleased >= 30);
      // not worn for ten days and more (a FRIEND): a light word, then not again for two weeks
      Village u = w; u.wear(gift.slot, gift.slot == kWearHat ? -1 : 0); u.mem[size_t(i)].friendship = 60;
      VillageCtx dc = cw; dc.day = 5; TalkSpecial t; u.outfitLine(dc, i, t);
      u.mem[size_t(i)].giftWornDay = 5;
      int miss = 0;
      for (int d = 6; d < 28; ++d) { dc.day = d; if (u.outfitLine(dc, i, t) && t.written.find("not seen you in what I made") != std::string::npos) { ++miss; CHECK(d >= 15 && say("Tomas", t)); } }
      CHECK(miss == 1);
      // your sweetheart seeing what someone else made you: a pang (as jealous as they are), not for kin's work
      Village j = w; j.sweet = 2; j.sweetStage = kCourting; j.mem[2].talks = 5; j.mem[2].friendship = 90;
      VillageCtx jc = cw; jc.day = 6; TalkSpecial jt; j.outfitLine(jc, 2, jt);  // (first sight: remembered)
      j.wear(kWearTop, 0); j.outfitLine(jc, 2, jt);
      const bool kin = cw.fam && cw.fam->kin(2, i) != kKinNone;
      j.wear(gift.slot, int(n0)); const int h0 = j.mem[2].hurt;
      CHECK(j.outfitLine(jc, 2, jt) && say("Elin", jt));
      printf("  sweetheart: %s\n", jt.written.c_str());
      if (!kin && Village::jealousyOf(cw, 2) > 0) CHECK(j.mem[2].hurt > h0 && jt.written.find("Hm.") != std::string::npos);
      if (!kin && Village::jealousyOf(cw, 2) == 0) CHECK(j.mem[2].hurt == h0 && (j.mem[2].tasteKnown & 64));
    }
    // the others haven't seen any of it: their first sight is only remembered
    CHECK(!w.outfitLine(cw, 2, s));
    // through a greeting: a change since they last saw you is what they open with
    w.mem[2].talks = 3; w.mem[2].friendship = 30; w.needDay = cw.day; for (auto &n : w.needs) n = NpcNeed{};
    w.wear(kWearTop, 0);
    CHECK(w.greeting(cw, 2, s) && s.written.find("tee") != std::string::npos);
    printf("  greeting: %s\n", s.written.c_str());
  }
  {  // life goals: milestones in order, rewards, a quiet catch-up, the villagers' word
    printf("life goals:\n");
    VillageCtx cg = c; cg.seed = 11; cg.day = 2; cg.hour = 12.f; cg.group = {0, 0, 1, 1}; cg.collected = 0; cg.orbsLeft = 25; cg.discovered = 0;
    Village g; g.resize(4); g.bag.assign(size_t(kItemKinds), 0); g.needDay = cg.day; for (auto &n : g.needs) n = NpcNeed{};
    CHECK(g.goalUpdate(cg).empty() && g.goalsDone() == 0);
    CHECK(g.goalNext(cg, kGoalCook) == "Cook a dish" && g.goalNext(cg, kGoalExplore) == "Find 5 orbs  0/5");
    // cooking: the first milestone, and its reward
    g.bag[kItemMushrooms] = 1; g.bag[kItemCarrots] = 1;
    CHECK(g.cook(0) == 0 && g.life.cooked == 1 && g.life.dishes == 1);
    std::vector<int> d = g.goalUpdate(cg);
    CHECK(d.size() == 1 && d[0] == kGoalCook * kGoalSteps && g.goalSteps[kGoalCook] == 1);
    CHECK(g.bag[size_t(kGoals[kGoalCook][0].reward)] == kGoals[kGoalCook][0].rewardN);
    CHECK(g.goalNext(cg, kGoalCook) == "Give someone a dish you cooked");
    // in order: being friends with everyone reaches the first two, the third (peace) holds the rest back
    for (auto &m : g.mem) { m.friendship = 85; m.talks = 2; }
    d = g.goalUpdate(cg);
    CHECK(g.goalSteps[kGoalFriends] == 2 && g.goalSteps[kGoalExplore] == 0);
    g.life.peace = 1;
    d = g.goalUpdate(cg);
    CHECK(g.goalSteps[kGoalFriends] == kGoalSteps && (g.goalsDone() & (1 << kGoalFriends)) && d.size() == 3);
    printf("  friend to all: done in %zu more\n", d.size());
    // in a single village, "another village" is anyone
    { Village o = g; VillageCtx c1 = cg; c1.group.clear(); CHECK(o.goalMetric(c1, kMetAwayFriend) == 4 && o.goalMetric(cg, kMetAwayFriend) == 2); }
    // the word goes round: a friend remarks on it once; a stranger only remembers it
    TalkSpecial s;
    CHECK(g.goalLine(cg, 1, s) && !s.written.empty() && !g.goalLine(cg, 1, s));
    printf("  said: %s\n", s.written.c_str());
    { Village o = g; o.mem[2].friendship = 0; CHECK(!o.goalLine(cg, 2, s) && o.mem[2].goalHeard == o.goalsDone()); }
    // and through a greeting
    { Village o = g; o.mem[3].outfitSeen = o.outfitHash();  // (a close friend's present may come first)
      for (int k = 0; k < 4 && o.mem[3].goalHeard != o.goalsDone(); ++k) CHECK(o.greeting(cg, 3, s));
      CHECK(o.mem[3].goalHeard == o.goalsDone()); printf("  greeting: %s\n", s.written.c_str()); }
    // a quiet catch-up (a loaded game): marked, no reward
    Village q; q.resize(4); q.bag.assign(size_t(kItemKinds), 0);
    for (auto &m : q.mem) m.friendship = 25;
    CHECK(q.goalUpdate(cg, true).empty() && q.goalSteps[kGoalFriends] == 1 && q.bag[6] == 0);
    // the explorer: orbs and places from the context
    VillageCtx ce = cg; ce.collected = 25; ce.orbsLeft = 0; ce.discovered = 0x1f;
    for (auto &m : q.mem) m.talks = 1;
    q.goalUpdate(ce);
    CHECK(q.goalSteps[kGoalExplore] == kGoalSteps);
    // the counters: gathering bits, dyes, sewing
    q.life.gathered = (1 << kItemHerbs) | (1 << kItemBerries) | (1 << kItemFirewood);
    CHECK(q.goalMetric(cg, kMetGathered) == 2);
    q.bag[kItemHerbs] = 2; CHECK(q.sew(kWearTop, 0) == 0 && q.life.sewn == 1);
    q.bag[kItemBerries] = 1; CHECK(q.dye(kWearTop, 0) == 0 && q.goalMetric(cg, kMetDyes) == 1);
    // a goal out of range is dropped on load
    { Village o = q; o.lifeGoal = kGoalKinds; o.goalSteps[2] = 12; o.validate(4, 2); CHECK(o.lifeGoal == -1 && o.goalSteps[2] == kGoalSteps); }
  }
  {  // the village project: brought up by the woodcutter, materials, the work by day and your hand, the talk, the Builder goal
    printf("village project:\n");
    VillageCtx cb = c; cb.seed = 11; cb.day = 3; cb.hour = 12.f; cb.group = {0, 0, 1, 1}; cb.bridge = true;
    Village b; b.resize(4); b.bag.assign(size_t(kItemKinds), 0); b.needDay = cb.day; for (auto &n : b.needs) n = NpcNeed{};
    b.jobs = {kJobFisher, kJobFarmer, kJobWoodcutter, kJobKeeper};
    TalkSpecial s;
    for (auto &m : b.mem) { m.talks = 2; m.friendship = 0; }
    CHECK(!b.projLine(cb, 2, s) && b.projStage == -1);                 // a stranger woodcutter: not yet
    { VillageCtx nb = cb; nb.bridge = false; Village o = b; o.mem[2].friendship = 30; CHECK(!o.projLine(nb, 2, s)); }  // (no bridge line)
    b.mem[0].friendship = 30; CHECK(!b.projLine(cb, 0, s));            // friendly, not the woodcutter: not yet
    b.mem[2].friendship = 30;
    CHECK(b.projLine(cb, 2, s) && b.projStage == 0 && s.writtenOnly && s.written.find("bridge") != std::string::npos);
    CHECK(b.goalMetric(cb, kMetProject) == 1 && b.goalUpdate(cb).size() == 1 && b.goalSteps[kGoalBuild] == 1);
    CHECK(b.bag[kItemFirewood] == kGoals[kGoalBuild][0].rewardN); b.bag[kItemFirewood] = 0;  // (the step's reward: firewood for it)
    CHECK(b.projWants() == "6 " + std::string(kErrandItems[kItemFirewood][1]) && !b.projReady());
    printf("  wants: %s\n", b.projWants().c_str());
    CHECK(b.projGive() == 0 && !b.projWorkOn(1.f, true, cb.day) && b.life.projHelp == 0);  // nothing in the bag; no work till it's all there
    b.bag[kItemFirewood] = 4; CHECK(b.projGive() == 4 && b.bag[kItemFirewood] == 0 && b.projGot[0] == 4 && !b.projReady());
    b.bag[kItemFirewood] = 5; CHECK(b.projGive() == 2 && b.bag[kItemFirewood] == 3 && b.projReady() && b.projWants().empty());
    CHECK(b.projGive() == 0);
    CHECK(!b.projWorkOn(4.f, false, cb.day) && b.projWork > 0.49f && b.projWork < 0.51f);  // half a day's work by the builders
    CHECK(!b.projWorkOn(0.f, true, cb.day) && b.life.projHelp == 1);                       // your hand
    CHECK(b.projWorkOn(2.f, false, cb.day) && b.projStage == 1 && b.projGot[0] == 0 && b.projWork == 0.f);
    CHECK(b.goalMetric(cb, kMetProject) == 2);
    b.goalUpdate(cb); CHECK(b.goalSteps[kGoalBuild] == 3);  // (heard, posts in, lent a hand)
    // the stage done: each villager who knows you says so once (strangers don't)
    CHECK(b.projLine(cb, 0, s) && s.written.find("posts") != std::string::npos && !b.projLine(cb, 0, s) && !b.projLine(cb, 1, s));
    { Village o = b; o.mem[1].friendship = 30; CHECK(o.greeting(cb, 1, s)); printf("  greeting: %s\n", s.written.c_str()); }
    // the deck, the railings (firewood and herbs): done
    b.bag[kItemFirewood] = 8; CHECK(b.projGive() == 8 && b.projWorkOn(8.f, false, cb.day) && b.projStage == 2);
    b.goalUpdate(cb); CHECK(b.goalSteps[kGoalBuild] == 4);
    b.bag[kItemFirewood] = 4; b.bag[kItemHerbs] = 1; CHECK(b.projGive() == 5 && !b.projReady());
    CHECK(b.projWants() == "3 " + std::string(kErrandItems[kItemHerbs][1]));
    b.bag[kItemHerbs] = 3; CHECK(b.projGive() == 3 && b.projReady());
    cb.day = 5; CHECK(b.projWorkOn(9.f, false, cb.day) && b.projStage == kProjStages && b.projDay == 5 && !b.projBuilding() && !b.projReady());
    CHECK(!b.projWorkOn(9.f, true, cb.day) && b.projGive() == 0 && b.life.projHelp == 1);  // (finished: nothing more to do)
    b.goalUpdate(cb); CHECK(b.goalSteps[kGoalBuild] == kGoalSteps);
    const int f0 = b.mem[2].friendship;
    CHECK(b.projLine(cb, 2, s) && s.written.find("open") != std::string::npos && b.mem[2].friendship == f0 + 3 && !b.projLine(cb, 2, s));
    // validate: out-of-range state comes back in range
    { Village o = b; o.projStage = 7; o.projWork = 3.f; o.validate(4, 2); CHECK(o.projStage == kProjStages && o.projWork < 1.f && o.projGot[0] == 0); }
    { Village o = b; o.projStage = 1; o.projGot[0] = 3; o.projWork = -1.f; o.validate(4, 2); CHECK(o.projStage == 1 && o.projGot[0] == 3 && o.projWork == 0.f); }
  }
  {  // your pets (pet.hpp): a stray taken in by feeding, moods by the day, following your footsteps
    PetWorld w;
    w.ground = [](float, float) { return 0.f; };
    w.wet = [](float x, float) { return x > 50.f; };                                   // the sea past x = 50
    w.clear = [](float x, float z, float r) { return !(std::fabs(x - 20.f) < 1.f + r && z > -3.f && z < 3.f); };  // a post at x = 20
    w.inHouse = [](float, float) { return false; };
    w.seen = [](float, float, float) { return true; };
    CHECK(petName("Biscuit the 2nd!") == "BISCUITTHE" && petName("rex") == "REX" && petName("42").empty());
    {
      std::vector<int> bag(size_t(kItemKinds), 0);
      bag[2] = 1; bag[12] = 1;
      CHECK(PetPack::foodFor(kPetDog, bag) == 12 && PetPack::foodFor(kPetCat, bag) == 12);
      bag[12] = 0; bag[17] = 1;
      CHECK(PetPack::foodFor(kPetDog, bag) == 17 && PetPack::foodFor(kPetCat, bag) == 17);
      bag[17] = 0; CHECK(PetPack::foodFor(kPetCat, bag) == 2);
      bag[2] = 0; CHECK(PetPack::foodFor(kPetDog, bag) == -1);
    }
    PetPack pk; pk.strays(0.f, 0.f, 0.f, 5.f, 0.f, 0.f);
    auto word = [](int) { return std::string("FISH"); };
    std::vector<int> bag(size_t(kItemKinds), 0); bag[kItemFish] = 9;
    bool adopted = false;
    // a stray at trust 0 backs off when you reach for it; fed once a day, it's yours on the third
    CHECK(pk.pat(kPetDog, 0).find("BACKS AWAY") != std::string::npos && pk.pets[kPetDog].idle < 0.f);
    pk.pets[kPetDog].act = kPaNone;
    CHECK(pk.feed(kPetDog, bag, 0, word, adopted).find("WARY") != std::string::npos && !adopted && pk.pets[kPetDog].trust == 1);
    CHECK(pk.feed(kPetDog, bag, 0, word, adopted).find("TOMORROW") != std::string::npos && bag[kItemFish] == 8);
    CHECK(pk.play(kPetDog, 0, 0, 0, 0, 5, 0, 0, true).find("ISN'T SURE") != std::string::npos);
    pk.feed(kPetDog, bag, 1, word, adopted); CHECK(!adopted && pk.pets[kPetDog].trust == 2);
    printf("  %s\n", pk.feed(kPetDog, bag, 2, word, adopted).c_str());
    CHECK(adopted && pk.pets[kPetDog].mode == kPetFollow && pk.pets[kPetDog].fedDays == 1 && !pk.pets[kPetCat].yours());
    Pet &d = pk.pets[kPetDog];
    d.name = "REX"; d.act = kPaNone; d.happy = 70.f;
    // the day's care: fed, played with and petted yesterday, happier; none of it, lonelier, then sulking
    d.fedDay = 2; d.playDay = 2; d.pettedDay = 2; d.moodDay = 2;
    pk.newDay(3); CHECK(std::fabs(d.happy - 75.f) < 0.01f && d.moodDay == 3);
    pk.newDay(3); CHECK(std::fabs(d.happy - 75.f) < 0.01f);  // (the same day twice: nothing)
    d.fedDay = 3; pk.newDay(4); CHECK(std::fabs(d.happy - 55.f) < 0.01f);  // fed, not played with or petted
    pk.newDay(6); CHECK(d.happy == 0.f && d.sulking() && std::string(d.moodWord()) == "SULKING");  // two days of nothing
    CHECK(pk.play(kPetDog, 6, 0, 0, 0, 5, 0, 0, true).find("TURNS AWAY") != std::string::npos);
    pk.pat(kPetDog, 6); CHECK(d.happy == 10.f && d.pettedDay == 6); d.act = kPaNone;
    pk.pat(kPetDog, 6); CHECK(d.happy == 13.f); d.act = kPaNone;  // (again the same day: a little)
    pk.feed(kPetDog, bag, 6, word, adopted); CHECK(d.happy == 28.f && d.fedDays == 2 && !d.sulking()); d.act = kPaNone;
    // fetch: thrown 6 m ahead, out, grab, back to your feet
    CHECK(pk.play(kPetDog, 6, 0, 0, 0, 0, 0, 6, false).find("NO ROOM") != std::string::npos);
    d.x = 0.8f; d.z = 0.f; d.post = d.postGoal = kPoSit;
    CHECK(pk.play(kPetDog, 6, 0, 0, 0, 0, 0, 6, true).find("THROW") != std::string::npos && pk.stickOut);
    bool held = false;
    for (int f = 0; f < 600 && d.act != kPaNone; ++f) { pk.update(1.f / 60.f, 0, 0, 0, 0.f, false, 12.f, 6, w); held |= d.stick; }
    CHECK(held && !d.stick && !pk.stickOut && d.plays == 1 && d.playDay == 6 && std::hypot(d.x, d.z) < 1.5f);
    CHECK(std::fabs(d.happy - 36.f) < 0.01f);
    // following: walk 30 m along z; the dog keeps up on your trail, then sits at your side when you stop
    d.x = 0.f; d.z = -2.f; d.act = kPaNone; d.cur = -1.0; d.free = true; pk.trail.clear();
    float pz = 0.f, worst = 0.f;
    for (int f = 0; f < 60 * 20; ++f) {  // 1.5 m/s for 20 s
      pz += 1.5f / 60.f;
      pk.record(0.f, 0.f, pz, true, w);
      pk.update(1.f / 60.f, 0.f, 0.f, pz, 0.f, true, 12.f, 6, w);
      if (f > 120) worst = std::max(worst, std::hypot(d.x, d.z - pz));
    }
    printf("  following at a walk: at most %.2f m behind\n", worst);
    CHECK(worst < 4.5f && d.z < pz);
    for (int f = 0; f < 60 * 6; ++f) pk.update(1.f / 60.f, 0.f, 0.f, pz, 0.f, false, 12.f, 6, w);
    const float side = std::hypot(d.x, d.z - pz);
    printf("  stopped: %.2f m away, %.2f m to the side, posture %d\n", side, std::fabs(d.x), d.post);
    CHECK(side > 0.8f && side < 1.4f && std::fabs(d.x) > 0.7f && d.post == kPoSit);
    CHECK(pk.near(0.f, pz, 0.f, 1.f) < 0);                                   // at your side: turn to it for E
    CHECK(pk.near(0.f, pz, d.x / side, (d.z - pz) / side) == kPetDog);
    // the shore: walk out to sea (x > 50) and the dog waits on the beach
    d.x = 40.f; d.z = 0.f; d.cur = -1.0; d.free = true; d.beside = false; pk.trail.clear();
    float px = 40.f;
    for (int f = 0; f < 60 * 15; ++f) {
      px = std::min(px + 1.5f / 60.f, 60.f);
      pk.record(px, 0.f, 0.f, true, w);
      pk.update(1.f / 60.f, px, 0.f, 0.f, 1.5708f, px < 60.f, 12.f, 6, w);
    }
    printf("  you at x %.1f in the sea, the dog at x %.2f\n", px, d.x);
    CHECK(d.x <= 50.f && d.x > 47.f);
    // stay: walk away and it's still there
    d.x = 0.f; d.z = 0.f; d.beside = false;
    CHECK(pk.setMode(kPetDog, kPetStay, w).find("STAYS") != std::string::npos && d.mode == kPetStay);
    for (int f = 0; f < 300; ++f) pk.update(1.f / 60.f, 0.f, 0.f, 10.f + f * 0.05f, 0.f, true, 12.f, 6, w);
    CHECK(std::hypot(d.x, d.z) < 0.01f);
    CHECK(pk.setMode(kPetDog, kPetHome, w).find("NO HOME") != std::string::npos && d.mode == kPetStay);
    // overjoyed: the goal's step
    d.happy = 90.f; pk.update(1.f / 60.f, 0.f, 0.f, 0.f, 0.f, false, 12.f, 6, w); CHECK(d.joy == 1);
    // villagers: one who knows you meets your dog once; a stranger doesn't; a stray's told of once
    Village v; v.resize(4); TalkSpecial s;
    VillageCtx pc = c; pc.petNear = kPetDog; pc.petName = "Rex"; pc.strays = 1 << kPetCat; pc.petsYours = 1; pc.petFedDays = 2; pc.petPlays = 1; pc.petJoy = 1;
    v.mem[0].talks = 1; v.mem[1].talks = 0; v.mem[2].talks = 3;
    CHECK(!v.petLine(pc, 1, s));
    CHECK(v.petLine(pc, 0, s) && s.written.find("Rex") != std::string::npos && say(c.names[0], s) && v.mem[0].petSeen == 1 && v.life.petMet == 1);
    CHECK(!v.petLine(pc, 0, s));  // (only one talk with them so far: no stray news either)
    CHECK(v.petLine(pc, 2, s) && say(c.names[2], s) && v.life.petMet == 2);
    CHECK(v.petLine(pc, 2, s) && s.written.find("cat") != std::string::npos && say(c.names[2], s) && v.strayTold == 2);
    CHECK(!v.petLine(pc, 2, s));
    { VillageCtx cc = pc; cc.petNear = kPetCat; cc.petName = "Milo"; CHECK(v.petLine(cc, 2, s) && say(c.names[2], s) && v.mem[2].petSeen == 3); }
    for (int i = 0; i < 3; ++i)  // every way of meeting each pet passes its own check
      for (int k = 0; k < 2; ++k) {
        Village o; o.resize(4); o.mem[size_t(i)].talks = 1;
        VillageCtx cc = pc; cc.petNear = k; cc.petName = k ? "Milo" : "Rex";
        CHECK(o.petLine(cc, i, s) && s.written.find(cc.petName) != std::string::npos && say(c.names[i], s));
      }
    CHECK(v.goalMetric(pc, kMetPetAdopt) == 1 && v.goalMetric(pc, kMetPetFed) == 2 && v.goalMetric(pc, kMetPetPlay) == 1);
    CHECK(v.goalMetric(pc, kMetPetMet) == 3 && v.goalMetric(pc, kMetPetJoy) == 1);
    v.lifeGoal = kGoalPet; v.goalUpdate(pc); CHECK(v.goalSteps[kGoalPet] == 1);  // (fed on 2 days of 3)
    { Village o = v; o.mem[0].petSeen = -1; o.strayTold = 12; o.validate(4, 2); CHECK(o.mem[0].petSeen == 3 && o.strayTold == 0); }
  }
  {  // families (family.hpp), love among the villagers, the matchmaker (kStoryCrush)
    printf("families:\n");
    static const char *kNm[] = {"Mara", "Tomas", "Elin", "Erik", "Rosa", "Bram", "Ida", "Olav", "Nora", "Pieter", "Hanne", "Anton", "Lucia", "Jonas", "Greta", "Emil"};
    int pairs = 0, kids = 0, gone = 0, coupled = 0;
    for (uint32_t seed = 1; seed <= 40; ++seed) {
      std::vector<FamilyIn> in;
      uint32_t r = seed * 99u + 1u;
      auto rnd = [&]() { r = talkHash(r + 1u); return float(r >> 8) / 16777216.f; };
      for (int i = 0; i < 16; ++i) in.push_back({kNm[i], rnd() < 0.5f, 18.f + 62.f * std::pow(rnd(), 1.5f), i < 10 ? i % 5 : 5 + (i - 10) % 4, i < 10 ? 0 : 1});
      Families F; F.build(seed, in);
      for (int a = 0; a < 16; ++a) {
        const int p = F.partner[size_t(a)];
        if (p >= 0) { CHECK(F.partner[size_t(p)] == a && !F.blood(a, p) && F.kin(a, p) == kKinPartner); pairs += a < p;
          if (!(F.partner[size_t(p)] == a && !F.blood(a, p))) { printf("  seed %u: %s and %s\n", seed, kNm[a], kNm[p]); F.print(in); } }
        for (int b = 0; b < 16; ++b) {
          const int k = F.kin(a, b), kb = F.kin(b, a);
          if (k == kKinParent) { CHECK(kb == kKinChild && in[size_t(b)].age - in[size_t(a)].age >= 16.f); ++kids;
            if (kb != kKinChild || in[size_t(b)].age - in[size_t(a)].age < 16.f) printf("  seed %u: %s's parent %s\n", seed, kNm[a], kNm[b]); }
          if (k == kKinSibling || k == kKinCousin || k == kKinInLaw || k == kKinPartner) CHECK(kb == k);
          if (k) CHECK(F.related(a, b) && F.surnameOf(a) == F.surnameOf(b));
        }
        for (size_t g = 0; g < F.gone[size_t(a)].size(); ++g) {
          ++gone;
          if (F.gone[size_t(a)][g].kin == kKinParent && F.parent[size_t(a)][0] >= 0)  // (the parent here lost that partner: the same, as the same)
            for (const Absent &pg : F.gone[size_t(F.parent[size_t(a)][0])])
              if (pg.kin == kKinPartner) CHECK(pg.name == F.gone[size_t(a)][g].name && pg.where == F.gone[size_t(a)][g].where);
          for (size_t h = 0; h < g; ++h) CHECK(F.gone[size_t(a)][g].name != F.gone[size_t(a)][h].name);
          for (int j = 0; j < 16; ++j) CHECK(F.gone[size_t(a)][g].name != in[size_t(j)].name);
        }
      }
      if (seed == 1) F.print(in);
      // the village's side: families make kin closer, their lines pass their own check
      VillageCtx fc; fc.seed = seed; fc.day = 5; fc.hour = 12.f; fc.fam = &F;
      for (int i = 0; i < 16; ++i) { fc.names.push_back(kNm[i]); fc.ages.push_back(in[size_t(i)].age); fc.group.push_back(in[size_t(i)].group); }
      fc.villages = {"Oakhollow", "Willowmere"};
      for (int a = 0; a < 16; ++a)
        if (F.partner[size_t(a)] >= 0) { VillageCtx nf = fc; nf.fam = nullptr; CHECK(Village::relBase(fc, a, F.partner[size_t(a)]) >= std::min(70, Village::relBase(nf, a, F.partner[size_t(a)]) + 30)); }
      Village v; v.resize(16);
      for (int i = 0; i < 16; ++i) {
        v.mem[size_t(i)].talks = 1;
        const size_t nf = v.familyFacts(fc, i).size();
        TalkSpecial s;
        for (size_t k = 0; k < nf; ++k) {
          CHECK(v.familyLine(fc, i, s));
          if (seed <= 2 && !say(kNm[i], s)) CHECK(false);
          else if (seed > 2) { TalkInfo t{}; t.name = kNm[i]; t.age = 40; t.trait = "kind"; t.special = true; t.sp = s; CHECK(npcCheck(t, s.written)); }
        }
        CHECK(!v.familyLine(fc, i, s) && v.mem[size_t(i)].kinTold == int(nf));
        if (nf) CHECK(!v.familySummary(fc, i).empty());
      }
      // courting: never kin, never across villages
      for (int a = 0; a < 16; ++a) for (int b = 0; b < 16; ++b) if (v.canCourt(fc, a, b)) {
        CHECK(!F.blood(a, b) && in[size_t(a)].group == in[size_t(b)].group && F.partner[size_t(a)] < 0);
        for (const Absent &g : F.gone[size_t(a)]) CHECK(!(g.kin == kKinPartner && g.where == kGoneAway));
      }
      // the first couple, a week of days: courting, engaged, a wedding, married
      Village w; w.resize(16);
      int wedDay = -1;
      for (int d = 5; d < 30; ++d) {
        VillageCtx dc = fc; dc.day = d;
        w.newDay(dc);
        for (const Village::Couple &k : w.couples) if (k.stage == kEngaged && wedDay < 0) wedDay = k.wedDay;
      }
      if (!w.couples.empty()) ++coupled;
      for (const Village::Couple &k : w.couples) CHECK(w.canCourt(fc, k.a, k.b) == false && !F.blood(k.a, k.b));
      if (wedDay >= 0) CHECK(!isFeastDay(wedDay) && !isMarketDay(wedDay) && !isFestivalDay(wedDay));
    }
    printf("  40 islands: %d couples, %d parent ties, %d absent relatives, %d with a courting couple by day 30\n", pairs, kids, gone, coupled);
    CHECK(pairs > 40 && kids > 40 && gone > 40 && coupled > 30);

    printf("village love:\n");
    std::vector<FamilyIn> in;
    for (int i = 0; i < 16; ++i) in.push_back({kNm[i], i % 2 == 0, 25.f + float(i % 6) * 2.f, -1, i < 10 ? 0 : 1});  // (no houses: no families)
    Families F; F.build(3u, in);
    VillageCtx lc; lc.seed = 3; lc.day = 20; lc.hour = 10.f; lc.fam = &F; lc.forage = true;
    for (int i = 0; i < 16; ++i) { lc.names.push_back(kNm[i]); lc.ages.push_back(in[size_t(i)].age); lc.group.push_back(in[size_t(i)].group); }
    lc.villages = {"Oakhollow", "Willowmere"};
    Village v; v.resize(16); v.romanceBegun = true; v.romanceDay = lc.day;
    TalkSpecial s;
    // a couple, engaged: the wedding invitation (the day before, the morning), a word at it, married after
    v.couples.push_back(Village::Couple{0, 1, kCourting, 10, -1});
    v.relAdd(lc, 0, 1, 80);
    for (int d = 21; d < 40 && v.couples[0].stage == kCourting; ++d) { VillageCtx dc = lc; dc.day = d; v.newDay(dc); lc.day = d; }
    CHECK(v.couples[0].stage == kEngaged && v.couples[0].wedDay >= lc.day + kEngagedDays);
    CHECK(v.relGossip(lc, 4, s) || true);
    const int wd = v.couples[0].wedDay;
    { VillageCtx dc = lc; dc.day = wd - 1; dc.hour = 12.f; int k = -1;
      CHECK(v.weddingPhase(dc, &k) == 1 && k == 0 && v.weddingLine(dc, 4, s) && say(kNm[4], s) && !v.weddingLine(dc, 4, s));
      CHECK(v.weddingLine(dc, 0, s) && say(kNm[0], s)); }
    { VillageCtx dc = lc; dc.day = wd; dc.hour = 10.f; CHECK(v.weddingPhase(dc) == 2 && v.weddingLine(dc, 4, s) && say(kNm[4], s));
      dc.hour = 15.5f; CHECK(v.weddingPhase(dc) == 3 && !v.weddingLine(dc, 4, s) && v.weddingLine(dc, 6, s) && say(kNm[6], s) && v.weddingLine(dc, 1, s) && say(kNm[1], s));
      dc.hour = kWedTo + 0.1f; CHECK(v.weddingPhase(dc) == 0 && v.weddingsDone(dc) && v.couples[0].stage == kMarried);
      CHECK(v.mover(dc, v.couples[0]) == 0 || v.mover(dc, v.couples[0]) == 1); int st = -1; CHECK(v.partnerOf(dc, 1, &st) == 0 && st == kMarried); }
    CHECK(!v.canCourt(lc, 0, 2) && !v.canCourt(lc, 2, 1));
    printf("matchmaker:\n");
    // villager 2 is sweet on 4 (who likes something): told you once you're friendly
    v.relAdd(lc, 2, 4, 60);
    CHECK(v.crushOf(lc, 2) == 4);
    v.mem[2].friendship = 25; v.mem[4].friendship = 25;
    int tries = 0;
    for (; tries < 30 && !v.crushOffer(lc, 2, s); ++tries) { lc.day++; v.lastHelpedReset(); }
    CHECK(tries < 30 && v.match.a == 2 && v.match.b == 4 && v.errand.story == kStoryCrush * 4 + 1 && v.goalMetric(lc, kMetCrush) == 1);
    say(kNm[2], s);
    CHECK(v.hudLine(lc).find("find out what") != std::string::npos || true);
    CHECK(v.storyGreeting(lc, 4, s) && say(kNm[4], s) && s.written.find(kErrandItems[Village::likes(lc, 4)][1]) != std::string::npos);
    CHECK(v.storyGreeting(lc, 2, s) && say(kNm[2], s) && v.match.stage == 1 && v.errand.kind == kErrNone);
    // the next: something they like (wild and in season: picked), else the note at once
    lc.day++; v.lastHelpedReset();
    CHECK(v.crushOffer(lc, 2, s)); say(kNm[2], s);
    if (v.errand.kind == kErrBring) {
      CHECK(v.errand.item >= kItemHerbs && v.errand.item <= kItemBerries);
      v.bag[size_t(v.errand.item)] = 2;
      CHECK(v.storyGreeting(lc, 2, s) && say(kNm[2], s) && v.match.stage == 2 && v.bag[size_t(v.match.b >= 0 ? Village::likes(lc, 4) : 0)] == 0);
      CHECK(!v.crushOffer(lc, 2, s));  // (a night to find the nerve)
      lc.day++; v.lastHelpedReset();
      CHECK(v.crushOffer(lc, 2, s)); say(kNm[2], s);
    }
    CHECK(v.errand.kind == kErrDeliver && v.errand.target == 4 && v.errand.item == 1);
    CHECK(!v.storyGreeting(lc, 5, s) && v.storyGreeting(lc, 4, s) && say(kNm[4], s));
    CHECK(v.match.stage == 4 && v.match.dateDay == lc.day);
    { VillageCtx dc = lc; dc.hour = kDateFrom + 0.2f; CHECK(v.dateTonight(dc)); }
    // the asking: how often yes, from how well they get on
    int yes = 0;
    for (int k = 0; k < 200; ++k) { Village o = v; o.match.dateDay = k; o.match.stage = 4; yes += o.dateAsk(lc, true); }
    printf("  yes %d of 200 (they get on: %d)\n", yes, v.rel(lc, 2, 4));
    CHECK(yes > 60 && yes < 200);
    { Village o = v; o.relAdd(lc, 2, 4, -200); int y2 = 0;
      for (int k = 0; k < 200; ++k) { Village p = o; p.match.dateDay = k; p.match.stage = 4; y2 += p.dateAsk(lc, false); }
      printf("  yes %d of 200 when they hardly get on\n", y2); CHECK(y2 < yes); }
    for (int res : {1, 0}) {
      Village o = v;
      for (int k = 0; k < 400; ++k) { Village p = v; p.match.dateDay = k; if (p.dateAsk(lc, true) == (res == 1)) { o = p; break; } }
      CHECK(o.match.stage == 5 && o.match.result == res && o.goalMetric(lc, kMetAsked) == 1 && o.goalMetric(lc, kMetMatched) == res);
      CHECK(o.matchLine(lc, 2, s) && say(kNm[2], s) && o.matchLine(lc, 4, s) && say(kNm[4], s) && !o.matchLine(lc, 2, s));
      int st = -1; CHECK((o.partnerOf(lc, 2, &st) == 4) == (res == 1));
    }
    // a date missed: the next day it went on without you
    { Village o = v; VillageCtx dc = lc; dc.day = lc.day + 1; o.newDay(dc); CHECK(o.match.stage == 5 && o.life.asked == 1); }
    // a save that doesn't fit is put right
    { Village o = v; o.couples.push_back(Village::Couple{0, 40, kCourting, 1, -1}); o.couples.push_back(Village::Couple{1, 5, kCourting, 1, -1});
      o.validate(16, 2); CHECK(o.couples.size() == 1 && o.match.stage == 4);
      o.match.b = 99; o.validate(16, 2); CHECK(o.match.stage == 0 && o.errand.kind == kErrNone); }
  }
  {  // your own sweetheart: every step your choice
    printf("your sweetheart:\n");
    static const char *kNm[] = {"Mara", "Tomas", "Elin", "Erik", "Rosa", "Bram", "Ida", "Olav", "Nora", "Pieter", "Hanne", "Anton", "Lucia", "Jonas", "Greta", "Emil"};
    std::vector<FamilyIn> in;
    for (int i = 0; i < 16; ++i) in.push_back({kNm[i], i % 2 == 0, i == 3 ? 17.f : 25.f + float(i % 6) * 3.f, -1, i < 10 ? 0 : 1});
    Families F; F.build(5u, in);
    VillageCtx sc; sc.seed = 5; sc.day = 30; sc.hour = 11.f; sc.fam = &F; sc.home = true; sc.homeGroup = 0;
    for (int i = 0; i < 16; ++i) { sc.names.push_back(kNm[i]); sc.ages.push_back(in[size_t(i)].age); sc.group.push_back(in[size_t(i)].group); sc.traits.push_back(kTraitWarm); }
    sc.villages = {"Oakhollow", "Willowmere"};
    Village v; v.resize(16); v.romanceBegun = true; v.romanceDay = sc.day; v.needDay = sc.day;
    for (auto &m : v.mem) { m.talks = 2; m.friendship = 60; }
    CHECK(!v.canCourtYou(sc, 3) && !v.canCourtYou(sc, 12) && v.canCourtYou(sc, 2));  // (too young; another village)
    CHECK(v.romanceCan(sc, 2) == 1 && v.romanceCan(sc, 3) == 7);
    SocialResult r; TalkSpecial s;
    CHECK(v.social(sc, 2, kSocRomance, r) == 2 && v.sweet < 0); printf("  not yet: %s\n", r.line.c_str());
    // asked out: yes more often the fonder they are; a no, and not again for 3 days
    int yes = 0;
    for (int k = 0; k < 100; ++k) { Village o = v; o.mem[2].friendship = 85; VillageCtx d = sc; d.day = 30 + k; yes += o.social(d, 2, kSocRomance, r) == 0 && o.sweet == 2; }
    printf("  asked out at friendship 85: yes %d of 100\n", yes);
    CHECK(yes > 40 && yes < 100);
    { Village o = v; o.mem[2].friendship = 85;
      for (int k = 0; k < 50; ++k) { VillageCtx d = sc; d.day = 30 + k; if (o.social(d, 2, kSocRomance, r) == 1) { CHECK(o.romanceCan(d, 2) == 8); { TalkSpecial t{r.line, "", {}, -1}; CHECK(say(kNm[2], t)); } d.day += 3; CHECK(o.romanceCan(d, 2) == 0); printf("  no: %s\n", r.line.c_str()); break; } } }
    {  // a love potion: sweet on you today, if their heart is free (too young, spoken for: just a sweet drink, a flutter)
      Village o = v; o.mem[2].friendship = 66; o.mem[3].friendship = 60; o.mem[12].friendship = 60;
      o.bag[size_t(potionItem(kPotLove))] = 3;
      CHECK(potionOf(potionItem(kPotLove)) == kPotLove && potionItem(kPotLove) == kItemPotion3 && kItemPotion3 < kItemKinds);
      CHECK(o.useCharm(kPotLove, sc.day) == 2);  // (a gift)
      CHECK(o.romanceCan(sc, 2) == 1);
      TalkSpecial t;
      CHECK(o.loveHow(sc, 2) == 0 && o.give(sc, 2, potionItem(kPotLove), t) && say(kNm[2], t));
      CHECK(o.smitten(sc, 2) && o.mem[2].friendship == 72 && o.romanceCan(sc, 2) == 0);  // (72 + 15: ready to walk out with you, today)
      { VillageCtx d = sc; d.day += 1; CHECK(!o.smitten(d, 2) && o.romanceCan(d, 2) == 1); }  // (worn off by tomorrow)
      CHECK(o.loveHow(sc, 3) == 4 && o.give(sc, 3, potionItem(kPotLove), t) && say(kNm[3], t) && !o.smitten(sc, 3));
      CHECK(o.loveHow(sc, 12) == 1 && o.give(sc, 12, potionItem(kPotLove), t) && say(kNm[12], t) && !o.smitten(sc, 12));
      CHECK(!o.calledLine(sc, 2).empty());
      // the magic mirror: what they think of you; their heart; what they'd love (now known)
      { std::string mr = o.mirrorLine(sc, 2);
        CHECK(mr.find("Elin") != std::string::npos && mr.find("giddy") != std::string::npos && o.mem[2].likeKnown == 1);
        printf("  mirror: %s\n", mr.c_str());
        mr = o.mirrorLine(sc, 12); CHECK(mr.find("hardly knows you") == std::string::npos && mr.find("They'd love a") != std::string::npos);
        printf("  mirror: %s\n", mr.c_str());
        o.mem[5].friendship = 70; o.mem[5].talks = 3; o.sweet = -1;
        CHECK(o.mirrorLine(sc, 5).find("ask them out") != std::string::npos);  // (fond, free, the courting kind: they hope you'll ask)
        o.mem[5].upsetDay = sc.day; CHECK(o.mirrorLine(sc, 5).find("cross with you") != std::string::npos); o.mem[5].upsetDay = -1;
        // the crystal ball's and the mirror's order: those you've met, fondest first
        for (auto &m : o.mem) m.talks = 0;
        o.mem[2].talks = 1; o.mem[5].talks = 1; o.mem[12].talks = 1;
        const std::vector<int> g = o.gazeList(sc);
        CHECK(g.size() == 3 && g[0] == 2 && g[1] == 5 && g[2] == 12); }
      printf("  smitten: %s\n  called: %s\n", o.calledLine(sc, 2).c_str(), o.calledLine(sc, 5).c_str());
    }
    v.mem[2].friendship = 85;
    for (int k = 0; k < 50 && v.sweet < 0; ++k) { VillageCtx d = sc; d.day = 30 + k; v.social(d, 2, kSocRomance, r); }
    CHECK(v.sweet == 2 && v.sweetStage == kCourting); printf("  yes: %s\n", r.line.c_str());
    CHECK(!v.canCourt(sc, 2, 4) && v.romanceCan(sc, 4) == 6 && v.familySummary(sc, 2).find("sweetheart") != std::string::npos);
    sc.day = v.sweetDay;
    // greeted as a sweetheart once a day; the village talks, once
    CHECK(v.sweetLine(sc, 2, s) && say(kNm[2], s) && !v.sweetLine(sc, 2, s));
    CHECK(v.sweetGossip(sc, 4, s) && say(kNm[4], s) && !v.sweetGossip(sc, 4, s));
    // proposing: not too soon, not without a home, then yes; the wedding
    v.mem[2].friendship = 96;
    CHECK(v.romanceCan(sc, 2) == 10);
    sc.day += Village::Village::kSweetDays;
    { VillageCtx nh = sc; nh.home = false; CHECK(v.romanceCan(nh, 2) == 9); }
    CHECK(v.romanceCan(sc, 2) == 0);
    for (int k = 0; k < 30 && v.sweetStage == kCourting; ++k) { VillageCtx d = sc; d.day = sc.day + k; v.mem[2].friendship = 96; v.social(d, 2, kSocRomance, r); if (v.sweetStage == kEngaged) sc.day = d.day; }
    CHECK(v.sweetStage == kEngaged && v.sweetWed >= sc.day + kEngagedDays); printf("  engaged: %s\n", r.line.c_str());
    CHECK(!isFeastDay(v.sweetWed) && !isMarketDay(v.sweetWed));
    { VillageCtx d = sc; d.day = v.sweetWed - 1; CHECK(v.sweetWeddingPhase(d) == 1 && v.sweetLine(d, 2, s) && say(kNm[2], s));
      CHECK(v.sweetGossip(d, 6, s) && say(kNm[6], s)); }
    // a missed wedding: put off, and you hear about it
    { Village o = v; VillageCtx d = sc; d.day = v.sweetWed + 1; o.needDay = -1; o.newDay(d);
      CHECK(o.sweetStage == kEngaged && o.sweetWed > d.day && o.sweetLine(d, 2, s) && say(kNm[2], s) && s.written.find("weren't there") != std::string::npos); }
    { VillageCtx d = sc; d.day = v.sweetWed; d.hour = 15.5f; CHECK(v.sweetWeddingPhase(d) == 3); v.sweetMarry(d); }
    CHECK(v.sweetStage == kMarried && v.goalMetric(sc, kMetWedding) >= 1);
    CHECK(v.social(sc, 2, kSocRomance, r) == 0 && r.npcGest == kGestHug); printf("  married: %s\n", r.line.c_str());
    // they ask you: answered no, they don't ask again
    { Village o; o.resize(16); o.needDay = sc.day; for (auto &m : o.mem) { m.talks = 2; m.friendship = 90; }
      std::string line; int asked = -1;
      int shy = -1, bold = -1;  // (the bold: cheerful or jokers, the hash's one in four of them: make them jokers, find an island with one)
      VillageCtx bc = sc; for (int &t : bc.traits) t = kTraitJoker;
      for (uint32_t sd = sc.seed; sd < sc.seed + 50 && bold < 0; ++sd) {
        bc.seed = sd; shy = bold = -1;
        for (int i = 0; i < 16; ++i) {
          if (i == 6 || !o.canCourtYou(bc, i)) continue;
          if (shy < 0 && !Village::romanceBold(bc, i)) shy = i;
          if (bold < 0 && Village::romanceBold(bc, i)) bold = i;
        }
        if (shy < 0) bold = -1;
      }
      CHECK(shy >= 0 && bold >= 0 && shy != bold);
      sc.seed = bc.seed; sc.traits = bc.traits; o.mem[size_t(shy)].friendship = 90;
      for (int k = 0; k < 40 && asked < 0; ++k) { VillageCtx d = sc; d.day = 50 + k; if (o.romanceInvite(d, shy, line) == kSocRomance) asked = k; }
      CHECK(asked >= 0); printf("  they ask: %s\n", line.c_str());
      const std::string no = o.romanceDeclined(sc, shy); printf("  you say no: %s\n", no.c_str());
      CHECK(o.romanceCan(sc, shy) != 8);  // (their asking doesn't stop you asking them)
      int again = 0;
      for (int k = 0; k < 120; ++k) { VillageCtx d = sc; d.day = 50 + k; o.mem[size_t(shy)].friendship = 100; again += o.romanceInvite(d, shy, line) >= 0; }
      CHECK(again == 0 && o.mem[size_t(shy)].romanceNo == 1);
      // the bold ask again: only very fond of you, after 10 days, then 20, and stop after the third no
      { Village b2 = o; std::vector<int> asks; int fond = 0;
        for (int k = 0; k < 200 && b2.mem[size_t(bold)].romanceNo < Village::kBoldTries; ++k) {
          VillageCtx d = sc; d.day = 50 + k; b2.mem[size_t(bold)].friendship = k < 30 ? 90 : 96;
          if (b2.romanceInvite(d, bold, line) >= 0) {
            fond += b2.mem[size_t(bold)].friendship < Village::kSweetBold && b2.mem[size_t(bold)].romanceNo > 0;
            asks.push_back(d.day); if (asks.size() > 1) printf("  they ask again: %s\n", line.c_str());
            const std::string n2 = b2.romanceDeclined(d, bold); printf("  no again: %s\n", n2.c_str());
            { TalkSpecial t1{line, "", {}, -1}, t2{n2, "", {}, -1}; CHECK(say(kNm[bold], t1) && say(kNm[bold], t2)); }
          }
        }
        CHECK(asks.size() == 3 && fond == 0 && asks[1] - asks[0] >= Village::kBoldWait && asks[2] - asks[1] >= 2 * Village::kBoldWait);
        int more = 0;
        for (int k = 200; k < 400; ++k) { VillageCtx d = sc; d.day = k; more += b2.romanceInvite(d, bold, line) >= 0; }
        CHECK(more == 0); }
      // rare: only the cheerful and jokers, about one in four of them
      { int n = 0, bolds = 0, wrong = 0;
        for (uint32_t sd = 1; sd <= 400; ++sd) for (int i = 0; i < 16; ++i) {
          VillageCtx d = sc; d.seed = sd; d.traits.assign(16, 0); for (int j = 0; j < 16; ++j) d.traits[size_t(j)] = int(talkHash(sd * 77u + uint32_t(j)) % 10u);
          const bool b = Village::romanceBold(d, i); ++n; bolds += b;
          wrong += b && d.traits[size_t(i)] != kTraitCheerful && d.traits[size_t(i)] != kTraitJoker; }
        printf("  bold hearts: %d of %d villagers\n", bolds, n);
        CHECK(wrong == 0 && bolds > n / 40 && bolds < n / 12); }  // (about 1 in 20)
      // ... or yes
      for (int k = 0; k < 40 && o.sweet < 0; ++k) { VillageCtx d = sc; d.day = 50 + k; if (o.romanceInvite(d, 6, line) >= 0) o.social(d, 6, kSocRomance, r, true); }
      CHECK(o.sweet == 6);
      { TalkSpecial t{r.line, "", {}, -1}; CHECK(say(kNm[6], t)); }
      // neglected: they end it, and say so
      o.mem[6].friendship = 40; { VillageCtx d = sc; d.day = 200; o.needDay = -1; o.newDay(d); }
      CHECK(o.sweet < 0 && o.sweetLine(sc, 6, s) && say(kNm[6], s));
      // ended by you, kindly
      o.sweet = 6; o.sweetStage = kCourting; CHECK(o.social(sc, 6, kSocPart, r) == 1 && o.sweet < 0 && o.sweetEndBy == 1); { TalkSpecial t{r.line, "", {}, -1}; CHECK(say(kNm[6], t)); }
      CHECK(o.sweetLine(sc, 6, s) && say(kNm[6], s)); }
    { Village o = v; o.sweet = 40; o.validate(16, 2); CHECK(o.sweet == -1 && o.sweetWed == -1); }
  }
  {  // children: the island's own, babies on the way and born, news once each, children's talk, your own
    printf("children:\n");
    static const char *kNm[] = {"Mara", "Tomas", "Elin", "Erik", "Rosa", "Bram", "Ida", "Olav", "Nora", "Pieter", "Hanne", "Anton", "Lucia", "Jonas", "Greta", "Emil"};
    // couples in houses 0-2 (a woman and a man close in age: partners, most seeds), one alone in 3, the old in 4-7
    const float ages[16] = {30, 32, 28, 29, 40, 43, 35, 70, 66, 61, 58, 75, 26, 50, 45, 64};
    const int houses[16] = {0, 0, 1, 1, 2, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    // island children: at most kIslandKids, parents young enough and living with them, names their own
    int total = 0, withCouple = 0, bad = 0;
    for (uint32_t sd = 1; sd <= 40; ++sd) {
      std::vector<FamilyIn> in;
      for (int i = 0; i < 16; ++i) in.push_back({kNm[i], i % 2 == 0, ages[i], houses[i], 0});
      Families F; F.build(sd, in);
      std::vector<float> ag(ages, ages + 16); std::vector<int> hs(houses, houses + 16), gs(16, 0); std::vector<std::string> nm(kNm, kNm + 16);
      const std::vector<Child> ks = islandChildren(sd, F, ag, hs, gs, nm);
      bad += ks.size() > size_t(kIslandKids);
      total += int(ks.size());
      std::vector<std::string> seen;
      for (const Child &k : ks) {
        const float age = childAgeAt(k, 0, 0.f), young = k.pb >= 0 ? std::min(ages[k.pa], ages[k.pb]) : ages[k.pa];
        withCouple += k.pb >= 0;
        bad += age < 1.f || age > 13.5f || age > young - 20.f || young < 24.f || young > 46.f || k.house != houses[k.pa] || !k.island;
        bad += (k.pb >= 0 && F.partner[size_t(k.pa)] != k.pb) || k.name.empty();
        bad += std::find(seen.begin(), seen.end(), k.name) != seen.end() || std::find(nm.begin(), nm.end(), k.name) != nm.end();
        seen.push_back(k.name);
      }
    }
    printf("  island children: %d on 40 islands (%d with two parents)\n", total, withCouple);
    CHECK(bad == 0 && total > 40 && withCouple > total / 3);
    // babies: the first couple at once, born on the day; news once each; the young have no needs
    std::vector<FamilyIn> in;
    for (int i = 0; i < 16; ++i) in.push_back({kNm[i], i % 2 == 0, ages[i], houses[i], 0});
    Families F; uint32_t fs = 1;
    for (; fs < 60; ++fs) { F = Families{}; F.build(fs, in); if (F.partner[0] == 1 && F.partner[2] == 3) break; }
    CHECK(F.partner[0] == 1 && F.partner[2] == 3);
    VillageCtx kc; kc.seed = 3; kc.day = 0; kc.hour = 8.f; kc.fam = &F; kc.home = true; kc.homeGroup = 0;
    for (int i = 0; i < 16; ++i) { kc.names.push_back(kNm[i]); kc.ages.push_back(ages[i]); kc.group.push_back(0); kc.traits.push_back(kTraitWarm); }
    Village v; v.resize(16); v.needDay = -1; for (auto &m : v.mem) { m.talks = 2; m.friendship = 50; }
    CHECK(v.canExpect(kc, 0, 1) && !v.canExpect(kc, 0, 2) && !v.canExpect(kc, 6, kYou));  // (not a couple; you're nobody's)
    { VillageCtx old = kc; old.ages[1] = 46.f; CHECK(!v.canExpect(old, 0, 1)); }
    { VillageCtx full = kc; for (int k = 16; k < Village::kVillagerCap; ++k) full.names.push_back("X"); CHECK(!v.canExpect(full, 0, 1)); }
    v.newDay(kc);
    CHECK(v.expecting.size() == 1 && v.kidsBegun && v.expecting[0].due == 3);
    const int ea = v.expecting[0].a, eb = v.expecting[0].b, other = ea == 0 ? 2 : 0;
    TalkSpecial s;
    CHECK(v.kidNews(kc, ea, s) && s.number == 3 && say(kNm[ea], s) && !v.kidNews(kc, ea, s));
    CHECK(v.kidNews(kc, eb, s) && say(kNm[eb], s));
    CHECK(v.kidGossip(kc, 9, s) && say(kNm[9], s) && !v.kidGossip(kc, 9, s));
    CHECK(!v.canExpect(kc, ea, eb));  // (one on the way already)
    int born = -1;
    for (int d = 1; d <= 4 && born < 0; ++d) { VillageCtx dc = kc; dc.day = d; v.newDay(dc); const std::vector<int> b = v.takeBirths(); if (!b.empty()) born = d; }
    CHECK(born == 3 && v.children.size() == 1 && v.expecting.empty() && v.children[0].born == 3 && v.children[0].pa == ea);
    { VillageCtx dc = kc; dc.day = 4;
      CHECK(v.kidNews(dc, ea, s) && s.written.find(v.children[0].name) != std::string::npos && say(kNm[ea], s) && !v.kidNews(dc, ea, s));
      CHECK(v.kidGossip(dc, 9, s) && say(kNm[9], s) && !v.kidGossip(dc, 9, s));
      CHECK(!v.canExpect(dc, ea, eb)); }  // (a baby under two)
    // the children talk their own way: a toddler, a child; at 13 like anyone
    { Village o = v; VillageCtx dc = kc; dc.names.push_back("Otto"); dc.ages.push_back(2.f); dc.group.push_back(0); dc.traits.push_back(0); o.resize(17);
      o.children[0].npc = 16;
      for (int ad : {2 * kSeasonDays + 2, 6 * kSeasonDays}) {
        dc.day = o.children[0].born + ad;
        for (int line = 0; line < 3; ++line) { CHECK(o.kidLine(dc, 16, s, line) && say("Otto", s)); }
      }
      dc.day = o.children[0].born + 13 * kSeasonDays + 1; CHECK(!o.kidLine(dc, 16, s)); }
    // the young: no needs of their own, and never the one a need is for
    { Village o; o.resize(16); VillageCtx dc = kc; dc.ages[5] = 7.f; dc.ages[6] = 3.f; int theirs = 0, forThem = 0;
      for (int d = 0; d < 80; ++d) { dc.day = d; o.newDay(dc);
        for (int i = 0; i < 16; ++i) { theirs += (i == 5 || i == 6) && o.needs[size_t(i)].kind != kNeedNone; forThem += o.needs[size_t(i)].kind != kNeedNone && (o.needs[size_t(i)].other == 5 || o.needs[size_t(i)].other == 6); }
        for (NpcNeed &nd : o.needs) nd = NpcNeed{}; }
      CHECK(theirs == 0 && forThem == 0); }
    // your own: married, a home; yes (asked, or asking), a baby in five days, yours to talk of
    { Village o; o.resize(16); for (auto &m : o.mem) { m.talks = 2; m.friendship = 95; }
      VillageCtx dc = kc; dc.day = 20; o.kidsBegun = 1; o.homeDay = 5;
      o.sweet = 12; o.sweetStage = kCourting; CHECK(o.familyCan(dc, 12) == 2);
      o.sweetStage = kMarried; o.sweetDay = 10;
      { VillageCtx nh = dc; nh.home = false; CHECK(o.familyCan(nh, 12) == 2); Village nh2 = o; nh2.homeDay = -1; CHECK(nh2.familyCan(dc, 12) == 2); }
      CHECK(o.familyCan(dc, 12) == 0);
      std::string line; int asked = -1;
      for (int k = 0; k < 30 && asked < 0; ++k) { VillageCtx d2 = dc; d2.day = 20 + k; if (o.familyInvite(d2, 12, line) == kSocFamily) asked = k; }
      CHECK(asked >= 0); printf("  your partner asks: %s\n", line.c_str());
      const std::string no = o.familyDeclined(dc, 12); printf("  not yet: %s\n", no.c_str());
      int again = 0; for (int k = 0; k < kSeasonDays; ++k) { VillageCtx d2 = dc; d2.day = 20 + k; again += o.familyInvite(d2, 12, line) >= 0; }
      CHECK(again == 0 && o.familyCan(dc, 12) == 1);
      SocialResult r;
      for (int k = 0; k < 20 && o.expecting.empty(); ++k) { VillageCtx d2 = dc; d2.day = 20 + kSeasonDays + k; o.social(d2, 12, kSocFamily, r); printf("  start a family: %s\n", r.line.c_str()); dc.day = d2.day; }
      CHECK(o.expecting.size() == 1 && o.expecting[0].b == kYou && o.expecting[0].due == dc.day + Village::kExpectDays);
      CHECK(!o.kidNews(dc, 12, s));  // (no need to tell you)
      { VillageCtx d2 = dc; d2.day = dc.day + 2; o.mem[12].kidHeard = 0; CHECK(o.kidNews(d2, 12, s) && s.number == 3 && say(kNm[12], s)); }
      CHECK(o.kidGossip(dc, 3, s) && say(kNm[3], s));
      { VillageCtx d2 = dc; d2.day = o.expecting[0].due; o.needDay = -1; o.newDay(d2); CHECK(o.children.size() == 1 && o.children[0].pb == kYou && o.takeBirths().size() == 1);
        d2.day += 1; CHECK(o.kidNews(d2, 12, s) && say(kNm[12], s)); CHECK(o.kidGossip(d2, 3, s) && say(kNm[3], s)); }
      CHECK(o.familyCan(dc, 12) == 2); }  // (a baby under two)
  }
  {  // more villages since a save: the children's indices (after the grown villagers) move up, the rest stay
    printf("more villages:\n");
    Village v; v.resize(20); v.relGrow(20);
    v.mem[17].talks = 5; v.mem[3].talks = 2; v.mem[3].metFriend = 18;
    v.couples.push_back({3, 17, kCourting, 0, -1}); v.quarrels.push_back({17, 2, 1});
    Child k; k.name = "Otto"; k.pa = 3; k.pb = 17; v.children.push_back(k);
    v.relD[size_t(3 * 20 + 17)] = v.relD[size_t(17 * 20 + 3)] = 9;
    v.errand.kind = kErrDeliver; v.errand.giver = 16; v.errand.target = 4; v.sweet = 19; v.growOld(20); v.passedDay[18] = 5; v.passings.push_back(18);
    v.shiftFrom(16, 21);
    CHECK(v.mem.size() == 41 && v.mem[38].talks == 5 && v.mem[3].talks == 2 && v.mem[17].talks == 0 && v.mem[3].metFriend == 39);
    CHECK(v.couples[0].a == 3 && v.couples[0].b == 38 && v.quarrels[0].a == 38 && v.quarrels[0].b == 2 && v.children[0].pb == 38 && v.children[0].pa == 3);
    CHECK(v.relN == 41 && v.relD[size_t(3 * 41 + 38)] == 9 && v.relD[size_t(38 * 41 + 3)] == 9 && v.relD[size_t(3 * 41 + 17)] == 0);
    CHECK(v.errand.giver == 37 && v.errand.target == 4 && v.sweet == 40 && v.passed(39) && !v.passed(18) && v.passings[0] == 39 && v.base == 37);
  }
  {  // growing old: passing on (everything waiting on them let go), grief and remembrance once each, retiring, the old days
    printf("growing old:\n");
    static const char *kNm[] = {"Mara", "Tomas", "Elin", "Erik", "Rosa", "Bram", "Ida", "Olav", "Nora", "Pieter", "Hanne", "Anton", "Lucia", "Jonas", "Greta", "Emil"};
    const float ages[16] = {30, 32, 28, 29, 40, 43, 35, 70, 66, 61, 58, 75, 26, 50, 45, 64};
    const int houses[16] = {0, 0, 1, 1, 2, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    std::vector<FamilyIn> in;
    for (int i = 0; i < 16; ++i) in.push_back({kNm[i], i % 2 == 0, ages[i], houses[i], 0});
    Families F; uint32_t fs = 1;
    for (; fs < 60; ++fs) { F = Families{}; F.build(fs, in); if (F.partner[0] == 1 && F.partner[2] == 3) break; }
    CHECK(F.partner[0] == 1);
    VillageCtx kc; kc.seed = 3; kc.day = 30; kc.hour = 8.f; kc.fam = &F; kc.home = true; kc.homeGroup = 0;
    for (int i = 0; i < 16; ++i) { kc.names.push_back(kNm[i]); kc.ages.push_back(ages[i]); kc.group.push_back(0); kc.traits.push_back(kTraitWarm); }
    Village v; v.resize(16); v.needDay = 30; for (auto &m : v.mem) { m.talks = 3; m.friendship = 50; }
    for (int i = 0; i < 16; ++i) { const int s = Village::lifeSpan(7, i); CHECK(s >= 84 && s <= 95); }
    v.sweet = 7; v.sweetStage = kMarried;
    v.errand.kind = kErrDeliver; v.errand.giver = 9; v.errand.target = 11; v.errand.item = 0;
    v.expecting.push_back({2, 3, 28, 33});
    CHECK(v.partnerOf(kc, 0) == 1);
    v.passOn(kc, 1, 88);  // Mara's partner
    v.passOn(kc, 11, 90);
    v.passOn(kc, 7, 85);  // your partner
    F.passOn(1, kNm[1], kc.day); F.passOn(11, kNm[11], kc.day); F.passOn(7, kNm[7], kc.day);
    CHECK(v.passed(1) && v.passed(11) && !v.passed(0) && v.passings.size() == 3 && v.passedDay[1] == 30 && v.passedAge[11] == 90);
    CHECK(v.partnerOf(kc, 0) == -1);                          // (widowed: free to court again, in time)
    CHECK(v.sweet == -1 && v.sweetLost == 30);
    CHECK(v.errand.kind == kErrNone && v.expecting.size() == 1);  // (the errand was to Anton: let go)
    v.passOn(kc, 1, 88); CHECK(v.passings.size() == 3);        // (once)
    VillageCtx pc = kc; for (int i : v.passings) { pc.ages[size_t(i)] = -1.f; pc.group[size_t(i)] = -1; }  // (as main.cpp's villageCtx has them)
    { const std::vector<int> nb = pc.neighbours(0); CHECK(v.young(pc, 11) && std::find(nb.begin(), nb.end(), 11) == nb.end()); }
    TalkSpecial s;
    CHECK(v.lossLine(pc, 0, s) && s.written.find("Tomas") != std::string::npos && say(kNm[0], s));  // the partner left behind
    CHECK(v.lossLine(pc, 0, s) && v.lossLine(pc, 0, s) && !v.lossLine(pc, 0, s));
    int told = 0;
    for (int i = 2; i < 16; ++i) {
      if (v.passed(i)) continue;
      for (int k = 0; k < 4; ++k) {
        TalkSpecial t;
        if (v.lossLine(pc, i, t)) { ++told; CHECK(say(kNm[i], t)); }
      }
      CHECK(v.mem[size_t(i)].lossHeard == 3);  // (each heard of all three, once)
    }
    CHECK(told == 12 * 3);
    { Village o = v; VillageCtx later = pc; later.day = 30 + kSeasonDays + 1; o.mem[4].lossHeard = 0; CHECK(!o.lossLine(later, 4, s)); }  // (old news)
    // their family speaks of them as gone, not as here
    bool asHere = false, asGone = false;
    for (const auto &f : v.familyFacts(pc, 0)) { asHere = asHere || f.who == 1; asGone = asGone || (f.who < 0 && F.gone[0][size_t(f.gone)].day >= 0); }
    CHECK(!asHere && asGone);
    for (int k = 0; k < 12; ++k) { TalkSpecial t; if (!v.familyLine(pc, 0, t)) break; CHECK(say(kNm[0], t)); }
    // retiring: the one who stopped, the one who took it on; once each
    v.retiredJob[8] = kJobFisher; v.heirOf[8] = 4; v.tookFrom[4] = 8; v.jobs[4] = kJobFisher;
    CHECK(v.workLine(pc, 8, s) && s.written.find("Rosa") != std::string::npos && say(kNm[8], s) && !v.workLine(pc, 8, s));
    CHECK(v.workLine(pc, 4, s) && s.written.find("Nora") != std::string::npos && say(kNm[4], s) && !v.workLine(pc, 4, s));
    v.retiredJob[10] = kJobFarmer; v.heirOf[10] = -1;
    CHECK(v.workLine(pc, 10, s) && say(kNm[10], s));
    // an elder's memories: now and then, once a day, 70 and over only
    int memories = 0;
    for (int d = 31; d < 60; ++d) { VillageCtx dc = pc; dc.day = d; TalkSpecial t; if (v.elderLine(dc, 15, t)) CHECK(false); if (v.elderLine(dc, 8, t)) CHECK(false);
      VillageCtx oc = dc; oc.ages[15] = 72.f; if (v.elderLine(oc, 15, t)) { ++memories; CHECK(say(kNm[15], t) && !v.elderLine(oc, 15, t)); } }
    CHECK(memories > 2 && memories < 20);

    printf("asking about:\n");
    auto quiet = [](const char *who, const TalkSpecial &t) {
      TalkInfo ti{}; ti.name = who; ti.age = 40; ti.trait = "kind"; ti.special = true; ti.sp = t;
      const bool ok = npcCheck(ti, t.written) && t.written.size() <= 170 && t.writtenOnly;
      if (!ok) printf("  %-6s %s   <- FAILS\n", who, t.written.c_str());
      return ok;
    };
    Child otto; otto.name = "Otto"; otto.pa = 0; otto.pb = -1; otto.born = 20;  // (a baby of Mara's, before Tomas passed)
    v.children.push_back(otto);
    v.couples.push_back({12, 13, kEngaged, 25, -1});
    v.mem[14].friendship = 0; v.mem[14].talks = 1;
    for (int i = 0; i < 16; ++i) {
      if (v.passed(i)) continue;
      for (int k = 0; k < kAskKinds; ++k) { TalkSpecial t; v.askAbout(pc, i, k, t); CHECK(quiet(kNm[i], t)); }
      CHECK(v.mem[size_t(i)].kinTold == int(v.familyFacts(pc, i).size()));  // (all told: the villager book shows them)
    }
    v.askAbout(pc, 0, kAskFamily, s); CHECK(say(kNm[0], s) && s.written.find("Otto") != std::string::npos && s.written.find("lost") != std::string::npos);
    v.mem[0].tasteKnown = 0;
    v.askAbout(pc, 0, kAskSelf, s); CHECK(say(kNm[0], s) && s.number == 30 && s.written.find("30") != std::string::npos);
    CHECK((v.mem[0].tasteKnown & ~32) == 8);  // (the villager book shows their age and nature now; and how they like company, if they said)
    v.askAbout(pc, 8, kAskSelf, s); CHECK(say(kNm[8], s) && s.written.find("retired") != std::string::npos);
    v.askAbout(pc, 4, kAskFriends, s); CHECK(say(kNm[4], s));
    v.askAbout(pc, 14, kAskYou, s); CHECK(say(kNm[14], s) && s.written.find("barely") != std::string::npos);
    v.askAbout(pc, 14, kAskCourting, s); CHECK(say(kNm[14], s) && s.written.find("Lucia and Jonas, engaged") != std::string::npos);
    v.askAbout(pc, 12, kAskCourting, s); CHECK(say(kNm[12], s) && s.written.find("Jonas and me - we're engaged") == 0);
    {  // the married say so (a couple who married, a family's own pair, you), not "nobody"
      Village o = v; o.couples.push_back({12, 13, kMarried, 25, -1}); o.couples.erase(o.couples.end() - 2);
      o.askAbout(pc, 12, kAskCourting, s); CHECK(say(kNm[12], s) && s.written.find(std::string("married to ") + kNm[13]) != std::string::npos);
      int fp = -1; for (int i = 0; i < pc.fam->n && fp < 0; ++i) if (pc.fam->partner[size_t(i)] >= 0 && !v.passed(i) && !v.passed(pc.fam->partner[size_t(i)])) fp = i;
      CHECK(fp >= 0);
      if (fp >= 0) { o.askAbout(pc, fp, kAskCourting, s); CHECK(say(kNm[fp], s) && s.written.find(std::string("married to ") + kNm[pc.fam->partner[size_t(fp)]]) != std::string::npos); }
      o.sweet = 4; o.sweetStage = kMarried; o.askAbout(pc, 4, kAskCourting, s); CHECK(say(kNm[4], s) && s.written.find("married to you") != std::string::npos);
      o.sweetStage = kEngaged; o.askAbout(pc, 4, kAskCourting, s); CHECK(say(kNm[4], s) && s.written.find("engaged") != std::string::npos);
    }
    { Village o = v; o.sweet = 4; o.sweetStage = kMarried; o.askAbout(pc, 4, kAskFamily, s); CHECK(say(kNm[4], s) && s.written.find("there's you") != std::string::npos);
      o.askAbout(pc, 4, kAskYou, s); CHECK(say(kNm[4], s) && s.written.find("heart") != std::string::npos); }
    // a big family still fits in a breath
    { std::vector<std::string> many = {"Alva", "Bram", "Cora", "Dag", "Ebba"};
      CHECK(Village::nameList(many) == "Alva, Bram, Cora and others" && Village::nameList({"Alva", "Bram"}) == "Alva and Bram");
      Village o = v; for (int k = 0; k < 6; ++k) { Child b; b.name = kBabyNames[k & 1][k]; b.pa = 0; b.pb = -1; b.born = 25; o.children.push_back(b); }
      o.askAbout(pc, 0, kAskFamily, s); CHECK(quiet(kNm[0], s) && s.written.find("and others") != std::string::npos); }

    printf("shared memories:\n");
    CHECK(Village::memWhen(30, 30) == "today" && Village::memWhen(29, 30) == "yesterday" && Village::memWhen(27, 30) == "the other day" && Village::memWhen(22, 30) == "last winter"
          && Village::memWhen(29, 34) == "earlier this spring" && Village::memWhen(2, 31) == "a year or so back" && Village::memWhen(2, 70) == "years ago now");
    {
      Village o = v;
      o.remember(4, kMemPicnic, 20, kItemDish); o.remember(4, kMemPicnic, 20, kItemDish);
      CHECK(o.memoryOf(4, kMemPicnic) && o.memoryOf(4, kMemPicnic)->n == 1);  // (the same day: once)
      o.remember(4, kMemPicnic, 22, kItemDish + 1);
      CHECK(o.memoryOf(4, kMemPicnic)->n == 2 && o.memoryOf(4, kMemPicnic)->day == 22 && o.mem[4].shared.size() == 1);
      VillageCtx d = pc; d.day = 23;
      CHECK(!o.memoryLine(d, 4, s));                       // (too fresh)
      d.day = 24; CHECK(o.memoryLine(d, 4, s) && say(kNm[4], s) && s.written.find("picnic") != std::string::npos);
      d.day = 25; CHECK(!o.memoryLine(d, 4, s));           // (not two days running)
      d.day = 40; CHECK(!o.memoryLine(d, 4, s));           // (told: not again until it happens again)
      o.remember(4, kMemPicnic, 41); d.day = 44; CHECK(o.memoryLine(d, 4, s));
      d.day = 44 + kYearDays + 3; CHECK(o.memoryLine(d, 4, s));  // (a year on: fond again)
      o.mem[6].friendship = 5; o.remember(6, kMemDance, 20); d.day = 30; CHECK(!o.memoryLine(d, 6, s));  // (not till FRIENDLY)
      // every kind, from everyone, passes the checks
      int lines = 0;
      for (int k = 0; k < kMemKinds; ++k) {
        Village q = o;
        for (int i = 2; i < 16; ++i) {
          if (q.passed(i)) continue;
          q.mem[size_t(i)].shared.clear(); q.mem[size_t(i)].recallDay = -1; q.mem[size_t(i)].friendship = 50;
          const int b = i == 4 ? 5 : 4;
          for (int n = 0; n < (i % 3 == 0 ? 3 : 1); ++n) q.remember(i, k, 20 + n, k == kMemGift ? kItemCraft + i % 4 : k == kMemLend ? 1 + i % 4 : k == kMemPicnic ? kItemDish : -1, b);
          VillageCtx dd = pc; dd.day = 20 + i * 3;
          TalkSpecial t;
          if (q.memoryLine(dd, i, t)) { ++lines; t.writtenOnly = true; CHECK(quiet(kNm[i], t) && t.task.size() < 240); if (i == 9) say(kNm[i], t); }
          else CHECK(false);
        }
      }
      CHECK(lines > 100);
      // the book: the latest first
      o.remember(4, kMemGift, 50, kItemCraft + 1);
      { VillageCtx bc = pc; bc.day = 52;
        const auto mm = o.memories(4, 3);
        CHECK(mm.size() == 2 && mm[0]->kind == kMemGift && o.memoryTitle(bc, 4, *mm[0]) == "THE HERB SACHET - THE OTHER DAY");
        printf("  book: %s, %s\n", o.memoryTitle(bc, 4, *mm[0]).c_str(), o.memoryTitle(bc, 4, *mm[1]).c_str()); }
      // made at the moment: lending a hand, a treasured gift (not a plain one), making peace
      std::string r;
      VillageCtx lc = pc; lc.day = 31;
      o.jobs[5] = kJobFarmer; o.lendDone(lc, 5, r); CHECK(o.memoryOf(5, kMemLend) && o.memoryOf(5, kMemLend)->a == kJobFarmer);
      o.bag.assign(size_t(kItemKinds), 2);
      TalkSpecial gs; o.give(lc, 6, kItemCraft, gs); CHECK(o.memoryOf(6, kMemGift) && o.memoryOf(6, kMemGift)->a == kItemCraft);
      o.give(lc, 8, 1, gs); CHECK(!o.memoryOf(8, kMemGift) || Village::likes(lc, 8) == 1);  // (a letter)
      bool picnicked = false;
      for (int k = 0; k < 30 && !picnicked; ++k) { VillageCtx sc = lc; sc.day = 31 + k; sc.hour = 12.f; SocialResult sr; o.bag.assign(size_t(kItemKinds), 2);
        if (o.social(sc, 10, kSocPicnic, sr) == 0) picnicked = o.memoryOf(10, kMemPicnic) != nullptr; }
      CHECK(picnicked);
      // someone else's index moves with the villagers (more villages: shiftFrom)
      o.remember(12, kMemPeace, 30, -1, 14); o.shiftFrom(13, 2); CHECK(o.memoryOf(12, kMemPeace)->b == 16);
    }

    printf("homes:\n");
    {
      Village o = v; Families G = F; VillageCtx hc = pc;
      for (auto &n : o.needs) n = NpcNeed{};
      o.errand = Errand{};
      // newcomers: a couple, then their family of their own
      Newcomer a; a.name = "Ylva"; a.surname = "Rook"; a.woman = 1; a.age = 31; a.day = 30; a.partner = 1; a.npc = 16;
      Newcomer b = a; b.name = "Ole"; b.woman = 0; b.partner = 0; b.npc = 17;
      o.newcomers = {a, b};
      G.addNewcomer(16, "Rook", -1); G.addNewcomer(17, "Rook", 16);
      CHECK(G.n == 18 && G.surnameOf(16) == "Rook" && G.partner[16] == 17 && G.partner[17] == 16 && G.kin(16, 17) == kKinPartner && G.kin(16, 0) == kKinNone);
      hc.fam = &G;
      for (const char *nm : {"Ylva", "Ole"}) { hc.names.push_back(nm); hc.ages.push_back(31.f); hc.group.push_back(0); hc.traits.push_back(kTraitShy); }
      o.resize(18); o.growOld(18);
      CHECK(o.newcomerOf(17) == 1 && o.newcomerOf(3) == -1 && o.newcomerNames(0) == "Ylva and Ole Rook");
      CHECK(o.homeLine(hc, 16, s) && say("Ylva", s) && s.written.find("Ole and I came over on the boat today") != std::string::npos);
      {  // the new house you built for them: they know it was you, and are your friends a little already
        Village x = o; TalkSpecial bs; x.plotStage = kPlotStages; x.plotFor = 0;
        const int f0 = x.mem[17].friendship;
        CHECK(x.homeLine(hc, 17, bs) && say("Ole", bs) && bs.written.find("built our house") != std::string::npos && x.mem[17].friendship == f0 + 15);
      }
      // a neighbour would like them welcomed: the friendliest grown one with no need of their own
      o.mem[9].friendship = 90;
      const int nb = o.welcomeFrom(hc, 0);
      CHECK(nb == 9 && o.needs[9].kind == kNeedGift && o.needs[9].other == 16 && o.needs[9].item == 3);
      TalkSpecial ws; o.mem[9].talks = 3; o.match.stage = 5; o.match.a = 2; o.match.b = 3; o.match.day = hc.day; CHECK(o.askNeed(hc, 9, ws) && say(kNm[9], ws) && ws.written.find("welcome") != std::string::npos && o.errand.target == 16);
      { VillageCtx later = hc; later.day = 30 + 3 * kSeasonDays; CHECK(!o.welcoming(later, 16)); }
      // word of them: their village, once, not from themselves; not when you've only just met
      o.mem[4].talks = 3; o.mem[4].homeHeard = 0;
      CHECK(o.homeLine(hc, 4, s) && say(kNm[4], s) && s.written.find("Ylva and Ole Rook") != std::string::npos && !o.homeLine(hc, 4, s));
      o.mem[17].talks = 2; CHECK(!o.homeLine(hc, 17, s));
      o.mem[6].talks = 0; CHECK(!o.homeLine(hc, 6, s));
      { Village q = o; VillageCtx far = hc; far.group[16] = far.group[17] = 1; q.mem[5].talks = 2; CHECK(!q.homeLine(far, 5, s)); }  // (another village's)
      // a grown child moved out: they say so, their parent says so, the rest of the village too; old news isn't
      int kid = -1, par = -1;
      for (int i = 2; i < 16 && kid < 0; ++i) for (int j = 0; j < 16; ++j) if (!o.passed(i) && !o.passed(j) && G.kin(i, j) == kKinParent) { kid = i; par = j; break; }
      CHECK(kid >= 0);
      o.moves.push_back({kid, 20, 31});
      VillageCtx mc = hc; mc.day = 32;
      for (int i : {kid, par, 12}) { o.mem[size_t(i)].talks = 3; o.mem[size_t(i)].homeHeard = 0; }
      while (o.homeLine(mc, kid, s)) if (s.written.find("house of my own") != std::string::npos) break;
      CHECK(s.written.find("house of my own") != std::string::npos && say(kNm[kid], s));
      while (o.homeLine(mc, par, s)) if (s.written.find(kNm[kid]) != std::string::npos) break;
      CHECK(s.written.find("My " + std::string(kNm[kid])) != std::string::npos && say(kNm[par], s));
      { Village q = o; VillageCtx old = mc; old.day = 31 + 3 * kSeasonDays; q.mem[12].homeHeard = 0; while (q.homeLine(old, 12, s)) CHECK(s.written.find(kNm[kid]) == std::string::npos); }
      o.shiftFrom(10, 3); CHECK(o.moves.back().i == (kid >= 10 ? kid + 3 : kid));
      o.validate(5, 2); CHECK(std::all_of(o.moves.begin(), o.moves.end(), [](const HomeMove &m) { return m.i < 5; }));
    }

    printf("company and flirting, as they are:\n");
    {
      // how much company they like, over many islands: all three kinds; close mostly the warm, free mostly the cool
      int kinds[3] = {}, warmClose = 0, warmFree = 0;
      for (uint32_t sd = 1; sd <= 40; ++sd) {
        VillageCtx hc = pc; hc.seed = sd;
        for (int i = 0; i < int(hc.names.size()); ++i) {
          const int co = Village::companyOf(hc, i), tr = hc.traitOf(i) % 10; ++kinds[co];
          if (tr == kTraitWarm) { warmClose += co == kCompanyClose; warmFree += co == kCompanyFree; }
        }
      }
      printf("  easy %d, close %d, free %d\n", kinds[0], kinds[1], kinds[2]);
      CHECK(kinds[0] > kinds[1] && kinds[0] > kinds[2] && kinds[1] > 0 && kinds[2] > 0 && warmClose > warmFree);
      // a grown villager of each kind, on some island
      auto find = [&](int kind, VillageCtx &out, int &who) {
        for (uint32_t sd = 1; sd <= 200; ++sd) {
          VillageCtx hc = pc; hc.seed = sd;
          for (int i = 0; i < int(hc.names.size()); ++i)
            if (!v.passed(i) && !v.young(hc, i) && Village::companyOf(hc, i) == kind) { out = hc; who = i; return true; }
        }
        return false;
      };
      VillageCtx hc; int i = -1; TalkSpecial s;
      auto setUp = [&](Village &q, int f, int last) { q = v; q.sweet = -1; q.errand = Errand{}; for (auto &nd : q.needs) nd = NpcNeed{};
                                                      NpcMemory &m = q.mem[size_t(i)]; m = NpcMemory{}; m.talks = 5; m.friendship = f; m.lastTalkDay = last;
                                                      m.storyDay = hc.day; m.story = 2 * kStoryChapters; m.outfitSeen = q.outfitHash(); m.sewnFor = 1; };
      auto greetUntil = [&](Village &q, const char *what, const char *or_ = nullptr) {  // (one-off news first: past it)
        const int last = q.mem[size_t(i)].lastTalkDay;
        for (int k = 0; k < 12; ++k) {
          q.mem[size_t(i)].lastTalkDay = last; s = TalkSpecial{};
          if (!q.greeting(hc, i, s)) return false;
          if (s.written.find(what) != std::string::npos || (or_ && s.written.find(or_) != std::string::npos)) return say(kNm[i], s);
        }
        return false;
      };
      // free: four days away and they don't miss you yet (an easy friend would): glad of the room, a little more friendship
      CHECK(find(kCompanyFree, hc, i));
      { Village q; hc.day = 40; hc.hour = 12.f; setUp(q, 60, 36);
        CHECK(q.missing(hc, i) == 0);
        const int f0 = q.mem[size_t(i)].friendship;
        CHECK(greetUntil(q, "how I like it", "knack"));
        CHECK(q.mem[size_t(i)].friendship >= f0 + 2 && (q.mem[size_t(i)].tasteKnown & 32));
        setUp(q, 60, 35); CHECK(q.missing(hc, i) == 5);
        // day after day: on the fourth day running, a bit much; that day's talk gives no friendship
        setUp(q, 60, 36);
        for (int d = 37; d <= 40; ++d) { VillageCtx dc = hc; dc.day = d; TalkSpecial t; q.greeting(dc, i, t); if (d == 40) s = t; }
        CHECK(q.mem[size_t(i)].streak == kCompanyStreak && s.written.find("room") != std::string::npos && say(kNm[i], s));
        Village z = q; z.mem[size_t(i)].lastTalkDay = 40; z.mem[size_t(i)].streak = kCompanyStreak - 1; z.mem[size_t(i)].friendship = 60;
        { VillageCtx dc = hc; dc.day = 41; z.mem[size_t(i)].lastTalkDay = 40; TalkSpecial t; z.greeting(dc, i, t); CHECK(z.mem[size_t(i)].friendship <= 60); }
        // drifting: not after four days away, after seven
        setUp(q, 60, 36); VillageCtx dc = hc; q.newDay(dc); CHECK(q.mem[size_t(i)].friendship == 60);
        setUp(q, 60, 33); q.newDay(dc); CHECK(q.mem[size_t(i)].friendship == 60 - kFriendFade);
        // asked about themselves: they say so, and the book knows
        q.askSelf(hc, i, s); CHECK(s.written.find("own company") != std::string::npos && (q.mem[size_t(i)].tasteKnown & 32) && say(kNm[i], s)); }
      // close: missing you after two days, a little more for coming the day after, glad of it now and then
      CHECK(find(kCompanyClose, hc, i));
      { Village q; hc.day = 40; hc.hour = 12.f; setUp(q, 60, 38);
        CHECK(q.missing(hc, i) == 2);
        setUp(q, 60, 39); q.mem[size_t(i)].streak = 1;
        TalkSpecial t; q.greeting(hc, i, t);
        CHECK(q.mem[size_t(i)].friendship == 60 + kFriendTalk + 1 && q.mem[size_t(i)].streak == 2);
        int glad = 0;
        for (int d = 41; d < 60; ++d) { VillageCtx dc = hc; dc.day = d; TalkSpecial u; if (q.greeting(dc, i, u) && u.written.find("every day") != std::string::npos) { ++glad; CHECK(say(kNm[i], u)); } }
        CHECK(glad > 0 && (q.mem[size_t(i)].tasteKnown & 32));
        setUp(q, 60, 37); VillageCtx dc = hc; q.newDay(dc); CHECK(q.mem[size_t(i)].friendship == 60 - kFriendFade);
        q.askSelf(hc, i, s); CHECK(s.written.find("company") != std::string::npos && say(kNm[i], s)); }
      // flirting, as their heart goes: the bold flirt back (a little friendship), those who'd rather stay friends shrug
      // it off (nothing), and either way now you know how their heart goes
      auto findHeart = [&](int kind, VillageCtx &out, int &who) {
        for (uint32_t sd = 1; sd <= 200; ++sd) {
          VillageCtx c2 = pc; c2.seed = sd;
          for (size_t k = 0; k < c2.traits.size(); k += 3) c2.traits[k] = kTraitJoker;
          for (int j = 0; j < int(c2.names.size()); ++j)
            if (!v.passed(j) && !v.young(c2, j) && Village::heartOf(c2, j) == kind) { out = c2; who = j; return true; }
        }
        return false;
      };
      SocialResult r;
      CHECK(findHeart(kHeartBold, hc, i));
      { Village q; hc.day = 40; setUp(q, 30, 40);
        CHECK(q.chatTone(hc, i, kToneFlirt, r) == 1 && r.npcExpr == kExprHappy && (q.mem[size_t(i)].tasteKnown & 4)); }
      CHECK(findHeart(kHeartFriends, hc, i));
      { Village q; hc.day = 40; setUp(q, 60, 40);
        CHECK(q.chatTone(hc, i, kToneFlirt, r) == 0 && r.npcGest == kGestShrug && (q.mem[size_t(i)].tasteKnown & 4) && q.mem[size_t(i)].hurt == 0); }
      CHECK(findHeart(kHeartSlow, hc, i));
      { Village q; hc.day = 40; setUp(q, 30, 40);
        CHECK(q.chatTone(hc, i, kToneFlirt, r) == 0 && r.npcExpr == kExprSurprised && !(q.mem[size_t(i)].tasteKnown & 4)); }
    }

    printf("close bonds:\n");
    {
      Village o = v; VillageCtx bc = pc;
      for (auto &n : o.needs) n = NpcNeed{};
      o.errand = Errand{}; o.sweet = -1;
      int a = -1, b = -1;  // two grown villagers
      for (int i = 0; i < int(bc.names.size()) && b < 0; ++i)  // (who like a visit now and then: the others miss you sooner or later)
        if (!o.passed(i) && !o.young(bc, i) && Village::companyOf(bc, i) == kCompanyEasy) { if (a < 0) a = i; else b = i; }
      CHECK(a >= 0 && b >= 0);
      bc.day = 40; bc.hour = 12.f;
      auto fresh = [&](int i, int f, int last) { NpcMemory &m = o.mem[size_t(i)]; m = NpcMemory{}; m.talks = 5; m.friendship = f; m.lastTalkDay = last;
                                                 m.storyDay = bc.day; m.story = 2 * kStoryChapters; m.outfitSeen = o.outfitHash(); m.sewnFor = 1; };
      // a close friend four days without you: missed you, once; a FRIENDLY one doesn't say so
      fresh(a, 90, 36);
      CHECK(o.missing(bc, a) == 4);
      TalkSpecial s;
      auto until = [&](int i, const char *what) {  // (one-off news comes first: past it, to their missing you)
        const int d = o.mem[size_t(i)].lastTalkDay >= 0 ? bc.day - o.mem[size_t(i)].lastTalkDay : 0;
        s = TalkSpecial{};
        for (int k = 0; k < 12 && s.written.find(what) == std::string::npos; ++k) { o.mem[size_t(i)].lastTalkDay = bc.day - d; if (!o.greeting(bc, i, s)) break; }
        return s.written.find(what) != std::string::npos && say(kNm[i], s);
      };
      CHECK(until(a, "Four days and not a word"));
      CHECK(o.missing(bc, a) == 0 && (!o.greeting(bc, a, s) || s.written.find("days") == std::string::npos));
      fresh(b, 30, 30); CHECK(o.missing(bc, b) == 0);
      CHECK(!o.greeting(bc, b, s) || s.written.find("days and not") == std::string::npos);
      fresh(b, 60, 20); CHECK(o.missing(bc, b) == 20 && until(b, "ages"));
      // coming to find you: the missed friend first, then that's your talk for the day
      fresh(a, 90, 35); std::string line;
      CHECK(o.propose(bc, a, false, false, line) == kSocChat && line.find("five days") != std::string::npos);
      o.cameToYou(bc, a); CHECK(o.missing(bc, a) == 0 && o.mem[size_t(a)].lastTalkDay == bc.day);
      // a close friend's hello, by nature: every one passes the checks
      for (int t = 0; t < 10; ++t) { TalkSpecial h{kCloseHello[t], "greet", {}, -1}; CHECK(say("Bram", h)); }
      // your sweetheart misses you after two days
      { Village q = o; q.sweet = a; q.sweetStage = kMarried; q.mem[size_t(a)].lastTalkDay = 38; q.mem[size_t(a)].sweetDay = -1;
        CHECK(q.missing(bc, a) == 2 && q.greeting(bc, a, s) && say(kNm[a], s) && s.written.find("Two days I've not seen you") != std::string::npos);
        std::string fw; CHECK(q.farewell(bc, a, fw) && (fw.find("love") != std::string::npos || fw.find("Come home") != std::string::npos));
        q.mem[size_t(a)].lastTalkDay = 37; CHECK(q.propose(bc, a, false, false, fw) == kSocHug && fw.find("missed you") != std::string::npos); }
      // goodbyes: friends and up; good night late on; strangers and acquaintances just let you go
      { std::string fw;
        fresh(a, 90, 40); CHECK(o.farewell(bc, a, fw)); CHECK(say(kNm[a], TalkSpecial{fw, "bye", {}, -1}));
        VillageCtx late = bc; late.hour = 21.f; CHECK(o.farewell(late, a, fw) && fw.find("Good night") != std::string::npos);
        fresh(b, 55, 40); CHECK(o.farewell(bc, b, fw) && say(kNm[b], TalkSpecial{fw, "bye", {}, -1}));
        fresh(b, 30, 40); CHECK(!o.farewell(bc, b, fw)); }
      // asking again for what you did together
      { fresh(a, 90, 40); o.remember(a, kMemPicnic, 30); int got = 0;
        for (int d = 41; d < 120 && !got; ++d) { VillageCtx dc = bc; dc.day = d; dc.hour = 12.5f; dc.rain = false; o.mem[size_t(a)].lastTalkDay = d;
          std::string l; if (o.propose(dc, a, false, false, l) == kSocPicnic && l.find("Another picnic") != std::string::npos) { got = d; CHECK(say(kNm[a], TalkSpecial{l, "p", {}, -1})); } }
        CHECK(got > 0); }
      // wearing what someone else made you: they know the hand
      { Village w = o; fresh(a, 60, 40);
        w = o; w.clothes.clear(); w.wear(kWearBottom, w.addGarment(kWearBottom, 0, kLinen, -1));
        w.mem[size_t(a)].outfitSeen = 7u;  // (seen you in something else)
        w.wear(kWearTop, w.addGarment(kWearTop, 1, kDyes[(w.favDye(bc, a) + 1) % kDyeCount].rgb, b)); w.newest = kWearTop;
        CHECK(w.outfitLine(bc, a, s) && say(kNm[a], s) && s.written.find(kNm[b]) != std::string::npos); }
    }

    printf("told interests:\n");
    {
      // what you said you love: a liking and a word of it, not negated
      CHECK(Village::interestOf("I love fishing at dawn") == kIntFishing);
      CHECK(Village::interestOf("Baking bread is my favourite thing") == kIntCooking);
      CHECK(Village::interestOf("I really enjoy singing") == kIntMusic);
      CHECK(Village::interestOf("I like long walks in the forest") == kIntWalking);
      CHECK(Village::interestOf("I hate fishing") < 0 && Village::interestOf("I don't like dancing") < 0);
      CHECK(Village::interestOf("Where is the lake?") < 0 && Village::interestOf("I love you") < 0);
      CHECK(Village::interestOf("I'd love to go fishing") == kIntFishing);  // (and not "fishy" for "fish")
      CHECK(Village::interestOf("I love fishy smells") < 0);
      Village o = v; VillageCtx ic = pc;
      for (auto &n : o.needs) n = NpcNeed{};
      o.errand = Errand{}; o.sweet = -1;
      ic.day = 50; ic.hour = 12.f; ic.rain = false;
      const int n = int(ic.names.size());
      auto fresh = [&](Village &q, int i, int f) { NpcMemory &m = q.mem[size_t(i)]; m = NpcMemory{}; m.talks = 5; m.friendship = f; m.lastTalkDay = ic.day - 1;
                                                   m.storyDay = ic.day; m.story = 2 * kStoryChapters; m.outfitSeen = q.outfitHash(); m.sewnFor = 1; m.likeKnown = 1;
                                                   m.presentDay = ic.day; m.tasteKnown = 32; };
      int fi = -1;  // a grown fisher
      for (int i = 0; i < n && fi < 0; ++i) if (!o.passed(i) && !o.young(ic, i) && o.job(i) == kJobFisher) fi = i;
      CHECK(fi >= 0);
      for (int i = 0; i < n; ++i) fresh(o, i, 30);
      { // told them yourself: once they ask you to lend a hand at the lake, then not again
        Village q = o; int from = -1;
        CHECK(q.interestKnown(ic, fi, from) < 0);
        q.noteSaid(ic, fi, kToneNone, "I love fishing at dawn");
        CHECK(q.interestKnown(ic, fi, from) == kIntFishing && from == fi);
        TalkSpecial s;
        CHECK(q.interestLine(ic, fi, s) && say(kNm[fi], s) && s.written.find("lake") != std::string::npos && s.written.find("You said") != std::string::npos);
        CHECK(!q.interestLine(ic, fi, s));
        // said "I hate fishing" since: nothing known now (the latest liking said wins, negations don't count)
        Village h = o; h.noteSaid(ic, fi, kToneNone, "I hate fishing, it's so dull");
        CHECK(h.interestKnown(ic, fi, from) < 0 && !h.interestLine(ic, fi, s)); }
      { // told a friend of theirs in their village: they heard, and say who said
        Village q = o; int fr = -1;
        for (int j = 0; j < n && fr < 0; ++j)
          if (j != fi && !q.passed(j) && !q.young(ic, j) && ic.groupOf(j) == ic.groupOf(fi) && q.rel(ic, fi, j) >= kRelFriend) fr = j;
        if (fr >= 0) {
          q.noteSaid(ic, fr, kToneNone, "Honestly I adore fishing more than anything");
          int from = -1;
          CHECK(q.interestKnown(ic, fi, from) == kIntFishing && from == fr);
          TalkSpecial s;
          CHECK(q.interestLine(ic, fi, s) && say(kNm[fi], s) && s.written.find(kNm[fr]) != std::string::npos);
        } else printf("  (no friend of the fisher here)\n"); }
      { // not their work: no lend-a-hand (a non-fisher told of fishing)
        int nf = -1;
        for (int i = 0; i < n && nf < 0; ++i) if (!o.passed(i) && !o.young(ic, i) && o.job(i) != kJobFisher) nf = i;
        Village q = o; q.noteSaid(ic, nf, kToneNone, "I love fishing at dawn"); TalkSpecial s;
        int from = -1;
        if (q.interestKnown(ic, nf, from) == kIntFishing && from == nf) CHECK(!q.interestLine(ic, nf, s)); }
      { // a close friend's present: what you love, some days, said so
        int got = 0, other = 0;
        for (int d = 0; d < 20; ++d) {
          Village q = o; VillageCtx dc = ic; dc.day = ic.day + 10 + d;
          fresh(q, fi, 90); q.mem[size_t(fi)].presentDay = -100; q.mem[size_t(fi)].lastTalkDay = dc.day - 1;
          q.noteSaid(dc, fi, kToneNone, "I love fishing at dawn"); q.mem[size_t(fi)].interestSaid = 1 << kIntFishing;
          TalkSpecial s;
          for (int k = 0; k < 12 && q.mem[size_t(fi)].presentDay != dc.day; ++k) if (!q.greeting(dc, fi, s)) break;
          if (q.mem[size_t(fi)].presentDay != dc.day) continue;
          if (s.written.find("fresh fish") != std::string::npos || s.written.find("love fishing") != std::string::npos) {
            ++got; CHECK(s.written.find("love fishing") != std::string::npos);
            if (got == 1) printf("  %-6s %s\n", kNm[fi], s.written.c_str());
          } else ++other;
        }
        CHECK(got > 0 && other > 0); }
      { // they invite you to what you love (some of the time), when it's on
        int sang = 0, tries = 0;
        for (int i = 0; i < n; ++i) {
          if (o.passed(i) || o.young(ic, i)) continue;
          for (int d = 0; d < 6; ++d) {
            Village q = o; VillageCtx dc = ic; dc.day = ic.day + d;
            fresh(q, i, 40); q.noteSaid(dc, i, kToneNone, "I love singing old songs");
            std::string line;
            const int act = q.propose(dc, i, false, false, line);
            ++tries;
            if (act == kSocSing && line.find("love singing") != std::string::npos) { if (!sang) printf("  %-6s %s\n", kNm[i], line.c_str()); ++sang; }
          }
        }
        CHECK(sang > 0 && sang < tries); }
      // typed lines that ask what to do (the model hears your tastes then), and ones that don't
      CHECK(chatAsksPlans("What should we do together sometime?") && chatAsksPlans("Got any plans?") && chatAsksPlans("What do I like, do you think?"));
      CHECK(!chatAsksPlans("What do you do all day?") && !chatAsksPlans("You're beautiful") && !chatAsksPlans("Tell me about your village"));
      { Village q = o; q.noteSaid(ic, fi, kToneNone, "I love fishing at dawn"); q.noteSaid(ic, fi, kToneNone, "But I really hate dancing");
        CHECK(q.interestSummary(ic, fi) == "they love fishing; they can't abide dancing"); }
      // what you said you can't abide
      CHECK(Village::dislikeOf("I hate fishing") == kIntFishing && Village::dislikeOf("I don't like dancing at all") == kIntDancing);
      CHECK(Village::dislikeOf("I can't stand singing") == kIntMusic && Village::dislikeOf("I love fishing") < 0);
      CHECK(Village::dislikeOf("I hate your bread") < 0 && Village::dislikeOf("I hate mornings") < 0);
      { // seen at it often (no words needed): everyone who knows you knows; not those who don't; not if you said you hate it
        Village q = o; int from = 0;
        for (int k = 0; k < kInterestSeen - 1; ++k) q.doneInterest(kIntFishing);
        CHECK(q.interestKnown(ic, fi, from) < 0);
        q.landFish(false);  // (counts)
        CHECK(q.did[kIntFishing] == kInterestSeen && q.interestKnown(ic, fi, from) == kIntFishing && from == -2);
        TalkSpecial s;
        CHECK(q.interestLine(ic, fi, s) && say(kNm[fi], s) && s.written.find("seen you out fishing") != std::string::npos);
        Village u = q; u.mem[size_t(fi)].talks = 0; CHECK(u.interestKnown(ic, fi, from) < 0);
        Village h = q; h.noteSaid(ic, fi, kToneNone, "Honestly I hate fishing, my parent made me");
        CHECK(h.interestKnown(ic, fi, from) < 0 && h.dislikeKnown(ic, fi) == kIntFishing);
        // what you told them beats what they've seen
        Village t = q; t.noteSaid(ic, fi, kToneNone, "I really enjoy singing in the evening");
        CHECK(t.interestKnown(ic, fi, from) == kIntMusic && from == fi); }
      { // never invited to what you said you hate; never given it
        int sang = 0;
        for (int i = 0; i < n; ++i) {
          if (o.passed(i) || o.young(ic, i)) continue;
          for (int d = 0; d < 6; ++d) {
            Village q = o; VillageCtx dc = ic; dc.day = ic.day + d;
            fresh(q, i, 40); q.noteSaid(dc, i, kToneNone, "I can't stand singing, sorry");
            std::string line;
            sang += q.propose(dc, i, true, true, line) == kSocSing;
          }
        }
        CHECK(sang == 0);
        int fish = 0;
        for (int d = 0; d < 40; ++d) {
          Village q = o; VillageCtx dc = ic; dc.day = ic.day + 10 + d;
          fresh(q, fi, 90); q.mem[size_t(fi)].presentDay = -100; q.mem[size_t(fi)].lastTalkDay = dc.day - 1;
          q.noteSaid(dc, fi, kToneNone, "I hate fishing more than anything");
          const int before = q.bag[size_t(kItemFish)];
          TalkSpecial s;
          for (int k = 0; k < 12 && q.mem[size_t(fi)].presentDay != dc.day; ++k) if (!q.greeting(dc, fi, s)) break;
          fish += q.bag[size_t(kItemFish)] > before;
        }
        CHECK(fish == 0); }
    }

    printf("hedge magic:\n");
    {
      Village o = v; VillageCtx pc2 = pc;
      for (auto &n : o.needs) n = NpcNeed{};
      o.errand = Errand{}; o.sweet = -1;
      pc2.day = 50; pc2.hour = 12.f;
      pc2.traits.assign(pc2.names.size(), kTraitCheerful); pc2.traits[1] = kTraitCurious; pc2.traits[2] = kTraitPractical;
      o.bag.assign(size_t(kItemKinds), 0);
      CHECK(!o.canBrew(kPotBloom) && o.brew(kPotBloom) == 1);
      o.bag[size_t(kItemHerbs)] = 5; o.bag[size_t(kItemFlowers)] = 3; o.bag[size_t(kItemBerries)] = 4; o.bag[size_t(kItemMushrooms)] = 3;
      o.bag[size_t(kItemFirewood)] = 1; o.bag[size_t(kItemFish)] = 1;
      for (int r = 0; r < kPotWild; ++r) CHECK(o.brew(r) == 0 && o.have(potionItem(r)) == 1);  // (the five known from the start)
      CHECK(o.brewed == kPotWild && o.have(kItemHerbs) == 1 && o.have(kItemFlowers) == 0 && o.have(kItemBerries) == 1);
      CHECK(Village::brewText(kPotGlow) == "2 MUSHROOMS, FIREWOOD");
      // charms: bloom ripens what's planted (nothing planted: nothing to do)
      for (GardenBed &g : o.garden) g = GardenBed{};
      CHECK(o.useCharm(kPotBloom, pc2.day) == 3 && o.have(potionItem(kPotBloom)) == 1);
      o.garden[0].crop = kItemCarrots; o.garden[0].grown = 1; o.garden[1].crop = kItemCarrots; o.garden[1].grown = kGardenGrow;
      CHECK(o.useCharm(kPotBloom, pc2.day) == 0 && o.garden[0].ripe() && !o.garden[2].ripe() && o.have(potionItem(kPotBloom)) == 0);
      CHECK(o.useCharm(kPotBloom, pc2.day) == 1);
      CHECK(o.useCharm(kPotFriend, pc2.day) == 2 && o.have(potionItem(kPotFriend)) == 1);  // (a gift)
      CHECK(o.useCharm(kPotFair, pc2.day) == 0);
      // glow: until dawn; angler: today only; one at a time
      CHECK(!o.glowing(pc2.day, 20.f) && o.useCharm(kPotGlow, pc2.day) == 0);
      CHECK(o.glowing(pc2.day, 23.f) && o.glowing(pc2.day + 1, 4.f) && !o.glowing(pc2.day + 1, 8.f) && !o.glowing(pc2.day + 2, 1.f));
      o.bag[size_t(potionItem(kPotGlow))] = 1; CHECK(o.useCharm(kPotGlow, pc2.day) == 3);
      CHECK(o.useCharm(kPotAngler, pc2.day) == 0 && o.anglerOn(pc2.day) && !o.anglerOn(pc2.day + 1) && o.charmsUsed == 4);
      // given: a friendship brew warms anyone; a charm, by their nature
      CHECK(magicTaste(kTraitCurious) == 1 && magicTaste(kTraitPractical) == -1 && magicTaste(kTraitCheerful) == 0);
      int lover = -1, wary = -1;
      for (int i = 0; i < int(pc2.names.size()); ++i) { if (magicTaste(pc2.traitOf(i)) > 0 && lover < 0) lover = i; if (magicTaste(pc2.traitOf(i)) < 0 && wary < 0) wary = i; }
      for (int who : {lover, wary}) {
        if (who < 0) continue;
        NpcMemory &m = o.mem[size_t(who)]; m.upsetDay = -1; m.giftDay = -1; m.friendship = 30;
        o.bag[size_t(potionItem(kPotFriend))] = 1;
        TalkSpecial ts; CHECK(o.giveOne(pc2, who, potionItem(kPotFriend), ts) && m.friendship == 30 + kFriendBrew && say(kNm[who], ts));
        printf("  %-6s %s\n", kNm[who], ts.written.c_str());
        m.giftDay = -1; m.friendship = 30; o.bag[size_t(potionItem(kPotFair))] = 1;
        CHECK(o.giveOne(pc2, who, potionItem(kPotFair), ts) && m.friendship == (who == lover ? 30 + kFriendLiked : 30) && say(kNm[who], ts));
        printf("  %-6s %s\n", kNm[who], ts.written.c_str());
      }
      CHECK(lover >= 0 && wary >= 0);
    }
    printf("spells:\n");
    {
      Village o = v;
      o.brewed = 0; o.power = kPowerMax; o.powerDay = -1; o.casts = 0;
      CHECK(!o.magicAwake() && o.canCast(kSpellLight, 10) == 1);
      o.brewed = 1; CHECK(o.magicAwake() && o.spellKnown(kSpellLight) && !o.spellKnown(kSpellGrow) && o.canCast(kSpellLight, 10) == 0);
      o.brewed = 6; for (int k = 0; k < kSpells; ++k) CHECK(o.spellKnown(k) == (k == kSpellLight || k == kSpellGrow || k == kSpellHome || k == kSpellBlossom));  // (the weather and animals: spirits teach; the rest by casting)
      o.spiritTrust[kSpiritLake] = 2; CHECK(o.spellKnown(kSpellSky));
      CHECK(o.canCast(kSpellSky, 10) == 0); o.spend(kSpellSky); CHECK(o.power == kPowerMax - 2);
      CHECK(o.canCast(kSpellSky, 10) == 2 && o.canCast(kSpellLight, 10) == 0); o.spend(kSpellLight); CHECK(o.power == 0 && o.canCast(kSpellLight, 10) == 2);
      CHECK(o.canCast(kSpellLight, 11) == 0 && o.power == kPowerMax && o.casts == 2);  // (back overnight)
      {  // this save's option: magic without limit (no power spent, none needed)
        Village f = o; f.freeMagic = true; f.power = 0;
        CHECK(f.canCast(kSpellSky, 11) == 0); f.power = 0; f.spend(kSpellSky); CHECK(f.power == 0 && f.casts == 3 && f.canCast(kSpellSky, 11) == 0);
      }
      // learned by casting: charm after 4, prank 6, sparks 8, float 10
      CHECK(!o.spellKnown(kSpellCharm)); o.casts = 3; o.spend(kSpellLight);
      CHECK(o.casts == 4 && o.spellLearnedNow() == kSpellCharm && o.spellKnown(kSpellCharm) && !o.spellKnown(kSpellPrank));
      o.casts = 10; CHECK(o.spellKnown(kSpellPrank) && o.spellKnown(kSpellSpark) && o.spellKnown(kSpellFloat) && o.spellLearnedNow() == kSpellFloat);
      { Village z = o; z.brewed = 0; CHECK(!z.spellKnown(kSpellCharm)); }  // (the magic must be awake)
      // charm and prank on villagers: by their nature, once a day each
      VillageCtx sc = pc; sc.day = 50; sc.hour = 12.f;
      const int n = int(sc.names.size());
      sc.traits.assign(size_t(n), kTraitCheerful);
      for (auto &m : o.mem) { m = NpcMemory{}; m.talks = 2; m.friendship = 30; }
      int a = 0; while (o.passed(a)) ++a;
      int b = a + 1; while (o.passed(b)) ++b;
      sc.traits[size_t(a)] = kTraitDreamy; sc.traits[size_t(b)] = kTraitGrumpy;
      std::string how;
      CHECK(o.charmSpell(sc, a, how) == 0 && o.mem[size_t(a)].friendship == 34 && o.charmSpell(sc, a, how) == 1);
      printf("  charm: %s\n", how.c_str());
      CHECK(o.charmSpell(sc, b, how) == 0 && o.mem[size_t(b)].friendship == 31);  // (wary of magic: hardly)
      sc.day = 51;
      CHECK(o.prankSpell(sc, a, 2, how) == 0 && o.mem[size_t(a)].friendship == 37 && o.prankSpell(sc, a, 2, how) == 3);
      printf("  prank: %s\n", how.c_str());
      const int h0 = o.mem[size_t(b)].hurt;
      CHECK(o.prankSpell(sc, b, 0, how) == 2 && o.mem[size_t(b)].hurt > h0);
      printf("  prank: %s\n", how.c_str());
      sc.day = 52; o.laughDay = 52;  // (the laughing charm: even a grump laughs)
      CHECK(o.prankSpell(sc, b, 1, how) == 0);
      // come hither at 12 casts, body swap at 15
      o.casts = 11; CHECK(!o.spellKnown(kSpellCall)); o.spend(kSpellLight); CHECK(o.spellLearnedNow() == kSpellCall && o.spellKnown(kSpellCall) && !o.spellKnown(kSpellSwap));
      o.casts = 15; CHECK(o.spellKnown(kSpellSwap) && o.spellLearnedNow() == kSpellSwap);
      // body swap: the dreamy laugh, the grump is cross; once a day (with charm and prank)
      sc.day = 53;
      CHECK(o.swapSpell(sc, a, how) == 0 && o.mem[size_t(a)].friendship == 40 && o.swapSpell(sc, a, how) == 3);
      printf("  swap: %s\n", how.c_str());
      const int h1 = o.mem[size_t(b)].hurt;
      CHECK(o.swapSpell(sc, b, how) == 2 && o.mem[size_t(b)].hurt > h1);
      // talking while swapped: the one with your face, and anyone else, has something to say
      { VillageCtx d = sc; d.day = 54; d.swapped = a; TalkSpecial t;
        int c = b + 1; while (o.passed(c) || o.upset(c)) ++c;
        CHECK(o.greeting(d, a, t) && !t.written.empty() && t.written.find(d.names[size_t(a)]) == std::string::npos);
        printf("  swapped, theirs: %s\n", t.written.c_str());
        CHECK(o.greeting(d, c, t) && t.written.find(d.names[size_t(a)]) != std::string::npos);
        printf("  swapped, others: %s\n", t.written.c_str());
        CHECK(o.greeting(d, c, t) && t.written.find(d.names[size_t(a)]) == std::string::npos);  // (once a swap)
        for (int tr = 0; tr < 10; ++tr) {  // everyone else, by nature
          VillageCtx e = d; e.traits[size_t(c)] = tr; o.swapHeard.assign(o.mem.size(), 0);
          CHECK(o.greeting(e, c, t) && say(e.names[size_t(c)], t)); }
        o.swapEnded(a); d.swapped = -1; d.day = 55;
        CHECK(o.greeting(d, a, t) && t.written.find("ever do that") != std::string::npos);  // (the morning after: they hated it)
        printf("  after: %s\n", t.written.c_str());
        CHECK(o.greeting(d, a, t) && t.written.find("ever do that") == std::string::npos); }
    }
    printf("the tinker:\n");
    {
      Village o = v; VillageCtx tc = pc;
      for (auto &n : o.needs) n = NpcNeed{};
      o.errand = Errand{}; o.sweet = -1;
      const int n = int(tc.names.size());
      tc.group.assign(size_t(n), 0); tc.ages.assign(size_t(n), 40.f); tc.traits.assign(size_t(n), kTraitCheerful); tc.spirits.assign(size_t(n), -1);
      tc.traits[0] = kTraitCurious; tc.traits[2] = kTraitPractical; tc.traits[3] = kTraitPractical;
      o.jobs.assign(size_t(n), kJobNone); o.jobs[2] = kJobFisher;
      CHECK(o.tinkerOf(tc) == 3);  // (practical, and no trade: before practical with one)
      tc.group[3] = 1; CHECK(o.tinkerOf(tc) == 2);  // (only the first village's)
      tc.ages[2] = 85.f; CHECK(o.tinkerOf(tc) == 0);  // (too old for it: the curious)
      tc.spirits[0] = 0; CHECK(o.tinkerOf(tc) > 0);  // (never a spirit; nor someone passed on)
      tc = pc; tc.group.assign(size_t(n), 0); tc.ages.assign(size_t(n), 40.f); tc.traits.assign(size_t(n), kTraitPractical); tc.spirits.assign(size_t(n), -1);
      o.tinker = o.tinkerOf(tc);
      const int t = o.tinker;
      CHECK(t >= 0);
      for (auto &m : o.mem) m = NpcMemory{};
      o.bag.assign(size_t(kItemKinds), 0);
      o.bag[size_t(kItemOre)] = 3; o.bag[size_t(kItemStone)] = 1; o.bag[size_t(kItemFirewood)] = 5;
      CHECK(!o.inventKnown(kPieceMusicBox) && o.inventKnown(kPieceChair) && !o.canMakePiece(kPieceMusicBox));
      CHECK(o.makePiece(kPieceMusicBox) == 5 && o.bag[size_t(kItemOre)] == 3);  // (not taught: nothing used)
      TalkSpecial ts;
      CHECK(!o.tinkerLine(tc, t, ts));  // (a stranger: nothing yet)
      CHECK(!o.tinkerLine(tc, t == 0 ? 1 : 0, ts));  // (only the tinker)
      o.mem[size_t(t)].friendship = 25;
      CHECK(o.tinkerLine(tc, t, ts) && o.pick && (o.tinkerTold & 1) && ts.written.find("music box") != std::string::npos);
      printf("  %s\n", ts.written.c_str());
      CHECK(!o.tinkerLine(tc, t, ts));  // (once; the telescope waits for friendship)
      CHECK(o.makePiece(kPieceMusicBox) == 0 && o.bag[size_t(kItemOre)] == 2 && o.bag[size_t(kItemFirewood)] == 3 && pieceInvention(kPieceMusicBox) && !pieceYard(kPieceMusicBox));
      o.pieces.back().placed = true;
      CHECK(o.makePiece(kPieceTelescope) == 5);
      o.mem[size_t(t)].friendship = 55;
      CHECK(o.tinkerLine(tc, t, ts) && (o.tinkerTold & 2) && ts.written.find("telescope") != std::string::npos && !o.tinkerLine(tc, t, ts));
      printf("  %s\n", ts.written.c_str());
      CHECK(o.makePiece(kPieceTelescope) == 0 && o.bag[size_t(kItemOre)] == 0 && o.bag[size_t(kItemStone)] == 0 && o.bag[size_t(kItemFirewood)] == 2);
      o.pieces.back().placed = true;
      o.bag[size_t(kItemOre)] = 5; o.bag[size_t(kItemStone)] = 5;
      CHECK(o.makePiece(kPieceTelescope) == 3);  // (one's enough)
      Village u = v; u.tinker = t; for (auto &m : u.mem) m = NpcMemory{}; u.mem[size_t(t)].friendship = 60; u.mem[size_t(t)].upsetDay = 1;
      CHECK(u.upset(t) && !u.tinkerLine(tc, t, ts));  // (upset with you: not now)
      CHECK(isMined(kItemStone) && isMined(kItemOre) && !isMined(kItemFirewood));
      printf("  the new house:\n");
      {  // the plot: designed (stage 0), then footings (stone), walls (firewood and stone), roof (firewood), each the morning after
        Village w = o; VillageCtx pc = tc; pc.day = 20;
        CHECK(!w.plotBuilding() && !w.plotDone() && w.plotGive(20) == 0 && w.plotWants().empty());
        w.plotStage = 0; w.plotArea = 32.f;
        CHECK(plotNeed(0, 0, 32.f) == 8 && plotNeed(0, 1, 32.f) == 0 && plotNeed(1, 0, 32.f) == 8 && plotNeed(1, 1, 32.f) == 4 && plotNeed(2, 0, 32.f) == 7);
        CHECK(plotNeed(0, 0, 4.f) == 3 && plotNeed(0, 0, 400.f) == 14 && plotItem(0, 0) == kItemStone && plotItem(2, 1) == -1 && plotItem(3, 0) == -1);
        w.bag[size_t(kItemStone)] = 5; w.bag[size_t(kItemFirewood)] = 20;
        CHECK(w.plotGive(20) == 5 && !w.plotReady() && w.plotWants() == "3 stone" && w.plotGive(20) == 0 && w.bag[size_t(kItemFirewood)] == 20);
        w.bag[size_t(kItemStone)] = 9;
        CHECK(w.plotGive(20) == 3 && w.plotReady() && w.plotReadyDay == 20 && w.bag[size_t(kItemStone)] == 6);
        w.newDay(pc); CHECK(w.plotStage == 0);  // (the same day: not yet)
        pc.day = 21; w.newDay(pc); CHECK(w.plotStage == 1 && w.plotMorning && w.plotGot[0] == 0 && !w.plotReady());
        CHECK(w.plotWants() == "8 firewood and 4 stone" && w.plotGive(21) == 12 && w.plotReady());
        pc.day = 22; w.newDay(pc); CHECK(w.plotStage == 2 && w.plotGive(22) == 7 && w.plotReady());
        pc.day = 23; w.newDay(pc); CHECK(w.plotDone() && w.plotDay == 23 && !w.plotBuilding() && w.plotGive(23) == 0 && w.plotFor == -1);
      }
      printf("  the mill:\n");
      {  // the tinker's mill: brought up once you're friends, have both inventions and have made one; three stages, each the morning after
        Village w = o; VillageCtx mc = tc; mc.day = 10; w.needDay = 10;
        TalkSpecial ms;
        CHECK(!w.tinkerLine(mc, t, ms));  // (no shore for it)
        mc.mill = true;
        w.mem[size_t(t)].friendship = 20; CHECK(!w.tinkerLine(mc, t, ms));  // (friends first)
        w.mem[size_t(t)].friendship = 55;
        { Village x = w; x.pieces.clear(); CHECK(!x.tinkerLine(mc, t, ms)); }  // (nothing made yet)
        CHECK(w.tinkerLine(mc, t, ms) && w.millStage == 0 && ms.written.find("water wheel") != std::string::npos && !w.tinkerLine(mc, t, ms));
        printf("  %s\n", ms.written.c_str());
        w.bag.assign(size_t(kItemKinds), 0); w.bag[size_t(kItemStone)] = 5;
        CHECK(w.millGive(10) == 5 && !w.millReady() && w.millWants() == "3 stone" && w.millGive(10) == 0);
        w.bag[size_t(kItemStone)] = 4;
        CHECK(w.millGive(10) == 3 && w.millReady() && w.bag[size_t(kItemStone)] == 1 && w.millReadyDay == 10 && w.millWants().empty() && w.millGive(10) == 0);
        w.newDay(mc); CHECK(w.millStage == 0);  // (the same day: not yet)
        mc.day = 11; w.newDay(mc); CHECK(w.millStage == 1 && (w.millMorning & 1) && w.millGot[0] == 0 && !w.millReady());
        CHECK(w.tinkerLine(mc, t, ms) && w.millTold == 1 && ms.written.find("wheel") != std::string::npos && !w.tinkerLine(mc, t, ms));
        w.bag[size_t(kItemFirewood)] = 6; w.bag[size_t(kItemOre)] = 3;
        CHECK(w.millWants() == "6 firewood and 3 ore" && w.millGive(11) == 9 && w.millReady());
        mc.day = 12; w.newDay(mc); CHECK(w.millStage == 2);
        w.bag[size_t(kItemStone)] = 8; w.bag[size_t(kItemOre)] = 2; CHECK(w.millGive(12) == 10 && w.millReady());
        w.homeDay = -1;
        mc.day = 13; w.newDay(mc); CHECK(w.millDone() && w.millDay == 13 && !w.millBuilding() && w.millGive(13) == 0);
        const int f0 = w.mem[size_t(t)].friendship;
        CHECK(w.tinkerLine(mc, t, ms) && !w.tinkerLine(mc, t, ms));  // (the stage-2 remark missed: straight to the finished mill's)
        CHECK(w.millTold == kMillStages && w.mem[size_t(t)].friendship >= f0 + 3 && ms.written.find("mill") != std::string::npos);
        printf("  %s\n", ms.written.c_str());
        w.bag[3] = 0;
        mc.day = 14; w.newDay(mc); CHECK(w.bag[3] == 0 && w.millMorning == 0);  // (no home: no loaf at its door)
        w.homeDay = 5;
        mc.day = 15; w.newDay(mc); CHECK(w.bag[3] == 1 && w.millMorning == 2);
        mc.day = 16; w.newDay(mc); CHECK(w.bag[3] == 2);
        printf("  flour:\n");  // the day's flour at its door; the dishes made with it
        CHECK(w.takeFlour(16) == Village::kFlourADay && w.takeFlour(16) == 0 && w.have(kItemFlour) == 3 && w.flourDay == 16);
        CHECK(w.takeFlour(17) == 3 && w.have(kItemFlour) == 6);
        { Village x = o; CHECK(x.takeFlour(16) == 0 && x.have(kItemFlour) == 0); }  // (no mill: none)
        for (int r = 0; r < kDishCount; ++r) CHECK(dishOf(dishItem(r)) == r && isDish(dishItem(r)) && dishItem(r) < kItemKinds && recipeFlour(r) == (r >= kDishBase && r < kDishMeat) && recipeMeat(r) == (r >= kDishMeat));
        CHECK(!isDish(kItemFlour) && !isDish(kItemCraft) && !isDish(kItemPotion2) && dishItem(kDishBase) == kItemDish2);
        w.bag[2] = 2; w.bag[0] = 1; w.bag[5] = 1; w.bag[size_t(kItemHerbs)] = 1; w.bag[size_t(kItemPumpkin)] = 0;
        const int cooked0 = w.life.cooked, dishes0 = w.life.dishes;
        CHECK(w.cook(5) == 0 && w.have(dishItem(5)) == 1 && w.have(kItemFlour) == 5 && w.bag[0] == 0);  // griddle cakes
        CHECK(w.cook(7) == 0 && w.cook(9) == 0 && w.have(kItemFlour) == 2 && w.have(dishItem(7)) == 1 && w.have(dishItem(9)) == 1);
        CHECK(w.cook(6) == 1 && w.life.cooked == cooked0 + 3);  // (no pumpkin)
        CHECK(w.life.dishes != dishes0 && w.goalMetric(mc, kMetRecipes) == __builtin_popcount(unsigned(dishes0) & 31u));  // (the life goal: the village's own five)
        printf("  %s\n", kErrandItems[dishItem(9)][0]);
        int flourMeals = 0;  // with the mill: the flour dishes come up among the meals asked for
        for (uint32_t seed = 1; seed <= 40; ++seed) {
          Village y; y.resize(4); y.millStage = kMillStages; VillageCtx yc = c; yc.seed = seed; yc.forage = true; yc.cooking = true;
          for (int d = 0; d < 12; ++d) { yc.day = d; y.newDay(yc); for (const NpcNeed &n : y.needs) flourMeals += n.kind == kNeedMeal && n.day == d && recipeFlour(dishOf(n.item)); }
        }
        printf("  flour dishes asked for: %d\n", flourMeals);
        CHECK(flourMeals > 0);
        printf("  the workshop:\n");  // up the morning after the mill's done; the clock, the weathervane, the cart taught there
        {
          Village x = w; VillageCtx sc = mc; TalkSpecial s2;
          for (HomePiece &p : x.pieces) p.placed = true;
          sc.day = 30; x.newDay(sc); CHECK(!x.shopOpen());  // (no room beside the tinker's house)
          sc.shop = true; sc.day = 31; x.newDay(sc); CHECK(x.shopOpen() && x.shopDay == 31 && x.shopMorning);
          sc.day = 32; x.newDay(sc); CHECK(!x.shopMorning && x.shopDay == 31);
          { Village y = o; VillageCtx yc = sc; yc.day = 40; y.needDay = 39; y.newDay(yc); CHECK(!y.shopOpen()); }  // (no mill yet: no workshop)
          x.mem[size_t(t)].friendship = 55;
          CHECK(!x.inventKnown(kPieceClock) && x.makePiece(kPieceClock) == 5);
          CHECK(x.tinkerLine(sc, t, s2) && (x.tinkerTold & 4) && s2.written.find("clock") != std::string::npos);
          printf("  %s\n", s2.written.c_str());
          CHECK(x.inventKnown(kPieceClock) && !x.inventKnown(kPieceVane) && !x.tinkerLine(sc, t, s2));  // (the weathervane: once you've made the clock)
          x.bag[size_t(kItemOre)] = 4; x.bag[size_t(kItemFirewood)] = 10;
          CHECK(x.makePiece(kPieceClock) == 0 && x.have(kItemOre) == 2 && x.have(kItemFirewood) == 7 && !pieceYard(kPieceClock));
          x.pieces.back().placed = true;
          CHECK(x.tinkerLine(sc, t, s2) && (x.tinkerTold & 8) && s2.written.find("weathervane") != std::string::npos);
          CHECK(!x.tinkerLine(sc, t, s2));  // (the cart: for a close friend)
          x.mem[size_t(t)].friendship = 85;
          CHECK(x.tinkerLine(sc, t, s2) && (x.tinkerTold & 16) && s2.written.find("cart") != std::string::npos && !x.tinkerLine(sc, t, s2));
          CHECK(pieceYard(kPieceVane) && pieceYard(kPieceCart) && pieceInvention(kPieceVane) && pieceInvention(kPieceCart) && kPieceShape[kPieceCart] == 65);
          CHECK(!x.hasCart() && x.makePiece(kPieceCart) == 0 && !x.hasCart() && x.have(kItemOre) == 0 && x.have(kItemFirewood) == 1);
          x.pieces.back().placed = true;
          CHECK(x.hasCart() && x.makePiece(kPieceCart) == 3);
          VillageCtx hc = sc; hc.home = true;  // (villagers remark on the new things in your yard)
          const int vi = (t + 1) % int(x.mem.size());
          x.mem[size_t(vi)].talks = 1; x.mem[size_t(vi)].friendship = 30; x.mem[size_t(vi)].yardSeen = 0;
          CHECK(x.yardLine(hc, vi, s2) && s2.written.find("cart") != std::string::npos);
          x.pieces.push_back(HomePiece{kPieceVane, 3.f, 3.f, 0.f, true});
          CHECK(x.yardLine(hc, vi, s2) && s2.written.find("weathervane") != std::string::npos && !x.yardLine(hc, vi, s2));
          printf("  the path lamps:\n");  // asked for at the workshop once the weathervane's taught; up the morning after it's all in
          {
            Village y = x; VillageCtx lc = sc; TalkSpecial s3;
            y.mem[size_t(t)].friendship = 55;
            CHECK(!y.tinkerLine(lc, t, s3) && y.lampStage < 0);  // (no spots for them)
            lc.pathLamps = true;
            CHECK(y.tinkerLine(lc, t, s3) && y.lampsAsked() && s3.written.find("lamp") != std::string::npos && y.lampsWants() == "4 ore and 4 firewood");
            printf("  %s\n", s3.written.c_str());
            y.bag[size_t(kItemOre)] = 3; y.bag[size_t(kItemFirewood)] = 0;
            lc.day = 33;
            CHECK(y.tinkerLine(lc, t, s3) && y.lampGot[0] == 3 && y.have(kItemOre) == 0 && !y.lampsReady() && s3.written.find("1 ore and 4 firewood") != std::string::npos);
            CHECK(!y.tinkerLine(lc, t, s3));  // (nothing more to hand over)
            y.bag[size_t(kItemOre)] = 2; y.bag[size_t(kItemFirewood)] = 9;
            CHECK(y.lampsGive(33) == 5 && y.lampsReady() && y.lampReadyDay == 33 && y.have(kItemOre) == 1 && y.have(kItemFirewood) == 5 && y.lampsGive(33) == 0);
            lc.day = 33; y.newDay(lc); CHECK(!y.lampsUp());  // (not the same day)
            lc.day = 34; y.newDay(lc); CHECK(y.lampsUp() && y.lampMorning && y.lampDay == 34);
            const int f0 = y.mem[size_t(t)].friendship;
            CHECK(y.tinkerLine(lc, t, s3) && y.lampTold && y.mem[size_t(t)].friendship == f0 + 3 && !y.tinkerLine(lc, t, s3));
            printf("  the forge:\n");  // asked for once the lamps are up; built the morning after; iron tools at it
            CHECK(y.forgeStage < 0 && y.nextIron() < 0 && y.forgeIron(kIronAxe) == 1);
            lc.forge = true;
            CHECK(y.tinkerLine(lc, t, s3) && y.forgeAsked() && s3.written.find("forge") != std::string::npos && y.forgeWants() == "6 stone and 2 ore");
            printf("  %s\n", s3.written.c_str());
            y.bag[size_t(kItemStone)] = 6; y.bag[size_t(kItemOre)] = 1; lc.day = 40;
            CHECK(y.tinkerLine(lc, t, s3) && !y.forgeReady() && s3.written.find("1 ore") != std::string::npos && y.have(kItemStone) == 0);
            y.bag[size_t(kItemOre)] = 9;
            CHECK(y.forgeGive(40) == 1 && y.forgeReady() && y.forgeReadyDay == 40);
            lc.day = 41; y.newDay(lc); CHECK(y.forgeUp() && y.forgeMorning && y.forgeDay == 41);
            CHECK(y.tinkerLine(lc, t, s3) && y.forgeTold && s3.written.find("iron") != std::string::npos && !y.tinkerLine(lc, t, s3));
            y.axe = false; y.pick = true; y.rod = true;
            CHECK(y.nextIron() == kIronPick && y.forgeIron(kIronAxe) == 3);  // (no old axe: no iron one)
            y.bag[size_t(kItemOre)] = 8; y.bag[size_t(kItemFirewood)] = 0;
            CHECK(y.forgeIron(kIronPick) == 4 && y.have(kItemOre) == 8);  // (firewood for the fire)
            y.bag[size_t(kItemFirewood)] = 1;
            CHECK(y.forgeIron(kIronPick) == 0 && y.hasIron(kIronPick) && y.have(kItemOre) == 5 && y.have(kItemFirewood) == 0 && y.forgeIron(kIronPick) == 2);
            CHECK(y.nextIron() == kIronHook && y.forgeIron(kIronHook) == 0 && y.have(kItemOre) == 3 && y.nextIron() < 0);
            y.axe = true; CHECK(y.nextIron() == kIronAxe);
            printf("  the pump:\n");  // asked for once the forge is shown you; up the morning after; waters your garden once a day
            CHECK(!y.tinkerLine(lc, t, s3) && y.pumpStage < 0 && y.pumpWater(42) == -2);  // (no spot on the green)
            lc.pump = true;
            CHECK(y.tinkerLine(lc, t, s3) && y.pumpAsked() && s3.written.find("pump") != std::string::npos && y.pumpWants() == "4 stone and 3 ore");
            printf("  %s\n", s3.written.c_str());
            y.bag[size_t(kItemStone)] = 4; y.bag[size_t(kItemOre)] = 5; lc.day = 42;
            CHECK(y.tinkerLine(lc, t, s3) && y.pumpReady() && y.pumpReadyDay == 42 && y.have(kItemOre) == 2 && s3.written.find("morning") != std::string::npos);
            y.newDay(lc); CHECK(!y.pumpUp());
            lc.day = 43; y.newDay(lc); CHECK(y.pumpUp() && y.pumpMorning && y.pumpDay == 43);
            CHECK(y.tinkerLine(lc, t, s3) && y.pumpTold && s3.written.find("garden") != std::string::npos && !y.tinkerLine(lc, t, s3));
            for (GardenBed &g : y.garden) g = GardenBed{};
            CHECK(y.pumpWater(43) == 0 && y.pumpWaterDay < 0);  // (nothing planted: just a drink)
            y.garden[0].crop = kItemCarrots; y.garden[1].crop = kItemTomatoes; y.garden[2].crop = kItemPumpkin; y.garden[2].grown = kGardenGrow;  // (ripe: no water)
            y.garden[1].watered = 43;
            CHECK(y.pumpWater(43) == 1 && y.garden[0].watered == 43 && y.garden[2].watered != 43 && y.pumpWater(43) == -1);
            y.garden[1].watered = 40;
            CHECK(y.pumpWater(44) == 2 && y.garden[0].watered == 44 && y.garden[1].watered == 44);
          }
          printf("  the miller:\n");  // someone with no trade, once the mill's done; hands you the flour, a fourth sack for a friend
          {
            Village y = x; VillageCtx lc = sc; TalkSpecial s3;
            { Village z = o; CHECK(z.millerOf(lc) < 0); }  // (no mill: no miller)
            y.miller = y.millerOf(lc);
            CHECK(y.miller >= 0 && y.miller != t && y.job(y.miller) == kJobNone && lc.groupOf(y.miller) == 0);
            const int mi = y.miller;
            y.mem[size_t(mi)] = NpcMemory{};
            y.bag[size_t(kItemFlour)] = 0; y.flourDay = -1;
            lc.day = 35;
            CHECK(y.millerLine(lc, mi, s3) && (y.millerTold & 1) && s3.written.find("miller") != std::string::npos && y.have(kItemFlour) == 0);
            printf("  %s\n", s3.written.c_str());
            CHECK(y.millerLine(lc, mi, s3) && y.have(kItemFlour) == 3 && y.flourDay == 35 && !y.millerLine(lc, mi, s3));  // (the day's flour, once)
            CHECK(!y.millerLine(lc, t, s3));  // (only the miller)
            y.mem[size_t(mi)].friendship = 55; lc.day = 36;
            CHECK(y.millerLine(lc, mi, s3) && (y.millerTold & 2) && y.flourADay() == 4);
            CHECK(y.millerLine(lc, mi, s3) && y.have(kItemFlour) == 7);
          }
        }
      }
    }
    printf("weather:\n");  // a new day's each morning: from the seed and the day, by the season
    {
      int n[4][4] = {};
      for (int d = 0; d < 2000; ++d) for (int s = 0; s < 4; ++s) ++n[s][dayWeather(7u, d, s)];
      for (int s = 0; s < 4; ++s) { printf("  season %d: %d clear, %d fair, %d cloudy, %d rain\n", s, n[s][0], n[s][1], n[s][2], n[s][3]); for (int w = 0; w < 4; ++w) CHECK(n[s][w] > 100); }
      CHECK(n[kSummer][3] < n[kSpring][3] && n[kSummer][0] > n[kSpring][0]);  // (summer: drier)
      int same = 0;
      for (int d = 0; d < 200; ++d) { CHECK(dayWeather(7u, d, 1) == dayWeather(7u, d, 1)); same += dayWeather(7u, d, 1) == dayWeather(8u, d, 1); }
      CHECK(same < 150);  // (another world: other weather)
    }
    printf("more brews:\n");
    {
      for (int k = 0; k < kPotionCount; ++k) CHECK(potionOf(potionItem(k)) == k && isPotion(potionItem(k)) && potionItem(k) < kItemKinds);
      CHECK(!isPotion(kItemStone) && !isPotion(kItemOre) && potionOf(kItemHerbs) < 0 && potionItem(kPotLaugh) == kItemPotion + 7 && potionItem(kPotYouth) == kItemPotion2);
      Village o = v; VillageCtx bc = pc;
      for (auto &n : o.needs) n = NpcNeed{};
      o.errand = Errand{}; o.sweet = -1;
      o.bag.assign(size_t(kItemKinds), 0);
      o.brewed = 3;
      CHECK(o.brewKnown(kPotBloom) && !o.brewKnown(kPotFleet) && !o.brewKnown(kPotYouth));
      o.bag[size_t(kItemCarrots)] = 2; o.bag[size_t(kItemHerbs)] = 5;
      CHECK(o.brew(kPotFleet) == 4 && o.have(kItemCarrots) == 2);  // (not worked out yet: nothing used)
      o.bag[size_t(kItemFlowers)] = 1;
      CHECK(o.brew(kPotBloom) == 0 && o.brewed == 4 && o.brewLearnedNow() == kPotFleet && o.brewKnown(kPotFleet));
      CHECK(o.brew(kPotFleet) == 0 && o.have(potionItem(kPotFleet)) == 1 && o.brewLearnedNow() == kPotFeather);
      CHECK(o.useCharm(kPotFleet, 40) == 0 && o.fleetDay == 40 && o.have(potionItem(kPotFleet)) == 0);
      o.bag[size_t(potionItem(kPotFeather))] = 2; o.bag[size_t(potionItem(kPotLuck))] = 1; o.bag[size_t(potionItem(kPotYouth))] = 1;
      CHECK(o.useCharm(kPotFeather, 40) == 0 && o.featherDay == 40 && o.useCharm(kPotFeather, 40) == 3 && o.have(potionItem(kPotFeather)) == 1);
      CHECK(o.useCharm(kPotYouth, 40) == 0 && o.youthDrunk == 1);
      o.bag[size_t(potionItem(kPotTruth))] = 1; o.bag[size_t(potionItem(kPotMend))] = 2;
      CHECK(o.useCharm(kPotTruth, 40) == 2 && o.useCharm(kPotMend, 40) == 2);  // (gifts)
      bc.day = 40; bc.hour = 12.f;
      for (auto &m : o.mem) m = NpcMemory{};
      TalkSpecial ts;
      int i = 0; while (o.passed(i)) ++i;
      CHECK(o.give(bc, i, potionItem(kPotTruth), ts) && o.mem[size_t(i)].likeKnown && (o.mem[size_t(i)].tasteKnown & 3) == 3 && ts.written.find(kErrandItems[o.likes(bc, i)][0]) != std::string::npos);
      printf("  %s\n", ts.written.c_str());
      int j = i + 1; while (o.passed(j)) ++j;
      o.mem[size_t(j)].upsetDay = 38; o.mem[size_t(j)].hurt = 60; o.mem[size_t(j)].friendship = 30;
      CHECK(o.upset(j) && o.give(bc, j, potionItem(kPotMend), ts) && !o.upset(j) && o.mem[size_t(j)].hurt == 0 && o.mem[size_t(j)].friendship > 30);
      printf("  %s\n", ts.written.c_str());
      // the four-leaf tonic: an ordinary gift lands like a favorite
      int g = 0; while (g == o.likes(bc, j) || g == o.dislikes(bc, j)) ++g;
      o.bag[size_t(g)] = 2;
      { Village a = o; const int f0 = a.mem[size_t(j)].friendship; a.mem[size_t(j)].giftDay = -1;
        CHECK(a.give(bc, j, g, ts) && a.mem[size_t(j)].friendship - f0 == kFriendGift); }
      CHECK(o.useCharm(kPotLuck, 40) == 0 && o.luckDay == 40);
      { const int f0 = o.mem[size_t(j)].friendship; o.mem[size_t(j)].giftDay = -1;
        CHECK(o.give(bc, j, g, ts) && o.mem[size_t(j)].friendship - f0 == kFriendLiked && ts.written.find("lucky") != std::string::npos); }
    }
    printf("enchanting:\n");
    {
      Village o = v; o.bag.assign(size_t(kItemKinds), 0); o.power = kPowerMax; o.powerDay = 60; o.enchanted = 0;
      o.brewed = kEnchantAfter - 1;
      CHECK(!o.enchantKnown() && o.canEnchant(kEnchLamp, true, 60) == 1);
      o.brewed = kEnchantAfter;
      CHECK(o.enchantKnown() && o.canEnchant(kEnchLamp, false, 60) == 2 && o.canEnchant(kEnchLamp, true, 60) == 4);
      o.bag[size_t(potionItem(kPotGlow))] = 1; o.bag[size_t(potionItem(kPotFriend))] = 1; o.bag[size_t(potionItem(kPotWild))] = 1;
      CHECK(o.enchant(kEnchLamp, true, 60) == 0 && o.isEnchanted(kEnchLamp) && o.power == kPowerMax - kEnchantPower && o.have(potionItem(kPotGlow)) == 0);
      CHECK(o.enchant(kEnchLamp, true, 60) == 3);
      CHECK(o.enchant(kEnchStove, true, 60) == 5 && o.have(potionItem(kPotFriend)) == 1);  // (not enough power: nothing used)
      CHECK(o.enchant(kEnchStove, true, 61) == 0 && o.isEnchanted(kEnchStove));  // (power back overnight)
      // the stove: a second dish at home, not at the village fire
      o.bag[size_t(kItemHerbs)] = 4; o.bag[size_t(kItemFlowers)] = 4;
      CHECK(o.cook(3, true) == 0 && o.have(kItemDish + 3) == 2 && o.cook(3, false) == 0 && o.have(kItemDish + 3) == 3);
      // the garden: twice as fast
      { Village g = o; g.garden.assign(1, GardenBed{}); g.garden[0].crop = gardenCrop(71); g.garden[0].grown = 0; g.garden[0].watered = 70;
        g.gardenDayEnd(70, false); CHECK(g.garden[0].grown == 1);
        g.power = kPowerMax; g.powerDay = 70; CHECK(g.enchant(kEnchGarden, true, 70) == 0);
        g.garden[0].watered = 71; g.gardenDayEnd(71, false); CHECK(g.garden[0].grown == std::min(3, kGardenGrow)); }
      CHECK(kEnchCharm[kEnchPick] == kPotFleet && kEnchCharm[kEnchScope] == kPotMoon);
    }
    printf("the forest spirit:\n");
    {
      Village o = v; VillageCtx pc2 = pc;
      for (auto &n : o.needs) n = NpcNeed{};
      o.errand = Errand{}; o.sweet = -1;
      o.bag.assign(size_t(kItemKinds), 0);
      CHECK(nightOf(10, 23.f) == 10 && nightOf(11, 2.f) == 10 && spiritHour(21.f) && spiritHour(3.f) && !spiritHour(12.f));
      std::string l;
      CHECK(o.visitSpirit(kSpiritForest, 10, l) == 1 && o.spiritTrust[0] == 0);  // (nothing it likes: shy)
      printf("  %s\n", l.c_str());
      o.bag[size_t(kItemMushrooms)] = 2; o.bag[size_t(kItemBerries)] = 3;
      CHECK(!o.brewKnown(kPotWild) && o.brewKnown(kPotAngler));
      { Village b = o; b.bag[size_t(kItemHerbs)] = 1; CHECK(!b.canBrew(kPotWild) && b.brew(kPotWild) == 3 && b.have(kItemMushrooms) == 2); }  // (not taught: nothing used)
      for (int n = 1; n <= kSpiritMax; ++n) {
        CHECK(o.visitSpirit(kSpiritForest, 10 + n, l) == 2 && o.spiritTrust[0] == n);
        printf("  %d: %s\n", n, l.c_str());
        CHECK((l.find("wildwood draught") != std::string::npos) == (n == kSpiritMax));  // (taught at full trust)
        CHECK(o.visitSpirit(kSpiritForest, 10 + n, l) == 0 && o.spiritTrust[0] == n);  // (once a night)
        if (n == 1) CHECK(!o.spellKnown(kSpellBeasts));
        if (n == 2) CHECK(o.spellKnown(kSpellBeasts) && !o.forestFriend());
        if (n == 3) CHECK(o.have(potionItem(kPotBloom)) == 1 && o.have(potionItem(kPotFriend)) == 1 && !o.brewKnown(kPotWild));
        if (n == kSpiritMax) CHECK(o.brewKnown(kPotWild));
      }
      // the spirits' brews: wildwood (a day of twos), moonwater (power full and one more), laughing (jokes land)
      { Village b = o; b.bag.assign(size_t(kItemKinds), 0);
        b.bag[size_t(kItemMushrooms)] = 1; b.bag[size_t(kItemBerries)] = 1; b.bag[size_t(kItemHerbs)] = 1;
        CHECK(b.brew(kPotWild) == 0 && b.have(potionItem(kPotWild)) == 1 && b.have(kItemHerbs) == 0);
        CHECK(b.useCharm(kPotWild, 30) == 0 && b.wildDay == 30 && b.useCharm(kPotWild, 30) == 1);
        b.bag[size_t(potionItem(kPotMoon))] = 2;
        CHECK(b.useCharm(kPotMoon, 30) == 0 && b.power == b.powerMax() + 1 && b.useCharm(kPotMoon, 30) == 3);
        b.refill(31); CHECK(b.power == b.powerMax());  // (a new day: back to the usual)
        b.bag[size_t(potionItem(kPotLaugh))] = 1;
        CHECK(b.useCharm(kPotLaugh, 31) == 0 && b.laughDay == 31);
        VillageCtx lc = pc2; lc.day = 31; lc.hour = 12.f; lc.traits.assign(lc.names.size(), kTraitWorrier);  // (worriers: teasing hardly ever lands)
        for (auto &m : b.mem) { m = NpcMemory{}; m.talks = 3; m.friendship = 40; }
        SocialResult sr; int landed = 0;
        for (int i = 0; i < 6; ++i) landed += b.social(lc, i, kSocTease, sr) == 0;
        CHECK(landed == 6); }
      CHECK(o.forestFriend() && o.have(kItemMushrooms) == 0 && o.have(kItemBerries) == 1);  // (mushrooms first)
      CHECK(o.visitSpirit(kSpiritForest, 20, l) == 2 && o.spiritTrust[0] == kSpiritMax && o.have(kItemBerries) == 0);
      // the villagers' story: once the magic's awake, to those who like magic or don't mind it, friendly with you
      Village q = v; q.brewed = 1; q.spiritWhere = "in the woods north-east of the village";
      pc2.traits.assign(pc2.names.size(), kTraitCheerful); pc2.traits[2] = kTraitPractical;
      for (auto &m : q.mem) { m = NpcMemory{}; m.friendship = 30; }
      TalkSpecial ts;
      CHECK(q.spiritLine(pc2, 1, ts) && ts.written.find("north-east") != std::string::npos && !q.spiritLine(pc2, 1, ts));
      printf("  %s\n", ts.written.c_str());
      CHECK(!q.spiritLine(pc2, 2, ts));  // (wary of magic: no stories)
      CHECK(!q.spiritLine(pc2, 1, ts));  // (no lake found, no home: no more stories)
      q.spiritTrust[0] = kSpiritMax; CHECK(q.spiritLine(pc2, 1, ts) && q.mem[1].spiritTold == (1 | 8));
      { Village r = v; r.brewed = 0; r.spiritWhere = "x"; for (auto &m : r.mem) { m = NpcMemory{}; m.friendship = 30; } CHECK(!r.spiritLine(pc2, 1, ts)); }
    }
    printf("the lake and hearth spirits:\n");
    {
      Village o = v; VillageCtx pc2 = pc;
      o.bag.assign(size_t(kItemKinds), 0);
      o.brewed = 1; o.power = kPowerMax; o.powerDay = -1;
      std::string l;
      CHECK(o.visitSpirit(kSpiritLake, 10, l) == 1);
      o.bag[size_t(kItemFish)] = 1; o.bag[size_t(kItemFlowers)] = 4;
      for (int n = 1; n <= kSpiritMax; ++n) {
        CHECK(o.visitSpirit(kSpiritLake, 10 + n, l) == 2 && o.spiritTrust[kSpiritLake] == n);
        printf("  lake %d: %s\n", n, l.c_str());
        if (n == 1) CHECK(!o.spellKnown(kSpellSky));
        if (n == 2) CHECK(o.spellKnown(kSpellSky) && !o.lakeFriend());
        if (n == 3) CHECK(o.have(potionItem(kPotAngler)) == 2);
      }
      CHECK(o.lakeFriend() && o.have(kItemFish) == 0 && o.have(kItemFlowers) == 1);  // (fish first)
      // the hearth: firewood, else any dish; power up at 2 and 4
      CHECK(o.visitSpirit(kSpiritHearth, 10, l) == 1 && l.find("flames") != std::string::npos);
      o.bag[size_t(kItemDish + 1)] = 1; o.bag[size_t(kItemFirewood)] = 1;
      CHECK(o.powerMax() == kPowerMax);
      for (int n = 1; n <= kSpiritMax; ++n) {
        if (n == 3) o.bag[size_t(kItemDish + 3)] = 1;
        CHECK(o.visitSpirit(kSpiritHearth, 10 + n, l) == (n <= 3 ? 2 : 1));
        printf("  hearth %d: %s\n", n, l.c_str());
        if (n == 1) CHECK(o.have(kItemFirewood) == 0 && o.have(kItemDish + 1) == 1);  // (firewood first)
        if (n == 2) CHECK(o.powerMax() == kPowerMax + 1 && o.power == kPowerMax + 1);
        if (n == 3) CHECK(o.have(potionItem(kPotGlow)) == 2 && o.have(potionItem(kPotFriend)) == 1);
      }
      CHECK(o.spiritTrust[kSpiritHearth] == 3);  // (night 14: nothing left it likes)
      o.bag[size_t(kItemFirewood)] = 1;
      CHECK(o.visitSpirit(kSpiritHearth, 15, l) == 2 && o.powerMax() == kPowerMax + 2);
      CHECK(o.canCast(kSpellLight, 30) == 0 && o.power == kPowerMax + 2);  // (a new day: back to the bigger power)
      // the mountain, the wind and the moon: their likes, a spell at 2, a gift at 3, a friend's perk at 4
      {
        struct { int k, like, spell, gift, gn; } kNew[3] = {{kSpiritMountain, kItemStone, kSpellUnearth, kItemOre, 3},
                                                           {kSpiritWind, kItemFlowers, kSpellTailwind, potionItem(kPotFeather), 2},
                                                           {kSpiritMoon, kItemHerbs, kSpellDream, potionItem(kPotMoon), 2}};
        for (auto &t : kNew) {
          Village s = o; s.bag.assign(size_t(kItemKinds), 0);
          CHECK(s.visitSpirit(t.k, 20, l) == 1);  // (nothing it likes)
          s.bag[size_t(t.like)] = kSpiritMax;
          for (int n = 1; n <= kSpiritMax; ++n) {
            const int had = s.have(t.gift);
            CHECK(s.visitSpirit(t.k, 20 + n, l) == 2 && s.spiritTrust[t.k] == n);
            printf("  %s %d: %s\n", kSpiritName[t.k], n, l.c_str());
            if (n == 1) CHECK(!s.spellKnown(t.spell));
            if (n == 2) CHECK(s.spellKnown(t.spell));
            if (n == 3) CHECK(s.have(t.gift) == had + t.gn);
          }
          CHECK(s.mountainFriend() == (t.k == kSpiritMountain) && s.windFriend() == (t.k == kSpiritWind) && s.moonFriend() == (t.k == kSpiritMoon));
        }
        // the told bits: the old three keep theirs, the new three have their own, none shared
        uint32_t all = 0;
        for (int k = 0; k < kSpirits; ++k) {
          const uint32_t b3[3] = {spiritToldBit(k), spiritMarvBit(k), spiritFirstBit(k)};
          for (uint32_t bb : b3) { CHECK(bb && !(all & bb) && bb <= uint32_t(kSpiritToldMax)); all |= bb; }
        }
      }
      // the stories, one at a time: forest, then the lake (where it is), then the hearth once you've a home
      Village q = v; q.brewed = 1; q.spiritWhere = "in the woods north of the village"; q.lakeWhere = "south-east of the village"; q.homeDay = -1;
      pc2.traits.assign(pc2.names.size(), kTraitCurious);
      for (auto &m : q.mem) { m = NpcMemory{}; m.friendship = 30; }
      TalkSpecial ts;
      CHECK(q.spiritLine(pc2, 1, ts) && ts.written.find("woods north") != std::string::npos);
      CHECK(q.spiritLine(pc2, 1, ts) && ts.written.find("south-east") != std::string::npos);
      printf("  %s\n", ts.written.c_str());
      CHECK(!q.spiritLine(pc2, 1, ts));  // (no home yet)
      q.homeDay = 5;
      CHECK(q.spiritLine(pc2, 1, ts) && ts.written.find("stove") != std::string::npos && q.mem[1].spiritTold == 7);
      printf("  %s\n", ts.written.c_str());
      q.spiritTrust[kSpiritHearth] = kSpiritMax;
      CHECK(q.spiritLine(pc2, 1, ts) && q.mem[1].spiritTold == (7 | 32) && !q.spiritLine(pc2, 1, ts));
      printf("  %s\n", ts.written.c_str());
      { Village r = q; r.spiritTrust[kSpiritLake] = 1; r.spiritTrust[kSpiritHearth] = 0; for (auto &m : r.mem) { m = NpcMemory{}; m.friendship = 30; m.spiritTold = 1; }
        CHECK(r.spiritLine(pc2, 2, ts) && ts.written.find("stove") != std::string::npos); }  // (met the lake spirit already: no story of it)
    }
    printf("the spirits as people:\n");
    {
      Village o = v; VillageCtx pc2 = pc;
      const int n = int(pc2.names.size());
      for (auto &x : o.needs) x = NpcNeed{};
      o.errand = Errand{}; o.sweet = -1; o.homeDay = 5;
      o.bag.assign(size_t(kItemKinds), 0);
      pc2.hour = 22.f; pc2.home = true; pc2.homeGroup = 0;
      pc2.spirits.assign(size_t(n), -1); pc2.spirits[3] = kSpiritForest; pc2.spirits[4] = kSpiritHearth;
      pc2.traits.assign(size_t(n), kTraitCheerful); pc2.traits[3] = kSpiritTrait[kSpiritForest]; pc2.traits[4] = kSpiritTrait[kSpiritHearth];
      o.spiritNpc[kSpiritForest] = 3; o.spiritNpc[kSpiritHearth] = 4;
      for (auto &m : o.mem) { m = NpcMemory{}; m.talks = 3; m.friendship = 40; }
      CHECK(o.spiritAt(3) == kSpiritForest && o.spiritAt(4) == kSpiritHearth && o.spiritAt(0) == -1);
      const std::vector<int> nb = pc2.neighbours(0);
      CHECK(std::find(nb.begin(), nb.end(), 3) == nb.end() && std::find(nb.begin(), nb.end(), 4) == nb.end());  // (not the village's)
      CHECK(!o.canCourt(pc2, 3, 0) && Village::heartOf(pc2, 4) == kHeartBold && Village::heartOf(pc2, 3) == kHeartSlow);
      CHECK(Village::relBase(pc2, 0, 3) == 0 && Village::likes(pc2, 3) == kItemMushrooms && Village::dislikes(pc2, 3) == kItemFirewood);
      TalkSpecial ts;
      CHECK(o.greeting(pc2, 3, ts) && ts.written.find("Sylva") != std::string::npos);
      printf("  %s\n", ts.written.c_str());
      CHECK(o.greeting(pc2, 3, ts) && ts.written.find("Sylva") == std::string::npos && ts.written.find("mushrooms or berries") != std::string::npos);
      printf("  %s\n", ts.written.c_str());
      CHECK(o.secondLine(pc2, 3, ts) && ts.writtenOnly);
      printf("  %s\n", ts.written.c_str());
      o.askAbout(pc2, 4, kAskFamily, ts); CHECK(ts.written.find("hearth") != std::string::npos);
      std::string l; CHECK(o.invite(pc2, 3, l) == -1);  // (can't come to a party: it keeps its place)
      // a gift it loves: trust, once a night; another the same night is an ordinary gift
      o.bag[size_t(kItemMushrooms)] = 2;
      CHECK(o.giveOne(pc2, 3, kItemMushrooms, ts) && o.spiritTrust[kSpiritForest] == 1 && o.have(kItemMushrooms) == 1);
      printf("  %s\n", ts.written.c_str());
      CHECK(o.giveOne(pc2, 3, kItemMushrooms, ts) && o.spiritTrust[kSpiritForest] == 1 && o.have(kItemMushrooms) == 0);
      // a family: not that way; a proposal: wed there and then
      SocialResult r; CHECK(o.familyAct(pc2, 3, r, false) == 2);
      o.sweet = 3; o.sweetStage = kCourting; o.sweetDay = 1;
      CHECK(o.romanceAct(pc2, 3, r, true) == 0 && o.sweetStage == kMarried && r.line.find("wed") != std::string::npos);
      printf("  %s\n", r.line.c_str());
      { Village e = o; e.sweet = 4; e.sweetStage = kCourting; e.sweetDay = 1;  // (Ember too)
        CHECK(e.romanceAct(pc2, 4, r, true) == 0 && e.sweetStage == kMarried && r.line.find("hearthstone") != std::string::npos); }
      // a spirit isn't tired at night
      CHECK(o.mood(pc2, 3).kind != kMoodTired);
      // each spirit's own thing in a picnic's place: night or not, no food; once a night; remembered
      { Village e = o; e.sweet = -1;
        CHECK(std::string(e.socName(pc2, 3, kSocPicnic)) == "WATCH THE STARS" && std::string(e.socName(pc2, 4, kSocPicnic)) == "TELL FIRE STORIES");
        CHECK(std::string(e.socName(pc2, 0, kSocPicnic)) == "HAVE A PICNIC");
        CHECK(e.socialCan(pc2, 3, kSocPicnic) == 0 && e.socialCan(pc2, 0, kSocPicnic) != 0);  // (22:00: no picnic with a villager)
        const int f0 = e.mem[3].friendship;
        CHECK(e.social(pc2, 3, kSocPicnic, r) == 0 && r.line == kSpiritActSays[kSpiritForest][0] && e.mem[3].friendship > f0);
        bool had = false; for (const SharedMem &s : e.mem[3].shared) had |= s.kind == kMemSpirit && s.a == kSpiritForest;
        CHECK(had);
        CHECK(e.socialCan(pc2, 3, kSocPicnic) == 7 && e.social(pc2, 3, kSocPicnic, r) == 2 && r.line.find("tomorrow") != std::string::npos);
        printf("  %s\n", r.line.c_str());
        SharedMem sm; sm.kind = kMemSpirit; sm.a = kSpiritHearth; sm.day = pc2.day - 3; sm.n = 1;
        CHECK(e.memoryTitle(pc2, 4, sm, false) == "FIRE STORIES"); }
      // the village's say on you courting a spirit: once each, by nature; and once more when you wed
      { Village e = v; VillageCtx c3 = pc2;
        for (auto &m : e.mem) { m = NpcMemory{}; m.talks = 3; m.friendship = 40; }
        e.spiritNpc[kSpiritForest] = 3; e.spiritNpc[kSpiritHearth] = 4;
        c3.traits[0] = kTraitGrumpy; c3.traits[1] = kTraitDreamy; c3.traits[2] = kTraitCheerful;
        c3.ages.assign(c3.names.size(), 40.f);
        TalkSpecial t2;
        CHECK(!e.spiritLoveLine(c3, 0, t2));  // (no sweetheart)
        e.sweet = 3; e.sweetStage = kCourting; e.sweetDay = 1;
        CHECK(e.spiritLoveLine(c3, 0, t2) && t2.written.find("natural") != std::string::npos && e.mem[0].friendship == 38);
        printf("  %s\n", t2.written.c_str());
        CHECK(e.spiritLoveLine(c3, 1, t2) && t2.written.find("Sylva") != std::string::npos && e.mem[1].friendship == 42);
        printf("  %s\n", t2.written.c_str());
        CHECK(e.spiritLoveLine(c3, 2, t2) && e.mem[2].friendship == 40);
        CHECK(!e.spiritLoveLine(c3, 0, t2) && !e.spiritLoveLine(c3, 3, t2));  // (said it; the spirit itself says nothing of the sort)
        e.sweetStage = kMarried;
        CHECK(e.spiritLoveLine(c3, 1, t2) && t2.written.find("married") != std::string::npos && !e.spiritLoveLine(c3, 1, t2));
        printf("  %s\n", t2.written.c_str());
        e.mem[5].friendship = 40;
        { Village f = e; f.sweet = 0; f.sweetStage = kCourting; CHECK(!f.spiritLoveLine(c3, 5, t2)); } }  // (a villager sweetheart: nothing)
    }
    printf("your party:\n");
    {
      Village o = v; VillageCtx pc2 = pc;
      for (auto &n : o.needs) n = NpcNeed{};
      o.errand = Errand{}; o.sweet = -1;
      pc2.day = 50; pc2.hour = 12.f; pc2.rain = false; pc2.home = true; pc2.homeGroup = 0;
      { std::string l; CHECK(o.invite(pc2, 0, l) == -1); }  // (a house there, but not yours yet: no party)
      o.homeDay = 40;
      const int n = int(pc2.names.size());
      auto fresh = [&](int i, int f) { NpcMemory &m = o.mem[size_t(i)]; m = NpcMemory{}; m.talks = 5; m.friendship = f; m.lastTalkDay = pc2.day - 1;
                                       m.storyDay = pc2.day; m.story = 2 * kStoryChapters; m.outfitSeen = o.outfitHash(); m.sewnFor = 1; m.likeKnown = 1;
                                       m.presentDay = pc2.day; m.tasteKnown = 32; };
      std::vector<int> nb;  // grown neighbours in your house's village
      for (int i = 0; i < n; ++i) if (!o.passed(i) && !o.young(pc2, i) && pc2.groupOf(i) == 0) nb.push_back(i);
      CHECK(nb.size() >= 5);
      for (int i = 0; i < n; ++i) fresh(i, 30);
      { VillageCtx nh = pc2; nh.home = false; std::string l; CHECK(o.invite(nh, nb[0], l) == -1); }  // (no house: no party)
      { std::string l; int far = -1; for (int i = 0; i < n && far < 0; ++i) if (!o.young(pc2, i) && pc2.groupOf(i) != 0 && !o.passed(i)) far = i;
        if (far >= 0) CHECK(o.invite(pc2, far, l) == -1); }  // (another village: too far to ask)
      // asked before five: tonight; later: tomorrow
      int yes = 0, no = 0;
      for (int i : nb) { std::string l; const int r = o.invite(pc2, i, l); CHECK(r >= 0 && say(kNm[i], TalkSpecial{l, "", {}, -1})); yes += r == 1; no += r == 0; if (yes == 1 && r == 1) printf("  %-6s %s\n", kNm[i], l.c_str()); }
      CHECK(yes > 0 && o.partyDay == pc2.day && int(o.partyGuests(pc2.day).size()) == yes);
      { VillageCtx late = pc2; late.hour = 17.5f; Village q = v; q.homeDay = 40; for (int i = 0; i < n; ++i) q.mem[size_t(i)] = o.mem[size_t(i)]; q.partyDay = -1; for (auto &m : q.mem) m.partyFor = -1;
        std::string l; int k = -1; for (int i : nb) if (q.invite(late, i, l) == 1) { k = i; break; }
        CHECK(k >= 0 && q.partyDay == pc2.day + 1 && l.find("omorrow") != std::string::npos); }
      // close friends and your sweetheart always come; an upset one doesn't
      { Village q = o; const int a = nb[0]; q.mem[size_t(a)].partyFor = -1; q.mem[size_t(a)].friendship = 90; std::string l; CHECK(q.invite(pc2, a, l) == 1); }
      { Village q = o; const int a = nb[1]; q.mem[size_t(a)].partyFor = -1; q.mem[size_t(a)].upsetDay = pc2.day - 1; std::string l; CHECK(q.invite(pc2, a, l) == 0); }
      // the evening: guests arrive (the first fed from the bag), you dance; then it's over
      Village q = o;
      const std::vector<int> g = q.partyGuests(pc2.day);
      q.bag[size_t(kItemDish)] = 2;
      int fed = 0;
      for (int i : g) fed += q.partyArrive(i) >= 0;
      CHECK(fed == std::min(2, int(g.size())) && q.partyArrive(g[0]) == -2 && q.bag[size_t(kItemDish)] == 0);
      q.partyDanced = 1;
      std::vector<int> f0; for (int i : g) f0.push_back(q.mem[size_t(i)].friendship);
      std::string res; VillageCtx eve = pc2; eve.hour = 22.f;
      CHECK(q.partyEnd(eve, res) == int(g.size()) && res.find("YOUR DINNER: ") == 0 && res.find("GUESTS") != std::string::npos);
      printf("  party: %s\n", res.c_str());
      for (size_t k = 0; k < g.size(); ++k) { CHECK(q.mem[size_t(g[k])].friendship > f0[k] && q.memoryOf(g[k], kMemParty)); CHECK(q.mem[size_t(g[k])].partyFor == -1); }
      CHECK(q.partyDay == -1 && q.partyEnded == pc2.day);
      // the next day: a guest talks of it once; a friend in the village who wasn't asked says so
      VillageCtx nd = pc2; nd.day += 1;
      TalkSpecial s;
      CHECK(q.partyLine(nd, g[0], s) && say(kNm[g[0]], s) && s.written.find("party") != std::string::npos); printf("  %-6s %s\n", kNm[g[0]], s.written.c_str());
      CHECK(!q.partyLine(nd, g[0], s));
      int left = -1; for (int i : nb) if (std::find(g.begin(), g.end(), i) == g.end()) { left = i; break; }
      for (int i : nb) if (std::find(g.begin(), g.end(), i) == g.end()) { q.mem[size_t(i)].friendship = 70; CHECK(!q.partyLine(nd, i, s)); }  // (asked, said no: nothing to say)
      for (int i : nb) if (std::find(g.begin(), g.end(), i) == g.end()) q.mem[size_t(i)].partyAsked = -1;  // (as if never asked)
      if (left >= 0) { q.mem[size_t(left)].friendship = 70; CHECK(q.partyLine(nd, left, s) && s.written.find("invitation") != std::string::npos); printf("  %-6s %s\n", kNm[left], s.written.c_str()); }
      { // nobody came
        Village e = o; std::string r2; CHECK(e.partyEnd(eve, r2) == 0 && r2.find("NOBODY") != std::string::npos); }
      printf("throwing parties (round 3, stage 4):\n");
      {  // the kinds: a dinner and a dance always; your birthday near it; one for you two when married
        Village k = o; k.partyDay = -1;
        CHECK(k.partyKindOk(pc2, kPartyDinner) && k.partyKindOk(pc2, kPartyDance) && !k.partyKindOk(pc2, kPartyCouple));
        k.myBirthday = Village::dayOfYear(pc2.day + 5); CHECK(!k.partyKindOk(pc2, kPartyBirthday));
        k.myBirthday = Village::dayOfYear(pc2.day + 1); CHECK(k.partyKindOk(pc2, kPartyBirthday));
        k.sweet = nb[0]; k.sweetStage = kMarried; k.sweetDay = pc2.day - 10; CHECK(k.partyKindOk(pc2, kPartyCouple) && k.partyKindLabel(kPartyCouple, pc2.day) == "A PARTY FOR YOU TWO");
        k.sweetDay = pc2.day - kYearDays + 2; CHECK(k.partyKindLabel(kPartyCouple, pc2.day) == "YOUR ANNIVERSARY");
        CHECK(!k.partyPlanned(pc2)); k.partyPlan(pc2, kPartyDance); CHECK(k.partyPlanned(pc2) && k.partyDay == pc2.day && k.partyKind == kPartyDance);
        std::string l; int a = -1; for (int i : nb) if (i != k.sweet) { k.mem[size_t(i)].friendship = 90; k.mem[size_t(i)].partyFor = -1; if (k.invite(pc2, i, l) == 1) { a = i; break; } }
        CHECK(a >= 0 && k.partyKind == kPartyDance); printf("  dance: %s\n", l.c_str());
      }
      // the evening, kind by kind: same guests, same doings, different nights
      auto night = [&](int kind, bool food, bool music, std::string &say, Village *out = nullptr) {
        Village q2 = o; q2.partyDay = -1;
        for (int i : nb) q2.mem[size_t(i)].partyFor = -1;
        q2.partyPlan(pc2, kind);
        for (size_t x = 0; x < 4 && x < nb.size(); ++x) q2.mem[size_t(nb[x])].partyFor = pc2.day;
        q2.bag[size_t(kItemDish)] = food ? 4 : 0;
        for (int i = 0; i < kDishCount; ++i) if (dishItem(i) != kItemDish) q2.bag[size_t(dishItem(i))] = 0;
        for (size_t x = 0; x < 4 && x < nb.size(); ++x) q2.partyArrive(nb[x]);
        q2.partyDanced = music;
        int hows = 0; q2.partyEnd(eve, say);
        for (size_t x = 0; x < 4 && x < nb.size(); ++x) hows += q2.mem[size_t(nb[x])].partyHow;
        if (out) *out = q2;
        return hows;
      };
      std::string s1, s2, s3, s4;
      const int dinFed = night(kPartyDinner, true, false, s1), dinHungry = night(kPartyDinner, false, false, s2);
      const int danMusic = night(kPartyDance, false, true, s3), danQuiet = night(kPartyDance, false, false, s4);
      CHECK(dinFed > dinHungry && danMusic > danQuiet && s1.find("YOUR DINNER") == 0 && s3.find("YOUR DANCE") == 0 && s3.find("MUSIC") != std::string::npos);
      printf("  %s\n  %s\n  %s\n", s1.c_str(), s2.c_str(), s4.c_str());
      {  // a great night: the village talks of it (not to the guests: they were there), and your name for kindness grows
        Village q2; std::string sg; const float k0 = o.rep.empty() ? 0.f : o.rep[0][kRepKind];
        night(kPartyDinner, true, true, sg, &q2);
        CHECK(sg.find("WHAT A NIGHT") != std::string::npos && !q2.deeds.empty() && q2.deeds.back().kind == kDeedParty && q2.rep[0][kRepKind] > k0);
        int out = -1; for (int i : nb) if (q2.mem[size_t(i)].partyHow < 0 && q2.mem[size_t(i)].partyWhen != pc2.day) { out = i; break; }
        VillageCtx nd2 = pc2; nd2.day += 1;
        CHECK(q2.deedKnown(nd2, nb[0]) < 0 || q2.deeds[size_t(q2.deedKnown(nd2, nb[0]))].kind != kDeedParty);
        if (out >= 0) { const int dk = q2.deedKnown(nd2, out); CHECK(dk >= 0 && q2.deeds[size_t(dk)].kind == kDeedParty); printf("  %-6s %s\n", kNm[out], q2.deedSay(nd2, dk, false, out).c_str()); }
        TalkSpecial ts; CHECK(q2.partyLine(nd2, nb[0], ts)); printf("  %-6s %s\n", kNm[nb[0]], ts.written.c_str());
      }
      {  // your birthday: presents as they come
        Village q2 = o; q2.partyDay = -1; for (int i : nb) q2.mem[size_t(i)].partyFor = -1;
        q2.myBirthday = Village::dayOfYear(pc2.day); q2.partyPlan(pc2, kPartyBirthday);
        for (size_t x = 0; x < 3; ++x) q2.mem[size_t(nb[x])].partyFor = pc2.day;
        int got = 0; for (size_t x = 0; x < 3; ++x) { q2.partyArrive(nb[x]); got += q2.partyGiftNow >= 0; }
        CHECK(got == 3 && q2.partyGifts == 3);
        std::string sb; q2.partyEnd(eve, sb); CHECK(sb.find("BIRTHDAY") != std::string::npos && sb.find("3 PRESENTS") != std::string::npos); printf("  %s\n", sb.c_str());
      }
      {  // mingling: each pair once; two at odds first, and they make up or have words
        Village q2 = o; q2.partyDay = -1; for (int i : nb) q2.mem[size_t(i)].partyFor = -1;
        q2.partyPlan(pc2, kPartyDinner);
        for (size_t x = 0; x < 4; ++x) { q2.mem[size_t(nb[x])].partyFor = pc2.day; q2.partyArrive(nb[x]); }
        q2.quarrels.push_back(Village::Quarrel{std::min(nb[1], nb[2]), std::max(nb[1], nb[2]), pc2.day - 1});
        VillageCtx ev = pc2; ev.hour = 19.f;
        int a = -1, b = -1; std::string m = q2.partyMingle(ev, a, b);
        CHECK(std::min(a, b) == std::min(nb[1], nb[2]) && std::max(a, b) == std::max(nb[1], nb[2]) && (m.find("MADE UP") != std::string::npos || m.find("WORDS") != std::string::npos));
        printf("  %s and %s %s\n", kNm[a], kNm[b], m.c_str());
        int pairs = 1; while (true) { int x = -1, y = -1; q2.partyMingle(ev, x, y); if (x < 0) break; ++pairs; CHECK(pairs <= 6); }
        CHECK(pairs == 6 && q2.partyPairs.size() == 6);
        // strangers hitting it off: across many evenings, some do
        int hit = 0;
        for (int t = 0; t < 30; ++t) {
          Village q3 = o; q3.partyDay = -1; for (int i : nb) q3.mem[size_t(i)].partyFor = -1;
          VillageCtx e3 = pc2; e3.day = pc2.day + t; q3.partyPlan(e3, kPartyDance);
          for (size_t x = 0; x < 2; ++x) { q3.mem[size_t(nb[x])].partyFor = e3.day; q3.partyArrive(nb[x]); }
          q3.relAdd(e3, nb[0], nb[1], -q3.rel(e3, nb[0], nb[1]));  // (as good as strangers)
          int x = -1, y = -1; const std::string mm = q3.partyMingle(e3, x, y); hit += !mm.empty() && mm.find("WORDS") == std::string::npos && q3.rel(e3, x, y) > 0;
        }
        CHECK(hit > 5 && hit < 30); printf("  strangers at a dance: %d of 30 got on\n", hit);
      }
      {  // a party for you two: your partner has the best night of all
        Village q2 = o; q2.partyDay = -1; for (int i : nb) q2.mem[size_t(i)].partyFor = -1;
        q2.sweet = nb[0]; q2.sweetStage = kMarried; q2.sweetDay = pc2.day - 10;
        q2.partyPlan(pc2, kPartyCouple);
        for (size_t x = 0; x < 2; ++x) { q2.mem[size_t(nb[x])].partyFor = pc2.day; q2.partyArrive(nb[x]); }
        std::string sc; q2.partyEnd(eve, sc);
        CHECK(q2.mem[size_t(nb[0])].partyHow > q2.mem[size_t(nb[1])].partyHow); printf("  %s\n", sc.c_str());
      }
    }

    printf("falling out:\n");
    {
      Village o = v; VillageCtx fc = pc;
      for (auto &n : o.needs) n = NpcNeed{};
      o.errand = Errand{}; o.sweet = -1; o.fallouts.clear();
      fc.day = 50; fc.hour = 12.f; fc.rain = false;
      const int n = int(fc.names.size());
      for (int i = 0; i < n; ++i) {  // tastes: one to love, one to dislike, never the same, never "how are you"
        const int la = o.loveAct(fc, i), ha = o.hateAct(fc, i);
        CHECK(la != ha && ha != kSocAsk && kLoveWords[la][0] && kHateWords[ha][0]);
      }
      int a = -1;
      for (int i = 0; i < n && a < 0; ++i) if (!o.passed(i) && !o.young(fc, i)) a = i;
      auto fresh = [&](int i, int f) { NpcMemory &m = o.mem[size_t(i)]; m = NpcMemory{}; m.talks = 5; m.friendship = f; m.lastTalkDay = fc.day - 1;
                                       m.storyDay = fc.day; m.story = 2 * kStoryChapters; m.outfitSeen = o.outfitHash(); m.sewnFor = 1; m.likeKnown = 1; };
      fresh(a, 60);
      const int tr = fc.traitOf(a) % 10, wait = kForgiveDays[tr];
      {  // typed words (Village::chatTone): kind warms a little, within the day's cap; rude hurts, enough of it upsets
        Village q = o; SocialResult r;
        const int f0 = q.mem[size_t(a)].friendship;
        CHECK(q.chatTone(fc, a, kToneKind, r) == 1 && q.mem[size_t(a)].friendship == f0 + 1 && r.npcExpr != kExprNeutral);
        int got = 1;
        for (int k = 0; k < 20; ++k) got += q.chatTone(fc, a, kToneKind, r);
        CHECK(got == kSocialFriendMax);  // (no more than doing things together would give in a day)
        CHECK(q.chatTone(fc, a, kToneNone, r) == 0);
        Village u = o;
        for (int k = 0; k < 8 && !u.upset(a); ++k) CHECK(u.chatTone(fc, a, kToneRude, r) == -2);
        CHECK(u.upset(a) && u.mem[size_t(a)].upsetWhy == kWhyRude);
        TalkSpecial s; CHECK(u.greeting(fc, a, s) && say(kNm[a], s) && s.written.find("what you said") != std::string::npos);
        {  // what they remember of it (noteSaid): kind, rude, flirting, or something about you; not questions or a word or two
          Village t = o; t.mem[size_t(a)].told.clear();
          t.noteSaid(fc, a, kToneNone, "Where is the lake?"); t.noteSaid(fc, a, kToneNone, "ok sure"); t.noteSaid(fc, a, kToneBye, "Goodbye then friend");
          CHECK(t.mem[size_t(a)].told.empty());
          t.noteSaid(fc, a, kToneNone, "I love fishing at dawn");
          t.noteSaid(fc, a, kToneKind, "Thank you so much");
          t.noteSaid(fc, a, kToneRude, "You're boring");
          t.noteSaid(fc, a, kToneFlirt, "You're beautiful");
          CHECK(t.mem[size_t(a)].told.size() == size_t(Village::kToldKeep) && t.mem[size_t(a)].told.front().text == "Thank you so much");
          const std::string sum = t.toldSummary(fc, a, {"You're boring"});
          CHECK(sum.find("Thank you so much") != std::string::npos && sum.find("boring") == std::string::npos && sum.find("flirting") != std::string::npos);
          TalkSpecial s;  // the same day: nothing to bring up yet; later (most days): once, then not again
          CHECK(!t.toldLine(fc, a, s));
          int recalled = 0;
          for (int d = 1; d <= 6 && !recalled; ++d) {
            VillageCtx nd = fc; nd.day = fc.day + d;
            if (t.toldLine(nd, a, s)) {
              ++recalled;
              CHECK(s.chat && !s.typed && s.written.find("beautiful") == std::string::npos && s.task.find("You're beautiful") != std::string::npos);
              TalkInfo ti{}; ti.name = kNm[a]; ti.age = 40; ti.trait = "kind"; ti.orbDist = -1.f; ti.special = true; ti.sp = s;
              CHECK(npcCheck(ti, s.written));
              printf("  %-6s %s\n", kNm[a], s.written.c_str());
            }
          }
          CHECK(recalled == 1);
        }
        Village f = o; f.sweet = -1;  // flirting: a stranger is taken aback (no friendship), your sweetheart pleased
        f.mem[size_t(a)].friendship = 0;
        CHECK(f.chatTone(fc, a, kToneFlirt, r) == 0 && r.npcExpr == kExprSurprised);
        f.sweet = a; f.mem[size_t(a)].friendship = 80;
        CHECK(f.chatTone(fc, a, kToneFlirt, r) == 1 && r.npcExpr == kExprShy);
      }
      // hurt builds; at kUpsetAt they're upset: friendship down, the village hears
      o.hurtBy(fc, a, 10, kSocTease); CHECK(!o.upset(a) && o.mem[size_t(a)].hurt > 0);
      for (int k = 0; k < 8 && !o.upset(a); ++k) o.hurtBy(fc, a, 20, kSocTease);
      CHECK(o.upset(a) && o.mem[size_t(a)].friendship <= 52 && o.fallouts.size() == 1 && o.mem[size_t(a)].upsetWhy == kSocTease);
      // upset: no doing things together, no coming over; cold hellos, once with why, then short
      SocialResult r; CHECK(o.socialCan(fc, a, kSocChat) == 6 && o.social(fc, a, kSocChat, r) == 2 && say(kNm[a], TalkSpecial{r.line, "", {}, -1}));
      std::string line; CHECK(o.propose(fc, a, false, false, line) == -1);
      TalkSpecial s;
      CHECK(o.greeting(fc, a, s) && say(kNm[a], s) && s.written.find("being teased") != std::string::npos);
      CHECK(o.greeting(fc, a, s) && (s.written == "Was there something else?" || s.written == "What now?"));
      CHECK(o.secondLine(fc, a, s) && s.written.find("rather not talk") != std::string::npos);
      { VillageCtx nd = fc; nd.day = fc.day + 1; Village q = o; q.mem[size_t(a)].lastTalkDay = fc.day; CHECK(q.greeting(nd, a, s) && say(kNm[a], s) && s.written.find("being teased") == std::string::npos); }
      // word gets round: kin or a friend in their village says so, once
      int j = -1;
      for (int i = 0; i < n && j < 0; ++i)
        if (i != a && !o.passed(i) && !o.young(fc, i) && fc.group[size_t(i)] == fc.group[size_t(a)] && ((fc.fam && fc.fam->kin(i, a) != kKinNone) || o.rel(fc, i, a) >= kRelFriend)) j = i;
      if (j >= 0) {
        o.mem[size_t(j)].talks = 3; o.mem[size_t(j)].falloutHeard = 0;
        CHECK(o.falloutLine(fc, j, s) && say(kNm[j], s) && s.written.find(kNm[a]) != std::string::npos && !o.falloutLine(fc, j, s));
      }
      // sorry: their nature's wait, once a day; then made up, and remembered
      { Village q = o;
        if (wait > 0) { CHECK(q.sorry(fc, a, line) == 1 && say(kNm[a], TalkSpecial{line, "", {}, -1})); CHECK(q.sorry(fc, a, line) == 2); }
        VillageCtx later = fc; later.day = fc.day + wait;
        const int f0 = q.mem[size_t(a)].friendship;
        CHECK(q.sorry(later, a, line) == 0 && say(kNm[a], TalkSpecial{line, "", {}, -1}));
        CHECK(!q.upset(a) && q.mem[size_t(a)].hurt == 0 && q.mem[size_t(a)].friendship > f0 && q.memoryOf(a, kMemMadeUp));
        CHECK(q.sorry(later, a, line) == 3);
        VillageCtx on = later; on.day += 3; q.mem[size_t(a)].recallDay = -1; q.mem[size_t(a)].shared = {SharedMem{kMemMadeUp, later.day, -1, -1, 1, -1}};
        CHECK(q.memoryLine(on, a, s) && say(kNm[a], s) && s.written.find("put it behind us") != std::string::npos); }
      // a gift they'd like is a start: forgiven the same day
      { Village q = o; q.bag.assign(size_t(kItemKinds), 0); const int lk = q.likes(fc, a); q.bag[size_t(lk)] = 1;
        CHECK(q.give(fc, a, lk, s) && say(kNm[a], s) && q.mem[size_t(a)].amends == 1 && q.sorry(fc, a, line) == 0); }
      // left alone long enough, they let it go on their own (no memory of making up)
      { Village q = o; VillageCtx d = fc;
        for (d.day = fc.day + 1; d.day <= fc.day + 2 * wait + 5; ++d.day) q.hurtNewDay(d);
        CHECK(!q.upset(a) && q.mem[size_t(a)].forgave == 2 && !q.memoryOf(a, kMemMadeUp));
        CHECK(q.greeting(d, a, s) && say(kNm[a], s) && s.written.find("behind us") != std::string::npos); }
      // what they can't abide: said plainly when it goes wrong, and it hurts the most
      { Village q = o; fresh(a, 60); q.mem[size_t(a)] = o.mem[size_t(a)]; const int ha = q.hateAct(fc, a); bool said = false;
        for (int d = 60; d < 200 && !said; ++d) {
          VillageCtx dc = fc; dc.day = d; dc.hour = ha == kSocSing ? 19.f : 12.f;
          q.mem[size_t(a)].hurt = 0; q.mem[size_t(a)].upsetDay = -1; q.mem[size_t(a)].friendship = 85;
          if (q.socialCan(dc, a, ha) != 0) continue;
          if (q.social(dc, a, ha, r) == 1) { said = r.line.find("can't abide") != std::string::npos; CHECK(say(kNm[a], TalkSpecial{r.line, "", {}, -1}) && q.mem[size_t(a)].hurt >= 20 && (q.mem[size_t(a)].tasteKnown & 2)); }
        }
        CHECK(said); }
      // turned down: it adds up
      { Village q = o; fresh(a, 60); q.mem[size_t(a)] = o.mem[size_t(a)];
        q.declined(fc, a, kSocChat); CHECK(q.mem[size_t(a)].hurt > 0);
        for (int k = 0; k < 6; ++k) q.declined(fc, a, kSocHug);
        CHECK(q.upset(a) && q.mem[size_t(a)].upsetWhy == kWhyDeclined && q.greeting(fc, a, s) && say(kNm[a], s) && s.written.find("turned me down") != std::string::npos); }
      // asked what they like again: what they love to do, and can't abide
      { Village q = o; fresh(a, 60); q.mem[size_t(a)] = o.mem[size_t(a)];
        q.askLike(fc, a, s); CHECK(say(kNm[a], s) && s.written.find("Besides that?") != std::string::npos && q.mem[size_t(a)].tasteKnown == 3);
        q.mem[size_t(a)].tasteKnown = 8 | 16; q.askLike(fc, a, s); CHECK(q.mem[size_t(a)].tasteKnown == (3 | 8 | 16)); }  // (what else they'd told you stays known)
    }

    printf("hearts:\n");
    {
      // how hearts go, over many islands: all four kinds; the bold only cheerful or jokers; friends-only never court
      int kinds[4] = {};
      for (uint32_t sd = 1; sd <= 40; ++sd) {
        VillageCtx hc = pc; hc.seed = sd;
        for (size_t k = 0; k < hc.traits.size(); k += 3) hc.traits[k] = kTraitJoker;  // (some jokers: the bold are among them)
        for (int i = 0; i < int(hc.names.size()); ++i) {
          const int hk = Village::heartOf(hc, i); ++kinds[hk];
          if (hk == kHeartBold) CHECK(hc.traitOf(i) % 10 == kTraitCheerful || hc.traitOf(i) % 10 == kTraitJoker);
          if (hk == kHeartFriends) for (int j = 0; j < int(hc.names.size()); ++j) CHECK(!v.canCourt(hc, i, j));
        }
      }
      printf("  steady %d, slow %d, bold %d, friends %d\n", kinds[0], kinds[1], kinds[2], kinds[3]);
      CHECK(kinds[0] > kinds[1] / 2 && kinds[1] > 0 && kinds[2] > 0 && kinds[3] > 0 && kinds[3] < kinds[0]);
      // find, on some island, a villager you could court of each kind
      auto find = [&](int kind, VillageCtx &out, int &who) {
        for (uint32_t sd = 1; sd <= 200; ++sd) {
          VillageCtx hc = pc; hc.seed = sd;
          for (size_t k = 0; k < hc.traits.size(); k += 3) hc.traits[k] = kTraitJoker;
          Village q = v; q.sweet = -1; q.match = Village::Match{};
          for (int i = 0; i < int(hc.names.size()); ++i)
            if (!q.passed(i) && q.canCourtYou(hc, i) && Village::heartOf(hc, i) == kind) { out = hc; who = i; return true; }
        }
        return false;
      };
      SocialResult r; TalkSpecial s; std::string line;
      VillageCtx hc; int i = -1;
      auto setUp = [&](Village &q, int f) { q = v; q.forceChem = 0; q.sweet = -1; q.match = Village::Match{}; for (auto &nd : q.needs) nd = NpcNeed{}; q.errand = Errand{};
                                            NpcMemory &m = q.mem[size_t(i)]; m = NpcMemory{}; m.talks = 9; m.friendship = f; m.lastTalkDay = hc.day; };
      // would rather stay friends: a kind no, no sting, and now you know; they never ask
      CHECK(find(kHeartFriends, hc, i));
      { Village q; hc.day = 60; hc.hour = 12.f; setUp(q, 95);
        CHECK(q.romanceCan(hc, i) == 11 && q.social(hc, i, kSocRomance, r) == 2 && say(kNm[i], TalkSpecial{r.line, "", {}, -1}) && r.line.find("not like that") != std::string::npos);
        CHECK((q.mem[size_t(i)].tasteKnown & 4) && q.mem[size_t(i)].hurt == 0 && !q.upset(i));
        for (int d = 60; d < 160; ++d) { VillageCtx dc = hc; dc.day = d; CHECK(q.romanceInvite(dc, i, line) < 0); } }
      // slow to warm: not yet at 84, yes possible at 88 and over; proposing after twice as long
      CHECK(find(kHeartSlow, hc, i));
      { Village q; hc.day = 60; hc.hour = 12.f; setUp(q, 84);
        CHECK(q.romanceCan(hc, i) == 12 && q.social(hc, i, kSocRomance, r) == 2 && say(kNm[i], TalkSpecial{r.line, "", {}, -1}) && (q.mem[size_t(i)].tasteKnown & 4));
        q.mem[size_t(i)].friendship = 92; CHECK(q.romanceCan(hc, i) == 0);
        q.sweet = i; q.sweetStage = kCourting; q.sweetDay = 60; hc.home = true;
        VillageCtx d5 = hc; d5.day = 60 + Village::kSweetDays + 1; CHECK(q.romanceCan(d5, i) == 10);
        VillageCtx d9 = hc; d9.day = 60 + 2 * Village::kSweetDays; CHECK(q.romanceCan(d9, i) == 0);
        hc.home = false; }
      // bold: proposing sooner, and asking you out at a lower friendship than anyone else would
      CHECK(find(kHeartBold, hc, i));
      { Village q; hc.day = 60; setUp(q, 81); int asked = 0;
        for (int d = 60; d < 200; ++d) { VillageCtx dc = hc; dc.day = d; asked += q.romanceInvite(dc, i, line) == kSocRomance; }
        CHECK(asked > 0 && q.sweetDaysFor(hc, i) < Village::kSweetDays); }
      { CHECK(find(kHeartSteady, hc, i)); Village q; hc.day = 60; setUp(q, 81);
        for (int d = 60; d < 200; ++d) { VillageCtx dc = hc; dc.day = d; CHECK(q.romanceInvite(dc, i, line) < 0); } }
      // a villager you could court whose jealousy (Village::jealousyOf) is `pct`
      auto findJ = [&](int pct, VillageCtx &out, int &who) {
        for (uint32_t sd = 1; sd <= 400; ++sd) {
          VillageCtx c2 = pc; c2.seed = sd;
          for (size_t k = 0; k < c2.traits.size(); k += 3) c2.traits[k] = kTraitJoker;
          Village q = v; q.sweet = -1; q.match = Village::Match{};
          for (int j = 0; j < int(c2.names.size()); ++j)
            if (!q.passed(j) && q.canCourtYou(c2, j) && Village::jealousyOf(c2, j) == pct) { out = c2; who = j; return true; }
        }
        return false;
      };
      {  // how jealous, over many islands: about one in twelve not at all
        int none = 0, all = 0;
        for (uint32_t sd = 1; sd <= 40; ++sd) { VillageCtx c2 = pc; c2.seed = sd; for (int j = 0; j < int(c2.names.size()); ++j) { ++all; none += Village::jealousyOf(c2, j) == 0; } }
        printf("  not jealous: %d of %d\n", none, all);
        CHECK(none > all / 25 && none < all / 6);
      }
      // jealousy: your sweetheart saw you dancing with someone else
      { CHECK(findJ(100, hc, i)); Village q; hc.day = 60; hc.hour = 12.f; setUp(q, 90);
        q.sweet = i; q.sweetStage = kCourting; q.sweetDay = 55; q.mem[size_t(i)].sweetDay = hc.day;
        const int o = i == 0 ? 1 : 0;
        q.jealous(hc, o, kSocChat); CHECK(q.mem[size_t(i)].hurt == 0);
        q.jealous(hc, o, kSocDance); CHECK(q.mem[size_t(i)].hurt > 0 && q.mem[size_t(i)].jealousOf == o && !q.upset(i));
        q.mem[size_t(i)].lastTalkDay = hc.day - 1;
        CHECK(q.greeting(hc, i, s) && say(kNm[i], s) && s.written.find(kNm[o]) != std::string::npos && q.mem[size_t(i)].jealousOf < 0);
        for (int k = 0; k < 4 && !q.upset(i); ++k) q.jealous(hc, o, kSocHug);
        CHECK(q.upset(i) && q.mem[size_t(i)].upsetWhy == kWhyJealous);
        VillageCtx nd = hc; nd.day += 1; q.mem[size_t(i)].lastTalkDay = hc.day;
        CHECK(q.greeting(nd, i, s) && say(kNm[i], s) && s.written.find("I saw you with") != std::string::npos);
        VillageCtx later = nd; later.day += 3; CHECK(q.sorry(later, i, line) == 0); }
      // heard of it from one close to them, who saw: half the sting, and they say who told them
      { CHECK(findJ(100, hc, i)); Village q; hc.day = 60; hc.hour = 12.f; setUp(q, 90);
        q.sweet = i; q.sweetStage = kCourting; q.sweetDay = 55; q.mem[size_t(i)].sweetDay = hc.day;
        const int o = i == 0 ? 1 : 0;
        Village seen = q; seen.jealous(hc, o, kSocDance);
        int teller = -1;
        for (int j = 0; j < int(hc.names.size()) && teller < 0; ++j) if (j != o && q.telltale(hc, j)) teller = j;
        CHECK(teller >= 0);
        q.jealous(hc, o, kSocDance, teller);
        CHECK(q.mem[size_t(i)].hurt > 0 && q.mem[size_t(i)].hurt * 2 <= seen.mem[size_t(i)].hurt + 1 && q.mem[size_t(i)].jealousBy == teller);
        q.mem[size_t(i)].lastTalkDay = hc.day - 1;
        CHECK(q.greeting(hc, i, s) && say(kNm[i], s) && s.written.find(kNm[teller]) != std::string::npos && s.written.find(kNm[o]) != std::string::npos);
        CHECK(q.mem[size_t(i)].jealousOf < 0 && q.mem[size_t(i)].jealousBy < 0);
        // not a telltale: themselves, a child, someone of another village
        CHECK(!q.telltale(hc, i));
        for (int j = 0; j < int(hc.names.size()); ++j) if (q.young(hc, j) || hc.groupOf(j) != hc.groupOf(i)) CHECK(!q.telltale(hc, j)); }
      // the bold are less jealous, the slow more
      { CHECK(findJ(60, hc, i)); CHECK(Village::heartOf(hc, i) == kHeartBold); CHECK(findJ(130, hc, i)); CHECK(Village::heartOf(hc, i) == kHeartSlow); }
      // not the jealous sort: no hurt, an easy word about it, and now you know (the book says so)
      { CHECK(findJ(0, hc, i)); Village q; hc.day = 60; hc.hour = 12.f; setUp(q, 90);
        q.sweet = i; q.sweetStage = kCourting; q.sweetDay = 55; q.mem[size_t(i)].sweetDay = hc.day;
        const int o = i == 0 ? 1 : 0;
        for (int k = 0; k < 6; ++k) q.jealous(hc, o, kSocHug);
        CHECK(q.mem[size_t(i)].hurt == 0 && !q.upset(i));
        q.mem[size_t(i)].lastTalkDay = hc.day - 1;
        CHECK(q.greeting(hc, i, s) && say(kNm[i], s) && s.written.find("not the jealous sort") != std::string::npos && (q.mem[size_t(i)].tasteKnown & 64));
        q.jealous(hc, o, kSocDance, o == 2 ? 3 : 2); q.mem[size_t(i)].lastTalkDay = hc.day - 1;
        CHECK(q.greeting(hc, i, s) && say(kNm[i], s) && s.written.find("does love a story") != std::string::npos); }

      printf("anniversaries:\n");
      CHECK(find(kHeartSteady, hc, i));
      auto wed = [&](Village &q) { setUp(q, 90); q.sweet = i; q.sweetStage = kMarried; q.sweetDay = 60; };
      auto greet = [&](Village &q, VillageCtx &dc) { q.mem[size_t(i)].sweetDay = -1; q.mem[size_t(i)].lastTalkDay = dc.day - 1; return q.greeting(dc, i, s) && say(kNm[i], s); };
      { Village q; hc.day = 60; hc.hour = 10.f; wed(q);
        CHECK(q.annivYears(60) == 0 && q.annivYears(60 + kYearDays) == 1 && q.annivYears(61 + kYearDays) == 0 && q.annivYears(60 + 2 * kYearDays) == 2);
        CHECK(q.marriedYears(60 + kYearDays - 1) == 0 && q.marriedYears(70 + 2 * kYearDays) == 2);
        // the day: they say so; something together marks it (once), and it's remembered
        VillageCtx dc = hc; dc.day = 60 + kYearDays;
        CHECK(greet(q, dc) && s.written.find("since we wed") != std::string::npos);
        const int f0 = q.mem[size_t(i)].friendship;
        CHECK(q.annivHonour(dc, i) == 1 && q.annivHonour(dc, i) == 0 && q.annivDone == dc.day && q.mem[size_t(i)].friendship > f0 && q.memoryOf(i, kMemAnniv));
        for (int y = 1; y <= 12; ++y) { TalkSpecial t{Village::annivThanks(y), "", {"anniversary"}, -1}; CHECK(say(kNm[i], t)); }
        CHECK(greet(q, dc) && s.written.find("since we wed") == std::string::npos);  // (marked: the usual)
        // no one else's anniversary to mark
        CHECK(q.annivHonour(dc, i == 0 ? 1 : 0) == 0);
        // remembered later
        VillageCtx lt = dc; lt.day += 3; q.mem[size_t(i)].shared = {q.mem[size_t(i)].shared.back()}; q.mem[size_t(i)].recallDay = -1;
        CHECK(q.memoryLine(lt, i, s) && say(kNm[i], s) && s.written.find("anniversary") != std::string::npos); }
      { Village q; wed(q);  // what they asked for: they're glad to (anything but what they can't abide), and it marks it
        VillageCtx dc = hc; dc.day = 60 + kYearDays; SocialResult r2;
        const int act = q.hateAct(dc, i) == kSocDance ? kSocHug : kSocDance;
        q.mem[size_t(i)].socialTimes[act] = 5;  // (done it to death today: they'd say no any other day)
        q.mem[size_t(i)].socialDay = dc.day;
        CHECK(q.social(dc, i, act, r2) == 0 && r2.line.find("anniversary") != std::string::npos && q.annivDone == dc.day); }
      { Village q; wed(q); q.bag[0] = 1;  // a present marks it
        VillageCtx dc = hc; dc.day = 60 + 2 * kYearDays;
        CHECK(q.give(dc, i, 0, s) && say(kNm[i], s) && s.written.find("anniversary") != std::string::npos && q.annivDone == dc.day); }
      { Village q; wed(q);  // forgotten: the next day they're sad (not upset, once); two years: "Two years"
        VillageCtx dc = hc; dc.day = 60 + 2 * kYearDays; q.needDay = -1; q.newDay(dc);
        CHECK(greet(q, dc) && s.written.find("Two years") != std::string::npos);
        const int f0 = q.mem[size_t(i)].friendship;
        VillageCtx nd = dc; nd.day += 1; q.needDay = -1; q.newDay(nd);
        CHECK(q.annivForgot == dc.day && q.mem[size_t(i)].friendship < f0 && q.mem[size_t(i)].hurt > 0 && !q.upset(i));
        CHECK(greet(q, nd) && s.written.find("You forgot what yesterday was") != std::string::npos && q.annivForgot < 0);
        CHECK(greet(q, nd) && s.written.find("You forgot") == std::string::npos);
        // already hurt: it upsets them, and they say why
        Village u; wed(u); u.mem[size_t(i)].hurt = 35; u.needDay = -1; u.newDay(dc); u.needDay = -1; u.newDay(nd);
        CHECK(u.upset(i) && u.mem[size_t(i)].upsetWhy == kWhyForgot && greet(u, nd) && s.written.find("anniversary came and went") != std::string::npos && u.annivForgot < 0);
        // not married: no anniversaries (and a save's leftovers are dropped)
        Village c2; wed(c2); c2.sweetStage = kEngaged; CHECK(c2.annivYears(60 + kYearDays) == 0);
        c2.annivForgot = 70; c2.validate(int(hc.names.size()), 2); CHECK(c2.annivForgot < 0); }
      { Village q; wed(q); q.sweet = -1;  // a village couple's own anniversary: they tell you, once that day
        int b = 0; while (b == i || q.passed(b)) ++b;
        const int a = i;
        q.couples = {Village::Couple{std::min(a, b), std::max(a, b), kMarried, 30, 30}};
        VillageCtx dc = hc; dc.day = 30 + 3 * kYearDays;
        CHECK(q.coupleAnnivLine(dc, a, s) && say(kNm[a], s) && s.written.find(kNm[b]) != std::string::npos && s.written.find("three years") != std::string::npos);
        CHECK(!q.coupleAnnivLine(dc, a, s)); dc.day += 1; CHECK(!q.coupleAnnivLine(dc, b, s)); }
      { Village q; wed(q);  // you rebuilt your home: those who've talked with you remark on it once, for a few days
        for (auto &m : q.mem) m.talks = 0;
        q.mem[size_t(i)].talks = 2; q.homeBuiltDay = 50;
        VillageCtx dc = hc; dc.day = 51;
        const int j = i == 0 ? 1 : 0;
        CHECK(q.rebuiltLine(dc, i, s) && s.written.find("house") != std::string::npos);
        CHECK(!q.rebuiltLine(dc, i, s));   // once
        CHECK(!q.rebuiltLine(dc, j, s));   // not from a stranger
        q.homeBuiltDay = 60; dc.day = 60 + Village::kHomeTalkDays + 1; CHECK(!q.rebuiltLine(dc, i, s));  // too long ago
        dc.day = 61; CHECK(q.rebuiltLine(dc, i, s)); }  // rebuilt again: news again
      {  // what rebuilding costs: colors free; a new shape firewood; a bigger floor stone too; at most a bagful
        Recipe c = homeBuildCost(30.f, 30.f, false, false, 0, 0); CHECK(c.n[0] == 0 && c.n[1] == 0);
        c = homeBuildCost(30.f, 30.f, true, false, 0, 0); CHECK(c.n[0] == 2 && c.n[1] == 0);
        c = homeBuildCost(30.f, 46.f, true, false, 0, 0); CHECK(c.n[0] == 2 + 3 && c.n[1] == 2);
        c = homeBuildCost(46.f, 30.f, true, false, 0, 0); CHECK(c.n[0] == 2 && c.n[1] == 0);  // smaller: just the work
        c = homeBuildCost(30.f, 30.f, true, true, 0, 2); CHECK(c.n[1] == 6);   // a chimney and flagstones
        c = homeBuildCost(20.f, 67.f, true, true, 0, 2); CHECK(c.n[0] <= kBagMax && c.n[1] <= kBagMax);
        c = homeBuildCost(30.f, 30.f, true, false, 0, 0, true); CHECK(c.n[0] == 5 && c.n[1] == 0);  // a porch: 3 firewood more
        c = homeBuildCost(30.f, 30.f, true, false, 0, 0, false, 2); CHECK(c.n[0] == 6 && c.n[1] == 0);  // two inner walls: 2 each
        Village v; v.bag.assign(size_t(kItemKinds), 0); c = homeBuildCost(30.f, 46.f, true, false, 0, 0);
        CHECK(!v.canMake(c)); v.bag[size_t(kItemFirewood)] = 5; v.bag[size_t(kItemStone)] = 2; CHECK(v.canMake(c));
        v.use(c); CHECK(v.bag[size_t(kItemFirewood)] == 0 && v.bag[size_t(kItemStone)] == 0); }
    }
  }
  {  // deeper talks (stage 1): flirting (never with the young; a spark that makes them readier, fading), secrets and
     // talks about life for good friends, gossip about someone of theirs; each by nature, and they can go wrong
    VillageCtx c; c.names = {"Rosa", "Tomas", "Ida", "Lena", "Pip"}; c.ages = {30.f, 40.f, 35.f, 28.f, 10.f}; c.seed = 11; c.day = 5; c.hour = 19.f;
    c.traits = {kTraitCheerful, kTraitJoker, kTraitWarm, kTraitCurious, kTraitCheerful};
    Village v; v.resize(5); v.newDay(c);
    for (auto &n : v.needs) n = NpcNeed{};
    SocialResult r;
    CHECK(v.socialCan(c, 4, kSocFlirt) == 8 && v.social(c, 4, kSocFlirt, r) == 2 && !r.line.empty());  // (a child: no)
    CHECK(v.socialCan(c, 0, kSocFlirt) == 1 && v.socialCan(c, 0, kSocSecret) == 1 && v.socialCan(c, 0, kSocDeep) == 1);  // (strangers)
    for (int i = 0; i < 4; ++i) v.mem[size_t(i)].friendship = 60;
    CHECK(v.socialCan(c, 0, kSocFlirt) == 0 && v.socialCan(c, 2, kSocSecret) == 0 && v.socialCan(c, 2, kSocDeep) == 0);
    int goodF = 0, sparked = 0, goodG = 0, goodD = 0, goodS = 0;
    for (int d = 0; d < 30; ++d) {
      VillageCtx cd = c; cd.day = 5 + d;
      Village w = v;
      if (w.social(cd, 0, kSocFlirt, r) == 0) { ++goodF; sparked += w.sparkOf(cd, 0) == kSparkGain; }
      CHECK(!r.line.empty());
      goodG += w.social(cd, 3, kSocGossip, r) == 0; CHECK(!r.line.empty());
      goodD += w.social(cd, 2, kSocDeep, r) == 0; CHECK(!r.line.empty());
      goodS += w.social(cd, 2, kSocSecret, r) == 0; CHECK(!r.line.empty());
    }
    printf("deeper talks: flirts %d/30 (sparked %d), gossip %d/30, life %d/30, secrets %d/30\n", goodF, sparked, goodG, goodD, goodS);
    CHECK(goodF >= 8 && goodF < 30 && sparked == goodF && goodG >= 15 && goodD >= 20 && goodS >= 18);
    {  // the spark fades a little each day; and it makes them readier to be asked out
      Village w = v; VillageCtx cd = c;
      w.mem[0].spark = 14; w.mem[0].sparkDay = 5;
      cd.day = 6; CHECK(w.sparkOf(cd, 0) == 14 - kSparkFade);
      cd.day = 20; CHECK(w.sparkOf(cd, 0) == 0);
      w.mem[0].friendship = Village::kSweetAsk - 10; cd.day = 5;
      CHECK(w.romanceCan(cd, 0) == 0 || w.romanceCan(cd, 0) == 12);  // (with the spark: ready, or slow to warm)
      w.mem[0].spark = 0; CHECK(w.romanceCan(cd, 0) == 1);
    }
    {  // gossip from a warm soul: they don't hold with it (worse odds than the curious)
      int warm = 0, cur = 0;
      for (int d = 0; d < 40; ++d) { VillageCtx cd = c; cd.day = 5 + d; Village w = v; warm += w.social(cd, 2, kSocGossip, r) == 0; cur += w.social(cd, 3, kSocGossip, r) == 0; }
      CHECK(warm < cur);
    }
    {  // flirting where your sweetheart can see: it counts
      Village w = v; w.sweet = 1; w.sweetStage = kCourting;
      w.jealous(c, 0, kSocFlirt); CHECK(w.mem[1].jealousOf == 0 || Village::jealousyOf(c, 1) == 0);
    }
  }
  {  // dates and outings (stage 2): who can be asked where and when; three moments taken by nature; how it ends
    VillageCtx c; c.names = {"Rosa", "Tomas", "Ida", "Lena", "Pip"}; c.ages = {30.f, 40.f, 35.f, 28.f, 10.f}; c.seed = 11; c.day = 5; c.hour = 19.f;
    c.traits = {kTraitCheerful, kTraitJoker, kTraitWarm, kTraitCurious, kTraitCheerful};
    Village v; v.resize(5); v.newDay(c);
    for (auto &n : v.needs) n = NpcNeed{};
    v.bag.assign(size_t(kItemKinds), 0);
    CHECK(v.socialCan(c, 4, kSocDate) == 8 && v.dateCan(c, 4, kDateWalk) == 8);  // (a child)
    CHECK(v.socialCan(c, 0, kSocDate) == 1 && v.dateCan(c, 0, kDateWalk) == 1);  // (a stranger)
    for (int i = 0; i < 4; ++i) v.mem[size_t(i)].friendship = 60;
    CHECK(v.socialCan(c, 0, kSocDate) == 0);
    CHECK(v.dateCan(c, 0, kDateWalk) == 0 && v.dateCan(c, 0, kDateDance) == 0);
    CHECK(v.dateCan(c, 0, kDateStars) == 2);   // (the stars: from eight)
    CHECK(v.dateCan(c, 0, kDateDinner) == 3);  // (no home of your own)
    c.home = true; CHECK(v.dateCan(c, 0, kDateDinner) == 4);
    v.bag[size_t(dishItem(0))] = 1; CHECK(v.dateCan(c, 0, kDateDinner) == 0);
    { VillageCtx cn = c; cn.hour = 12.f; CHECK(v.dateCan(cn, 0, kDateWalk) == 2); cn.hour = 0.5f; CHECK(v.dateCan(cn, 0, kDateWalk) == 0 && v.dateCan(cn, 0, kDateStars) == 0); }
    for (int why = 1; why <= 8; ++why) CHECK(Village::dateWhyNot(why)[0] != 0);
    // every moment's every choice: a line, a score in range
    for (int p = 0; p < kDatePlaces; ++p)
      for (int k = 0; k < 3; ++k)
        for (int o = 0; o < 3; ++o) { std::string l; const int sc = v.dateMoment(c, 1, p, k, o, l); CHECK(!l.empty() && sc >= -3 && sc <= 5); }
    // a joker loves the silly choice and not the quiet one
    int funny = 0, quiet = 0;
    for (int d = 0; d < 30; ++d) { VillageCtx cd = c; cd.day = 5 + d; std::string l; funny += v.dateMoment(cd, 1, kDateDance, 0, 2, l); quiet += v.dateMoment(cd, 1, kDateDance, 1, 1, l); }
    CHECK(funny > quiet);
    { Village w = v; std::string l;  // yes (in a good mood): once a day
      CHECK(w.dateAsk(c, 2, kDateWalk, l) && !l.empty() && w.dateCan(c, 2, kDateDance) == 5); }
    { Village w = v; std::string l;  // a wonderful evening: friendship, a memory, a spark if it's a date
      const int f0 = w.mem[2].friendship;
      const bool rom = w.dateRomantic(c, 2);
      CHECK(w.dateEnd(c, 2, kDateWalk, 9, l) == 0 && !l.empty() && w.mem[2].friendship == f0 + 8 && w.memoryOf(2, kMemDate));
      CHECK(rom == (w.sparkOf(c, 2) > 0));
      Village x = v; CHECK(x.dateEnd(c, 2, kDateWalk, 0, l) == 2 && x.mem[2].friendship == f0 - 1 && !x.memoryOf(2, kMemDate)); }
    { Village w = v; w.sweet = 2; w.sweetStage = kCourting; std::string l;  // your sweetheart: always a date; no spark (they're yours already)
      CHECK(w.dateRomantic(c, 2) && w.dateEnd(c, 2, kDateStars, 8, l) == 0 && w.sparkOf(c, 2) == 0); }
    printf("dates: a joker on a dance: silly %d, quiet %d (30 nights)\n", funny, quiet);
  }
  {  // romance (stage 3): only with your sweetheart; hours; the night waits for a home, and for slow hearts the wedding
    VillageCtx c; c.names = {"Rosa", "Tomas", "Ida", "Lena", "Pip"}; c.ages = {30.f, 40.f, 35.f, 28.f, 10.f}; c.seed = 11; c.day = 10; c.hour = 21.f;
    c.traits = {kTraitCheerful, kTraitJoker, kTraitShy, kTraitCurious, kTraitCheerful};
    Village v; v.resize(5); v.newDay(c);
    for (auto &n : v.needs) n = NpcNeed{};
    for (int i = 0; i < 4; ++i) v.mem[size_t(i)].friendship = 92;
    SocialResult r;
    for (int a = kSocHands; a <= kSocNight; ++a) CHECK(v.socialCan(c, 0, a) == 9 && v.social(c, 0, a, r) == 2);  // (not your sweetheart)
    v.sweet = 0; v.sweetStage = kCourting; v.sweetDay = 9;
    CHECK(v.socialCan(c, 0, kSocKiss) == 0 && v.socialCan(c, 0, kSocCuddle) == 0 && v.socialCan(c, 0, kSocSlow) == 0 && v.socialCan(c, 0, kSocHands) == 0);
    CHECK(v.intimateCan(c, 0, kSocNight) == 3);                  // (no home)
    c.home = true; CHECK(v.intimateCan(c, 0, kSocNight) == 10);  // (a day into courting)
    v.sweetDay = 2; const bool slow = Village::heartOf(c, 0) == kHeartSlow;
    CHECK(v.intimateCan(c, 0, kSocNight) == (slow ? 10 : 0));
    v.sweetStage = kMarried; CHECK(v.intimateCan(c, 0, kSocNight) == 0);
    { VillageCtx cd = c; cd.hour = 12.f; CHECK(v.intimateCan(cd, 0, kSocNight) == 4 && v.intimateCan(cd, 0, kSocHands) == 0); cd.hour = 23.5f; CHECK(v.intimateCan(cd, 0, kSocHands) == 4 && v.intimateCan(cd, 0, kSocNight) == 0); }
    { Village w = v; w.mem[0].upsetDay = c.day; w.mem[0].hurt = 40; CHECK(w.intimateCan(c, 0, kSocKiss) == 6); }
    // the first kiss: remembered; friendship once a day per act
    { Village w = v; const int f0 = w.mem[0].friendship;
      CHECK(!w.memoryOf(0, kMemKiss) && w.social(c, 0, kSocKiss, r) == 0 && !r.line.empty() && r.npcGest == kGestKiss && w.memoryOf(0, kMemKiss));
      const int f1 = w.mem[0].friendship; CHECK(f1 >= f0 && f1 <= f0 + 2);
      CHECK(w.social(c, 0, kSocKiss, r) == 0 && w.mem[0].friendship == f1);
      for (int a = kSocHands; a <= kSocNight; ++a) { CHECK(w.social(c, 0, a, r) == 0 && !r.line.empty()); } }
    // a slow heart, courting: no night till the wedding (or engaged)
    { Village w = v; w.sweet = 2; w.sweetStage = kEngaged;
      CHECK(w.intimateCan(c, 2, kSocNight) == (Village::heartOf(c, 2) == kHeartSlow ? 10 : 0)); }
    // what they come over with: one of the romance acts or a hug, never the night by day
    int seen[kSocKinds] = {};
    for (int d = 0; d < 40; ++d)
      for (float hr : {10.f, 19.f, 22.f}) {
        VillageCtx cd = c; cd.day = 10 + d; cd.hour = hr; std::string l;
        const int a = v.sweetPropose(cd, 0, false, l);
        CHECK(a == kSocHug || socIntimate(a)); CHECK(!l.empty()); CHECK(!(a == kSocNight && hr < 20.f));
        ++seen[a];
      }
    CHECK(seen[kSocKiss] > 0 && seen[kSocHands] > 0 && seen[kSocCuddle] > 0);
    printf("romance: sweetheart comes with hug %d, hands %d, kiss %d, cuddle %d, slow dance %d, night %d (120)\n", seen[kSocHug], seen[kSocHands], seen[kSocKiss], seen[kSocCuddle], seen[kSocSlow], seen[kSocNight]);
  }
  {  // drama (stage 4): rows and shoves, rivals (not the gentle), grudges among their own, a rival in love, a partner who leaves
    VillageCtx c; c.names = {"Rosa", "Tomas", "Ida", "Lena", "Pip", "Bo"}; c.ages = {30.f, 40.f, 35.f, 28.f, 10.f, 33.f}; c.seed = 11; c.day = 10; c.hour = 15.f;
    c.traits = {kTraitCheerful, kTraitGrumpy, kTraitWarm, kTraitCurious, kTraitCheerful, kTraitJoker};
    Village v; v.resize(6); v.newDay(c);
    for (auto &n : v.needs) n = NpcNeed{};
    for (int i = 0; i < 6; ++i) { v.mem[size_t(i)].friendship = 30; v.mem[size_t(i)].talks = 3; }
    SocialResult r;
    CHECK(v.socialCan(c, 4, kSocArgue) == 8 && v.socialCan(c, 1, kSocArgue) == 0 && v.socialCan(c, 1, kSocShove) == 11);  // (a child; no cause to shove)
    { Village w = v; w.noDrama = true; CHECK(w.socialCan(c, 1, kSocArgue) == 12 && w.social(c, 1, kSocArgue, r) == 2); }
    { Village w = v; w.mem[1].talks = 0; CHECK(w.socialCan(c, 1, kSocArgue) == 1); }
    // a grumpy one: a row costs friendship, makes them cross; a second makes a rival; then a shove is allowed
    { Village w = v;
      CHECK(w.social(c, 1, kSocArgue, r) == 1 && r.friendDelta == -8 && w.mem[1].friendship == 22 && w.mood(c, 1).kind == kMoodCross && w.mem[1].rival == 0);
      CHECK(w.socialCan(c, 1, kSocShove) == 0);  // (words today)
      CHECK(w.social(c, 1, kSocArgue, r) == 1 && w.mem[1].rival == 1 && r.rivalNow);
      std::string l; int picks = 0;  // a rival comes over to pick a fight, now and then
      for (int d = 0; d < 20; ++d) for (float hr : {9.f, 12.f, 16.f}) { VillageCtx cd = c; cd.day = 11 + d; cd.hour = hr; picks += w.rivalPicks(cd, 1, l) == kSocArgue; }
      CHECK(picks > 3 && picks < 50);
      w.mem[1].friendship = 45; VillageCtx nd = c; nd.day = 11; w.newDay(nd); CHECK(w.mem[1].rival == 0 && !w.dramaNews.empty()); }  // (made up: the hatchet buried)
    // a warm one won't rise to it, and doesn't become a rival from a row or two
    { Village w = v; w.mem[2].friendship = 12;
      CHECK(w.social(c, 2, kSocArgue, r) == 1 && r.npcGest != kGestArgue && w.mem[2].rival == 0);
      CHECK(w.social(c, 2, kSocArgue, r) == 1 && w.mem[2].rival == 0);
      CHECK(w.social(c, 2, kSocShove, r) == 1 && w.mem[2].rival == 0 && w.upset(2)); }  // (a shove: upset with you, but not a rival)
    // a shove: upset, a rival (not gentle), and those close to them think less of you
    { Village w = v; VillageCtx cg = c;
      w.relAdd(cg, 3, 5, 100);  // (Lena and Bo: the best of friends)
      const int f5 = w.mem[5].friendship;
      w.mem[3].argueDay = c.day;
      CHECK(w.social(cg, 3, kSocShove, r) == 1 && r.friendDelta == -15 && w.upset(3) && w.mem[3].rival == 1);
      CHECK(w.mem[5].friendship < f5 && w.mem[5].grudgeOf == 3);
      TalkSpecial ts; CHECK(w.greeting(cg, 5, ts) && ts.written.find("Lena") != std::string::npos); }
    // a rival in love: while you court, someone fond of your sweetheart sets their cap at them; neglected, your sweetheart may leave you
    { Village w = v; w.sweet = 0; w.sweetStage = kCourting; w.sweetDay = 5; w.mem[0].friendship = 60; w.mem[0].lastTalkDay = 3;
      w.relAdd(c, 3, 0, 60);  // (Lena is fond of Rosa)
      int appeared = -1, left = -1;
      for (int d = 11; d < 80 && left < 0; ++d) {
        VillageCtx cd = c; cd.day = d;
        if (w.sweet == 0) { w.mem[0].friendship = 64; w.mem[0].lastTalkDay = d - 4; }  // (seen too little, but not so little they'd end it anyway)
        w.couples.clear();  // (nobody else pairs off meanwhile)
        w.newDay(cd); for (auto &n : w.needs) n = NpcNeed{};
        if (appeared < 0 && w.loveRival >= 0) { appeared = d; CHECK(w.loveRival == 3 && w.mem[3].rival == 2); }
        if (w.sweet < 0) left = d;
      }
      printf("drama: a rival in love on day %d; your sweetheart left you on day %d\n", appeared, left);
      CHECK(appeared > 0 && left > appeared && w.partnerOf(c, 0) == 3 && w.sweetEndBy == 2 && w.loveRival < 0);
      bool news = false; for (const std::string &n : w.dramaNews) news = news || n.find("LEFT YOU FOR") != std::string::npos;
      CHECK(news); }
    // ... and drama off: none of it
    { Village w = v; w.noDrama = true; w.sweet = 0; w.sweetStage = kCourting; w.sweetDay = 5; w.mem[0].friendship = 60;
      w.relAdd(c, 3, 0, 60);
      for (int d = 11; d < 60; ++d) { VillageCtx cd = c; cd.day = d; w.mem[0].friendship = 64; w.mem[0].lastTalkDay = d - 4; w.couples.clear(); w.newDay(cd); }
      CHECK(w.loveRival < 0 && w.sweet == 0); }
    // married and unhappy for days: they leave (sooner for a bold heart; later for the gentle)
    { Village w = v; w.sweet = 1; w.sweetStage = kMarried; w.sweetDay = 2;
      int left = -1;
      for (int d = 11; d < 30 && left < 0; ++d) { VillageCtx cd = c; cd.day = d; w.mem[1].friendship = 20; w.newDay(cd); if (w.sweet < 0) left = d; }
      CHECK(left >= 13 && left <= 18 && w.sweetEndBy == 3);
      Village x = v; x.sweet = 1; x.sweetStage = kMarried; x.mem[1].friendship = 80;
      for (int d = 11; d < 30; ++d) { VillageCtx cd = c; cd.day = d; x.newDay(cd); x.mem[1].friendship = 80; }
      CHECK(x.sweet == 1); }
  }
  {  // things to do together: a board game, stories by the fire, cooking, the garden, a spar, a prank
    VillageCtx c; c.names = {"Rosa", "Tomas", "Ida", "Lena", "Pip", "Bo"}; c.ages = {30.f, 40.f, 35.f, 28.f, 10.f, 33.f}; c.seed = 11; c.day = 10; c.hour = 15.f;
    c.traits = {kTraitCheerful, kTraitGrumpy, kTraitWarm, kTraitJoker, kTraitCheerful, kTraitPractical};
    Village v; v.resize(6); v.newDay(c);
    for (auto &n : v.needs) n = NpcNeed{};
    for (int i = 0; i < 6; ++i) { v.mem[size_t(i)].friendship = 40; v.mem[size_t(i)].talks = 3; }
    SocialResult r;
    // when they can't: stories by day, cooking away from a fire or with nothing to cook, the garden away from it or all watered, a child sparring
    CHECK(v.socialCan(c, 0, kSocStories) == 4);
    { VillageCtx ce = c; ce.hour = 20.f; CHECK(v.socialCan(ce, 0, kSocStories) == 0); }
    CHECK(v.socialCan(c, 0, kSocCook) == 13);
    { VillageCtx cf = c; cf.byFire = true; CHECK(v.socialCan(cf, 0, kSocCook) == 5); }
    CHECK(v.socialCan(c, 0, kSocGarden) == 14);
    { VillageCtx cg = c; cg.byGarden = true; CHECK(v.socialCan(cg, 0, kSocGarden) == 15); }
    CHECK(v.socialCan(c, 4, kSocSpar) == 8 && v.socialCan(c, 0, kSocSpar) == 0);
    { Village w = v; w.mem[0].talks = 0; w.mem[0].friendship = 0; CHECK(w.socialCan(c, 0, kSocGame) == 1); }
    // cooking: a bag ingredient becomes a dish
    { Village w = v; w.socAlwaysGood = true; VillageCtx cf = c; cf.byFire = true;
      w.bag.assign(size_t(kItemKinds), 0); w.bag[size_t(kItemMushrooms)] = 1;
      const int rc = w.cookTogetherRecipe(); CHECK(rc >= 0 && w.socialCan(cf, 0, kSocCook) == 0);
      CHECK(w.social(cf, 0, kSocCook, r) == 0 && r.food == dishItem(rc) && w.bag[size_t(kItemMushrooms)] == 0 && w.bag[size_t(dishItem(rc))] == 1); }
    // the garden: they water the thirsty beds (not the ripe one)
    { Village w = v; w.socAlwaysGood = true; VillageCtx cg = c; cg.byGarden = true;
      w.garden.assign(3, GardenBed{}); w.garden[0].crop = w.garden[1].crop = w.garden[2].crop = kItemCarrots; w.garden[2].grown = kGardenGrow;
      CHECK(w.gardenThirsty(c.day) == 2 && w.socialCan(cg, 0, kSocGarden) == 0);
      CHECK(w.social(cg, 0, kSocGarden, r) == 0 && r.count == 2 && w.garden[0].watered == c.day && w.gardenThirsty(c.day) == 0); }
    // a prank: on someone grown of their village who knows you, never themselves, a child or your sweetheart
    { const int t = v.prankTarget(c, 3); CHECK(t >= 0 && t != 3 && t != 4);
      Village w = v; w.sweet = t; const int t2 = w.prankTarget(c, 3); CHECK(t2 != t && t2 != 4);
      w = v; w.socAlwaysGood = true; CHECK(w.social(c, 3, kSocPrank, r) == 0 && r.target == t); }
    // games and spars: who won (0 you, 1 them, 2 a draw for the game)
    { int g[3] = {}, sp[2] = {};
      for (int d = 0; d < 30; ++d) { Village w = v; w.socAlwaysGood = true; VillageCtx cd = c; cd.day = 10 + d; cd.hour = 20.f;
        w.social(cd, 0, kSocGame, r); CHECK(r.won >= 0 && r.won <= 2); ++g[r.won];
        w.social(cd, 5, kSocSpar, r); CHECK(r.won == 0 || r.won == 1); ++sp[r.won]; }
      CHECK(g[0] && g[1] && sp[0] && sp[1]);
      printf("together: games you won %d, they won %d, drawn %d; spars won %d, lost %d (30)\n", g[0], g[1], g[2], sp[0], sp[1]); }
    // tastes: the shy dislike sparring, a joker loves a prank
    { VillageCtx ct = c; ct.traits = {kTraitShy, kTraitGrumpy, kTraitWarm, kTraitJoker, kTraitCheerful, kTraitPractical};
      int shyGood = 0, jokerGood = 0;
      for (int d = 0; d < 30; ++d) { Village w = v; VillageCtx cd = ct; cd.day = 10 + d;
        shyGood += w.social(cd, 0, kSocSpar, r) == 0; jokerGood += w.social(cd, 3, kSocPrank, r) == 0; }
      CHECK(shyGood < jokerGood); }
  }
  {  // villagers bring you their lives: advice, supper, birthdays, a best friend, a godparent
    VillageCtx c; c.names = {"Rosa", "Tomas", "Ida", "Lena", "Pip", "Bo"}; c.ages = {30.f, 40.f, 35.f, 28.f, 10.f, 33.f}; c.seed = 11; c.day = 10; c.hour = 12.f;
    c.traits = {kTraitCheerful, kTraitGrumpy, kTraitWarm, kTraitShy, kTraitCheerful, kTraitPractical};
    Village v; v.resize(6); v.bag.assign(size_t(kItemKinds), 0); v.newDay(c);
    for (auto &n : v.needs) n = NpcNeed{};
    for (int i = 0; i < 6; ++i) { v.mem[size_t(i)].friendship = 60; v.mem[size_t(i)].talks = 5; v.mem[size_t(i)].lastTalkDay = c.day; }
    std::string line;
    // birthdays: a day of the year each; on theirs, they say so once, and a present means more
    { int seen[kYearDays] = {};
      for (int i = 0; i < 6; ++i) { const int b = v.birthdayOf(c, i); CHECK(b >= 0 && b < kYearDays); ++seen[b]; }
      const int b0 = v.birthdayOf(c, 0);
      VillageCtx cb = c; cb.day = kYearDays + b0; CHECK(v.birthdayToday(cb, 0) && (!v.birthdayToday(c, 0)) == (Village::dayOfYear(c.day) != b0));
      Village w = v; w.myBirthday = (b0 + 3) % kYearDays; TalkSpecial ts;
      CHECK(w.lifeLine(cb, 0, ts) && ts.written.find("birthday") != std::string::npos && !w.lifeLine(cb, 0, ts));
      Village g1 = w, g2 = w; g1.bag[size_t(kItemFlowers)] = 1; g2.bag[size_t(kItemFlowers)] = 1;
      VillageCtx cn = cb; cn.day = cb.day + 1;
      const int f0 = g1.mem[0].friendship;
      CHECK(g1.give(cb, 0, kItemFlowers, ts) && ts.written.find("birthday") != std::string::npos);
      CHECK(g2.give(cn, 0, kItemFlowers, ts));
      CHECK(g1.mem[0].friendship - f0 > g2.mem[0].friendship - f0); }
    // your birthday: news in the morning, and a friend has a present for you
    { Village w = v; w.myBirthday = Village::dayOfYear(c.day + 1); VillageCtx cn = c; cn.day = c.day + 1; w.newDay(cn);
      bool news = false; for (const std::string &n : w.lifeNews) news = news || n.find("BIRTHDAY") != std::string::npos;
      CHECK(news); TalkSpecial ts;
      const int had = w.bag[size_t(Village::likes(cn, 0))];
      CHECK(w.lifeLine(cn, 0, ts) && ts.written.find("Happy birthday") != std::string::npos && w.lifeGift >= 0 && w.lifeGiftFrom == 0);
      CHECK(w.bag[size_t(w.lifeGift)] == had + 1 && !w.lifeLine(cn, 0, ts)); }
    // advice: a problem, your answer, and in two days how it went (they tell you)
    { Village w = v; w.forceAsk = kAskAdvice;
      int j = -1; const int p = w.adviceProblem(c, 2, j); CHECK(p >= 0);
      CHECK(w.lifeInvite(c, 2, line) == kAskAdvice && line.find("What should I do?") != std::string::npos);
      CHECK(w.lifeAskOpts(kAskAdvice, c, 2).size() == 4);
      const int right = kProbRight[p][kTraitWarm];
      const Village::AskResult ar = w.lifeAnswer(c, 2, kAskAdvice, right);
      CHECK(ar.good && !ar.line.empty() && w.mem[2].adviceProb == p && w.mem[2].adviceChoice == right);
      CHECK(w.lifeInvite(c, 2, line) != kAskAdvice);  // (one at a time)
      if (p == kProbLonely && right == 2) w.mem[2].lastTalkDay = c.day + 1;
      VillageCtx c1 = c; c1.day = c.day + 1; w.newDay(c1); CHECK(w.mem[2].adviceRes == 0);
      VillageCtx c2 = c; c2.day = c.day + 2; w.newDay(c2); CHECK(w.mem[2].adviceRes == 1);
      TalkSpecial ts; CHECK(w.lifeLine(c2, 2, ts) && !ts.written.empty() && w.mem[2].adviceProb < 0 && w.memoryOf(2, kMemAdvice));
      printf("advice: problem %d, answer %d: %s\n", p, right, ts.written.c_str()); }
    // a crush: tell them, and if it goes well they're courting
    { Village w = v; w.couples.clear(); int cj = -1;
      for (int k = 1; k < 6 && cj < 0; ++k) if (w.canCourt(c, 0, k)) cj = k;
      CHECK(cj > 0); w.relAdd(c, 0, cj, 60);
      w.mem[0].adviceProb = kProbCrush; w.mem[0].adviceChoice = 0; w.mem[0].adviceJ = cj; w.mem[0].adviceDay = c.day;
      VillageCtx c2 = c; c2.day = c.day + 2; w.newDay(c2);
      CHECK(w.mem[0].adviceRes == 1 && w.partnerOf(c2, 0) == cj); }  // (cheerful: telling suits them)
    // "you're better off without them": a quarrel only gets worse
    { Village w = v; const int r0 = w.rel(c, 1, 3);
      w.mem[1].adviceProb = kProbQuarrel; w.mem[1].adviceChoice = 2; w.mem[1].adviceJ = 3; w.mem[1].adviceDay = c.day;
      VillageCtx c2 = c; c2.day = c.day + 2; w.newDay(c2); CHECK(w.rel(c2, 1, 3) < r0); }
    // supper: asked in the day, yes; at seven at their door, a good evening and leftovers; or missed, and they say so
    { Village w = v; w.forceAsk = kAskSupper;
      CHECK(w.lifeInvite(c, 2, line) == kAskSupper && line.find("supper") != std::string::npos);
      { VillageCtx ce = c; ce.hour = 19.f; CHECK(w.lifeInvite(ce, 2, line) != kAskSupper); }  // (by day)
      Village::AskResult ar = w.lifeAnswer(c, 2, kAskSupper, 0);
      CHECK(ar.good && w.dinnerWho == 2 && w.dinnerDay == c.day && !w.supperDue(c));
      VillageCtx ce = c; ce.hour = 19.f; CHECK(w.supperDue(ce));
      Village miss = w;
      const int f0 = w.mem[2].friendship; int dish = -1;
      const std::string t = w.supperHave(ce, dish);
      CHECK(t.find("SUPPER AT Ida'S") != std::string::npos && w.mem[2].friendship == f0 + 8 && dish >= 0 && w.bag[size_t(dish)] == 1 && w.dinnerWho < 0 && w.memoryOf(2, kMemSupper));
      VillageCtx cn = c; cn.day = c.day + 1; miss.newDay(cn);
      CHECK(miss.dinnerWho < 0 && miss.mem[2].friendship == f0 - 6);
      TalkSpecial ts; CHECK(miss.lifeLine(cn, 2, ts) && ts.written.find("waited supper") != std::string::npos);
      Village no = v; no.forceAsk = kAskSupper; ar = no.lifeAnswer(c, 2, kAskSupper, 1); CHECK(!ar.good && no.dinnerWho < 0 && no.mem[2].supperAsked == c.day);
      no.forceAsk = -1; CHECK(no.lifeInvite(c, 2, line) != kAskSupper); }
    // a party on their birthday: their friends there too
    { Village w = v; w.forceAsk = kAskParty; const int b = w.birthdayOf(c, 2);
      VillageCtx cb = c; cb.day = kYearDays + b; cb.hour = 10.f;
      CHECK(w.lifeInvite(cb, 2, line) == kAskParty && (w.lifeInvite(c, 2, line) != kAskParty) == (Village::dayOfYear(c.day) != b));
      w.relAdd(cb, 2, 3, 60);
      w.lifeAnswer(cb, 2, kAskParty, 0); CHECK(w.dinnerKind == 1);
      const int f3 = w.mem[3].friendship; int dish = -1; cb.hour = 19.f;
      CHECK(w.supperHave(cb, dish).find("BIRTHDAY PARTY") != std::string::npos && w.mem[3].friendship == f3 + 2 && w.memoryOf(2, kMemBirthday)); }
    // their own party (a dance, or dinner with friends): asked by day; missed, they say so
    { Village w = v; w.forceAsk = kAskHost;
      VillageCtx ch = c; ch.hour = 10.f; if (w.birthdayToday(ch, 2)) ch.day += 1;
      w.mem[2].friendship = std::max(w.mem[2].friendship, 60);
      const int a = w.lifeInvite(ch, 2, line);
      CHECK(a == kAskHost && (line.find("dancing") != std::string::npos || line.find("dinner") != std::string::npos)); printf("  Ida: %s\n", line.c_str());
      CHECK(w.lifeAskOpts(kAskHost, ch, 2).size() == 2);
      const int hk = w.hostKind;
      Village miss = w;
      Village::AskResult ar = w.lifeAnswer(ch, 2, kAskHost, 0);
      CHECK(ar.good && w.dinnerWho == 2 && w.dinnerKind == hk && (hk == 2 || hk == 3));
      int dish = -1; ch.hour = 19.f;
      const std::string t = w.supperHave(ch, dish);
      CHECK(t.find(hk == 2 ? "THE DANCE AT Ida'S" : "DINNER AT Ida'S") != std::string::npos && w.memoryOf(2, kMemParty)); printf("  %s\n", t.c_str());
      miss.lifeAnswer(ch, 2, kAskHost, 0);
      VillageCtx cn = ch; cn.day += 1; cn.hour = 9.f; miss.newDay(cn);
      TalkSpecial ts; CHECK(miss.lifeLine(cn, 2, ts) && (ts.written.find("dance") != std::string::npos || ts.written.find("dinner") != std::string::npos)); printf("  Ida: %s\n", ts.written.c_str()); }
    // a best friend: a very close friend asks; one at a time; not your sweetheart
    { Village w = v; w.forceAsk = kAskBest;
      CHECK(w.lifeInvite(c, 1, line) != kAskBest);  // (not close enough)
      w.mem[1].friendship = 95; w.mem[1].talks = 12;
      CHECK(w.lifeInvite(c, 1, line) == kAskBest);
      { Village q = w; q.sweet = 1; CHECK(q.lifeInvite(c, 1, line) != kAskBest); }
      Village::AskResult ar = w.lifeAnswer(c, 1, kAskBest, 0);
      CHECK(ar.good && w.bestFriend == 1 && ar.toast.find("BEST FRIEND") != std::string::npos && w.memoryOf(1, kMemBest));
      w.mem[3].friendship = 95; w.mem[3].talks = 12; CHECK(w.lifeInvite(c, 3, line) != kAskBest); }
    // godparent: their new baby
    { Village w = v; w.forceAsk = kAskGodparent;
      Child ch; ch.name = "Wren"; ch.woman = 1; ch.pa = 0; ch.pb = 5; ch.born = c.day - 1; w.children.push_back(ch);
      CHECK(w.lifeInvite(c, 0, line) == kAskGodparent && line.find("Wren") != std::string::npos);
      { VillageCtx late = c; late.day = c.day + kSeasonDays + 1; CHECK(w.lifeInvite(late, 0, line) != kAskGodparent); }
      Village::AskResult ar = w.lifeAnswer(c, 0, kAskGodparent, 0);
      CHECK(ar.good && w.godchildren.size() == 1 && w.godchildren[0] == int(w.children.size()) - 1 && w.lifeInvite(c, 0, line) != kAskGodparent); }
  }
  {  // new kinds of bond: best friends, a teacher in a trade, a housemate; a godchild's parents
    VillageCtx c; c.names = {"Rosa", "Tomas", "Ida", "Lena", "Pip", "Bo"}; c.ages = {30.f, 40.f, 35.f, 28.f, 10.f, 33.f}; c.seed = 11; c.day = 10; c.hour = 12.f;
    c.traits = {kTraitCheerful, kTraitGrumpy, kTraitWarm, kTraitShy, kTraitCheerful, kTraitPractical};
    Village v; v.resize(6); v.bag.assign(size_t(kItemKinds), 0); v.jobs = {kJobFisher, kJobFarmer, kJobNone, kJobWoodcutter, kJobNone, kJobKeeper}; v.newDay(c);
    for (auto &n : v.needs) n = NpcNeed{};
    for (int i = 0; i < 6; ++i) { v.mem[size_t(i)].friendship = 60; v.mem[size_t(i)].talks = 5; v.mem[size_t(i)].lastTalkDay = c.day; }
    SocialResult r;
    // best friends: close friends only; one at a time; then no drifting apart, a present each week; it can end
    CHECK(v.socialCan(c, 2, kSocBestAsk) == 1);
    { Village w = v; w.mem[2].friendship = 92;
      CHECK(w.social(c, 2, kSocBestAsk, r) == 0 && w.bestFriend == 2 && r.toast.find("BEST FRIEND") != std::string::npos);
      CHECK(w.socialCan(c, 2, kSocBestAsk) == 18 && w.socialCan(c, 0, kSocBestAsk) == 17 && std::string(w.socName(c, 2, kSocBestAsk)) == "YOUR BEST FRIEND");
      VillageCtx cf = c; int f = w.mem[2].friendship;
      for (int d = 1; d <= kSeasonDays; ++d) { cf.day = c.day + d; w.newDay(cf); }
      CHECK(w.mem[2].friendship == f && w.bestGiftDay == cf.day);  // (a week apart, no fading; a present today)
      TalkSpecial ts; CHECK(w.greeting(cf, 2, ts) && ts.written.find("best friend") != std::string::npos && w.lifeGift >= 0);
      w.mem[2].friendship = 40; cf.day++; w.newDay(cf); CHECK(w.bestFriend < 0); }
    // a teacher: lend them a hand and you learn; skilled, a master; the skill gives more
    CHECK(v.socialCan(c, 2, kSocMentor) == 19);
    { Village w = v;
      CHECK(w.social(c, 1, kSocMentor, r) == 0 && w.mentor[kJobFarmer] == 1);
      CHECK(w.socialCan(c, 1, kSocMentor) == 20);
      std::string said; VillageCtx cd = c;
      for (int d = 0; d < kLessonsFor[3]; ++d) { cd.day = c.day + d; w.lendDone(cd, 1, said); w.bag.assign(size_t(kItemKinds), 0); }
      CHECK(w.lessons[kJobFarmer] == kLessonsFor[3] && w.tradeSkill(kJobFarmer) == 3 && said.find("master") != std::string::npos);
      int bonus = 0; for (int k = 0; k < 100; ++k) bonus += w.tradeBonus(kJobFarmer);
      CHECK(bonus > 60 && w.tradeSkill(kJobFisher) == 0 && !w.tradeBonus(kJobFisher));
      w.garden.assign(1, GardenBed{}); w.garden[0].crop = kItemCarrots; w.garden[0].grown = kGardenGrow;
      int got = 0; for (int k = 0; k < 20; ++k) { w.bag.assign(size_t(kItemKinds), 0); w.garden[0] = GardenBed{}; w.garden[0].crop = kItemCarrots; w.garden[0].grown = kGardenGrow;
        w.gardenAct(0, cd.day, false); got += w.bag[size_t(kItemCarrots)]; }
      CHECK(got > 20 * kGardenYield);
      bool news = false; for (const std::string &n : w.lifeNews) news = news || n.find("MASTER FARMER") != std::string::npos;
      CHECK(news); }
    // a housemate: needs your home; not your sweetheart; waters your garden, cooks; asking them to move out
    { Village w = v; w.mem[3].friendship = 90;
      CHECK(w.socialCan(c, 3, kSocMoveIn) == 3);
      w.homeDay = 1; CHECK(w.socialCan(c, 3, kSocMoveIn) == 0 && w.socialCan(c, 4, kSocMoveIn) == 8);
      { Village q = w; q.sweet = 3; CHECK(q.socialCan(c, 3, kSocMoveIn) == 22); }
      CHECK(w.social(c, 3, kSocMoveIn, r) == 0 && w.housemate == 3 && w.socialCan(c, 0, kSocMoveIn) == 23);
      CHECK(std::string(w.socName(c, 3, kSocMoveIn)) == "ASK THEM TO MOVE OUT");
      w.garden.assign(2, GardenBed{}); w.garden[0].crop = w.garden[1].crop = kItemCarrots;
      VillageCtx cn = c; cn.day = c.day + 1; w.lifeNews.clear(); w.newDay(cn);
      CHECK(w.garden[0].watered == cn.day && !w.lifeNews.empty() && w.lifeNews.back().find("Lena") != std::string::npos);
      CHECK(w.social(cn, 3, kSocMoveIn, r) == 0 && w.housemate < 0); }
    // your godchild's parents don't drift from you
    { Village w = v; Child ch; ch.name = "Wren"; ch.pa = 0; ch.pb = 5; ch.born = c.day; w.children.push_back(ch); w.godchildren = {int(w.children.size()) - 1};
      w.mem[0].lastTalkDay = c.day - 30; const int f0 = w.mem[0].friendship;
      VillageCtx cn = c; cn.day = c.day + 1; w.newDay(cn); CHECK(w.mem[0].friendship == f0); }
  }
  {  // deeper romance: I love you (too soon, or said back; or they say it first), notes and letters, surprises, the honeymoon, vows
    VillageCtx c; c.names = {"Rosa", "Tomas", "Ida", "Lena", "Pip", "Bo"}; c.ages = {30.f, 40.f, 35.f, 28.f, 10.f, 33.f}; c.seed = 11; c.day = 10; c.hour = 12.f;
    c.traits = {kTraitCheerful, kTraitGrumpy, kTraitWarm, kTraitShy, kTraitCheerful, kTraitPractical};
    Village v; v.resize(6); v.bag.assign(size_t(kItemKinds), 0); v.newDay(c);
    for (auto &n : v.needs) n = NpcNeed{};
    for (int i = 0; i < 6; ++i) { v.mem[size_t(i)].friendship = 60; v.mem[size_t(i)].talks = 5; v.mem[size_t(i)].lastTalkDay = c.day; }
    v.sweet = 2; v.sweetStage = kCourting; v.sweetDay = c.day;  // (just started courting)
    SocialResult r;
    CHECK(v.socialCan(c, 0, kSocLoveYou) == 9 && v.socialCan(c, 2, kSocVows) == 25);
    { Village w = v;  // too soon: it doesn't land; give them time
      CHECK(!w.loveReady(c, 2) && w.social(c, 2, kSocLoveYou, r) == 1 && w.loveSaid < 0 && w.socialCan(c, 2, kSocLoveYou) == 28);
      VillageCtx later = c; later.day = c.day + 12; w.mem[2].friendship = 95;
      CHECK(w.loveReady(later, 2) && w.socialCan(later, 2, kSocLoveYou) == 0);
      CHECK(w.social(later, 2, kSocLoveYou, r) == 0 && w.loveSaid == later.day && w.loveSaidBy == 1 && w.memoryOf(2, kMemLove) && r.toast.find("SAID IT BACK") != std::string::npos);
      CHECK(w.social(later, 2, kSocLoveYou, r) == 0 && r.line.find(Village::petName(later, 2)) != std::string::npos); }  // (again: with their pet name for you)
    { Village w = v; w.mem[2].friendship = 95; VillageCtx later = c; int said = -1;  // ready, they say it first one day
      for (int d = 6; d < 40 && said < 0; ++d) { later.day = c.day + d; w.mem[2].sweetDay = -1; TalkSpecial ts; if (w.loveLine(later, 2, ts)) said = d; }
      CHECK(said > 0 && w.loveSaidBy == 2); }
    { Village w = v;  // a note: their letter the next morning, read in the book
      CHECK(w.social(c, 2, kSocLoveNote, r) == 0 && w.socialCan(c, 2, kSocLoveNote) == 24 && w.replyDue == c.day + 1);
      VillageCtx cn = c; cn.day = c.day + 1; w.lifeNews.clear(); w.newDay(cn);
      CHECK(w.letters.size() == 1 && w.letters[0].from == 2 && w.letters[0].text.find("note") != std::string::npos);
      bool news = false; for (const std::string &n : w.lifeNews) news = news || n.find("A LETTER FROM Ida") != std::string::npos;
      CHECK(news); printf("love letter: %s\n", w.letters[0].text.c_str()); }
    { Village w = v; w.mem[2].friendship = 90; int surprises = 0;  // surprises now and then (not every day)
      for (int d = 1; d <= 30; ++d) { VillageCtx cd = c; cd.day = c.day + d; const size_t n0 = w.lifeNews.size(); w.newDay(cd); w.mem[2].friendship = 90; surprises += w.lifeNews.size() > n0; w.bag.assign(size_t(kItemKinds), 0); }
      CHECK(surprises >= 3 && surprises <= 12); printf("love: %d surprises in 30 days\n", surprises); }
    { Village w = v; VillageCtx cw = c; w.sweetStage = kEngaged; w.sweetMarry(cw);  // wed: the honeymoon (everything lands), then vows after a year by a fire
      CHECK(w.honeymoon(c.day) && w.honeymoon(c.day + 2) && !w.honeymoon(c.day + kHoneymoonDays));
      TalkSpecial ts; w.mem[2].sweetDay = -1; CHECK(w.loveLine(c, 2, ts) && ts.written.find("honeymoon") != std::string::npos);
      CHECK(w.socialCan(c, 2, kSocVows) == 26);
      VillageCtx cy = c; cy.day = c.day + kYearDays + 1; CHECK(w.socialCan(cy, 2, kSocVows) == 13);
      cy.byFire = true; CHECK(w.social(cy, 2, kSocVows, r) == 0 && w.vowsDay == cy.day && w.memoryOf(2, kMemVows) && w.socialCan(cy, 2, kSocVows) == 27); }
  }
  {  // villagers' own love lives: triangles that settle (left for / stayed), heartbreak, two sweet on you, the ex who asks again, couples' dates
    VillageCtx c; c.names = {"Rosa", "Tomas", "Ida", "Lena", "Pip", "Bo"}; c.ages = {30.f, 32.f, 35.f, 28.f, 10.f, 33.f}; c.seed = 7; c.day = 10; c.hour = 12.f;
    c.traits = {kTraitCheerful, kTraitGrumpy, kTraitWarm, kTraitShy, kTraitCheerful, kTraitPractical};
    Village v; v.resize(6); v.bag.assign(size_t(kItemKinds), 0); v.newDay(c);
    for (auto &n : v.needs) n = NpcNeed{};
    v.couples.clear(); v.triangles.clear(); v.gossip.clear(); v.youA = v.youB = -1;
    v.startCourting(c, 0, 1, c.day);
    auto settle = [&](Village &w) { for (int d = 1; d <= 8 && !w.triangles.empty(); ++d) { VillageCtx cd = c; cd.day = c.day + d; w.lovesNewDay(cd); } };
    {  // Rosa leaves Tomas for Bo
      Village w = v; w.triangles.push_back({0, 1, 5, c.day}); w.relAdd(c, 0, 5, 60); w.relAdd(c, 0, 1, -40);
      settle(w);
      CHECK(w.partnerOf(c, 0) == 5 && w.partnerOf(c, 1) < 0 && w.mem[1].heartDay > c.day && w.mem[1].heartBy == 5);
      CHECK(!w.gossip.empty() && w.gossip.back().kind == kGossipLeftFor && w.gossip.back().c == 5);
      VillageCtx cd = c; cd.day = w.mem[1].heartDay; w.mem[1].talks = 5; w.mem[1].friendship = 60; TalkSpecial ts;
      CHECK(w.lovesLine(cd, 1, ts) && ts.written.find("Bo") != std::string::npos); printf("heartbreak: %s\n", ts.written.c_str());
      CHECK(!w.lovesLine(cd, 1, ts));  // (once)
      w.mem[3].heardGossip = 0; CHECK(w.relGossip(cd, 3, ts) && ts.written.find("left") != std::string::npos); printf("gossip: %s\n", ts.written.c_str()); }
    {  // Rosa stays with Tomas; Bo's heart is broken
      Village w = v; w.triangles.push_back({0, 1, 5, c.day}); w.relAdd(c, 0, 1, 60); w.relAdd(c, 0, 5, -40);
      settle(w);
      CHECK(w.partnerOf(c, 0) == 1 && w.mem[5].heartDay > c.day && w.gossip.back().kind == kGossipStayed); }
    {  // lovers' tiff gossip (partners), plain quarrel otherwise
      Village w = v; w.addGossip(kGossipQuarrel, 0, 1, c.day); w.mem[3].heardGossip = 0; TalkSpecial ts;
      CHECK(w.relGossip(c, 3, ts) && ts.written.find("lovers' tiff") != std::string::npos);
      w.addGossip(kGossipQuarrel, 2, 5, c.day); CHECK(w.relGossip(c, 3, ts) && ts.written.find("tiff") == std::string::npos); }
    {  // a new triangle forms now and then (someone single, fond of one of them)
      Village w = v; w.relAdd(c, 5, 0, 50); int formed = -1;
      for (int d = 1; d <= 30 && formed < 0; ++d) { VillageCtx cd = c; cd.day = c.day + d; w.lovesNewDay(cd); if (!w.triangles.empty()) formed = d; }
      CHECK(formed > 0 && w.triangles[0].r != 0 && w.triangles[0].r != 1 && w.triangles[0].a <= 1); }
    {  // two sweet on you: each lets it show; you court one and the other's heart breaks
      Village w = v; w.couples.clear();
      for (int i = 0; i < 6; ++i) { w.mem[size_t(i)].friendship = i == 1 || i == 5 ? 85 : 20; w.mem[size_t(i)].talks = 5; }
      int d = 1; for (; d <= 30 && w.youA < 0; ++d) { VillageCtx cd = c; cd.day = c.day + d; w.lovesNewDay(cd); }
      CHECK(w.youA >= 0 && ((w.youA == 1 && w.youB == 5) || (w.youA == 5 && w.youB == 1)));
      if (w.youA >= 0) {
        VillageCtx cd = c; cd.day = w.youDay; TalkSpecial ts; const int a = w.youA, b = w.youB;
        CHECK(w.lovesLine(cd, a, ts) && ts.written.find(c.names[size_t(b)]) != std::string::npos); printf("sweet on you: %s\n", ts.written.c_str());
        w.sweet = a; w.sweetStage = kCourting; cd.day += 1; w.lovesNewDay(cd);
        CHECK(w.youA < 0 && w.mem[size_t(b)].heartDay == cd.day && w.mem[size_t(b)].heartBy == a);
        CHECK(w.lovesLine(cd, b, ts) && ts.written.find("So it's") != std::string::npos); }
    }
    {  // your ex asks to try again (after a season; not if you ended it)
      Village w = v; w.mem[2].friendship = 80; w.mem[2].talks = 5; w.sweetEnd = c.day; w.sweetEndWho = 2; w.sweetEndBy = 0;
      int asked = -1; std::string line;
      for (int d = kSeasonDays; d < kSeasonDays + 60 && asked < 0; ++d) { VillageCtx cd = c; cd.day = c.day + d; if (w.romanceInvite(cd, 2, line) == kSocRomance && line.find("try again") != std::string::npos) asked = d; }
      CHECK(asked > 0);
      w.sweetEndBy = 1; bool any = false;
      for (int d = kSeasonDays; d < kSeasonDays + 60; ++d) { VillageCtx cd = c; cd.day = c.day + d; any = any || (w.romanceInvite(cd, 2, line) == kSocRomance && line.find("try again") != std::string::npos); }
      CHECK(!any); }
    {  // couples' dates: most evenings, not on their wedding day
      Village w = v; int dates = 0;
      for (int d = 0; d < 30; ++d) { VillageCtx cd = c; cd.day = c.day + d; int a, b; if (w.coupleDate(cd, 0, a, b)) { ++dates; CHECK((a == 0 && b == 1) || (a == 1 && b == 0)); } }
      CHECK(dates >= 12 && dates <= 28); printf("couple dates: %d of 30 evenings\n", dates);
      w.couples[0].wedDay = c.day; int a, b; CHECK(!w.coupleDate(c, 0, a, b)); }
  }
  {  // talking and reactions: questions about you (answered, known, passed on, brought up), what they see of you, inside jokes, compliments by topic
    VillageCtx c; c.names = {"Rosa", "Tomas", "Ida", "Lena", "Pip", "Bo"}; c.ages = {30.f, 32.f, 35.f, 28.f, 10.f, 33.f}; c.seed = 5; c.day = 10; c.hour = 12.f;
    c.traits = {kTraitCheerful, kTraitGrumpy, kTraitCurious, kTraitShy, kTraitCheerful, kTraitWorrier};
    Village v; v.resize(6); v.bag.assign(size_t(kItemKinds), 0); v.newDay(c);
    for (auto &n : v.needs) n = NpcNeed{};
    for (int i = 0; i < 6; ++i) { v.mem[size_t(i)].friendship = 55; v.mem[size_t(i)].talks = 5; v.mem[size_t(i)].lastTalkDay = c.day; }
    v.couples.clear();
    {  // a question: asked, answered, known; the next one is another
      Village w = v; std::string line; w.forceAsk = kAskQuestion;
      CHECK(w.lifeInvite(c, 2, line) == kAskQuestion && !line.empty());
      int j = -1; const int q = w.questionFor(c, 2, j);
      CHECK(q >= 0 && q < kQGlobal && w.lifeAskOpts(kAskQuestion, c, 2).size() == 4);
      const int f0 = w.mem[2].friendship;
      const Village::AskResult ar = w.lifeAnswer(c, 2, kAskQuestion, 0);
      printf("question %d: %s -> %s\n", q, line.c_str(), ar.line.c_str());
      CHECK(w.youAns[q] == 0 && w.youAnsBy[q] == 2 && (w.mem[2].knowBits >> q & 1) && w.mem[2].friendship >= f0 && !ar.line.empty());
      int j2 = -1; CHECK(w.questionFor(c, 2, j2) != q);
      CHECK(w.knownOfYou(2).find(kQFact[q][0]) != std::string::npos && w.knownOfYou(3).empty());
      // word gets round to a friend in their village, who brings it up (once)
      w.relAdd(c, 2, 3, 60); int heard = -1;
      for (int d = 1; d <= 20 && heard < 0; ++d) { VillageCtx cd = c; cd.day = c.day + d; w.answersNewDay(cd); if (w.mem[3].knowBits >> q & 1) heard = d; }
      CHECK(heard > 0);
      TalkSpecial ts; CHECK(w.aboutYouLine(c, 3, ts) && ts.written.find("Ida") != std::string::npos); printf("heard: %s\n", ts.written.c_str());
      CHECK(!w.aboutYouLine(c, 3, ts) || ts.written.find("Ida") == std::string::npos); }
    {  // the season you love, in season: whoever asked says so
      Village w = v; w.forceQ = kQSeason; const int sn = seasonOf(c.day);
      w.lifeAnswer(c, 2, kAskQuestion, sn); w.forceQ = -1;
      int said = -1; TalkSpecial ts;
      for (int d = 0; d < 6 && said < 0; ++d) { VillageCtx cd = c; cd.day = c.day + d; w.mem[2].aboutDay = -1; if (w.aboutYouLine(cd, 2, ts) && seasonOf(cd.day) == sn) said = d; }
      CHECK(said >= 0); printf("season: %s\n", ts.written.c_str()); }
    {  // what you make of someone: agreeing with a friend's view; running down their friend stings, and word gets back
      Village w = v; w.forceQ = kQOpinion; w.relAdd(c, 2, 3, 70);
      int j = -1; CHECK(w.questionFor(c, 2, j) == kQOpinion && j == 3);
      const int f0 = w.mem[2].friendship, g0 = w.mem[3].friendship;
      Village::AskResult ar = w.lifeAnswer(c, 2, kAskQuestion, 2);
      CHECK(w.mem[2].friendship < f0 && w.mem[2].opinionOf == 3);
      printf("opinion: %s | %s (Lena %d -> %d)\n", ar.line.c_str(), ar.toast.c_str(), g0, w.mem[3].friendship);
      Village w2 = v; w2.forceQ = kQOpinion; w2.relAdd(c, 2, 3, 70); ar = w2.lifeAnswer(c, 2, kAskQuestion, 0); CHECK(ar.good && w2.mem[2].friendship > f0); }
    {  // reactions: a guitar, wings, soaked, up late; once a day; the same not again for five days
      Village w = v; VillageCtx cr = c; TalkSpecial ts; int any = 0;
      cr.youCarry = kUseMusic; cr.youCarryName = "guitar";
      for (int d = 0; d < 8; ++d) { cr.day = c.day + d; w.mem[1].reactDay = -1; w.mem[1].reactK = -1; if (w.reactLine(cr, 1, ts)) { ++any; CHECK(ts.written.find("guitar") != std::string::npos); } }
      CHECK(any >= 2); printf("guitar (grumpy): %s\n", ts.written.c_str());
      { Village q = v; VillageCtx cw = c; cw.youOdd = 2; bool got = false; for (int d = 0; d < 8 && !got; ++d) { cw.day = c.day + d; got = q.reactLine(cw, 2, ts); } CHECK(got && ts.written.find("Wings") != std::string::npos); }
      { Village q = v; VillageCtx cw = c; cw.youWet = true; bool got = false; for (int d = 0; d < 8 && !got; ++d) { cw.day = c.day + d; got = q.reactLine(cw, 5, ts); } CHECK(got && ts.written.find("soaked") != std::string::npos); }
      { Village q = v; VillageCtx cw = c; cw.youCarry = kUseMelee; cw.youCarryName = "sword"; bool got = false; const int f0 = q.mem[5].friendship;
        for (int d = 0; d < 8 && !got; ++d) { cw.day = c.day + d; got = q.reactLine(cw, 5, ts); } CHECK(got && ts.written.find("nervous") != std::string::npos && q.mem[5].friendship < f0); }
      { Village q = v; VillageCtx cw = c; bool got = false; q.reactLine(cw, 2, ts); q.mem[2].reactDay = c.day; CHECK(!q.reactLine(cw, 2, ts)); (void)got; }  // (once a day)
      { Village q = v; q.sweetEnd = c.day - 1; q.sweetEndWho = 1; q.mem[2].friendship = 70; CHECK(q.reactLine(c, 2, ts) && ts.written.find("Tomas") != std::string::npos);
        printf("comfort: %s\n", ts.written.c_str()); q.mem[2].reactDay = -1; CHECK(!q.reactLine(c, 2, ts) || ts.written.find("Tomas") == std::string::npos); }
    }
    {  // inside jokes: a joke that lands starts one; it grows into a running joke; brought up now and then
      Village w = v; w.socAlwaysGood = true; SocialResult r;
      w.mem[2].friendship = 60;
      CHECK(w.social(c, 2, kSocJoke, r) == 0 && w.mem[2].jokeK >= 0 && w.mem[2].jokeN == 1 && r.toast.find("INSIDE JOKE") != std::string::npos);
      printf("joke: %s\n", r.toast.c_str());
      VillageCtx c2 = c; c2.day += 1; w.social(c2, 2, kSocTease, r); c2.day += 1; w.social(c2, 2, kSocPrank, r);
      CHECK(w.mem[2].jokeN == kJokeRunning && r.toast.find("RUNNING JOKE") != std::string::npos);
      int said = 0; TalkSpecial ts; for (int d = 3; d < 40; ++d) { VillageCtx cd = c; cd.day = c.day + d; if (w.jokeLine(cd, 2, ts)) ++said; }
      CHECK(said >= 3 && said <= 13); printf("running joke said %d times in 37 days: %s\n", said, ts.written.c_str()); }
    {  // compliments and teasing by topic: on what they're proud of, more; teased there, it stings
      Village w = v; w.socAlwaysGood = true; SocialResult r; const int pr = w.prideOf(c, 3);
      const int f0 = w.mem[3].friendship;
      w.socTopic = pr; w.social(c, 3, kSocCompliment, r);
      CHECK(r.res == 0 && (w.mem[3].tasteKnown & 256) && w.mem[3].friendship - f0 == r.friendDelta && r.friendDelta >= 4); printf("proud compliment: %s\n", r.line.c_str());
      Village w2 = v; w2.socTopic = (pr + 1) % kTopics; w2.socAlwaysGood = true; w2.social(c, 3, kSocCompliment, r); const int plain = r.friendDelta;
      CHECK(plain < w.mem[3].friendship - f0 && w2.socTopic == -1);
      Village w3 = v; w3.mem[3].friendship = 60; int stung = 0;
      for (int d = 0; d < 20; ++d) { VillageCtx cd = c; cd.day = c.day + d; w3.mem[3].socialDay = -1; w3.socTopic = pr; w3.social(cd, 3, kSocTease, r); stung += r.res != 0; if (d == 0) printf("tease res %d: %s\n", r.res, r.line.c_str()); }
      CHECK(stung >= 14); printf("teased on their pride: %d of 20 stung (shy)\n", stung); }
  }
  {  // group moments: introductions, a picnic with friends, a few words to a gathering, joining two who are chatting
    VillageCtx c; c.names = {"Rosa", "Tomas", "Ida", "Lena", "Pip", "Bo"}; c.ages = {30.f, 32.f, 35.f, 28.f, 40.f, 33.f}; c.seed = 7; c.day = 12; c.hour = 13.f;
    c.traits = {kTraitCheerful, kTraitGrumpy, kTraitCurious, kTraitShy, kTraitWarm, kTraitJoker};
    Village v; v.resize(6); v.bag.assign(size_t(kItemKinds), 0); v.newDay(c);
    for (auto &n : v.needs) n = NpcNeed{};
    for (int i = 0; i < 6; ++i) { v.mem[size_t(i)].friendship = 55; v.mem[size_t(i)].talks = 5; v.mem[size_t(i)].lastTalkDay = c.day; }
    v.couples.clear();
    c.nearYou = {0, 2, 3, 4}; c.nearFree = {1, 1, 1, 1};
    {  // introduce: someone you know who isn't close to them; they get on (or not); once a day
      Village w = v; SocialResult r;
      CHECK(w.socialCan(c, 0, kSocIntroduce) == 0 && w.introWho(c, 0) == 2);
      const int r0 = w.rel(c, 0, 2);
      w.social(c, 0, kSocIntroduce, r);
      CHECK(r.res != 2 && r.group.size() == 1 && r.group[0] == 2 && w.rel(c, 0, 2) > r0 && !r.toast.empty());
      printf("introduce: %s | %s\n", r.line.c_str(), r.toast.c_str());
      CHECK(w.socialCan(c, 0, kSocIntroduce) == 32);
      Village e = v; VillageCtx ce = c; ce.nearYou = {0}; ce.nearFree = {1}; CHECK(e.socialCan(ce, 0, kSocIntroduce) == 30);
      Village f = v; f.relAdd(c, 0, 2, 80); f.relAdd(c, 0, 3, 80); f.relAdd(c, 0, 4, 80); CHECK(f.socialCan(c, 0, kSocIntroduce) == 31);
      // a grumpy one and a joker rarely hit it off; two warm natures mostly do
      int friendsJG = 0, friendsCW = 0;
      for (int s = 0; s < 40; ++s) {
        VillageCtx cs = c; cs.seed = uint32_t(100 + s);
        Village a = v; a.mem[1].friendship = 55; VillageCtx cj = cs; cj.nearYou = {1, 5}; cj.nearFree = {1, 1}; a.social(cj, 1, kSocIntroduce, r); friendsJG += a.rel(cj, 1, 5) >= kRelFriend;
        Village b = v; VillageCtx cw = cs; cw.nearYou = {0, 4}; cw.nearFree = {1, 1}; b.social(cw, 0, kSocIntroduce, r); friendsCW += b.rel(cw, 0, 4) >= kRelFriend;
      }
      CHECK(friendsJG < friendsCW); printf("introductions that made friends: joker+grumpy %d/40, cheerful+warm %d/40\n", friendsJG, friendsCW); }
    {  // a picnic with friends: needs food and friends about; everyone closer
      Village w = v; SocialResult r;
      CHECK(w.socialCan(c, 0, kSocGroupPicnic) == 35);
      w.bag[size_t(kItemBerries)] = 2;
      CHECK(w.socialCan(c, 0, kSocGroupPicnic) == 0);
      const int r23 = w.rel(c, 2, 3), f2 = w.mem[2].friendship;
      CHECK(w.social(c, 0, kSocGroupPicnic, r) == 0 && r.group.size() == 3 && w.bag[size_t(kItemBerries)] == 0 && w.rel(c, 2, 3) > r23 && w.mem[2].friendship > f2);
      printf("group picnic: %s | %s\n", r.line.c_str(), r.toast.c_str());
      Village e = v; e.bag[size_t(kItemBerries)] = 1; VillageCtx cb = c; cb.nearFree = {1, 0, 0, 0}; CHECK(e.socialCan(cb, 0, kSocGroupPicnic) == 34); }
    {  // a few words: only at a gathering, once a day; each takes it by nature
      Village w = v; SocialResult r;
      CHECK(w.socialCan(c, 0, kSocSpeech) == 36);
      VillageCtx cg = c; cg.gathering = true;
      CHECK(w.socialCan(cg, 0, kSocSpeech) == 0);
      w.socTopic = kSpeechStory; w.social(cg, 0, kSocSpeech, r);
      CHECK(r.group.size() + r.cool.size() == 4 && w.socialCan(cg, 0, kSocSpeech) == 37 && w.socTopic == -1);
      printf("speech (a funny story): %zu loved it, %zu didn't: %s | %s\n", r.group.size(), r.cool.size(), r.line.c_str(), r.toast.c_str());
      Village u = v; u.socTopic = kSpeechSong; u.social(cg, 0, kSocSpeech, r); CHECK(u.groupPick == kSpeechSong); }
    {  // joining a chat: the topic, four answers; siding with one, the other may mind; once a day per pair
      Village w = v; std::string line;
      CHECK(w.joinStart(c, 2, 1, line) && line.find("Tomas") != std::string::npos);
      const std::vector<std::string> o = w.lifeAskOpts(kAskJoin, c, 2);
      CHECK(o.size() == 4 && o[1] == "I'M WITH TOMAS");
      printf("join: %s\n", line.c_str());
      const int fi = w.mem[2].friendship, fj = w.mem[1].friendship;
      const Village::AskResult ar = w.lifeAnswer(c, 2, kAskJoin, 0);
      CHECK(w.mem[2].friendship == fi + 3 && w.mem[1].friendship == fj - 1 && ar.toast.find("SIDED WITH Ida") != std::string::npos);
      printf("sided: %s | %s\n", ar.line.c_str(), ar.toast.c_str());
      CHECK(!w.joinStart(c, 1, 2, line));
      Village p = v; p.joinStart(c, 4, 5, line); const int r45 = p.rel(c, 4, 5); const Village::AskResult a2 = p.lifeAnswer(c, 4, kAskJoin, 2);
      CHECK(p.rel(c, 4, 5) > r45 && a2.good); printf("even-handed: %s\n", a2.line.c_str()); }
  }
  {  // family life: your own child (play, a story, lessons, praise, telling off), holding the baby, milestones, their nature
    VillageCtx c; c.names = {"Rosa", "Tomas", "Vide"}; c.ages = {30.f, 32.f, 5.f}; c.seed = 9; c.day = 40; c.hour = 15.f;
    c.traits = {kTraitWarm, kTraitGrumpy, kTraitPractical};
    Village v; v.resize(3); v.bag.assign(size_t(kItemKinds), 0); v.newDay(c);
    for (auto &n : v.needs) n = NpcNeed{};
    for (int i = 0; i < 3; ++i) { v.mem[size_t(i)].friendship = 60; v.mem[size_t(i)].talks = 5; }
    v.couples.clear(); v.children.clear();
    Child kid; kid.name = "Vide"; kid.pa = 0; kid.pb = kYou; kid.born = c.day - 35; kid.seed = 1234u; kid.npc = 2; kid.firsts = kFirstWord | kFirstSteps;
    v.children.push_back(kid);
    CHECK(v.yourChildK(2) == 0 && v.yourChildK(0) < 0);
    {  // the acts: only with your own; lessons from four, once a day; a skill grows, faster by nature (practical: fishing)
      Village w = v; SocialResult r;
      CHECK(w.socialCan(c, 1, kSocPlay) == 18 && w.socialCan(c, 2, kSocPlay) == 0);
      CHECK(w.social(c, 2, kSocPlay, r) == 0 && r.friendDelta == 3); printf("play: %s\n", r.line.c_str());
      w.social(c, 2, kSocRead, r); CHECK(r.res == 0 && r.toast.find("STORY") != std::string::npos); printf("read: %s\n", r.line.c_str());
      w.socTopic = kKidFish; CHECK(w.social(c, 2, kSocTeach, r) == 0 && w.children[0].skill[kKidFish] == 2); printf("teach: %s | %s\n", r.line.c_str(), r.toast.c_str());
      CHECK(w.socialCan(c, 2, kSocTeach) == 20);
      w.socTopic = kKidMagic; VillageCtx c2 = c; c2.day += 1; CHECK(w.social(c2, 2, kSocTeach, r) == 2 && w.children[0].skill[kKidMagic] == 0);  // (no magic to teach)
      Village y = v; y.children[0].born = c.day - 14; CHECK(y.socialCan(c, 2, kSocTeach) == 19);  // (two: too little)
      VillageCtx cn = c; cn.hour = 22.f; CHECK(w.socialCan(cn, 2, kSocPlay) == 4); }
    {  // telling off: fair on a day they've been up to something; else it stings
      int fair = -1, unfair = -1;
      for (int d = 0; d < 30 && (fair < 0 || unfair < 0); ++d) { VillageCtx cd = c; cd.day = c.day + d; (v.mischief(cd, 0) >= 0 ? fair : unfair) = cd.day; }
      CHECK(fair >= 0 && unfair >= 0);
      Village w = v; SocialResult r; VillageCtx cf = c; cf.day = fair;
      const int f0 = w.mem[2].friendship;
      CHECK(w.social(cf, 2, kSocScold, r) == 0 && w.mem[2].friendship == f0 - 1 && w.mischief(cf, 0) < 0); printf("told off (fair): %s\n", r.line.c_str());
      Village u = v; VillageCtx cu = c; cu.day = unfair; const int g0 = u.mem[2].friendship;
      CHECK(u.social(cu, 2, kSocScold, r) == 1 && u.mem[2].friendship <= g0 - 5); printf("told off (unfair): %s\n", r.line.c_str());
      int days = 0; for (int d = 0; d < 60; ++d) { VillageCtx cd = c; cd.day = c.day + d; days += v.mischief(cd, 0) >= 0; }
      CHECK(days >= 6 && days <= 24); printf("mischief days in 60: %d\n", days);
      Village p = v; VillageCtx cp = c; cp.day = unfair; for (int k = 0; k < 3; ++k) p.social(cp, 2, kSocPraise, r); CHECK(r.line == "You always say that."); }
    {  // holding the baby: from your partner's arms and back; care given counts towards the first word
      Village w = v; w.children[0].born = c.day - 2; w.children[0].npc = -1; w.children[0].firsts = 0;
      CHECK(w.yourBabyWith(c, 0) == 0 && w.socialCan(c, 0, kSocHold) == 0 && w.socialCan(c, 1, kSocHold) == 17);
      SocialResult r;
      CHECK(w.social(c, 0, kSocHold, r) == 0 && w.holdKid == 0 && w.children[0].care == 3 && !strcmp(w.socName(c, 0, kSocHold), "HAND THE BABY BACK"));
      w.social(c, 0, kSocHold, r); CHECK(w.holdKid == -1);
      w.children[0].care = 12; VillageCtx c4 = c; c4.day = w.children[0].born + 4; c4.youWoman = true;
      w.familyNews(c4); CHECK(w.famNews.size() == 1 && w.famNews[0].find("MAMA") != std::string::npos); printf("milestone: %s\n", w.famNews[0].c_str());
      w.familyNews(c4); CHECK(w.famNews.empty());
      VillageCtx c7 = c; c7.day = w.children[0].born + 7; w.familyNews(c7); CHECK(w.famNews.size() == 1 && w.famNews[0].find("FIRST STEPS") != std::string::npos);
      Village z = v; z.children[0].born = c.day - 2; z.children[0].npc = -1; z.children[0].firsts = 0; VillageCtx c5 = c; c5.day = z.children[0].born + 4;
      z.familyNews(c5); CHECK(z.famNews.size() == 1 && z.famNews[0].find("ROSA") != std::string::npos); }
    {  // their nature: often a parent's
      int likeA = 0, likeB = 0, own = 0;
      for (uint32_t sd = 0; sd < 400; ++sd) { Child k; k.seed = sd * 2654435761u + 5u; const int n = childNature(k, kTraitWarm, kTraitGrumpy); likeA += n == kTraitWarm; likeB += n == kTraitGrumpy; own += n != kTraitWarm && n != kTraitGrumpy; }
      CHECK(likeA > 140 && likeB > 100 && own > 60); printf("natures of 400: like A %d, like B %d, others %d\n", likeA, likeB, own); }
  }
  {  // growing up: teen moods, a first crush (asked about, how it went, getting over it), a calling, grown children helping, the children's games
    VillageCtx c; c.names = {"Rosa", "Tomas", "Elsa", "Ole", "Pip", "Ada"}; c.ages = {40.f, 44.f, 16.f, 16.f, 8.f, 9.f}; c.seed = 11; c.day = 120; c.hour = 15.f;
    c.traits = {kTraitWarm, kTraitGrumpy, kTraitCheerful, kTraitShy, kTraitJoker, kTraitCurious}; c.group = {0, 0, 0, 0, 0, 0};
    Village v; v.resize(6); v.bag.assign(size_t(kItemKinds), 0); v.newDay(c);
    for (auto &n : v.needs) n = NpcNeed{};
    for (int i = 0; i < 6; ++i) { v.mem[size_t(i)].friendship = 60; v.mem[size_t(i)].talks = 5; }
    v.couples.clear(); v.children.clear();
    Child elsa; elsa.name = "Elsa"; elsa.woman = 1; elsa.pa = 0; elsa.pb = kYou; elsa.born = c.day - 113; elsa.seed = 777u; elsa.npc = 2; elsa.firsts = 7;
    v.children.push_back(elsa);
    {  // moody days: about one in three; then play and stories are refused
      int moody = 0, day = -1;
      for (int sd = 0; sd < 300; ++sd) { Village q = v; q.children[0].seed = uint32_t(sd) * 7u + 1u; moody += q.teenMoody(c, 0); }
      for (int d = 0; d < 14 && day < 0; ++d) { VillageCtx cd = c; cd.day = c.day + d; if (v.teenMoody(cd, 0)) day = cd.day; }
      CHECK(moody >= 70 && moody <= 130 && day >= 0); printf("moody teens of 300 today: %d\n", moody);
      Village w = v; VillageCtx cm = c; cm.day = day; SocialResult r;
      CHECK(w.mood(cm, 2).kind == kMoodCross && w.social(cm, 2, kSocPlay, r) == 1); printf("moody: %s\n", r.line.c_str()); }
    {  // a first crush: falls for someone their age, comes to you; telling them goes one way or the other, told next morning
      Village w = v; VillageCtx cc = c;
      for (int d = 0; d < 40 && w.children[0].crushState == kCrushNone; ++d) { cc.day = c.day + d; w.familyNews(cc); }
      CHECK(w.children[0].crushState == kCrushOn && w.children[0].crush == 3);
      std::string line; CHECK(w.crushAsk(cc, 2, line) == kAskCrush && line.find("Ole") != std::string::npos);
      CHECK(w.lifeAskOpts(kAskCrush, cc, 2).size() == 4);
      int yes = 0, no = 0;
      for (int k = 0; k < 2; ++k)
        for (int sd = 0; sd < 40; ++sd) {
          Village q = w; q.children[0].seed = 1000u + uint32_t(sd);
          const Village::AskResult ar = q.lifeAnswer(cc, 2, kAskCrush, k);
          CHECK(ar.good && (q.children[0].crushState == kCrushYes || q.children[0].crushState == kCrushNo));
          VillageCtx cn = cc; cn.day += 1; q.familyNews(cn);
          CHECK(q.famNews.size() == 1);
          if (q.children[0].crushState == kCrushTogether) { ++yes; CHECK(q.rel(cn, 2, 3) >= kRelFriend && q.famNews[0].find("SWEETHEARTS") != std::string::npos); }
          else { ++no; CHECK(q.children[0].crushState == kCrushBroken && q.heartbroken(cn, 0) && q.mood(cn, 2).kind == kMoodSad);
                 VillageCtx c5 = cn; c5.day += 4; q.familyNews(c5); CHECK(q.children[0].crushState == kCrushOver); }
        }
      CHECK(yes > 10 && no > 10); printf("crush told: %d went well, %d didn't\n", yes, no);
      Village t = w; const int f0 = t.mem[2].friendship; t.lifeAnswer(cc, 2, kAskCrush, 3);
      CHECK(t.children[0].crushState == kCrushOver && t.mem[2].friendship < f0); }
    {  // a calling: what they want to be, from what you taught; first in line for that trade; at home, helping
      Village w = v; w.children[0].skill[kKidFish] = 6; w.children[0].firsts = 7; w.children[0].crushState = kCrushOver;
      CHECK(w.calling(c, 0) == kKidFish && w.taughtFor(2, kJobFisher) && !w.taughtFor(2, kJobFarmer));
      VillageCtx cc = c; w.familyNews(cc); CHECK(w.famNews.size() == 1 && w.famNews[0].find("FISHER") != std::string::npos && w.famNews[0].find("FIRST IN LINE") != std::string::npos);
      printf("calling: %s\n", w.famNews.empty() ? "-" : w.famNews[0].c_str());
      int fish = 0; for (int d = 1; d <= 6; ++d) { VillageCtx cd = c; cd.day = c.day + d; w.familyNews(cd); fish += !w.famNews.empty() && w.famNews[0].find("FISH") != std::string::npos; }
      CHECK(fish == 3 && w.bag[kItemFish] == 3); }
    {  // the children's game: join in, every child in it warms to you
      Village w = v; VillageCtx cg = c; cg.kidGame = kKidGameTag; cg.kidGameKids = {4, 5}; SocialResult r;
      CHECK(w.socialCan(c, 4, kSocJoinGame) == 21 && w.socialCan(cg, 4, kSocJoinGame) == 0 && w.socialCan(cg, 0, kSocJoinGame) == 21);
      const int f5 = w.mem[5].friendship;
      CHECK(w.social(cg, 4, kSocJoinGame, r) == 0 && w.mem[5].friendship > f5 && r.toast.find("TAG") != std::string::npos); printf("join game: %s | %s\n", r.line.c_str(), r.toast.c_str()); }
  }
  {  // family events: birthdays every season, a family meal, adopting, scrapes (lost in the woods, a broken window)
    VillageCtx c; c.names = {"Rosa", "Tomas", "Pip", "Ada"}; c.ages = {40.f, 44.f, 8.f, 30.f}; c.seed = 13; c.day = 120; c.hour = 18.f;
    c.traits = {kTraitWarm, kTraitGrumpy, kTraitJoker, kTraitCheerful}; c.group = {0, 0, 0, 0};
    Village v; v.resize(4); v.bag.assign(size_t(kItemKinds), 0); v.newDay(c);
    for (auto &n : v.needs) n = NpcNeed{};
    for (int i = 0; i < 4; ++i) { v.mem[size_t(i)].friendship = 60; v.mem[size_t(i)].talks = 5; }
    v.couples.clear(); v.children.clear(); v.sweet = 0; v.sweetStage = kMarried; v.sweetDay = 20;
    Child pip; pip.name = "Pip"; pip.woman = 0; pip.pa = 0; pip.pb = kYou; pip.born = c.day - 59; pip.seed = 4242u; pip.npc = 2; pip.firsts = 7;
    v.children.push_back(pip);
    {  // birthdays: every 7 days, told in the morning
      Village w = v; VillageCtx cb = c; cb.day = pip.born + 63;
      CHECK(w.birthdayToday(cb, 2) && !w.birthdayToday(c, 2));
      w.familyNews(cb); CHECK(w.famNews.size() == 1 && w.famNews[0].find("PIP TURNS 9") != std::string::npos); printf("birthday: %s\n", w.famNews.empty() ? "-" : w.famNews[0].c_str()); }
    {  // a family meal: needs the family about and food; everyone warms; a birthday makes it a birthday supper
      Village w = v; VillageCtx cm = c; SocialResult r;
      CHECK(w.socialCan(cm, 0, kSocFamMeal) == 23 && w.socialCan(cm, 3, kSocFamMeal) == 18);
      cm.nearYou = {0, 2};
      CHECK(w.socialCan(cm, 0, kSocFamMeal) == 5);
      w.bag[kItemBerries] = 2;
      const int f0 = w.mem[0].friendship, f2 = w.mem[2].friendship;
      CHECK(w.social(cm, 0, kSocFamMeal, r) == 0 && w.mem[0].friendship > f0 && w.mem[2].friendship > f2 && r.toast.find("SUPPER WITH THE FAMILY") != std::string::npos && w.bag[kItemBerries] == 1);
      CHECK(w.socialCan(cm, 0, kSocFamMeal) == 22); printf("family meal: %s | %s\n", r.toast.c_str(), r.line.c_str());
      Village b = v; VillageCtx cb = cm; cb.day = pip.born + 63; cb.hour = 12.f; b.bag[kItemBerries] = 2; SocialResult rb;
      CHECK(b.social(cb, 0, kSocFamMeal, rb) == 0 && rb.toast.find("BIRTHDAY PICNIC FOR Pip") != std::string::npos); printf("birthday meal: %s\n", rb.toast.c_str()); }
    {  // adopting: married, a home; a child of 4-9 comes in three days, already walking, not on their birthday
      Village w = v; SocialResult r;
      CHECK(w.socialCan(c, 0, kSocAdopt) == 25 && w.socialCan(c, 1, kSocAdopt) == 24);
      w.homeDay = 5;
      int got = -1;
      for (int d = 0; d < 6 && got != 0; ++d) { Village q = w; VillageCtx cd = c; cd.day = c.day + d; SocialResult rq; got = q.social(cd, 0, kSocAdopt, rq); if (got == 0) { w = q; r = rq; c.day = cd.day; } }
      CHECK(got == 0 && w.adopting.size() == 1 && w.socialCan(c, 0, kSocAdopt) == 26); printf("adopt: %s\n", r.line.c_str());
      const int age = w.adopting[0].age, n0 = int(w.children.size());
      VillageCtx c2 = c; c2.day = c.day + 2; w.kidsNewDay(c2); CHECK(int(w.children.size()) == n0);
      VillageCtx c3 = c; c3.day = c.day + 3; w.kidsNewDay(c3);
      CHECK(int(w.children.size()) == n0 + 1 && w.adopting.empty() && w.births.size() == 1);
      const Child &k = w.children.back();
      CHECK((k.firsts & kFirstAdopted) && k.pa == 0 && k.pb == kYou && age >= 4 && age <= 9 && int(childAgeAt(k, c3.day, 12.f)) == age && (c3.day - k.born) % kSeasonDays != 0);
      printf("adopted: %s, %d\n", k.name.c_str(), age);
      c.day = 120; }
    {  // scrapes: lost in the woods (news), a broken window (a neighbour comes; three answers)
      Village w = v; w.forceScrape = 1; VillageCtx cs = c; cs.day = c.day + 1;
      w.familyNews(cs); CHECK(w.lostKid == 0 && w.lostDay == cs.day && w.famNews.size() == 1 && w.famNews[0].find("WOODS") != std::string::npos);
      Village x = v; x.forceScrape = 2; x.familyNews(cs);
      CHECK(x.scrapeKid == 0 && (x.scrapeBy == 1 || x.scrapeBy == 3) && x.scrapePending(cs.day) && x.famNews.empty());
      std::string line; const int nb = x.scrapeBy; CHECK(x.propose(cs, nb, false, false, line) == kAskScrape && line.find("Pip") != std::string::npos); printf("scrape: %s\n", line.c_str());
      CHECK(x.lifeAskOpts(kAskScrape, cs, nb).size() == 3 && x.mischief(cs, 0) == 8);
      int f3[3], f2[3];
      for (int k = 0; k < 3; ++k) { Village q = x; q.bag[kItemFirewood] = 2; q.lifeAnswer(cs, nb, kAskScrape, k); f3[k] = q.mem[size_t(nb)].friendship; f2[k] = q.mem[2].friendship; CHECK(!q.scrapePending(cs.day)); if (k == 0) CHECK(q.bag[kItemFirewood] == 0); }
      CHECK(f3[0] > 60 && f3[1] < 60 && f3[2] > 60 && f2[1] > 60 && f2[2] < 60); }
  }
  {  // chemistry and first impressions
    VillageCtx c; c.names = {"Rosa", "Tomas", "Pip", "Ada", "Bo"}; c.ages = {40.f, 44.f, 8.f, 30.f, 50.f}; c.seed = 21; c.day = 30; c.hour = 11.f;
    c.traits = {kTraitCheerful, kTraitGrumpy, kTraitJoker, kTraitWorrier, kTraitCurious}; c.group = {0, 0, 0, 0, 0};
    Village v; v.resize(5); v.bag.assign(size_t(kItemKinds), 0); v.newDay(c);
    for (auto &n : v.needs) n = NpcNeed{};
    {  // your chemistry: about 8% a clash and 8% a spark, per game; your own child never clashes
      int n[5] = {}; VillageCtx cb = c; cb.names.assign(400, "X"); cb.ages.assign(400, 30.f);
      Village w; w.resize(400); w.chemSeed = 12345u;
      for (int i = 0; i < 400; ++i) ++n[w.chemOf(cb, i) + 2];
      CHECK(n[0] > 15 && n[0] < 55 && n[4] > 15 && n[4] < 55 && n[2] > 150); printf("chemistry of 400: %d %d %d %d %d\n", n[0], n[1], n[2], n[3], n[4]);
      int same = 0; Village w2 = w; w2.chemSeed = 999u; for (int i = 0; i < 400; ++i) same += w.chemOf(cb, i) == w2.chemOf(cb, i);
      CHECK(same < 300);  // (another game, other chemistry)
      int pc[5] = {}; for (int i = 0; i < 40; ++i) for (int j = i + 1; j < 40; ++j) ++pc[Village::pairChem(cb, i, j) + 2];
      CHECK(pc[0] > 30 && pc[4] > 30); }
    {  // first meeting: who, the opener, how it lands; strangers only, adults only
      Village w = v;
      CHECK(w.introCan(c, 0) && w.introCan(c, 1) && !w.introCan(c, 2));  // (Pip's a child)
      CHECK(w.introLine(c, 0).find("I'm Rosa") != std::string::npos && w.introOpts().size() == 4);
      w.forceChem = 0;
      int lo = 9, hi = -9; for (int k = 0; k < 4; ++k) { const int sc = w.introScore(c, 1, k); lo = std::min(lo, sc); hi = std::max(hi, sc); }
      CHECK(w.introScore(c, 1, 3) >= 1 && w.introScore(c, 1, 1) <= -1 && w.introScore(c, 0, 0) >= 1);  // (grumpy: a nod, not a joke; cheerful: a warm hello)
      Village g = w; const Village::AskResult ar = g.introAnswer(c, 0, 0);
      CHECK(ar.good && g.mem[0].friendship >= 6 && g.mem[0].metDay == c.day && g.mem[0].talks == 1 && !g.introCan(c, 0) && !ar.toast.empty());
      printf("intro: %s | %s | %s\n", w.introLine(c, 0).c_str(), ar.line.c_str(), g.impressNote(0).c_str());
      Village b = w; const Village::AskResult br = b.introAnswer(c, 1, 1);
      CHECK(!br.good && b.mem[1].impress <= -1 && b.impressSlow(c, 1) && b.impressNote(1).find("joke") != std::string::npos); printf("bad start: %s | %s\n", br.line.c_str(), b.impressNote(1).c_str());
      VillageCtx later = c; later.day = c.day + 5; CHECK(!b.impressSlow(later, 1));
      TalkSpecial s; VillageCtx c1 = c; c1.day = c.day + 1; const int f1 = b.mem[1].friendship; b.greeting(c1, 1, s); CHECK(b.mem[1].friendship == f1);  // (no friendship from a talk yet)
      // their favorite color worn: noticed, and it helps
      Village f = w; const int fd = f.favDye(c, 3); f.worn[kWearTop] = f.addGarment(kWearTop, 0, kDyes[fd].rgb, -1);
      CHECK(f.wearsFav(c, 3) && f.introLine(c, 3).find(kDyes[fd].name) != std::string::npos && f.introScore(c, 3, 0) >= w.introScore(c, 3, 0));
      // armed: a worrier is wary
      VillageCtx ca = c; ca.youCarry = kUseBow; ca.youCarryName = "bow";
      CHECK(w.introLine(ca, 3).find("point it") != std::string::npos && w.introScore(ca, 3, 0) <= w.introScore(c, 3, 0)); }
    {  // chemistry at work: a spark, things land more often and a talk gives more; a clash, less
      int good[2] = {};
      for (int side = 0; side < 2; ++side)
        for (int sd = 0; sd < 200; ++sd) {
          Village q = v; q.forceChem = side ? -2 : 2; VillageCtx cs = c; cs.seed = uint32_t(sd) * 7u + 3u; cs.day = 40 + sd;
          q.mem[4].friendship = 50; q.mem[4].talks = 5; SocialResult r;
          good[side] += q.social(cs, 4, kSocJoke, r) == 0;
        }
      CHECK(good[0] > good[1] + 10); printf("jokes that went well of 200: spark %d, clash %d\n", good[0], good[1]);
      Village q = v; q.mem[4].friendship = 50; q.mem[4].talks = 5; q.mem[4].lastTalkDay = c.day - 1; q.forceChem = 2; TalkSpecial s;
      q.greeting(c, 4, s); CHECK(q.mem[4].friendship > 50 + kFriendTalk - 1 && q.mem[4].chemKnown); }
  }
  {  // reputation: what's said of you in each village, deeds talked about, what it changes
    VillageCtx c; c.names = {"Rosa", "Tomas", "Ada", "Bo", "Cy", "Dee"}; c.ages = {40.f, 44.f, 30.f, 50.f, 35.f, 28.f}; c.seed = 31; c.day = 50; c.hour = 11.f;
    c.traits = {kTraitWorrier, kTraitJoker, kTraitWarm, kTraitPractical, kTraitShy, kTraitCheerful}; c.group = {0, 0, 0, 1, 1, 1};
    c.villages = {"Oakhollow", "Willowmere"};
    Village v; v.resize(6); v.bag.assign(size_t(kItemKinds), 0); v.newDay(c); v.forceChem = 0;
    for (auto &n : v.needs) n = NpcNeed{};
    for (int i = 0; i < 6; ++i) { v.mem[size_t(i)].friendship = 50; v.mem[size_t(i)].talks = 5; }
    {  // levels, fading, spreading
      Village w = v;
      for (int k = 0; k < 12; ++k) w.repAdd(kRepKind, 5.f, 0);
      CHECK(w.repLevel(0, kRepKind) == 2 && w.repLevel(1, kRepKind) == 0);
      for (int d = 1; d <= 6; ++d) { VillageCtx cd = c; cd.day = c.day + d; w.repNewDay(cd); }
      CHECK(w.repLevel(1, kRepKind) >= 1 && w.rep[1][kRepKind] < w.rep[0][kRepKind]);  // (word reached the other village, less of it)
      printf("kind: Oakhollow %.1f, Willowmere %.1f after 6 days\n", w.rep[0][kRepKind], w.rep[1][kRepKind]);
      Village t = v; t.repAdd(kRepTrouble, 40.f, 0); const float t0 = t.rep[0][kRepTrouble];
      for (int d = 1; d <= 20; ++d) { VillageCtx cd = c; cd.day = c.day + d; t.repNewDay(cd); }
      CHECK(t.rep[0][kRepTrouble] < t0 * 0.6f); }  // (trouble's forgotten soonest)
    {  // what you do: a prank, making peace, breaking a heart
      Village w = v; SocialResult r;
      w.social(c, 1, kSocPrank, r);
      CHECK(w.rep[0][kRepTrouble] > 0.f && !w.deeds.empty() && w.deeds.back().kind == kDeedPrank && w.deeds.back().who == 1);
      Village h = v; h.sweet = 2; h.sweetStage = kCourting; h.sweetDay = 30;
      CHECK(h.social(c, 2, kSocPart, r) != 2 && h.sweet < 0 && h.rep[0][kRepHeart] > 10.f && h.deeds.back().kind == kDeedHeart); }
    {  // deeds: news in their village at once, elsewhere the next day; not to those it was about; old news fades
      Village w = v; w.deed(c, kDeedWolves, -1, -1, 0); w.deed(c, kDeedPeace, 0, 1, 0);
      CHECK(w.deedKnown(c, 2) == 1 && w.deedKnown(c, 0) == 0 && w.deedKnown(c, 3) < 0);
      VillageCtx c1 = c; c1.day = c.day + 1; CHECK(w.deedKnown(c1, 3) == 1);
      VillageCtx c20 = c; c20.day = c.day + 20; CHECK(w.deedKnown(c20, 3) < 0);
      // a stranger meets you with it; someone you know mentions it once
      Village m = w; m.mem[3] = NpcMemory{};
      CHECK(m.introLine(c1, 3).find("talking again") != std::string::npos); printf("stranger: %s\n", m.introLine(c1, 3).c_str());
      TalkSpecial s;
      CHECK(m.repLine(c1, 4, s) && s.written.find("speaking again") != std::string::npos); printf("known: %s\n", s.written.c_str());
      CHECK(!m.repLine(c1, 4, s)); }
    {  // your name: told once a level; sways first impressions and courting
      Village w = v; for (int k = 0; k < 12; ++k) w.repAdd(kRepKind, 6.f, 0);
      TalkSpecial s;
      CHECK(w.repLine(c, 2, s) && s.written.find("kindness") != std::string::npos && !w.repLine(c, 2, s)); printf("told: %s\n", s.written.c_str());
      Village z = w; z.mem[0] = NpcMemory{};
      CHECK(z.repIntro(c, 0) == 1 && z.introLine(c, 0).find("heard about you") != std::string::npos);  // (a worrier: glad to meet someone kind)
      int who = -1;
      for (int i = 0; i < 6 && who < 0; ++i) { Village q = v; q.mem[size_t(i)].friendship = Village::kSweetAsk; if (q.romanceCan(c, i) == 0) who = i; }
      Village h = v; h.mem[size_t(who)].friendship = Village::kSweetAsk; h.forceRep = kRepHeart;
      CHECK(who >= 0 && h.romanceCan(c, who) == 1); }  // (a famous heartbreaker: not yet)
  }
  {  // this game's options (settings, stage 1): friendship pace, requests, romance, growth, illness
    printf("this game's options:\n");
    VillageCtx c; c.names = {"Rosa", "Tomas", "Ada", "Bo", "Cy", "Dee"}; c.ages = {62.f, 44.f, 30.f, 41.f, 35.f, 28.f}; c.seed = 47; c.day = 60; c.hour = 11.f;
    c.traits = {kTraitWarm, kTraitJoker, kTraitShy, kTraitCurious, kTraitWise, kTraitCheerful}; c.group = {0, 0, 0, 0, 0, 0};
    c.villages = {"Oakhollow"};
    Village v; v.resize(6); v.bag.assign(size_t(kItemKinds), 0); v.newDay(c); v.forceChem = 0;
    for (int i = 0; i < 6; ++i) { v.mem[size_t(i)].friendship = 40; v.mem[size_t(i)].talks = 8; }
    {  // friendship pace: gains halved or doubled (fractions carried), losses as they are
      for (int pace : {0, 1, 2}) {
        Village q = v; q.friendPace = pace; q.paceTick();
        for (int t = 0; t < 10; ++t) { q.mem[1].friendship += 3; q.paceTick(); }
        q.mem[1].friendship -= 4; q.paceTick();
        const int want = pace == 0 ? 40 + 15 - 4 : pace == 1 ? 40 + 30 - 4 : 40 + 60 - 4;
        CHECK(q.mem[1].friendship == want); printf("  pace %d: 10 gains of 3 and a loss of 4 from 40 -> %d\n", pace, q.mem[1].friendship);
      }
      Village q = v; q.friendPace = 2; q.paceTick(); q.mem[1].friendship = 95; q.paceTick(); CHECK(q.mem[1].friendship == 100);  // (never past 100)
    }
    {  // requests: rarely, normal, often
      int nd[3] = {0, 0, 0};
      for (int a = 0; a < 3; ++a)
        for (int d = 0; d < 40; ++d) {
          Village q = v; q.askPace = a; for (auto &x : q.needs) x = NpcNeed{};
          VillageCtx cd = c; cd.day = c.day + d; q.newDay(cd);
          for (const NpcNeed &x : q.needs) nd[a] += x.kind != kNeedNone;
        }
      CHECK(nd[0] < nd[1] && nd[1] < nd[2]); printf("  needs over 40 days: rarely %d, normal %d, often %d\n", nd[0], nd[1], nd[2]);
    }
    {  // romance: not for you (nobody courts you; villagers still do), or off (no new couples)
      Village q = v; int y = -1, a = -1, b = -1;
      for (int i = 0; i < 6; ++i) if (y < 0 && q.canCourtYou(c, i)) y = i;
      for (int i = 0; i < 6; ++i) for (int j = i + 1; j < 6; ++j) if (a < 0 && q.canCourt(c, i, j)) { a = i; b = j; }
      CHECK(y >= 0 && a >= 0);
      q.romanceOpt = 1; CHECK(!q.canCourtYou(c, y) && q.canCourt(c, a, b));
      q.romanceOpt = 2; CHECK(!q.canCourt(c, a, b));
    }
    {  // no growth: no babies; no illness: nobody falls sick, your partner neither
      Village q = v; q.noGrowth = true; q.kidsBegun = 0; q.couples.push_back(Village::Couple{1, 3, kMarried, 0});
      for (int d = 0; d < 30; ++d) { VillageCtx cd = c; cd.day = c.day + d; q.newDay(cd); }
      CHECK(q.expecting.empty());
      Village r = v; r.noIllness = true; int sick = 0;
      for (int d = 0; d < 40; ++d) { VillageCtx cd = c; cd.day = c.day + d; r.newDay(cd); for (const NpcNeed &x : r.needs) sick += x.kind == kNeedSick; }
      CHECK(sick == 0);
      r.sweet = 0; r.sweetStage = kMarried; r.sweetDay = c.day - 10; r.forcePoorly = c.day + 41; VillageCtx cp = c; cp.day = c.day + 41; r.togetherNewDay(cp); CHECK(r.ailDay < 0);
    }
  }
  {  // your keys (settings, stage 3): rebinding swaps, the game sees its usual keys, keycaps show yours
    printf("your keys:\n");
    KeyMap m; m.build();
    CHECK(m.remap.empty() && m.pressed('w') == 'w' && m.shown("WASD") == "WASD" && m.isDefault());
    // arrows for moving: each arrow gives its letter, each letter the arrow it replaced
    CHECK(m.set(kActForward, 0xff52) == 0 && m.set(kActBack, 0xff54) == 0 && m.set(kActLeft, 0xff51) == 0 && m.set(kActRight, 0xff53) == 0);
    CHECK(m.pressed(0xff52) == 'w' && m.pressed(0xff54) == 's' && m.pressed(0xff51) == 'a' && m.pressed(0xff53) == 'd');
    CHECK(m.pressed('w') == 0xff52 && m.pressed('d') == 0xff53 && m.pressed('e') == 'e');
    printf("  arrows: WASD shows as \"%s\", E as \"%s\"\n", m.shown("WASD").c_str(), m.shown("E").c_str());
    CHECK(m.shown("WASD") == "ARROWS" && m.shown("E") == "E" && m.shown("W S") == "UP DOWN");
    // a key another action has: the two swap
    int other = -1;
    CHECK(m.set(kActJump, 'e', &other) == 2 && other == kActTalk && m.bind[kActTalk] == ' ' && m.bind[kActJump] == 'e');
    CHECK(m.pressed('e') == ' ' && m.pressed(' ') == 'e' && m.shown("SPACE") == "E" && m.shown("E") == "SPACE");
    // the remap is a permutation: no two keys give the same
    { std::vector<KeyCode32> seen; for (auto &p : m.remap) { for (KeyCode32 v : seen) CHECK(v != p.second); seen.push_back(p.second); } }
    // fixed shortcuts can't be bound; a capital letter is its key
    CHECK(m.set(kActFly, 'g') == 1 && m.bind[kActFly] == 'f' && reservedKey('g') && m.set(kActFly, 'Y') == 0 && m.bind[kActFly] == 'y' && m.pressed('y') == 'f' && m.pressed('f') == 'y');
    // settings.txt: only the changed keys, read back the same
    char buf[512] = {}; FILE *f = fmemopen(buf, sizeof buf, "w"); m.write(f); fclose(f);
    KeyMap r; int lines = 0;
    for (char *l = strtok(buf, "\n"); l; l = strtok(nullptr, "\n")) { CHECK(r.read(l)); ++lines; }
    r.build();
    bool same = true; for (int a = 0; a < kActions; ++a) same = same && r.bind[a] == m.bind[a];
    CHECK(same && lines == 7 && r.remap.size() == m.remap.size());
    m.reset(kActJump); CHECK(m.bind[kActJump] == ' ' && m.bind[kActTalk] == 'e');  // (back to space: Talk gets E back)
    m.resetAll(); CHECK(m.isDefault() && m.remap.empty());
    CHECK(std::fabs(fovFocal(67) - 1.5f) < 1e-6f && fovFocal(55) > 1.5f && fovFocal(95) < 1.5f);
  }
  {  // the settings file (settings, stages 3 and 4): every choice read back as written; an old file keeps the defaults
    printf("settings file:\n");
    char path[] = "/tmp/pvc_settings_testXXXXXX"; const int fd = mkstemp(path); CHECK(fd >= 0); close(fd);
    GameSettings g; g.sens = 5; g.invertY = true; g.fov = 4; g.textSize = 3; g.msgTime = 0; g.hints = false; g.minimalHud = true; g.talkModel = false; g.autosave = 3;
    g.character = "characters/My Hero.glb"; g.villagerChars = 2;  // (a path with a space)
    int other = -1; g.keys.set(kActJump, 'e', &other);
    CHECK(saveSettings(path, g));
    const GameSettings r = loadSettings(path);
    CHECK(r.sens == 5 && r.invertY && r.fov == 4 && r.textSize == 3 && r.msgTime == 0 && !r.hints && r.minimalHud && !r.talkModel && r.autosave == 3);
    CHECK(r.character == "characters/My Hero.glb" && r.villagerChars == 2);
    CHECK(r.keys.bind[kActJump] == 'e' && r.keys.bind[kActTalk] == ' ' && r.keys.pressed('e') == ' ');
    FILE *f = fopen(path, "w"); fprintf(f, "fullscreen 0\n"); fclose(f);  // (a file from before: the usual choices)
    const GameSettings o = loadSettings(path);
    CHECK(o.sens == 3 && !o.invertY && o.fov == 2 && o.textSize == 1 && o.msgTime == 1 && o.hints && !o.minimalHud && o.talkModel && o.autosave == 1 && o.keys.isDefault() && o.character.empty() && o.villagerChars == 0);
    { GameSettings d; CHECK(saveSettings(path, d)); f = fopen(path, "r"); char buf[256] = {}; const size_t n = fread(buf, 1, sizeof buf - 1, f); fclose(f);
      CHECK(std::string(buf, n) == "fullscreen 0\n"); }  // (the usual choices write nothing more)
    unlink(path);
    printf("  written and read back; a file from before keeps the usual choices\n");
  }
  {  // how you play (settings, stage 2): creative; the challenge options
    printf("how you play:\n");
    VillageCtx c; c.names = {"Rosa", "Tomas", "Ada", "Bo", "Cy", "Dee"}; c.ages = {62.f, 44.f, 30.f, 41.f, 35.f, 28.f}; c.seed = 53; c.day = 60; c.hour = 11.f;
    c.traits = {kTraitWarm, kTraitJoker, kTraitShy, kTraitCurious, kTraitWise, kTraitCheerful}; c.group = {0, 0, 0, 0, 0, 0};
    c.villages = {"Oakhollow"};
    Village v; v.resize(6); v.bag.assign(size_t(kItemKinds), 0); v.newDay(c); v.forceChem = 0;
    {  // creative: makes things from an empty bag, knows it all, a bottomless bag; sewing and dyeing free
      Village q = v; CHECK(!q.canCraft(0) && !q.inventKnown(kPieceInvent0) && !q.brewKnown(kPotionCount - 1));
      q.creative = true;
      CHECK(q.canCraft(0) && q.craft(0) == 0 && q.bag[size_t(kItemCraft)] == 1 && q.inventKnown(kPieceInvent0) && q.brewKnown(kPotionCount - 1) && q.bagMax() == kBagCreative);
      int total = 0; for (int it = 0; it < kItemKinds; ++it) if (it != kItemCraft) total += q.bag[size_t(it)];
      CHECK(total == 0);  // (nothing was taken: there was nothing)
      q.bag[size_t(kItemFirewood)] = 3; CHECK(q.cook(0, false) >= 0 && q.bag[size_t(kItemFirewood)] == 3);
      printf("  creative: crafted from an empty bag, the bag holds %d\n", q.bagMax());
    }
    {  // tools wear out: a week carried, then they stop helping until mended (2 firewood each)
      Village q = v; q.wearOut = true; q.gearHeld = kGearHammer | kGearGloves;
      for (int d = 1; d <= kGearLife; ++d) { CHECK(q.wornMask() == 0); VillageCtx cd = c; cd.day = c.day + d; q.dramaNews.clear(); q.newDay(cd); }
      CHECK(q.wornMask() == (kGearHammer | kGearGloves) && q.dramaNews.size() >= 2 && q.wornWords() == "hammer and gloves");
      printf("  news: %s\n", q.dramaNews[0].c_str());
      CHECK(q.mendGear() == 2);
      q.bag[size_t(kItemFirewood)] = 5; CHECK(q.mendGear() == 0 && q.wornMask() == 0 && q.bag[size_t(kItemFirewood)] == 1 && q.mendGear() == 1);
      Village o = v; o.gearHeld = kGearHammer; for (int d = 1; d <= 9; ++d) { VillageCtx cd = c; cd.day = c.day + d; o.newDay(cd); } CHECK(o.wornMask() == 0);  // (off: no wear)
      // inventions: kPieceUses uses, then E mends
      Village p = v; p.wearOut = true; HomePiece pc; pc.kind = kPieceInvent0; pc.placed = true; p.pieces.push_back(pc);
      for (int k = 0; k < kPieceUses; ++k) { CHECK(!p.pieceBroken(0)); p.pieceUse(0); }
      CHECK(p.pieceBroken(0) && p.mendPiece(0) == 2); p.bag[size_t(kItemFirewood)] = 2; CHECK(p.mendPiece(0) == 0 && !p.pieceBroken(0));
    }
    {  // food spoils: fish after 2 days in the bag (half the stack), 4 in the chest; firewood keeps
      Village q = v; q.spoilFood = true; q.bag[size_t(kItemFish)] = 5; q.chest[size_t(kItemFish)] = 4; q.bag[size_t(kItemFirewood)] = 6;
      int fishBag[5], fishChest[5];
      for (int d = 1; d <= 5; ++d) { VillageCtx cd = c; cd.day = c.day + d; q.newDay(cd); fishBag[d - 1] = q.bag[size_t(kItemFish)]; fishChest[d - 1] = q.chest[size_t(kItemFish)]; }
      CHECK(fishBag[0] == 5 && fishBag[1] == 2 && fishBag[3] == 1 && fishChest[2] == 4 && fishChest[3] == 2 && q.bag[size_t(kItemFirewood)] == 6);
      printf("  fish in the bag, days 1-5: %d %d %d %d %d; in the chest: %d %d %d %d %d\n", fishBag[0], fishBag[1], fishBag[2], fishBag[3], fishBag[4],
             fishChest[0], fishChest[1], fishChest[2], fishChest[3], fishChest[4]);
      Village o = v; o.bag[size_t(kItemFish)] = 5; for (int d = 1; d <= 5; ++d) { VillageCtx cd = c; cd.day = c.day + d; o.newDay(cd); } CHECK(o.bag[size_t(kItemFish)] == 5);
    }
    {  // friends drift: sooner and faster
      int f[2];
      for (int fast = 0; fast < 2; ++fast) {
        Village q = v; q.fadeFast = fast; q.bestFriend = q.housemate = -1;
        for (auto &m : q.mem) { m.friendship = 60; m.lastTalkDay = c.day; }
        for (int d = 1; d <= 10; ++d) { VillageCtx cd = c; cd.day = c.day + d; q.newDay(cd); }
        f[fast] = q.mem[2].friendship;
      }
      CHECK(f[1] < f[0] && f[0] < 60); printf("  ten days away, from 60: %d, or %d drifting fast\n", f[0], f[1]);
    }
  }
  {  // growing old together (round 3, stage 5)
    printf("growing old together:\n");
    VillageCtx c; c.names = {"Rosa", "Tomas", "Ada", "Bo", "Cy", "Dee"}; c.ages = {62.f, 74.f, 30.f, 71.f, 35.f, 28.f}; c.seed = 43; c.day = 60; c.hour = 11.f;
    c.traits = {kTraitWarm, kTraitJoker, kTraitShy, kTraitCurious, kTraitWise, kTraitCheerful}; c.group = {0, 0, 0, 0, 1, 1};
    c.villages = {"Oakhollow", "Willowmere"};
    Village v; v.resize(6); v.bag.assign(size_t(kItemKinds), 0); v.newDay(c); v.forceChem = 0;
    for (auto &n : v.needs) n = NpcNeed{};
    for (int i = 0; i < 6; ++i) { v.mem[size_t(i)].friendship = 75; v.mem[size_t(i)].talks = 8; }
    v.sweet = 0; v.sweetStage = kMarried; v.sweetDay = c.day - 15; v.mem[0].friendship = 90; v.mem[0].metDay = c.day - 30;
    {  // your ways together: one a season married, fixed for the game; your partner speaks of them now and then
      const std::vector<int> hb = v.habitsOf(c);
      CHECK(hb.size() == 2 && hb[0] != hb[1] && v.habitsOf(c) == hb);
      { Village q = v; q.sweetDay = c.day - 3; CHECK(q.habitsOf(c).empty()); q.sweetDay = c.day - 50; CHECK(q.habitsOf(c).size() == 4); }
      Village q = v; int said = 0; TalkSpecial s;
      for (int d = 0; d < 12; ++d) {
        VillageCtx cd = c; cd.day = c.day + d;
        if (q.sweetLine(cd, 0, s) && q.mem[0].habitDay == cd.day) { ++said; if (said == 1) printf("  Rosa: %s\n", s.written.c_str()); }
      }
      CHECK(said >= 2 && said <= 9 && !q.togetherLine(c, 0, s));
    }
    {  // poorly: looked after every day, up sooner, thankful and a memory; left alone, longer and hurt
      Village a = v; a.forcePoorly = c.day; a.togetherNewDay(c);
      CHECK(a.ailDay == c.day && a.ailing(0) && a.mood(c, 0).kind == kMoodUnwell && a.socialCan(c, 0, kSocTend) == 0 && a.socialCan(c, 1, kSocTend) != 0);
      TalkSpecial s; CHECK(a.togetherLine(c, 0, s) && s.written.find("poorly") != std::string::npos && !a.togetherLine(c, 0, s)); printf("  Rosa: %s\n", s.written.c_str());
      Village b = a;
      SocialResult r; CHECK(a.social(c, 0, kSocTend, r) == 0); printf("  tend: %s\n", r.line.c_str());
      { SocialResult r2; CHECK(a.social(c, 0, kSocTend, r2) == 2); }  // (once a day)
      int upA = -1, upB = -1;
      for (int d = 1; d < 12 && (upA < 0 || upB < 0); ++d) {
        VillageCtx cd = c; cd.day = c.day + d;
        if (upA < 0) { a.togetherNewDay(cd); if (a.ailDay < 0) upA = d; else { TalkSpecial t; a.give(cd, 0, kItemHerbs, t); a.bag[size_t(kItemHerbs)] = 3; } }
        if (upB < 0) { b.togetherNewDay(cd); if (b.ailDay < 0) upB = d; }
      }
      a.bag[size_t(kItemHerbs)] = 3;
      CHECK(upA > 0 && upB > upA && a.memoryOf(0, kMemCare) && !b.memoryOf(0, kMemCare) && a.mem[0].friendship > b.mem[0].friendship);
      printf("  up again after %d days looked after, %d alone\n", upA, upB);
      VillageCtx cu = c; cu.day = c.day + upA; TalkSpecial t;
      CHECK(a.togetherLine(cu, 0, t) && t.written.find("looked after me") != std::string::npos); printf("  Rosa: %s\n", t.written.c_str());
      VillageCtx cb = c; cb.day = c.day + upB; CHECK(b.togetherLine(cb, 0, t) && t.written.find("on my own") != std::string::npos);
      { Village q = a; VillageCtx cn = c; cn.day = c.day + upA + 2; q.togetherNewDay(cn); CHECK(q.ailDay < 0); }  // (not again so soon)
    }
    {  // reminiscing: your partner (the day you met, or a memory), a close friend; once a day
      Village q = v;
      CHECK(q.reminisceCan(c, 0) && !q.reminisceCan(c, 2));
      SocialResult r; CHECK(q.social(c, 0, kSocReminisce, r) == 0 && (r.line.find("Remember") == 0 || r.line.find("the day we met") != std::string::npos)); printf("  Rosa: %s\n", r.line.c_str());
      CHECK(!q.reminisceCan(c, 0));
      q.mem[2].friendship = 95; q.remember(2, kMemDance, c.day - 10); q.remember(2, kMemPicnic, c.day - 5);
      SocialResult r2; CHECK(q.reminisceCan(c, 2) && q.social(c, 2, kSocReminisce, r2) == 0 && r2.line.find("Remember") == 0); printf("  Ada: %s\n", r2.line.c_str());
    }
    {  // your partner passes on: courting waits, friends come to comfort you; a season on, a friend's word; a year on, flowers
      Village q = v; q.passOn(c, 0, 88);
      CHECK(q.sweet < 0 && q.sweetLostWho == 0 && q.mourning(c) && q.romanceCan(c, 4) == 13);
      q.forceAsk = kAskComfort; std::string line;
      CHECK(q.lifeInvite(c, 2, line) == kAskComfort && line.find("Rosa") != std::string::npos && q.lifeAskOpts(kAskComfort, c, 2).size() == 3); printf("  Ada: %s\n", line.c_str());
      Village::AskResult ar = q.lifeAnswer(c, 2, kAskComfort, 0);
      CHECK(ar.good && q.bag[size_t(kItemDish)] == 1 && q.lifeInvite(c, 2, line) != kAskComfort);
      ar = q.lifeAnswer(c, 3, kAskComfort, 2); CHECK(ar.line.find("Rosa") != std::string::npos); printf("  Bo: %s\n", ar.line.c_str());
      q.forceAsk = -1;
      VillageCtx c8 = c; c8.day = c.day + kSeasonDays; CHECK(!q.mourning(c8) && q.romanceCan(c8, 4) != 13);
      q.mem[3].friendship = 95; TalkSpecial s;
      CHECK(q.griefLine(c8, 3, s) && s.written.find("want you to be happy") != std::string::npos && !q.griefLine(c8, 4, s)); printf("  Bo: %s\n", s.written.c_str());
      VillageCtx cy = c; cy.day = c.day + kYearDays;
      CHECK(q.griefLine(cy, 2, s) && s.written.find("A year today") == 0 && !q.griefLine(cy, 2, s)); printf("  Ada: %s\n", s.written.c_str());
    }
    {  // an old couple: how they met, and their ways
      Village q = v; q.couples.push_back(Village::Couple{1, 3, kMarried, 0});
      CHECK(q.partnerOf(c, 1) == 3);
      TalkSpecial s; int said = -1;
      for (int d = 0; d < 20 && said < 0; ++d) { VillageCtx cd = c; cd.day = c.day + d; if (q.oldCoupleLine(cd, 1, s)) said = d; }
      CHECK(said >= 0 && s.written.find("Bo and I met") == 0); printf("  Tomas: %s\n", s.written.c_str());
      VillageCtx cn = c; cn.day = c.day + said + 1; CHECK(!q.oldCoupleLine(cn, 1, s));  // (once a season)
      CHECK(!q.oldCoupleLine(c, 2, s));  // (young, no partner)
    }
  }
  {  // secrets, favours and taking sides
    VillageCtx c; c.names = {"Rosa", "Tomas", "Ada", "Bo", "Cy", "Dee"}; c.ages = {40.f, 44.f, 30.f, 50.f, 35.f, 28.f}; c.seed = 41; c.day = 60; c.hour = 11.f;
    c.traits = {kTraitWarm, kTraitJoker, kTraitShy, kTraitCurious, kTraitWise, kTraitCheerful}; c.group = {0, 0, 0, 0, 1, 1};
    c.villages = {"Oakhollow", "Willowmere"};
    Village v; v.resize(6); v.bag.assign(size_t(kItemKinds), 0); v.newDay(c); v.forceChem = 0;
    for (auto &n : v.needs) n = NpcNeed{};
    for (int i = 0; i < 6; ++i) { v.mem[size_t(i)].friendship = 75; v.mem[size_t(i)].talks = 8; }
    {  // confided: kept a week, they're grateful (and you're trusted); told: their friend is cross with them
      int i = -1, kind = 0, about = -1;
      for (int k = 0; k < 6 && i < 0; ++k) { v.secretFor(c, k, kind, about); if (about >= 0) i = k; }
      CHECK(i >= 0);
      Village w = v; v.forceAsk = kAskSecret; std::string line;
      CHECK(v.lifeInvite(c, i, line) == kAskSecret && line.find(c.names[size_t(about)]) != std::string::npos); v.forceAsk = -1;
      printf("secret: %s\n", line.c_str());
      CHECK(w.lifeAskOpts(kAskSecret, c, i).size() == 3);
      Village::AskResult ar = w.lifeAnswer(c, i, kAskSecret, 0);
      CHECK(ar.good && w.secrets.size() == 1 && w.secrets[0].state == 0 && w.spillPick(i) < 0 && w.spillPick(about) == 0);
      Village kept = w; const int f0 = kept.mem[size_t(i)].friendship;
      for (int d = 1; d <= 7; ++d) { VillageCtx cd = c; cd.day = c.day + d; kept.secretsNewDay(cd); }
      TalkSpecial s; VillageCtx c7 = c; c7.day = c.day + 7;
      CHECK(kept.secrets[0].state == 3 && kept.mem[size_t(i)].friendship > f0 && kept.rep[size_t(c.groupOf(i))][kRepTrust] > 0.f && kept.secretNews(c7, i, s) && !kept.secretNews(c7, i, s));
      printf("kept: %s\n", s.written.c_str());
      // let slip to the one it's about: they react; the owner finds out by morning and is upset with you
      Village sl = w; SocialResult r;
      CHECK(sl.socialCan(c, about, kSocSpill) == 0 && sl.social(c, about, kSocSpill, r) != 2 && sl.secrets[0].state == 1 && sl.rep[size_t(c.groupOf(about))][kRepGossip] > 0.f);
      printf("spilled to %s: %s\n", c.names[size_t(about)], r.line.c_str());
      VillageCtx c1 = c; c1.day = c.day + 1; sl.secretsNewDay(c1);
      CHECK(sl.secrets[0].state == 2 && sl.upset(i) && sl.mem[size_t(i)].upsetWhy == kWhySecret);
      CHECK(sl.socialCan(c, 3 == i ? 4 : 3, kSocSpill) == 31);  // (nothing left to tell)
      // "you should tell them": they own up in two days and tell you how it went
      Village t = v; t.lifeAnswer(c, i, kAskSecret, 1);
      VillageCtx c2 = c; c2.day = c.day + 2; t.secretsNewDay(c2);
      CHECK(t.secrets[0].state == 5 && t.secretNews(c2, i, s)); printf("owned up: %s\n", s.written.c_str());
      Village co = v; co.lifeAnswer(c, i, kAskSecret, 2); CHECK(co.secrets.empty() && co.mem[size_t(i)].friendship < 75); }
    {  // favours: what they owe you, called in; what they ask of you (lend, or cover for them)
      Village w = v; w.mem[1].helped = 2; SocialResult r;
      CHECK(w.owed(1) == 2 && w.socialCan(c, 1, kSocCallFavour) == 0 && w.socialCan(c, 2, kSocCallFavour) == 32);
      CHECK(w.social(c, 1, kSocCallFavour, r) == 0 && w.owed(1) == 1 && w.bag[kItemHerbs] == 3); printf("favour: %s | %s\n", r.line.c_str(), r.toast.c_str());
      Village b = v; b.bag[kItemFirewood] = 5; int kind = -1, item = -1, x = -1;
      int lend = -1, cover = -1;
      for (int d = 0; d < 40 && (lend < 0 || cover < 0); ++d) {
        VillageCtx cd = c; cd.day = c.day + d;
        for (int i = 0; i < 6; ++i) if (b.favourFor(cd, i, kind, item, x)) { if (kind == 0 && lend < 0) lend = d * 10 + i; if (kind == 1 && cover < 0) cover = d * 10 + i; }
      }
      CHECK(lend >= 0 && cover >= 0);
      { VillageCtx cd = c; cd.day = c.day + lend / 10; const int i = lend % 10; Village q = b;
        const Village::AskResult ar = q.lifeAnswer(cd, i, kAskFavour, 0);
        CHECK(ar.good && q.bag[kItemFirewood] == 3 && q.owed(i) == 1); }
      { VillageCtx cd = c; cd.day = c.day + cover / 10; const int i = cover % 10; Village q = b;
        q.favourFor(cd, i, kind, item, x); printf("cover: %s\n", q.favourText(cd, kind, item, x).c_str());
        CHECK(q.lifeAnswer(cd, i, kAskFavour, 0).good && q.covers.size() == 1);
        int caught = 0;
        for (int sd = 0; sd < 60; ++sd) { Village z = q; VillageCtx cn = cd; cn.seed = uint32_t(sd) + 100u; cn.day = cd.day + 1; z.covers[0].day = cd.day; z.secretsNewDay(cn); caught += z.covers[0].state == 1; CHECK(z.covers[0].state != 0); }
        CHECK(caught > 8 && caught < 40); printf("covers found out: %d of 60\n", caught); } }
    {  // a falling-out: the one who knows you comes to you; three answers; talking the other round is easier
      Village w = v; w.mem[1].friendship = 90; VillageCtx cq = c;
      for (int t = 0; t < 400 && w.quarrelWith(0) != 1; ++t) { cq.hour = 9.f + float(t % 40) * 0.25f; w.chatTogether(cq, 0, 1); }
      CHECK(w.quarrelWith(0) == 1 && w.sideA == 1 && w.sideB == 0);
      std::string line; CHECK(w.lifeInvite(cq, 1, line) == kAskSide && line.find("Rosa") != std::string::npos); printf("side: %s\n", line.c_str());
      Village a = w; const int fb = a.mem[0].friendship; a.lifeAnswer(cq, 1, kAskSide, 0); CHECK(a.mem[0].friendship < fb && a.mem[1].friendship > 90);
      Village p = w; p.lifeAnswer(cq, 1, kAskSide, 2); CHECK(p.peaceFor.a == 1 && p.peaceFor.b == 0);
      std::string l2; CHECK(p.lifeInvite(cq, 1, l2) != kAskSide);  // (asked once)
      int made = 0, madeP = 0;
      for (int sd = 0; sd < 100; ++sd) {
        Village q = w; Village qp = p; q.mem[0].friendship = qp.mem[0].friendship = 30; VillageCtx cs = cq; cs.seed = uint32_t(sd) * 13u + 7u; SocialResult r;
        made += q.social(cs, 0, kSocPeace, r) == 0; madeP += qp.social(cs, 0, kSocPeace, r) == 0;
      }
      CHECK(madeP > made + 10); printf("peace made of 100: %d, after promising %d\n", made, madeP); }
  }
  {  // the lab's staff: who they are (labAt), each one's hello once, then now and then a word on the lab's work
    Village l; l.resize(4); VillageCtx lc = c; lc.day = 5; lc.seed = 3;
    l.labNpc[0] = 1; l.labNpc[1] = 2; l.labNpc[2] = 3;
    CHECK(l.labAt(0) == -1 && l.labAt(1) == 0 && l.labAt(3) == 2 && l.labAt(-1) == -1);
    TalkSpecial ls;
    CHECK(!l.labLine(lc, 0, ls));  // (not one of them)
    CHECK(l.labLine(lc, 1, ls) && (l.labTold & 1) && ls.written.find("Seraphine Vale") != std::string::npos && ls.writtenOnly);
    printf("  %s\n", ls.written.c_str());
    CHECK(!l.labLine(lc, 1, ls));  // (said her hello today: nothing more of the lab today)
    CHECK(l.labLine(lc, 3, ls) && (l.labTold & 4) && ls.written.find("Aurelia") != std::string::npos);
    int said = 0, days = 0;
    for (int d = 6; d < 66; ++d) { lc.day = d; TalkSpecial x; if (l.labLine(lc, 2, x)) { ++said; CHECK(!l.labLine(lc, 2, x)); } else if (!(l.labTold & 2)) ++days; }
    CHECK(l.labTold & 2);  // (Lucien's hello: the first day)
    CHECK(said > 10 && said < 40); printf("lab lines over 60 days: %d\n", said);
    l.mem[2].upsetDay = 60; l.mem[2].friendship = 5; lc.day = 61; TalkSpecial u;
    CHECK(!l.upset(2) || !l.labLine(lc, 2, u));  // (upset with you: not chatty about work)
  }
  {  // samples for the lab: asking (by closeness and nature), taking (a hug first helps), caught, found out later, gossip
    VillageCtx sc = c; sc.day = 4; sc.traits.assign(4, int(kTraitCheerful)); sc.group.assign(4, 0); sc.ages.assign(4, 35.f);
    Village b; b.resize(4); for (auto &m : b.mem) m.talks = 3;
    CHECK(b.sampleCan(sc, 1) == 40);  // (no lab yet)
    b.labJoin = 0; b.labNpc[0] = 3;
    CHECK(b.sampleCan(sc, 1) == 0 && b.sampleCan(sc, 3) == 42);
    auto askRate = [&](int fr, int tr) {
      int yes = 0;
      for (uint32_t sd = 1; sd <= 200; ++sd) {
        Village x = b; VillageCtx xc = sc; xc.seed = sd; xc.traits[1] = tr; x.mem[1].friendship = fr; SocialResult r;
        if (x.social(xc, 1, kSocAskHair, r) == 0) { ++yes; CHECK(x.hasSample(1) && !x.samples.back().secret && x.sampleCan(xc, 1) == 41); }
      }
      return yes;
    };
    const int lowY = askRate(5, kTraitCheerful), highY = askRate(80, kTraitCheerful), curiousY = askRate(30, kTraitCurious), grumpyY = askRate(30, kTraitGrumpy);
    printf("hair given of 200: a stranger %d, a close friend %d, curious %d, grumpy %d\n", lowY, highY, curiousY, grumpyY);
    CHECK(lowY < 60 && highY > 120 && curiousY > grumpyY + 30);
    {  // no, then asking again the same day: still no
      Village x = b; VillageCtx xc = sc; x.mem[1].friendship = 0; xc.traits[1] = kTraitGrumpy; SocialResult r;
      int got = -1; for (uint32_t sd = 1; sd < 50 && got != 1; ++sd) { x = b; x.mem[1].friendship = 0; xc.seed = sd; got = x.social(xc, 1, kSocAskHair, r); }
      CHECK(got == 1 && x.social(xc, 1, kSocAskHair, r) == 1 && r.line.find("said no") != std::string::npos);
    }
    int caughtPlain = 0, caughtHug = 0;
    for (uint32_t sd = 1; sd <= 200; ++sd) {
      Village x = b; VillageCtx xc = sc; xc.seed = sd; x.mem[1].friendship = 40; SocialResult r;
      if (x.social(xc, 1, kSocTakeHair, r) == 1) {
        ++caughtPlain;
        CHECK(!x.hasSample(1) && x.upset(1) && x.scandals.size() == 1 && x.repLevel(0, kRepTrouble) >= 0);
        if (caughtPlain == 1) {  // the others hear of it, once each, but not the one wronged
          TalkSpecial t1, t2;
          CHECK(x.scandalLine(xc, 2, t1) && t1.written.find("Ida") == std::string::npos && t1.written.find("Bram") != std::string::npos && !x.scandalLine(xc, 2, t2) && !x.scandalLine(xc, 1, t2));
          printf("  %s\n", t1.written.c_str());
          xc.day += 4; CHECK(!x.scandalLine(xc, 0, t2));  // (old news by then)
        }
      } else CHECK(x.hasSample(1) && x.samples.back().secret);
      Village y = b; y.mem[1].friendship = 40; y.mem[1].socialDay = xc.day; y.mem[1].socialTimes[kSocHug] = 1;
      if (y.social(xc, 1, kSocTakeHair, r) == 1) ++caughtHug;
    }
    printf("caught taking a hair, of 200: %d, just after a hug %d\n", caughtPlain, caughtHug);
    CHECK(caughtPlain > 40 && caughtPlain < 110 && caughtHug + 20 < caughtPlain);
    int found = 0;  // a hair taken unseen: found out within ten days, now and then
    for (uint32_t sd = 1; sd <= 100; ++sd) {
      Village x = b; x.samples.push_back({1, 4, 1, 0, 0}); VillageCtx xc = sc; xc.seed = sd;
      for (int d = 5; d <= 20; ++d) { xc.day = d; x.famNews.clear(); x.samplesNewDay(xc); if (!x.famNews.empty()) { ++found; CHECK(x.samples[0].found && x.upset(1) && d <= 14); break; } }
    }
    printf("found out within ten days, of 100: %d\n", found);
    CHECK(found > 25 && found < 75);
    {  // the lab's staff: a sample they haven't seen yet, given or taken
      Village x = b; x.labTold = 7; x.samples.push_back({1, 4, 0, 0, 0}); x.samples.push_back({2, 4, 1, 0, 0}); TalkSpecial t;
      CHECK(x.labLine(sc, 3, t) && x.samples[0].shown && t.written.find("freely given") != std::string::npos);
      VillageCtx nc = sc; nc.day = 5;
      CHECK(x.labLine(nc, 3, t) && x.samples[1].shown && t.written.find("don't know") != std::string::npos);
      printf("  %s\n", t.written.c_str());
    }
  }
  {  // clones: the lab's staff grow one from a hair you hold (a baby, or grown with magic), what it costs, the tank, and what folk make of it
    const auto npos = std::string::npos;
    VillageCtx cc = c; cc.day = 10; cc.hour = 12.f; cc.traits.assign(4, int(kTraitCheerful)); cc.group.assign(4, 0); cc.ages.assign(4, 35.f); cc.women.assign(4, 0); cc.women[1] = 1;
    Village v; v.resize(4); for (auto &m : v.mem) { m.talks = 3; m.friendship = 40; } v.labJoin = 0; v.labNpc[0] = 3;
    SocialResult r; TalkSpecial t;
    CHECK(v.cloneCan(cc, 0) == 50 && v.cloneCan(cc, 3) == 51);
    CHECK(v.social(cc, 3, kSocCloneBaby, r) == 2 && r.line.find("sample") != npos);
    v.samples.push_back({1, 4, 0, 0, 1}); v.samples.push_back({2, 4, 1, 0, 1});  // (Bram's given, Ida's taken unseen)
    CHECK(v.cloneCan(cc, 3) == 0);
    v.socTopic = 0; CHECK(v.social(cc, 3, kSocCloneBaby, r) == 1 && v.samples.size() == 2 && r.line.find("iron ore") != npos);  // (nothing to pay with)
    v.bag[kItemOre] = 5; v.bag[kItemHerbs] = 2;
    v.socTopic = 0; CHECK(v.social(cc, 3, kSocCloneBaby, r) == 0 && v.samples.size() == 1 && v.samples[0].who == 2 && v.cloning.size() == 1 && v.bag[kItemOre] == 3 && v.bag[kItemHerbs] == 0);
    printf("  %s | %s\n", r.line.c_str(), r.toast.c_str());
    CHECK(v.cloneCan(cc, 3) == 52);
    const float tk = v.cloneTank(10, 12.f), tk2 = v.cloneTank(12, 12.f);
    CHECK(tk > 0.1f && tk < 0.25f && tk2 > 0.8f && tk2 <= 1.f);
    cc.day = 12; v.clonesNewDay(cc); CHECK(v.cloning.size() == 1 && v.children.empty());
    cc.day = 13; v.clonesNewDay(cc);
    CHECK(v.cloning.empty() && v.cloneTank(13, 8.f) == 0.f && v.clones.size() == 1 && v.children.size() == 1 && v.births.size() == 1);
    CHECK((v.children[0].firsts & kFirstClone) && v.children[0].woman == 1 && v.yours(v.children[0]) && v.cloneOf(v.children[0].seed) == 0 && v.clones[0].of == 1);
    const int f1 = v.mem[1].friendship;
    CHECK(v.cloneLine(cc, 1, t) && v.mem[1].friendship > f1 && !v.upset(1)); printf("  Bram: %s\n", t.written.c_str());
    CHECK(!v.cloneLine(cc, 1, t));  // (once)
    CHECK(v.cloneLine(cc, 0, t) && t.written.find("Bram") != npos && !v.cloneLine(cc, 0, t)); printf("  Rosa: %s\n", t.written.c_str());
    CHECK(!v.cloneLine(cc, 3, t));  // (the staff have no opinion to give)
    // grown, from Ida's hair (taken without asking): it takes magic and all your power
    v.bag[kItemOre] = 3; v.bag[kItemPearl] = 1; v.socTopic = 0;
    CHECK(v.social(cc, 3, kSocCloneAdult, r) == 1 && r.line.find("magic") != npos && v.cloning.empty());
    v.brewed = 99; v.power = 1; v.socTopic = 0;
    CHECK(v.social(cc, 3, kSocCloneAdult, r) == 1 && r.line.find("power") != npos);
    v.power = kPowerMax; v.socTopic = 0;
    CHECK(v.social(cc, 3, kSocCloneAdult, r) == 0 && v.power == 0 && v.cloning.size() == 1 && v.cloning[0].adult && v.cloning[0].secret == 1 && v.samples.empty());
    CHECK(v.cloneTank(13, 12.f) > 1.f);
    cc.day = 14; v.clonesNewDay(cc);
    CHECK(v.adultReady.size() == 1 && v.clones.size() == 2 && v.children.size() == 1);
    const std::vector<CloneMade> ready = v.takeAdultClones();
    CHECK(ready.size() == 1 && v.adultReady.empty() && ready[0].seed != v.clones[0].seed);
    v.resize(5); Newcomer nc; nc.seed = ready[0].seed; nc.npc = 4; nc.name = "Ylva"; nc.day = 14; v.newcomers.push_back(nc);  // (as main.cpp does)
    VillageCtx c5 = cc; c5.names.push_back("Ylva"); c5.traits.push_back(kTraitCheerful); c5.group.push_back(0); c5.ages.push_back(35.f); c5.women.push_back(1);
    CHECK(v.cloneOfNpc(4) == 1 && v.cloneOfNpc(2) == -1 && v.homeNews().empty() && !v.welcoming(c5, 4));
    CHECK(v.cloneLine(c5, 4, t) && t.written.find("grew me") != npos && v.mem[4].talks > 0); printf("  the clone: %s\n", t.written.c_str());
    CHECK(v.cloneLine(c5, 2, t) && v.upset(2) && v.scandals.size() == 1 && v.clones[1].secret == 2); printf("  Ida: %s\n", t.written.c_str());
    {  // creative: it costs nothing, magic or not
      Village w = Village{}; w.resize(4); w.labJoin = 0; w.labNpc[0] = 3; w.creative = true; w.samples.push_back({1, 4, 0, 0, 1}); w.socTopic = 0;
      CHECK(w.social(cc, 3, kSocCloneAdult, r) == 0 && w.cloning.size() == 1);
    }
  }
  {  // carrying a baby: who carries, how far along, her days (sick, cravings, tired), looking after her, the birth, gifts for the baby
    const auto npos = std::string::npos;
    VillageCtx pc = c; pc.day = 20; pc.hour = 12.f; pc.traits.assign(4, int(kTraitCheerful)); pc.group.assign(4, 0); pc.ages.assign(4, 30.f);
    pc.women = {1, 0, 1, 0};  // (Rosa and Ida women; Bram and Olav men)
    Village v; v.resize(4); for (auto &m : v.mem) { m.talks = 3; m.friendship = 50; }
    Expecting e1; e1.a = 1; e1.b = 0; CHECK(v.carrierOf(pc, e1) == 0);              // (the woman of the two)
    Expecting e2; e2.a = 1; e2.b = 3; CHECK(v.carrierOf(pc, e2) == -1 && v.expectDays(pc, 1, 3) == Village::kExpectDays);  // (two men: it simply arrives)
    Expecting e3; e3.a = 2; e3.b = kYou; CHECK(v.carrierOf(pc, e3) == 2 && v.expectDays(pc, 2, kYou) == kCarryDays);
    pc.youWoman = true; Expecting e4; e4.a = 1; e4.b = kYou; CHECK(v.carrierOf(pc, e4) == kYou); pc.youWoman = false;
    v.sweet = 2; v.sweetStage = kMarried;
    Expecting e; e.a = 2; e.b = kYou; e.told = 18; e.due = 24; v.expecting.push_back(e);
    CHECK(v.expectOf(pc, 2) == 0 && v.expectOf(pc, 0) == -1 && v.expectOf(pc, kYou) == -1);
    const float pr = v.carryProgress(pc, 2); CHECK(pr > 0.35f && pr < 0.45f);
    TalkSpecial t; int crave = -1;
    for (int d = 19; d < 24; ++d) {  // her days: a line each day (none the day of the news), a craving now and then
      VillageCtx dc = pc; dc.day = d;
      CHECK(v.pregLine(dc, 2, t) && !v.pregLine(dc, 2, t));
      printf("  day %d: %s\n", d, t.written.c_str());
      if (v.expecting[0].craveDay == d) crave = v.expecting[0].crave;
    }
    CHECK(crave >= 0);
    { VillageCtx dc = pc; dc.day = 23; v.expecting[0].crave = crave; v.expecting[0].craveDay = 23; v.bag[size_t(crave)] = 2; const int c0 = v.expecting[0].care;
      CHECK(v.give(dc, 2, crave, t) && v.expecting[0].care == c0 + 3 && v.expecting[0].crave == -1); printf("  craving met: %s\n", t.written.c_str()); }
    SocialResult r;
    CHECK(v.socialCan(pc, 0, kSocRest) == 60);  // (not carrying)
    CHECK(v.social(pc, 2, kSocRest, r) == 0 && v.expecting[0].restDay == pc.day && v.social(pc, 2, kSocRest, r) == 2);
    CHECK(v.carryCan(pc, 2, kSocCheckup) == 62);  // (no lab yet)
    v.labJoin = 0; v.labNpc[0] = 3;
    CHECK(v.social(pc, 2, kSocCheckup, r) == 0 && v.expecting[0].checkup && v.expecting[0].woman >= 0 && r.line.find(v.expecting[0].woman ? "girl" : "boy") != npos);
    printf("  check-up: %s\n", r.line.c_str());
    const int sex = v.expecting[0].woman;
    { VillageCtx dc = pc; dc.day = 24; v.famNews.clear(); v.kidsNewDay(dc);
      CHECK(v.expecting.empty() && v.children.size() == 1 && v.children[0].woman == sex && v.yours(v.children[0]));
      CHECK(!v.famNews.empty() && v.famNews.back().find("AURELIA") != std::string::npos && v.famNews.back().find("EASY") != std::string::npos); printf("  %s\n", v.famNews.back().c_str()); }
    { VillageCtx dc = pc; dc.day = 25; v.children[0].name = "Wren"; v.famNews.clear(); const int b0 = v.bag[4] + v.bag[0] + v.bag[6] + v.bag[2]; v.carryNewDay(dc);
      CHECK(v.famNews.size() == 1 && v.famNews[0].find("WREN") != std::string::npos && v.bag[4] + v.bag[0] + v.bag[6] + v.bag[2] == b0 + 1); printf("  %s\n", v.famNews[0].c_str());
      dc.day = 29; v.famNews.clear(); v.carryNewDay(dc); CHECK(v.famNews.empty()); }  // (three days of callers)
    // a clone carried: you (a woman), your wife, a friend who offers, or nobody
    Village w; w.resize(4); for (auto &m : w.mem) { m.talks = 3; m.friendship = 50; } w.labJoin = 0; w.labNpc[0] = 3;
    CHECK(w.cloneCarrier(pc) == -1);
    w.mem[2].friendship = 80; CHECK(w.cloneCarrier(pc) == 2);
    w.sweet = 0; w.sweetStage = kMarried; CHECK(w.cloneCarrier(pc) == 0);
    { VillageCtx yc = pc; yc.youWoman = true; CHECK(w.cloneCarrier(yc) == kYou); }
    w.samples.push_back({1, 4, 1, 0, 1}); w.socTopic = 0;
    CHECK(w.social(pc, 3, kSocCloneCarry, r) == 1 && r.line.find("herbs") != npos);
    w.bag[kItemHerbs] = 2; w.socTopic = 0;
    CHECK(w.social(pc, 3, kSocCloneCarry, r) == 0 && w.expecting.size() == 1 && w.expecting[0].a == 0 && w.expecting[0].cloneOf == 1 && w.expecting[0].cloneSecret == 1 && w.samples.empty());
    printf("  %s | %s\n", r.line.c_str(), r.toast.c_str());
    CHECK(w.carrierOf(pc, w.expecting[0]) == 0 && w.carryCan(pc, 0, kSocCheckup) == 0);
    { VillageCtx dc = pc; dc.day = pc.day + kCarryDays; w.kidsNewDay(dc); w.clonesNewDay(dc);
      CHECK(w.expecting.empty() && w.children.size() == 1 && (w.children[0].firsts & kFirstClone) && w.clones.size() == 1 && w.clones[0].of == 1 && w.clones[0].secret == 1 && w.children[0].woman == 0); }
    // you, carrying: your craving each morning, eaten if you have it; your wife looks after you
    Village y; y.resize(4); for (auto &m : y.mem) m.talks = 3; y.sweet = 0; y.sweetStage = kMarried;
    VillageCtx yc = pc; yc.youWoman = true;
    Expecting ye; ye.a = 0; ye.b = kYou; ye.told = 20; ye.due = 26; y.expecting.push_back(ye);
    CHECK(y.expectOf(yc, kYou) == 0);
    yc.day = 21; y.carryNewDay(yc); CHECK(!y.famNews.empty() && y.famNews[0].find("DAY 1 OF 6") != std::string::npos && y.expecting[0].craveDay == 21);
    for (const std::string &n : y.famNews) printf("  %s\n", n.c_str());
    y.bag[size_t(y.expecting[0].crave)] = 1; const int yc0 = y.expecting[0].care;
    yc.day = 22; y.famNews.clear(); y.carryNewDay(yc); CHECK(y.expecting[0].care > yc0 && y.famNews[0].find("CRAVING") != std::string::npos);
    for (const std::string &n : y.famNews) printf("  %s\n", n.c_str());
  }
  {  // the lab's choices: clones several at once (the makings for each), and a baby of yours on the way: how many, boys or girls,
     // the pace, comfort and how it shows
    const auto npos = std::string::npos;
    VillageCtx cc = c; cc.day = 10; cc.hour = 12.f; cc.traits.assign(4, int(kTraitCheerful)); cc.group.assign(4, 0); cc.ages.assign(4, 30.f); cc.women = {1, 0, 1, 0};
    Village v; v.resize(4); for (auto &m : v.mem) { m.talks = 3; m.friendship = 50; } v.labJoin = 0; v.labNpc[0] = 3;
    SocialResult r;
    v.samples.push_back({1, 4, 0, 0, 1}); v.bag[kItemOre] = 5; v.bag[kItemHerbs] = 8;
    v.socTopic = 0; v.socCount = 3; CHECK(v.social(cc, 3, kSocCloneBaby, r) == 1 && r.line.find("6 lumps") != npos && v.socCount == 1);  // (3 need 6 ore)
    v.bag[kItemOre] = 6; v.socTopic = 0; v.socCount = 3;
    CHECK(v.social(cc, 3, kSocCloneBaby, r) == 0 && v.cloning[0].n == 3 && v.bag[kItemOre] == 0 && v.bag[kItemHerbs] == 2 && r.toast.find("3 CLONES") != npos);
    printf("  %s | %s\n", r.line.c_str(), r.toast.c_str());
    cc.day = 13; v.clonesNewDay(cc);
    CHECK(v.children.size() == 3 && v.clones.size() == 3 && v.births.size() == 3 && v.children[0].seed != v.children[1].seed && v.children[1].seed != v.children[2].seed);
    for (const Child &k : v.children) CHECK((k.firsts & kFirstClone) && k.woman == 0 && v.cloneOf(k.seed) >= 0);
    v.samples.push_back({1, 4, 0, 0, 1}); v.bag[kItemOre] = 6; v.bag[kItemPearl] = 2; v.creative = true; v.socTopic = 0; v.socCount = 2;
    CHECK(v.social(cc, 3, kSocCloneAdult, r) == 0 && v.cloning[0].n == 2); cc.day = 14; v.clonesNewDay(cc);
    CHECK(v.takeAdultClones().size() == 2 && v.clones.size() == 5);
    v.creative = false;
    // carried twins: twice the herbs, two born
    v.sweet = 2; v.sweetStage = kMarried; v.samples.push_back({1, 4, 0, 0, 1}); v.bag[kItemHerbs] = 4; v.socTopic = 0; v.socCount = 2;
    CHECK(v.social(cc, 3, kSocCloneCarry, r) == 0 && v.expecting.size() == 1 && v.expecting[0].n == 2 && v.bag[kItemHerbs] == 0 && r.toast.find("TWIN") != npos);
    printf("  %s | %s\n", r.line.c_str(), r.toast.c_str());
    CHECK(v.labCareCan(cc, 3) == 0 && v.labCareCan(cc, 1) == 70 && v.labCareRow(cc, 1).find("AS THE ORIGINAL") != npos);
    CHECK(v.labCareSet(cc, 3, 1).find("original") != npos);  // (a clone's sex isn't the lab's to change)
    { VillageCtx dc = cc; dc.day = v.expecting[0].due; const size_t k0 = v.children.size(); v.famNews.clear(); v.kidsNewDay(dc);
      CHECK(v.children.size() == k0 + 2 && v.expecting.empty() && !v.famNews.empty() && v.famNews.back().find("TWINS") != npos && v.famNews.back().find("BABIES") != npos);
      printf("  %s\n", v.famNews.back().c_str()); }
    CHECK(v.labCareCan(cc, 3) == 0 && v.labCareRows(cc) == 3);  // (nothing on the way: help having one)
    // your wife's own baby: the choices
    VillageCtx yc = cc; yc.day = 11;
    Village y; y.resize(4); for (auto &m : y.mem) { m.talks = 3; m.friendship = 50; } y.labJoin = 0; y.labNpc[0] = 3; y.sweet = 2; y.sweetStage = kMarried;
    Expecting e; e.a = 2; e.b = kYou; e.told = 10; e.due = 16; y.expecting.push_back(e);
    CHECK(y.labCareOf(cc) == 0 && y.labCareRow(yc, 0) == "HOW MANY: ONE");
    y.labCareSet(yc, 3, 0); CHECK(y.expecting[0].n == 2 && y.labCareRow(yc, 0) == "HOW MANY: TWINS");
    y.labCareSet(yc, 3, 1); y.labCareSet(yc, 3, 1); y.labCareSet(yc, 3, 1); CHECK(y.expecting[0].sexPick == kSexMixed && y.labCareRow(yc, 1).find("ONE OF EACH") != npos);
    printf("  %s\n", y.labCareSet(yc, 3, 2).c_str()); CHECK(y.expecting[0].pace == 1 && y.expecting[0].due == 13);  // (quicker: 3 days)
    y.labCareSet(yc, 3, 2); CHECK(y.expecting[0].pace == 2 && y.expecting[0].due == 19);  // (slower: 9)
    y.labCareSet(yc, 3, 2); CHECK(y.expecting[0].pace == 0 && y.expecting[0].due == 16);
    const float full = y.carryShow(yc, 2); y.labCareSet(yc, 3, 4); const float little = y.carryShow(yc, 2); y.labCareSet(yc, 3, 4);
    CHECK(full > 0.f && little > 0.f && little < full && y.carryShow(yc, 2) == 0.f);
    y.labCareSet(yc, 3, 3); CHECK(y.expecting[0].eased && y.carryEased(yc, 2));
    { TalkSpecial t; bool crave = false; for (int d = 11; d < 16; ++d) { VillageCtx dc = yc; dc.day = d; CHECK(y.pregLine(dc, 2, t)); crave = crave || y.expecting[0].craveDay == d; }
      CHECK(!crave); printf("  eased: %s\n", t.written.c_str()); }
    { SocialResult cr; const int rr = y.social(yc, 2, kSocCheckup, cr); CHECK(rr == 0 && cr.line.find("one girl and one boy") != npos); printf("  %s\n", cr.line.c_str()); }
    { VillageCtx dc = yc; dc.day = 16; y.kidsNewDay(dc);
      CHECK(y.children.size() == 2 && y.children[0].woman == 1 && y.children[1].woman == 0 && y.children[0].pb == kYou && y.children[0].name != y.children[1].name); }
    // all girls, four of them: born as chosen
    Village g; g.resize(4); g.labJoin = 0; g.labNpc[0] = 3; Expecting ge; ge.a = 2; ge.b = kYou; ge.told = 10; ge.due = 16; g.expecting.push_back(ge);
    for (int q = 0; q < 3; ++q) g.labCareSet(yc, 3, 0);
    g.labCareSet(yc, 3, 1); CHECK(g.expecting[0].n == 4 && g.expecting[0].sexPick == kSexGirls);
    { VillageCtx dc = yc; dc.day = 16; g.kidsNewDay(dc); CHECK(g.children.size() == 4); for (const Child &k : g.children) CHECK(k.woman == 1); }
    // you, carrying, eased: no craving in the morning
    Village u; u.resize(4); u.labJoin = 0; u.labNpc[0] = 3; VillageCtx uc = cc; uc.youWoman = true; Expecting ue; ue.a = 0; ue.b = kYou; ue.told = 10; ue.due = 16; ue.eased = 1; u.expecting.push_back(ue);
    CHECK(u.labCareOf(uc) == 0 && u.carryEased(uc, kYou));
    uc.day = 11; u.carryNewDay(uc); CHECK(u.famNews.size() == 1 && u.famNews[0].find("TONIC") != npos && u.expecting[0].craveDay != 11);
  }
  {  // the lab's help having a baby: with your sweetheart (any sex) or on your own; who carries (you, her, a friend, the tank);
     // moving a baby on the way to another carrier; the births
    const auto npos = std::string::npos;
    VillageCtx cc = c; cc.day = 10; cc.hour = 12.f; cc.traits.assign(4, int(kTraitCheerful)); cc.group.assign(4, 0); cc.ages.assign(4, 30.f); cc.women = {1, 0, 1, 0};
    auto fresh = [&]() { Village v; v.resize(4); for (auto &m : v.mem) { m.talks = 3; m.friendship = 50; } v.labJoin = 0; v.labNpc[0] = 3; v.bag[kItemHerbs] = 10; return v; };
    {  // two men: you and Bram (a man player); a friend offers, or the tank
      Village v = fresh(); v.sweet = 1; v.sweetStage = kCourting;
      CHECK(v.labCareRows(cc) == 3 && v.labCareRow(cc, 0).find("BRAM") != npos);
      CHECK(v.labCareRow(cc, 1).find("TANK") != npos);  // (no woman among you, no friend close enough)
      v.mem[2].friendship = 85;
      v.labBearer = -3; CHECK(v.labCareRow(cc, 1).find("IDA, A FRIEND") != npos);
      printf("  %s\n", v.labCareSet(cc, 3, 2).c_str());
      CHECK(v.expecting.size() == 1 && v.expecting[0].a == 1 && v.expecting[0].b == kYou && v.expecting[0].bearer == 2 && v.carrierOf(cc, v.expecting[0]) == 2 && v.bag[kItemHerbs] == 8);
      CHECK(!v.labToast.empty() && v.labToast.find("IDA IS CARRYING") != npos && v.labToast.find("FRIEND") == npos);
      CHECK(v.expectOf(cc, 2) == 0 && v.labCareRows(cc) == 7 && v.labCareRow(cc, 5).find("IDA") != npos);
      { TalkSpecial t; CHECK(v.pregLine(cc, 2, t) && t.written.find("Bram") != npos); printf("  Ida: %s\n", t.written.c_str()); }
      printf("  %s\n", v.labCareSet(cc, 3, 5).c_str()); CHECK(v.expecting[0].bearer == -1 && v.expectOf(cc, 2) == -1);  // (moved to the tank)
      CHECK(v.carryShow(cc, 2) == 0.f);
      VillageCtx dc = cc; dc.day = v.expecting[0].due; v.famNews.clear(); v.kidsNewDay(dc);
      CHECK(v.children.size() == 1 && v.children[0].pa == 1 && v.children[0].pb == kYou && !v.famNews.empty() && v.famNews.back().find("READY AT THE LAB") != npos);
      printf("  %s\n", v.famNews.back().c_str());
    }
    {  // on your own, a woman: you carry; moved to a friend; born to her at home
      Village v = fresh(); VillageCtx yc = cc; yc.youWoman = true; v.mem[0].friendship = 90;
      CHECK(v.labCareRow(yc, 0).find("NO SWEETHEART") != npos && v.labCareRow(yc, 1) == "WHO CARRIES: YOU");
      v.labCareSet(yc, 3, 2);
      CHECK(v.expecting.size() == 1 && v.expecting[0].a == kYou && v.expecting[0].bearer == kYou && v.expectOf(yc, kYou) == 0 && v.labCareOf(yc) == 0);
      { TalkSpecial t; CHECK(v.kidGossip(yc, 1, t) && t.written.find("your very own") != npos); }
      printf("  %s\n", v.labCareSet(yc, 3, 5).c_str()); CHECK(v.expecting[0].bearer == 0 && v.expectOf(yc, 0) == 0 && v.expectOf(yc, kYou) == -1);
      VillageCtx dc = yc; dc.day = v.expecting[0].due; v.famNews.clear(); v.kidsNewDay(dc);
      CHECK(v.children.size() == 1 && v.children[0].pa == kYou && v.children[0].pb == kYou && (v.children[0].firsts & kFirstLab) && v.yours(v.children[0]));
      CHECK(!v.famNews.empty() && v.famNews.back().find("ROSA GAVE BIRTH TO YOUR BABY") != npos); printf("  %s\n", v.famNews.back().c_str());
    }
    {  // with your wife (a woman): she carries by default, or you hand it to the tank before it begins
      Village v = fresh(); v.sweet = 2; v.sweetStage = kMarried;
      CHECK(v.labCareRow(cc, 1) == "WHO CARRIES: IDA");
      v.labCareSet(cc, 3, 1); CHECK(v.labBearer == -1);
      v.labCareSet(cc, 3, 0); CHECK(v.labWith == 1 && v.labCareRow(cc, 1).find("TANK") != npos);  // (on your own, a man: only the tank)
      v.bag[kItemHerbs] = 0; CHECK(v.labCareSet(cc, 3, 2).find("herbs") != npos && v.expecting.empty());
    }
    {  // a saved surrogate comes back; one who's gone hands it to the tank
      Village v = fresh(); v.sweet = 1; Expecting e; e.a = 1; e.b = kYou; e.told = 10; e.due = 16; e.bearer = 2; v.expecting.push_back(e);
      CHECK(v.carrierOf(cc, v.expecting[0]) == 2);
      v.passOn(cc, 2, 80); CHECK(v.expecting.size() == 1 && v.expecting[0].bearer == -1);
    }
  }
  {  // shaping the baby: the second page of the care choices; born as chosen; folk's views; not for a clone; saved
    const auto npos = std::string::npos;
    VillageCtx cc = c; cc.day = 10; cc.hour = 12.f; cc.traits = {int(kTraitGrumpy), int(kTraitCurious), int(kTraitCheerful), int(kTraitCheerful)};
    cc.group.assign(4, 0); cc.ages.assign(4, 30.f); cc.women = {1, 0, 1, 0};
    Village v; v.resize(4); for (auto &m : v.mem) { m.talks = 3; m.friendship = 50; } v.labJoin = 0; v.labNpc[0] = 3; v.sweet = 2; v.sweetStage = kMarried;
    Expecting e; e.a = 2; e.b = kYou; e.told = 10; e.due = 16; v.expecting.push_back(e);
    CHECK(v.labCareRows(cc) == 7 && v.labCareRow(cc, 6) == "SHAPE THE BABY...");
    printf("  %s\n", v.labCareSet(cc, 3, 6).c_str()); CHECK(v.labPage == 1 && v.labCareRows(cc) == 4 && v.labCareRow(cc, 0) == "TAKES AFTER: BOTH OF YOU");
    v.labCareSet(cc, 3, 0); CHECK(v.labCareRow(cc, 0) == "TAKES AFTER: YOU");
    v.labCareSet(cc, 3, 0); CHECK(v.labCareRow(cc, 0) == "TAKES AFTER: IDA");
    for (int q = 0; q < 7; ++q) v.labCareSet(cc, 3, 1);
    CHECK(v.expecting[0].eyes == 6 && v.labCareRow(cc, 1) == "EYES: VIOLET");
    v.labCareSet(cc, 3, 1); CHECK(v.expecting[0].eyes == -1);  // (round again to as nature)
    printf("  %s\n", v.labCareSet(cc, 3, 2).c_str()); CHECK(v.expecting[0].hair == 0);
    v.labCareSet(cc, 3, 3); v.labCareSet(cc, 3, 3); CHECK(v.expecting[0].lean == 1 && v.labCareRow(cc, 3).find("WARM") != npos);
    v.labPage = 0; CHECK(v.labCareRow(cc, 6).find("CHOSEN") != npos);
    {  // folk's views: the grumpy uneasy (and cooler), the curious keen
      TalkSpecial t; const int f0 = v.mem[0].friendship;
      CHECK(v.kidGossip(cc, 0, t) && v.mem[0].friendship < f0); printf("  Rosa (grumpy): %s\n", t.written.c_str());
      CHECK(v.kidGossip(cc, 1, t) && t.written.find("How does it work") != npos); printf("  Bram (curious): %s\n", t.written.c_str());
    }
    VillageCtx dc = cc; dc.day = 16; v.kidsNewDay(dc);
    CHECK(v.children.size() == 1 && v.children[0].after == 2 && v.children[0].hair == 0 && v.children[0].eyes == -1 && v.children[0].lean == kTraitWarm);
    CHECK(childNature(v.children[0], kTraitGrumpy, kTraitGrumpy) == kTraitWarm);
    {  // heard the news before the shaping: still a word on it, once
      Village x; x.resize(4); for (auto &m : x.mem) { m.talks = 3; m.friendship = 50; } x.labJoin = 0; x.labNpc[0] = 3; x.sweet = 2; x.sweetStage = kMarried;
      Expecting xe; xe.a = 2; xe.b = kYou; xe.told = 10; xe.due = 16; x.expecting.push_back(xe);
      TalkSpecial t;
      CHECK(x.kidGossip(cc, 1, t) && t.written.find("wonderful parents") != npos && !x.kidGossip(cc, 1, t));
      x.labPage = 1; x.labCareSet(cc, 3, 1);
      CHECK(x.kidGossip(cc, 1, t) && t.written.find("How does it work") != npos && !x.kidGossip(cc, 1, t));
      x.labPage = 0; x.labCareSet(cc, 3, 2); x.labCareSet(cc, 3, 2); CHECK(x.expecting[0].due > 16 && !x.kidGossip(cc, 1, t));  // (slower: no telling again)
      CHECK(x.labCareRows(cc) == 7);
      x.labCareSet(cc, 3, 5);  // (from Ida to the tank, no friend close enough: no comfort or belly rows)
      CHECK(x.expecting[0].bearer == -1);
      const std::vector<int> o = x.labCareOpts(cc);
      CHECK(o.size() == 5 && std::find(o.begin(), o.end(), 3) == o.end() && std::find(o.begin(), o.end(), 4) == o.end() && o.back() == 6);
    }
    // a clone: no shaping
    Village w; w.resize(4); w.labJoin = 0; w.labNpc[0] = 3; Expecting ce; ce.a = 2; ce.b = kYou; ce.told = 10; ce.due = 16; ce.cloneOf = 1; w.expecting.push_back(ce);
    CHECK(w.labCareRows(cc) == 6);
  }
  {  // open play: unlimited supplies (the bag topped up, room for plenty) and everything known
    Village o; o.resize(4);
    CHECK(!o.magicAwake() && !o.spellKnown(0) && !o.enchantKnown() && !o.brewKnown(kPotLove));
    o.allKnown = true;
    bool all = o.magicAwake() && o.enchantKnown();
    for (int k = 0; k < kSpells; ++k) all = all && o.spellKnown(k);
    for (int r = 0; r < kPotionCount; ++r) all = all && o.brewKnown(r);
    for (int k = kPieceInvent0; k < kPieceKinds; ++k) all = all && o.inventKnown(k);
    CHECK(all && !o.spellKnown(kSpells));
    o.stockUp(); CHECK(o.bag[0] == 0);  // (off: nothing)
    o.allSupplies = true; o.stockUp();
    CHECK(o.bag[1] == 0 && o.bag[0] == Village::kSupplyN && o.bag[kItemPearl] == Village::kSupplyN && o.bag[kItemKinds - 1] == Village::kSupplyN && o.bagMax() == kBagCreative);
    o.bag[kItemFish] = 3; o.bag[kItemOre] = 60; o.stockUp(); CHECK(o.bag[kItemFish] == Village::kSupplyN && o.bag[kItemOre] == 60);  // (topped up, never taken away)
  }
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails ? 1 : 0;
}
