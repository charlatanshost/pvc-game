// Saved games: a small text file per scene (saves/game_<scene>.txt), "key values" per line.
// Written on F5 and when the game exits; read on F9 and when the game starts
// (PVC_NEWGAME=1 starts fresh). Test runs (PVC_DUMP) never read or write it.
#pragma once
#include <ctime>
#include "game.hpp"
#include "errand.hpp"
#include "pet.hpp"
#include <cstdio>
#include <cstdlib>
#include <string>

struct SaveData {
  GameState g{};           // player position, velocity, orbs collected, timer, orbs still alive
  float hour = 9.5f;
  int weather = 1;
  int fly = 0, thirdPerson = 1;
  float yaw = 0.f, pitch = 0.f;
  uint32_t discovered = 0;  // bit k: points of interest k found
  int day = 0;              // days since the game started
  std::string player;       // your name (the game menu's new game asks it; "" in older saves)
  Village village;          // errand, favors, news, what each villager remembers
  std::vector<std::pair<int, int>> picked;  // forage spots picked (spot, day) that haven't grown back
  std::vector<std::pair<float, float>> work; // the work to see, in placing order (main.cpp WorkThing): amount, day sown
  std::vector<float> piles;                  // the keepers' heaps of leaves or snow, in placing order: how big
  Pet pets[kPets]; bool petsSaved = false;   // the dog and the cat (pet.hpp): strays, or yours
};

inline std::string saveGamePath() {
  std::string s = getenv("PVC_SCENE") ? getenv("PVC_SCENE") : "scene";
  if (auto k = s.find_last_of('/'); k != std::string::npos) s = s.substr(k + 1);
  if (auto k = s.find_last_of('.'); k != std::string::npos) s = s.substr(0, k);
  return "saves/game_" + s + ".txt";
}

inline bool writeSave(const SaveData &d, const std::string &path) {
  if (auto k = path.find_last_of('/'); k != std::string::npos)
    if (system(("mkdir -p '" + path.substr(0, k) + "'").c_str()) != 0) return false;
  std::string tmp = path + ".tmp";
  FILE *f = fopen(tmp.c_str(), "w");
  if (!f) return false;
  const GameState &g = d.g;
  fprintf(f, "# saved game (F5 saves, F9 loads; delete to start over)\n");
  fprintf(f, "pos %.3f %.3f %.3f\nvel %.3f %.3f %.3f\n", g.pos.x, g.pos.y, g.pos.z, g.vel.x, g.vel.y, g.vel.z);
  fprintf(f, "orbs %d %u\nwon %d\ntimer %.2f\n", g.collected, g.alive, g.won, g.time);
  fprintf(f, "hour %.3f\nweather %d\nfly %d\nthirdperson %d\nview %.4f %.4f\ndiscovered %u\n", d.hour, d.weather, d.fly,
          d.thirdPerson, d.yaw, d.pitch, d.discovered);
  fprintf(f, "day %d\n", d.day);
  if (!d.player.empty()) fprintf(f, "player %s\n", d.player.c_str());
  fprintf(f, "saved %lld\n", (long long)time(nullptr));  // (when: the game menu's list of saves)
  for (auto &[k, pd] : d.picked) fprintf(f, "picked %d %d\n", k, pd);
  for (auto &[amt, sown] : d.work) fprintf(f, "work %.2f %.4f\n", amt, sown);
  for (float a : d.piles) fprintf(f, "pile %.2f\n", a);
  const Village &v = d.village;
  const Errand &e = v.errand, &n = v.news;
  fprintf(f, "errand %d %d %d %d %d %d %d %d %d %d\nfavors %d\n", e.kind, e.giver, e.target, e.poi, e.item, e.count, e.start, e.reached, e.need, e.story, v.favors);
  if (e.kind == kErrFetch) fprintf(f, "fetch %.3f %.3f\n", e.ix, e.iz);  // where the item lies
  for (const Errand &q : v.queued)  // errands waiting: as the errand line, then where a fetch item lies (or a meal's fire)
    fprintf(f, "queued %d %d %d %d %d %d %d %d %d %d %.3f %.3f\n", q.kind, q.giver, q.target, q.poi, q.item, q.count, q.start, q.reached, q.need, q.story, q.ix, q.iz);
  fprintf(f, "news %d %d %d %d %d %d %d\n", v.newsId, n.kind, n.giver, n.target, n.poi, n.item, n.need);
  for (size_t i = 0; i < v.mem.size(); ++i)  // villager i's story: chapters done, the day the last was done
    if (v.mem[i].story) fprintf(f, "story %zu %d %d\n", i, v.mem[i].story, v.mem[i].storyDay);
  for (size_t i = 0; i < v.mem.size(); ++i) {  // villager i: talks, orb told, place told, helped, news heard, errands given, friend came
    const NpcMemory &m = v.mem[i];
    if (m.talks || m.errands || m.metFriend >= 0)
      fprintf(f, "villager %zu %d %d %d %d %d %d %d\n", i, m.talks, m.orbTold, m.poiTold, m.helped, m.heardNews, m.errands, m.metFriend);
  }
  fprintf(f, "needday %d\nmeet %d %d %d\nbag", v.needDay, v.meetA, v.meetB, v.meetDay);
  for (int k = 0; k < kItemKinds; ++k) fprintf(f, " %d", size_t(k) < v.bag.size() ? v.bag[size_t(k)] : 0);  // count per item kind
  fprintf(f, "\n");
  for (size_t i = 0; i < v.mem.size(); ++i) {  // villager i: friendship, last talk day, their like known, last present day, last gift day, last work gift day
    const NpcMemory &m = v.mem[i];
    if (m.friendship || m.lastTalkDay >= 0 || m.likeKnown)
      fprintf(f, "friend %zu %d %d %d %d %d %d %d\n", i, m.friendship, m.lastTalkDay, m.likeKnown, m.presentDay, m.giftDay, m.workGiftDay, m.lentDay);
  }
  for (int a = 0; a < v.relN; ++a)  // how villagers a and b get on: moved this far from where they started (errand.hpp Village::rel)
    for (int b = a + 1; b < v.relN; ++b)
      if (const int d = v.relD[size_t(a * v.relN + b)]) fprintf(f, "rel %d %d %d\n", a, b, d);
  for (const Village::Quarrel &q : v.quarrels) fprintf(f, "quarrel %d %d %d\n", q.a, q.b, q.day);  // at odds since that day
  if (v.partyDay >= 0 || v.partyEnded >= 0) fprintf(f, "party %d %d %d %d\n", v.partyDay, v.partyEnded, v.partyKind, v.partyEndKind);  // your party: the evening planned, the last held
  if (v.homeOwned()) {  // your house: since when; what's in the chest (a count per item kind); a friend calling today
    fprintf(f, "home %d\nchest", v.homeDay);
    for (int k = 0; k < kItemKinds; ++k) fprintf(f, " %d", size_t(k) < v.chest.size() ? v.chest[size_t(k)] : 0);
    fprintf(f, "\nvisit %d %d %d\nshow", v.visitor, v.visitDay, v.visitDone);
    for (int k = 0; k < kCraftCount; ++k) fprintf(f, " %d", v.onShow[k]);  // what you made, on show (the wreath, then the shelf)
    fprintf(f, "\n");
    for (size_t b = 0; b < v.garden.size(); ++b)  // your garden: bed, crop, watered days so far, the day last watered
      if (v.garden[b].crop >= 0) fprintf(f, "garden %zu %d %d %d\n", b, v.garden[b].crop, v.garden[b].grown, v.garden[b].watered);
    for (const HomePiece &pc : v.pieces)  // furniture you made: kind, where in the house or yard (the house's frame), turned how far, put down (0: carried)
      if (pc.used) fprintf(f, "piece %d %.3f %.3f %.4f %d %d\n", pc.kind, pc.x, pc.z, pc.yaw, int(pc.placed), pc.used);  // (an invention's wear)
      else fprintf(f, "piece %d %.3f %.3f %.4f %d\n", pc.kind, pc.x, pc.z, pc.yaw, int(pc.placed));
  }
  if (v.rod) fprintf(f, "fishing %d %d\n", v.fishCaught, v.bigFish);  // the rod's yours: fish caught, big ones among them
  if (v.axe) fprintf(f, "axe %d\n", v.woodChopped);
  if (v.pick || v.tinkerTold || v.shopDay >= 0 || v.wakeHour != 7) fprintf(f, "pick %d %d %d %d %d\n", int(v.pick), v.mined, v.tinkerTold, v.shopDay, v.wakeHour);  // the tinker's pick, chunks dug, what they've taught, their workshop's day, your clock's waking hour
  if (v.lampStage >= 0 || v.millerTold)  // the path lamps: stage, what's been brought, the day the last came, the day they went up, thanks said; the miller's
    fprintf(f, "lamps %d %d %d %d %d %d %d\n", v.lampStage, v.lampGot[0], v.lampGot[1], v.lampReadyDay, v.lampDay, v.lampTold, v.millerTold);
  if (v.pumpStage >= 0)  // the pump: stage, what's been brought, the day the last came, the day it went up, the tinker's word said, the day you last watered from it
    fprintf(f, "pump %d %d %d %d %d %d %d\n", v.pumpStage, v.pumpGot[0], v.pumpGot[1], v.pumpReadyDay, v.pumpDay, v.pumpTold, v.pumpWaterDay);
  if (v.forgeStage >= 0 || v.iron)  // the forge: stage, what's been brought, the day the last came, the day it was built, the tinker's word said, iron tools
    fprintf(f, "forge %d %d %d %d %d %d %d\n", v.forgeStage, v.forgeGot[0], v.forgeGot[1], v.forgeReadyDay, v.forgeDay, v.forgeTold, v.iron);
  if (v.spiritJoin >= 0) fprintf(f, "spiritjoin %d\n", v.spiritJoin);
  if (v.labJoin >= 0) fprintf(f, "labjoin %d\n", v.labJoin);  // the day the lab's staff joined the villagers
  if (v.labTold) fprintf(f, "labtold %d\n", v.labTold);  // the day the spirits joined the villagers
  if (v.spiritJoin2 >= 0) fprintf(f, "spiritjoin2 %d\n", v.spiritJoin2);  // the day the mountain, wind and moon spirits joined
  for (int k = 0; k < kSpirits; ++k)
    if (v.spiritTrust[k] || v.spiritNight[k] >= 0) fprintf(f, "spirit %d %d %d\n", k, v.spiritTrust[k], v.spiritNight[k]);  // a spirit: trust, the night of your last gift
  if (v.casts || v.powerDay >= 0) fprintf(f, "spells %d %d %d\n", v.power, v.powerDay, v.casts);
  if (v.noWolves || v.freeMagic || v.noDrama || v.dayMinutes != 20 || v.friendPace != 1 || v.askPace != 1 || v.romanceOpt || v.noGrowth || v.noIllness)
    fprintf(f, "options %d %d %d %d %d %d %d %d %d\n", int(v.noWolves), int(v.freeMagic), int(v.noDrama), v.dayMinutes, v.friendPace, v.askPace, v.romanceOpt, int(v.noGrowth), int(v.noIllness));
  if (v.creative || v.noOrbs || v.wearOut || v.spoilFood || v.fadeFast || v.boldWolves)  // (settings, stage 2: how you play)
    fprintf(f, "play %d %d %d %d %d %d\n", int(v.creative), int(v.noOrbs), int(v.wearOut), int(v.spoilFood), int(v.fadeFast), int(v.boldWolves));
  if (v.allSupplies || v.allKnown) fprintf(f, "openplay %d %d\n", int(v.allSupplies), int(v.allKnown));  // (settings: unlimited supplies, everything known)
  {
    bool any = false;
    for (int k = 0; k < kGearKinds; ++k) any = any || v.gearWear[k];
    if (any) { fprintf(f, "wear"); for (int k = 0; k < kGearKinds; ++k) fprintf(f, " %d", v.gearWear[k]); fprintf(f, "\n"); }
    for (int it = 0; it < kItemKinds; ++it)
      if (v.spoilBag[it] || v.spoilChest[it]) fprintf(f, "spoil %d %d %d\n", it, v.spoilBag[it], v.spoilChest[it]);  // food: days kept in the bag, the chest
  }
  for (size_t i = 0; i < v.mem.size(); ++i) if (v.mem[i].rival) fprintf(f, "rival %zu %d %d\n", i, v.mem[i].rival, v.mem[i].rivalDay);
  if (v.chemSeed) fprintf(f, "chemseed %u\n", v.chemSeed);  // your chemistry with everyone (drawn at a new game)
  for (size_t g = 0; g < v.rep.size(); ++g) {  // what's said of you in village g (kRep)
    bool any = false;
    for (float x : v.rep[g]) any = any || x > 0.05f;
    if (!any) continue;
    fprintf(f, "rep %zu", g);
    for (float x : v.rep[g]) fprintf(f, " %.2f", x);
    fprintf(f, "\n");
  }
  for (const Deed &dd : v.deeds) fprintf(f, "deed %d %d %d %d %d\n", dd.kind, dd.day, dd.group, dd.who, dd.who2);  // notable deeds (kDeed, day, village, whom)
  for (const Secret &sc : v.secrets)  // secrets confided in you: whose, what, about whom, the day, how it stands, told whom (or how it went), when, news for you
    fprintf(f, "secret %d %d %d %d %d %d %d %d\n", sc.who, sc.kind, sc.about, sc.day, sc.state, sc.told, sc.toldDay, int(sc.news));
  for (const Cover &cv : v.covers) fprintf(f, "cover %d %d %d %d %d\n", cv.who, cv.from, cv.day, cv.state, int(cv.news));
  for (const Sample &sm : v.samples) fprintf(f, "sample %d %d %d %d %d\n", sm.who, sm.day, sm.secret, sm.found, sm.shown);  // hairs for the lab: whose, the day, taken without asking, found out, shown to the staff
  for (const Cloning &cl : v.cloning) fprintf(f, "cloning %d %d %d %d %d %d\n", cl.who, cl.adult, cl.start, cl.due, cl.secret, cl.n);  // a clone in the lab's tank
  for (const CloneMade &cm : v.clones) fprintf(f, "clone %d %u %d %d %d %d\n", cm.of, cm.seed, cm.adult, cm.secret, cm.met, cm.day);  // clones made: of whom, their looks seed
  for (const Scandal &sd : v.scandals) fprintf(f, "scandal %d %d\n", sd.who, sd.day);  // a hair taken without asking that came out  // you covered for who with from
  for (size_t i = 0; i < v.mem.size(); ++i)  // favours of theirs you've called in; the last day they confided in you, asked a favour
    if (v.mem[i].calledIn || v.mem[i].secretDay >= 0 || v.mem[i].favourDay >= 0) fprintf(f, "favour %zu %d %d %d\n", i, v.mem[i].calledIn, v.mem[i].secretDay, v.mem[i].favourDay);
  for (size_t i = 0; i < v.mem.size(); ++i)  // what they've told you of your name, the last deed they spoke of
    if (v.mem[i].repHeard || v.mem[i].deedHeard >= 0) fprintf(f, "repheard %zu %d %d\n", i, v.mem[i].repHeard, v.mem[i].deedHeard);
  for (size_t i = 0; i < v.mem.size(); ++i)  // how you first met: how it went, why, the day; your chemistry known
    if (v.mem[i].metDay >= 0 || v.mem[i].chemKnown) fprintf(f, "impress %zu %d %d %d %d\n", i, v.mem[i].impress, v.mem[i].impressWhy, v.mem[i].metDay, int(v.mem[i].chemKnown));
  for (size_t i = 0; i < v.mem.size(); ++i) {  // their lives: advice, suppers, best friends, godparents, birthdays
    const NpcMemory &m = v.mem[i];
    if (m.adviceDay >= 0 || m.supperAsked >= 0 || m.bestAsked >= 0 || m.stoodUp || m.godAsked || m.bdayWished >= 0 || m.bdayGift >= 0)
      fprintf(f, "lives %zu %d %d %d %d %d %d %d %d %d %d %d\n", i, m.adviceDay, m.adviceProb, m.adviceChoice, m.adviceJ, m.adviceRes, m.supperAsked, m.bestAsked,
              m.stoodUp, m.godAsked, m.bdayWished, m.bdayGift);
  }
  if (v.dinnerWho >= 0 || v.myBirthday >= 0 || v.bestFriend >= 0)
    fprintf(f, "lifev %d %d %d %d %d %d\n", v.dinnerWho, v.dinnerDay, v.dinnerKind, v.myBirthday, v.bestFriend, v.bestDay);  // a supper said yes to, your birthday, your best friend
  for (int k : v.godchildren) fprintf(f, "godchild %d\n", k);
  if (v.loveSaid >= 0 || v.loveTooSoon >= 0 || v.noteDay >= 0 || v.vowsDay >= 0 || v.gestureDay >= 0)  // deeper romance: I love you (day, by), too soon, your note, their reply, a surprise, vows
    fprintf(f, "love %d %d %d %d %d %d %d\n", v.loveSaid, v.loveSaidBy, v.loveTooSoon, v.noteDay, v.replyDue, v.gestureDay, v.vowsDay);
  for (const Village::Letter &e : v.letters) fprintf(f, "letter %d %d %s\n", e.from, e.day, e.text.c_str());  // their letters to you
  if (v.housemate >= 0 || v.mentor[1] >= 0 || v.mentor[2] >= 0 || v.mentor[3] >= 0 || v.mentor[4] >= 0)  // bonds: your housemate (since), your teachers and lessons by trade
    fprintf(f, "bonds %d %d %d %d %d %d %d %d %d %d\n", v.housemate, v.housemateDay, v.mentor[1], v.lessons[1], v.mentor[2], v.lessons[2], v.mentor[3], v.lessons[3], v.mentor[4], v.lessons[4]);  // drama: your rivals
  if (v.loveRival >= 0 || v.sweetLowDays) fprintf(f, "loverival %d %d %d\n", v.loveRival, v.loveRivalDay, v.sweetLowDays);  // this save's settings: no wolf attacks, magic without limit  // spells: power left, the day it came back, cast
  if (v.brewed || v.charmsUsed || v.glowDay >= 0 || v.anglerDay >= 0)
    fprintf(f, "magic %d %d %d %d %d %d %d %d %d %d %d\n", v.brewed, v.charmsUsed, v.glowDay, v.anglerDay, v.wildDay, v.laughDay, v.fleetDay, v.featherDay, v.luckDay, v.youthDrunk, v.enchanted);  // hedge magic: brews, charms used, glow and angler days                     // the axe's yours: bundles split
  {  // what you've done of each interest (villagers see it)
    bool any = false;
    for (int k = 0; k < kInterests; ++k) any = any || v.did[k];
    if (any) { fprintf(f, "did"); for (int k = 0; k < kInterests; ++k) fprintf(f, " %d", v.did[k]); fprintf(f, "\n"); }
  }
  for (const Garment &g : v.clothes)  // clothes you own: slot, style, color, who made them (-1: you)
    fprintf(f, "garment %d %d %.3f %.3f %.3f %d\n", g.slot, g.style, g.rgb[0], g.rgb[1], g.rgb[2], g.from);
  if (!v.clothes.empty()) fprintf(f, "worn %d %d %d %d\n", v.worn[0], v.worn[1], v.worn[2], v.worn[3]);  // which of them, per slot
  for (size_t i = 0; i < v.mem.size(); ++i)  // villager i: your clothes when they last saw you, they've made you some
    if (v.mem[i].outfitSeen || v.mem[i].sewnFor) fprintf(f, "outfit %zu %u %d\n", i, v.mem[i].outfitSeen, v.mem[i].sewnFor);
  // life goals: the one chosen (-1: none), milestones done per goal; what they count; who's remarked on which finished goal
  fprintf(f, "goal %d", v.lifeGoal);
  for (int g = 0; g < kGoalKinds; ++g) fprintf(f, " %d", v.goalSteps[g]);
  fprintf(f, "\n");
  if (v.projStage >= 0)  // the village project: stage, what's been brought, the work, the day it was finished
    fprintf(f, "project %d %d %d %.3f %d\n", v.projStage, v.projGot[0], v.projGot[1], v.projWork, v.projDay);
  if (v.plotStage >= 0)  // the new house: stage, what's been brought, the day the last of it came, the day it was done, who moved in, area, design
    fprintf(f, "plot %d %d %d %d %d %d %.2f %s\n", v.plotStage, v.plotGot[0], v.plotGot[1], v.plotReadyDay, v.plotDay, v.plotFor, v.plotArea, v.plotDesign.c_str());
  if (v.millStage >= 0)  // the tinker's mill: stage, what's been brought, the day the last of it came, stages remarked on, the day it was done
    fprintf(f, "mill %d %d %d %d %d %d %d\n", v.millStage, v.millGot[0], v.millGot[1], v.millReadyDay, v.millTold, v.millDay, v.flourDay);
  if (!v.homeDesign.empty())  // your home as you rebuilt it (house.hpp houseDesignText), and the day
    fprintf(f, "homedesign %s %d\n", v.homeDesign.c_str(), v.homeBuiltDay);
  {
    const LifeStats &l = v.life;
    fprintf(f, "life %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d\n", l.cooked, l.dishes, l.dishGifts, l.meals, l.guests, l.peace, l.gathered,
            l.harvests, l.fishSeasons, l.sewn, l.dyes, l.wornGift, l.feasts, l.projHelp, l.yardPraise, l.petMet, l.crushes, l.asked, l.matched, l.weddings);
  }
  // love: the first couple chosen, the last day two got together, the last wedding you were at; couples
  // (a b stage day wedDay); the matchmaker (a b stage day dateDay result); what each has told you of family
  fprintf(f, "romance %d %d %d\n", int(v.romanceBegun), v.romanceDay, v.weddingSeen);
  for (const Village::Couple &k : v.couples) fprintf(f, "couple %d %d %d %d %d\n", k.a, k.b, k.stage, k.day, k.wedDay);
  for (const Village::Triangle &t : v.triangles) fprintf(f, "triangle %d %d %d %d\n", t.a, t.b, t.r, t.day);  // (since 2026-12-25)
  if (v.youA >= 0) fprintf(f, "rivalsyou %d %d %d\n", v.youA, v.youB, v.youDay);
  fprintf(f, "youans %d %d %d %d %d %d %d %d %d %d\n", v.youAns[0], v.youAns[1], v.youAns[2], v.youAns[3], v.youAns[4], v.youAnsBy[0], v.youAnsBy[1], v.youAnsBy[2], v.youAnsBy[3], v.youAnsBy[4]);
  if (v.match.stage > 0)
    fprintf(f, "match %d %d %d %d %d %d\n", v.match.a, v.match.b, v.match.stage, v.match.day, v.match.dateDay, v.match.result);
  for (size_t i = 0; i < v.mem.size(); ++i)
    if (v.mem[i].kinTold || v.mem[i].matchTold) fprintf(f, "kin %zu %d %d\n", i, v.mem[i].kinTold, v.mem[i].matchTold);
  // your sweetheart: who (-1), stage, since, the wedding day; the last one's end (day, who, by you), a missed wedding;
  // per villager: the day they said no to you, you said no to them, what they've said of it, a parting word due
  if (v.sweet >= 0 || v.sweetEndWho >= 0)
    fprintf(f, "sweet %d %d %d %d %d %d %d %d\n", v.sweet, v.sweetStage, v.sweetDay, v.sweetWed, v.sweetEnd, v.sweetEndWho, v.sweetEndBy, v.sweetMissed);
  if (v.annivDone >= 0 || v.annivForgot >= 0) fprintf(f, "anniv %d %d\n", v.annivDone, v.annivForgot);  // the last anniversary marked, one forgotten (not yet spoken of)
  for (size_t i = 0; i < v.mem.size(); ++i) {
    const NpcMemory &m = v.mem[i];
    if (m.askNoDay >= 0 || m.romanceNo || m.sweetSeen || m.sweetGone) fprintf(f, "heart %zu %d %d %d %d %d\n", i, m.askNoDay, m.romanceNo, m.sweetSeen, m.sweetGone, m.youNoDay);
    if (m.heartDay >= 0 || m.youSaid) fprintf(f, "broke %zu %d %d %d %d\n", i, m.heartDay, m.heartBy, m.heartSaid, m.youSaid);
    if (m.knowBits || m.saidBits || m.opinionOf >= 0 || m.jokeK >= 0) fprintf(f, "talkq %zu %d %d %d %d %d\n", i, m.knowBits, m.saidBits, m.opinionOf, m.jokeK, m.jokeN);
    if (m.kidHeard || m.kidBorn || m.shapeHeard) fprintf(f, "kidnews %zu %d %d %d\n", i, m.kidHeard, m.kidBorn, m.shapeHeard);
  }
  // children: those born in play (the island's own aren't saved: worked out at the start), in order;
  // name, girl, looks seed, parents (-2 you), village, house, the day born. Babies on the way.
  fprintf(f, "kids %d %d\n", v.kidsBegun, v.familyNo);
  for (const Child &k : v.children)
    if (!k.island) fprintf(f, "child %s %d %u %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d\n", k.name.c_str(), k.woman, k.seed, k.pa, k.pb, k.group, k.house, k.born,
                           k.skill[0], k.skill[1], k.skill[2], k.skill[3], k.firsts, k.care, k.crush, k.crushState, k.crushDay, k.after, k.eyes, k.hair, k.lean);
  for (const Expecting &e : v.expecting) fprintf(f, "expect %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d\n", e.a, e.b, e.told, e.due, e.care, e.crave, e.craveDay, e.restDay, e.checkup, e.woman, e.cloneOf, e.cloneSecret, e.n, e.sexPick, e.pace, e.eased, e.show, e.bearer, e.after, e.eyes, e.hair, e.lean);  // (carried: care, today's craving, rest, a check-up, the sex once told, a clone; the lab's choices)
  for (const Adopting &a : v.adopting) fprintf(f, "adopt %d %d %d\n", a.a, a.due, a.age);
  // newcomers (name, surname, woman, looks seed, age on arrival, village, house, the day, partner: index among them) and
  // grown children who moved into a house of their own (villager, house, day); what each villager has said of them
  for (const Newcomer &n : v.newcomers)
    fprintf(f, "newcomer %s %s %d %u %.1f %d %d %d %d\n", n.name.c_str(), n.surname.c_str(), n.woman, n.seed, n.age, n.group, n.house, n.day, n.partner);
  for (const HomeMove &m : v.moves) fprintf(f, "moved %d %d %d\n", m.i, m.house, m.day);
  for (size_t i = 0; i < v.mem.size(); ++i) if (v.mem[i].homeHeard) fprintf(f, "homeheard %zu %d\n", i, v.mem[i].homeHeard);
  // growing old: the options (elders pass on; you grow old, from what age and day), who has passed on (in order: day, age)
  fprintf(f, "base %d\n", v.base);  // grown villagers on the island (the children's indices come after them)
  fprintf(f, "aging %d %d %.2f %d %d %d\n", int(v.passingOn), int(v.youGrow), v.youAge0, v.youFrom, v.sweetLost, v.sweetLostWho);
  if (v.ailDay >= 0 || v.ailLast >= 0 || v.ailThanks || v.movedOnTold >= 0)  // growing old together: your partner poorly, the last spell, a friend's word
    fprintf(f, "together %d %d %d %d %d %d %d %d\n", v.ailDay, v.ailUntil, v.ailCare, v.ailCaredDay, v.ailLast, v.ailMissed, v.ailThanks, v.movedOnTold);
  for (size_t i = 0; i < v.mem.size(); ++i) {
    const NpcMemory &m = v.mem[i];
    if (m.habitDay >= 0 || m.coupleDay >= 0 || m.griefDay >= 0 || m.lossYear >= 0 || m.remDay >= 0)
      fprintf(f, "togetherm %zu %d %d %d %d %d\n", i, m.habitDay, m.coupleDay, m.griefDay, m.lossYear, m.remDay);
  }
  for (int i : v.passings)
    if (size_t(i) < v.passedDay.size()) fprintf(f, "passed %d %d %d\n", i, v.passedDay[size_t(i)], v.passedAge[size_t(i)]);
  for (size_t i = 0; i < v.mem.size(); ++i)
    if (v.mem[i].lossHeard || v.mem[i].workTold) fprintf(f, "elder %zu %d %d\n", i, v.mem[i].lossHeard, v.mem[i].workTold);
  // shared memories: villager, kind, the day (the latest), what about (a, b), how many times, the day last brought up; and that day for each villager
  for (size_t i = 0; i < v.mem.size(); ++i) {
    for (const SharedMem &e : v.mem[i].shared) fprintf(f, "shared %zu %d %d %d %d %d %d\n", i, e.kind, e.day, e.a, e.b, e.n, e.told);
    if (v.mem[i].recallDay >= 0) fprintf(f, "recall %zu %d\n", i, v.mem[i].recallDay);
    { const NpcMemory &m = v.mem[i];  // your party: said yes to; how the last went for them; when they last spoke of one
      if (m.partyFor >= 0 || m.partyWhen >= 0 || m.partySaid >= 0 || m.partyAsked >= 0) fprintf(f, "partyguest %zu %d %d %d %d %d\n", i, m.partyFor, m.partyHow, m.partyWhen, m.partySaid, m.partyAsked); }
    for (const ChatNote &n : v.mem[i].told) fprintf(f, "told %zu %d %d %d %s\n", i, n.day, n.tone, n.recalled, n.text.c_str());  // what you said to them (the words last)
    if (v.mem[i].interestSaid) fprintf(f, "interest %zu %d\n", i, v.mem[i].interestSaid);  // what you love they've acted on
    if (v.mem[i].spiritTold) fprintf(f, "spirittold %zu %d\n", i, v.mem[i].spiritTold);  // the spirits' stories told (bits)
    {  // falling out with you, and their tastes you know
      const NpcMemory &m = v.mem[i];
      if (m.hurt || m.upsetDay >= 0 || m.tasteKnown || m.jealousOf >= 0) fprintf(f, "hurt %zu %d %d %d %d %d %d %d\n", i, m.hurt, m.upsetDay, m.upsetWhy, m.amends, m.tasteKnown, m.jealousOf, m.jealousBy);
    }
  }
  for (size_t i = 0; i < v.mem.size(); ++i)
    if (v.mem[i].goalHeard || v.mem[i].projHeard || v.mem[i].yardSeen || v.mem[i].petSeen)  // (the kinds in your yard they've remarked on; your pets they've met)
      fprintf(f, "goalheard %zu %d %d %d %d\n", i, v.mem[i].goalHeard, v.mem[i].projHeard, v.mem[i].yardSeen, v.mem[i].petSeen);
  if (v.strayTold) fprintf(f, "strays %d\n", v.strayTold);  // the strays you've been told of
  for (int i = 0; i < kPets && d.petsSaved; ++i) {  // the dog, the cat: stray (0) or yours (1 following, 2 staying, 3 at home); name (- none); coat,
    const Pet &p = d.pets[i];        // markings, ears; where; its haunt or where it stays; days fed as a stray; the days last fed,
    fprintf(f, "pet %d %d %s %d %d %d %.3f %.3f %.3f %.3f %.3f %.3f %.3f %d %d %d %d %d %.2f %d %d %d\n", i, p.mode,  // played with,
            p.name.empty() ? "-" : p.name.c_str(), p.coat, p.marks, p.ears, p.x, p.y, p.z, p.yaw,        // petted, moods counted;
            p.spotX, p.spotY, p.spotZ, p.trust, p.fedDay, p.playDay, p.pettedDay, p.moodDay, p.happy,     // happiness; plays, days fed,
            p.plays, p.fedDays, p.joy);                                                                   // ever overjoyed
  }
  for (size_t i = 0; i < v.needs.size(); ++i) {  // villager i's need: kind, other villager, item, day it came up, hinted
    const NpcNeed &n = v.needs[i];
    if (n.kind != kNeedNone) fprintf(f, "need %zu %d %d %d %d %d\n", i, n.kind, n.other, n.item, n.day, n.hinted);
  }
  bool ok = fclose(f) == 0;
  return ok && rename(tmp.c_str(), path.c_str()) == 0;  // never leave a half-written save
}

inline bool readSave(SaveData &d, const std::string &path) {
  FILE *f = fopen(path.c_str(), "r");
  if (!f) return false;
  char line[256];
  int got = 0;
  while (fgets(line, sizeof line, f)) {
    GameState &g = d.g;
    char key[32];
    if (sscanf(line, "%31s", key) != 1 || key[0] == '#') continue;
    const char *v = line + strlen(key);
    if (!strcmp(key, "pos")) got += sscanf(v, "%f %f %f", &g.pos.x, &g.pos.y, &g.pos.z) == 3;
    else if (!strcmp(key, "vel")) sscanf(v, "%f %f %f", &g.vel.x, &g.vel.y, &g.vel.z);
    else if (!strcmp(key, "orbs")) got += sscanf(v, "%d %u", &g.collected, &g.alive) == 2;
    else if (!strcmp(key, "won")) sscanf(v, "%d", &g.won);
    else if (!strcmp(key, "timer")) sscanf(v, "%f", &g.time);
    else if (!strcmp(key, "hour")) sscanf(v, "%f", &d.hour);
    else if (!strcmp(key, "weather")) sscanf(v, "%d", &d.weather);
    else if (!strcmp(key, "fly")) sscanf(v, "%d", &d.fly);
    else if (!strcmp(key, "thirdperson")) sscanf(v, "%d", &d.thirdPerson);
    else if (!strcmp(key, "view")) sscanf(v, "%f %f", &d.yaw, &d.pitch);
    else if (!strcmp(key, "discovered")) sscanf(v, "%u", &d.discovered);
    else if (!strcmp(key, "errand")) {
      Errand &e = d.village.errand;
      sscanf(v, "%d %d %d %d %d %d %d %d %d %d", &e.kind, &e.giver, &e.target, &e.poi, &e.item, &e.count, &e.start, &e.reached, &e.need, &e.story);  // (story: since 2026-12-09)
      if (e.kind < kErrNone || e.kind > kErrAsk || e.item < 0 || e.item >= kItemKinds || e.need < 0 || e.need >= kNeedKinds) e = Errand{};
    } else if (!strcmp(key, "queued")) {
      Errand q;
      if (sscanf(v, "%d %d %d %d %d %d %d %d %d %d %f %f", &q.kind, &q.giver, &q.target, &q.poi, &q.item, &q.count, &q.start, &q.reached, &q.need, &q.story, &q.ix, &q.iz) == 12 &&
          q.kind > kErrNone && q.kind <= kErrAsk && q.item >= 0 && q.item < kItemKinds && q.need >= 0 && q.need < kNeedKinds && d.village.queued.size() < size_t(kErrandMax))
        d.village.queued.push_back(q);
    } else if (!strcmp(key, "fetch")) sscanf(v, "%f %f", &d.village.errand.ix, &d.village.errand.iz);
    else if (!strcmp(key, "favors")) sscanf(v, "%d", &d.village.favors);
    else if (!strcmp(key, "news")) {
      Errand &n = d.village.news;
      sscanf(v, "%d %d %d %d %d %d", &d.village.newsId, &n.kind, &n.giver, &n.target, &n.poi, &n.item);
      sscanf(v, "%*d %*d %*d %*d %*d %*d %d", &n.need);
      if (n.item < 0 || n.item >= kItemKinds) n.item = 0;
      if (n.need < 0 || n.need >= kNeedKinds) n.need = 0;
    } else if (!strcmp(key, "villager")) {
      int i = -1; NpcMemory m;
      if (sscanf(v, "%d %d %d %d %d %d %d %d", &i, &m.talks, &m.orbTold, &m.poiTold, &m.helped, &m.heardNews, &m.errands, &m.metFriend) >= 7 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        NpcMemory &o = d.village.mem[size_t(i)];  // (keep the friend line's fields, whichever came first)
        m.friendship = o.friendship; m.lastTalkDay = o.lastTalkDay; m.likeKnown = o.likeKnown; m.presentDay = o.presentDay; m.giftDay = o.giftDay; m.workGiftDay = o.workGiftDay;
        m.story = o.story; m.storyDay = o.storyDay;  // (and the story line's)
        o = m;
      }
    } else if (!strcmp(key, "need")) {
      int i = -1; NpcNeed n;
      if (sscanf(v, "%d %d %d %d %d %d", &i, &n.kind, &n.other, &n.item, &n.day, &n.hinted) == 6 && i >= 0 && i < 256) {
        if (d.village.needs.size() <= size_t(i)) d.village.needs.resize(size_t(i) + 1);
        d.village.needs[size_t(i)] = n;
      }
    } else if (!strcmp(key, "needday")) sscanf(v, "%d", &d.village.needDay);
    else if (!strcmp(key, "meet")) sscanf(v, "%d %d %d", &d.village.meetA, &d.village.meetB, &d.village.meetDay);
    else if (!strcmp(key, "day")) sscanf(v, "%d", &d.day);
    else if (!strcmp(key, "player")) {  // (the rest of the line: a name may have spaces)
      std::string n = v; while (!n.empty() && (n[0] == ' ' || n[0] == '\t')) n.erase(0, 1);
      while (!n.empty() && (n.back() == '\n' || n.back() == '\r' || n.back() == ' ')) n.pop_back();
      d.player = n.substr(0, 24);
    }
    else if (!strcmp(key, "pile")) { float a; if (sscanf(v, "%f", &a) == 1) d.piles.push_back(a); }
    else if (!strcmp(key, "work")) { float a, s; if (sscanf(v, "%f %f", &a, &s) == 2) d.work.push_back({a, s}); }
    else if (!strcmp(key, "picked")) { int k, pd; if (sscanf(v, "%d %d", &k, &pd) == 2) d.picked.push_back({k, pd}); }
    else if (!strcmp(key, "home")) sscanf(v, "%d", &d.village.homeDay);
    else if (!strcmp(key, "show")) {
      int a[kCraftCount] = {}, n = 0;
      for (int k = 0; k < kCraftCount; ++k) { int c, used; if (sscanf(v + n, "%d%n", &c, &used) != 1) break; a[k] = c != 0; n += used; }
      for (int k = 0; k < kCraftCount; ++k) d.village.onShow[k] = a[k];
    }
    else if (!strcmp(key, "garden")) {
      int b = -1; GardenBed g;
      if (sscanf(v, "%d %d %d %d", &b, &g.crop, &g.grown, &g.watered) == 4 && b >= 0 && b < kGardenBeds && isGrown(g.crop)) {
        d.village.garden.resize(size_t(kGardenBeds));
        d.village.garden[size_t(b)] = g;
      }
    }
    else if (!strcmp(key, "piece")) {
      HomePiece pc; int placed = 0;
      if (sscanf(v, "%d %f %f %f %d %d", &pc.kind, &pc.x, &pc.z, &pc.yaw, &placed, &pc.used) >= 5 && pc.kind >= 0 && pc.kind < kPieceKinds &&
          d.village.piecesIn(pieceYard(pc.kind)) < (pieceYard(pc.kind) ? kYardMax : kPiecesMax) && (placed || d.village.carried() < 0)) {
        pc.placed = placed != 0;
        d.village.pieces.push_back(pc);
      }
    }
    else if (!strcmp(key, "garment")) {
      Garment g;
      if (sscanf(v, "%d %d %f %f %f %d", &g.slot, &g.style, &g.rgb[0], &g.rgb[1], &g.rgb[2], &g.from) == 6 && d.village.clothes.size() < size_t(kClothesMax))
        d.village.clothes.push_back(g);
    }
    else if (!strcmp(key, "worn")) { Village &vg = d.village; sscanf(v, "%d %d %d %d", &vg.worn[0], &vg.worn[1], &vg.worn[2], &vg.worn[3]); }
    else if (!strcmp(key, "outfit")) {
      int i = -1, sw = 0; unsigned seen = 0;
      if (sscanf(v, "%d %u %d", &i, &seen, &sw) == 3 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        d.village.mem[size_t(i)].outfitSeen = seen; d.village.mem[size_t(i)].sewnFor = sw;
      }
    }
    else if (!strcmp(key, "goal")) {
      Village &vg = d.village;
      sscanf(v, "%d %d %d %d %d %d %d %d %d %d %d", &vg.lifeGoal, &vg.goalSteps[0], &vg.goalSteps[1], &vg.goalSteps[2], &vg.goalSteps[3], &vg.goalSteps[4],
             &vg.goalSteps[5], &vg.goalSteps[6], &vg.goalSteps[7], &vg.goalSteps[8], &vg.goalSteps[9]);
      static_assert(kGoalKinds == 10, "the goal line's fields");
    }
    else if (!strcmp(key, "project")) {
      Village &vg = d.village;
      sscanf(v, "%d %d %d %f %d", &vg.projStage, &vg.projGot[0], &vg.projGot[1], &vg.projWork, &vg.projDay);
    }
    else if (!strcmp(key, "homedesign")) {
      char t[160] = ""; int day = -1;
      if (sscanf(v, "%159s %d", t, &day) >= 1) { d.village.homeDesign = t; d.village.homeBuiltDay = day; }
    }
    else if (!strcmp(key, "plot")) {
      Village &vg = d.village;
      char t[160] = "";
      sscanf(v, "%d %d %d %d %d %d %f %159s", &vg.plotStage, &vg.plotGot[0], &vg.plotGot[1], &vg.plotReadyDay, &vg.plotDay, &vg.plotFor, &vg.plotArea, t);
      vg.plotStage = std::clamp(vg.plotStage, -1, kPlotStages); vg.plotDesign = t;
      for (int &g : vg.plotGot) g = std::clamp(g, 0, 20);
      if (vg.plotDesign.empty()) vg.plotStage = -1;
    }
    else if (!strcmp(key, "mill")) {
      Village &vg = d.village;
      sscanf(v, "%d %d %d %d %d %d %d", &vg.millStage, &vg.millGot[0], &vg.millGot[1], &vg.millReadyDay, &vg.millTold, &vg.millDay, &vg.flourDay);
      vg.millStage = std::clamp(vg.millStage, -1, kMillStages); vg.millTold = std::clamp(vg.millTold, 0, kMillStages);
      for (int &g : vg.millGot) g = std::clamp(g, 0, 20);
    }
    else if (!strcmp(key, "life")) {
      LifeStats &l = d.village.life;
      sscanf(v, "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d", &l.cooked, &l.dishes, &l.dishGifts, &l.meals, &l.guests, &l.peace, &l.gathered,
             &l.harvests, &l.fishSeasons, &l.sewn, &l.dyes, &l.wornGift, &l.feasts, &l.projHelp, &l.yardPraise, &l.petMet,
             &l.crushes, &l.asked, &l.matched, &l.weddings);
    }
    else if (!strcmp(key, "romance")) {
      int b = 0;
      Village &vg = d.village;
      if (sscanf(v, "%d %d %d", &b, &vg.romanceDay, &vg.weddingSeen) >= 1) vg.romanceBegun = b != 0;
    }
    else if (!strcmp(key, "couple")) {
      Village::Couple k;
      if (sscanf(v, "%d %d %d %d %d", &k.a, &k.b, &k.stage, &k.day, &k.wedDay) == 5) d.village.couples.push_back(k);
    }
    else if (!strcmp(key, "match")) {
      Village::Match &m = d.village.match;
      sscanf(v, "%d %d %d %d %d %d", &m.a, &m.b, &m.stage, &m.day, &m.dateDay, &m.result);
    }
    else if (!strcmp(key, "sweet")) {
      Village &vg = d.village;
      sscanf(v, "%d %d %d %d %d %d %d %d", &vg.sweet, &vg.sweetStage, &vg.sweetDay, &vg.sweetWed, &vg.sweetEnd, &vg.sweetEndWho, &vg.sweetEndBy, &vg.sweetMissed);
    }
    else if (!strcmp(key, "anniv")) sscanf(v, "%d %d", &d.village.annivDone, &d.village.annivForgot);
    else if (!strcmp(key, "kidnews")) {
      int i = -1, a = 0, b = 0, sh = 0;
      if (sscanf(v, "%d %d %d %d", &i, &a, &b, &sh) >= 2 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        d.village.mem[size_t(i)].kidHeard = a; d.village.mem[size_t(i)].kidBorn = b; d.village.mem[size_t(i)].shapeHeard = sh;
      }
    }
    else if (!strcmp(key, "base")) sscanf(v, "%d", &d.village.base);
    else if (!strcmp(key, "aging")) {
      int po = 1, yg = 0;
      sscanf(v, "%d %d %f %d %d %d", &po, &yg, &d.village.youAge0, &d.village.youFrom, &d.village.sweetLost, &d.village.sweetLostWho);
      d.village.passingOn = po != 0; d.village.youGrow = yg != 0;
    }
    else if (!strcmp(key, "passed")) {
      int i = -1, dy = -1, ag = 0;
      if (sscanf(v, "%d %d %d", &i, &dy, &ag) == 3 && i >= 0 && i < 256 && dy >= 0) {
        Village &vg = d.village; vg.growOld(i + 1);
        if (vg.passedDay[size_t(i)] < 0) { vg.passedDay[size_t(i)] = dy; vg.passedAge[size_t(i)] = ag; vg.passings.push_back(i); }
      }
    }
    else if (!strcmp(key, "elder")) {
      int i = -1, a = 0, b = 0;
      if (sscanf(v, "%d %d %d", &i, &a, &b) == 3 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        d.village.mem[size_t(i)].lossHeard = a; d.village.mem[size_t(i)].workTold = b;
      }
    }
    else if (!strcmp(key, "newcomer")) {
      Newcomer n; char nm[32] = {}, sn[32] = {};
      if (sscanf(v, "%31s %31s %d %u %f %d %d %d %d", nm, sn, &n.woman, &n.seed, &n.age, &n.group, &n.house, &n.day, &n.partner) == 9 && nm[0] && sn[0]) {
        n.name = nm; n.surname = sn; d.village.newcomers.push_back(n);
      }
    }
    else if (!strcmp(key, "moved")) {
      HomeMove m;
      if (sscanf(v, "%d %d %d", &m.i, &m.house, &m.day) == 3 && m.i >= 0 && m.i < 256 && m.house >= 0) d.village.moves.push_back(m);
    }
    else if (!strcmp(key, "homeheard")) {
      int i = -1, n = 0;
      if (sscanf(v, "%d %d", &i, &n) == 2 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        d.village.mem[size_t(i)].homeHeard = n;
      }
    }
    else if (!strcmp(key, "hurt")) {
      int i = -1, h = 0, ud = -1, why = 0, am = 0, tk = 0, jo = -1, jb = -1;
      if (sscanf(v, "%d %d %d %d %d %d %d %d", &i, &h, &ud, &why, &am, &tk, &jo, &jb) >= 5 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        NpcMemory &m = d.village.mem[size_t(i)];
        m.hurt = h; m.upsetDay = ud; m.upsetWhy = why; m.amends = am; m.tasteKnown = tk; m.jealousOf = jo; m.jealousBy = jb;
      }
    }
    else if (!strcmp(key, "shared")) {
      int i = -1; SharedMem e;
      if (sscanf(v, "%d %d %d %d %d %d %d", &i, &e.kind, &e.day, &e.a, &e.b, &e.n, &e.told) == 7 && i >= 0 && i < 256 && e.kind >= 0 && e.kind < kMemKinds && e.n > 0) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        std::vector<SharedMem> &sv = d.village.mem[size_t(i)].shared;
        if (std::none_of(sv.begin(), sv.end(), [&](const SharedMem &o) { return o.kind == e.kind; })) sv.push_back(e);
      }
    }
    else if (!strcmp(key, "together")) {
      Village &vg = d.village;
      sscanf(v, "%d %d %d %d %d %d %d %d", &vg.ailDay, &vg.ailUntil, &vg.ailCare, &vg.ailCaredDay, &vg.ailLast, &vg.ailMissed, &vg.ailThanks, &vg.movedOnTold);
      vg.ailCare = std::max(0, vg.ailCare); vg.ailMissed = std::max(0, vg.ailMissed); vg.ailThanks = std::clamp(vg.ailThanks, 0, 2);
      if (vg.ailDay < 0) vg.ailUntil = -1;
    }
    else if (!strcmp(key, "togetherm")) {
      int i = -1, a = -1, b = -1, cc = -1, e = -1, g = -1;
      if (sscanf(v, "%d %d %d %d %d %d", &i, &a, &b, &cc, &e, &g) == 6 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        NpcMemory &m = d.village.mem[size_t(i)];
        m.habitDay = a; m.coupleDay = b; m.griefDay = cc; m.lossYear = e; m.remDay = g;
      }
    }
    else if (!strcmp(key, "party")) {
      sscanf(v, "%d %d %d %d", &d.village.partyDay, &d.village.partyEnded, &d.village.partyKind, &d.village.partyEndKind);
      d.village.partyKind = std::clamp(d.village.partyKind, 0, kPartyKinds - 1); d.village.partyEndKind = std::clamp(d.village.partyEndKind, 0, kPartyKinds - 1);
    }
    else if (!strcmp(key, "partyguest")) {
      int i = -1, a = -1, b = -1, w = -1, sd = -1, ak = -1;
      if (sscanf(v, "%d %d %d %d %d %d", &i, &a, &b, &w, &sd, &ak) >= 5 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        NpcMemory &m = d.village.mem[size_t(i)];
        m.partyFor = a; m.partyHow = std::clamp(b, -1, 3); m.partyWhen = w; m.partySaid = sd; m.partyAsked = ak;
      }
    }
    else if (!strcmp(key, "spirittold")) {
      int i = -1, b = 0;
      if (sscanf(v, "%d %d", &i, &b) == 2 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        d.village.mem[size_t(i)].spiritTold = b == 2 ? 1 | 8 : std::clamp(b, 0, kSpiritToldMax);  // (bits; an old save's 2: the forest's told and marvelled - a 2 alone can't happen now)
      }
    }
    else if (!strcmp(key, "interest")) {
      int i = -1, b = 0;
      if (sscanf(v, "%d %d", &i, &b) == 2 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        d.village.mem[size_t(i)].interestSaid = b & ((1 << kInterests) - 1);
      }
    }
    else if (!strcmp(key, "told")) {
      int i = -1, n = 0; ChatNote e;
      if (sscanf(v, "%d %d %d %d %n", &i, &e.day, &e.tone, &e.recalled, &n) == 4 && i >= 0 && i < 256 && e.tone >= 0 && e.tone < kTones) {
        e.text = chatSaid(v + n);  // (as typed, made safe again)
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        std::vector<ChatNote> &tv = d.village.mem[size_t(i)].told;
        if (!e.text.empty() && tv.size() < size_t(Village::kToldKeep)) tv.push_back(e);
      }
    }
    else if (!strcmp(key, "recall")) {
      int i = -1, dy = -1;
      if (sscanf(v, "%d %d", &i, &dy) == 2 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        d.village.mem[size_t(i)].recallDay = dy;
      }
    }
    else if (!strcmp(key, "kids")) sscanf(v, "%d %d", &d.village.kidsBegun, &d.village.familyNo);
    else if (!strcmp(key, "child")) {
      Child k; char nm[32] = {};
      int n = 0;
      if (sscanf(v, "%31s %d %u %d %d %d %d %d%n", nm, &k.woman, &k.seed, &k.pa, &k.pb, &k.group, &k.house, &k.born, &n) == 8 && nm[0]) {
        k.name = nm;
        sscanf(v + n, "%d %d %d %d %d %d %d %d %d %d %d %d %d", &k.skill[0], &k.skill[1], &k.skill[2], &k.skill[3], &k.firsts, &k.care, &k.crush, &k.crushState, &k.crushDay, &k.after, &k.eyes, &k.hair, &k.lean);
        k.after = std::clamp(k.after, 0, 2); k.eyes = std::clamp(k.eyes, -1, kShapeEyeN - 1); k.hair = std::clamp(k.hair, -1, kShapeHairN - 1); k.lean = std::clamp(k.lean, -1, 9);  // (yours: taught, milestones, care, a crush; older saves: none)
        for (int &q : k.skill) q = std::clamp(q, 0, kKidSkillMax);
        d.village.children.push_back(k);
      }
    }
    else if (!strcmp(key, "chemseed")) sscanf(v, "%u", &d.village.chemSeed);
    else if (!strcmp(key, "rep")) {
      int g = -1, n = 0; std::array<float, kRepKinds> r{};
      if (sscanf(v, "%d%n", &g, &n) == 1 && g >= 0 && g < 16) {
        const char *q = v + n;
        for (int k = 0; k < kRepKinds; ++k) { int m = 0; if (sscanf(q, "%f%n", &r[size_t(k)], &m) != 1) break; r[size_t(k)] = std::clamp(r[size_t(k)], 0.f, 100.f); q += m; }
        if (d.village.rep.size() <= size_t(g)) d.village.rep.resize(size_t(g) + 1, std::array<float, kRepKinds>{});
        d.village.rep[size_t(g)] = r;
      }
    }
    else if (!strcmp(key, "deed")) {
      Deed dd;
      if (sscanf(v, "%d %d %d %d %d", &dd.kind, &dd.day, &dd.group, &dd.who, &dd.who2) == 5 && dd.kind >= 0 && dd.kind < kDeedKinds) d.village.deeds.push_back(dd);
    }
    else if (!strcmp(key, "sample")) {
      Sample sm;
      if (sscanf(v, "%d %d %d %d %d", &sm.who, &sm.day, &sm.secret, &sm.found, &sm.shown) == 5 && sm.who >= 0) d.village.samples.push_back(sm);
    }
    else if (!strcmp(key, "cloning")) {
      Cloning cl;
      if (sscanf(v, "%d %d %d %d %d %d", &cl.who, &cl.adult, &cl.start, &cl.due, &cl.secret, &cl.n) >= 5 && cl.who >= 0 && d.village.cloning.empty()) { cl.n = std::clamp(cl.n, 1, kCloneMax); d.village.cloning.push_back(cl); }
    }
    else if (!strcmp(key, "clone")) {
      CloneMade cm;
      if (sscanf(v, "%d %u %d %d %d %d", &cm.of, &cm.seed, &cm.adult, &cm.secret, &cm.met, &cm.day) == 6 && cm.of >= 0 && cm.seed) d.village.clones.push_back(cm);
    }
    else if (!strcmp(key, "scandal")) {
      Scandal sd;
      if (sscanf(v, "%d %d", &sd.who, &sd.day) == 2 && sd.who >= 0) d.village.scandals.push_back(sd);
    }
    else if (!strcmp(key, "secret")) {
      Secret sc; int nw = 0;
      if (sscanf(v, "%d %d %d %d %d %d %d %d", &sc.who, &sc.kind, &sc.about, &sc.day, &sc.state, &sc.told, &sc.toldDay, &nw) == 8 && sc.who >= 0 && sc.kind >= 0 && sc.kind < kSecKinds) {
        sc.news = nw != 0; d.village.secrets.push_back(sc);
      }
    }
    else if (!strcmp(key, "cover")) {
      Cover cv; int nw = 0;
      if (sscanf(v, "%d %d %d %d %d", &cv.who, &cv.from, &cv.day, &cv.state, &nw) == 5 && cv.who >= 0) { cv.news = nw != 0; d.village.covers.push_back(cv); }
    }
    else if (!strcmp(key, "favour")) {
      int i = -1, ci = 0, sd = -1, fd = -1;
      if (sscanf(v, "%d %d %d %d", &i, &ci, &sd, &fd) == 4 && i >= 0 && i < 256) {
        if (size_t(i) >= d.village.mem.size()) d.village.mem.resize(size_t(i) + 1);
        NpcMemory &m = d.village.mem[size_t(i)]; m.calledIn = ci; m.secretDay = sd; m.favourDay = fd;
      }
    }
    else if (!strcmp(key, "repheard")) {
      int i = -1, b = 0, dh = -1;
      if (sscanf(v, "%d %d %d", &i, &b, &dh) == 3 && i >= 0 && i < 256) {
        if (size_t(i) >= d.village.mem.size()) d.village.mem.resize(size_t(i) + 1);
        d.village.mem[size_t(i)].repHeard = b; d.village.mem[size_t(i)].deedHeard = dh;
      }
    }
    else if (!strcmp(key, "impress")) {
      int i = -1, im = 0, why = 0, md = -1, ck = 0;
      if (sscanf(v, "%d %d %d %d %d", &i, &im, &why, &md, &ck) == 5 && i >= 0 && i < 256) {
        if (size_t(i) >= d.village.mem.size()) d.village.mem.resize(size_t(i) + 1);
        NpcMemory &m = d.village.mem[size_t(i)];
        m.impress = std::clamp(im, -2, 2); m.impressWhy = why; m.metDay = md; m.chemKnown = ck != 0;
      }
    }
    else if (!strcmp(key, "adopt")) {
      Adopting a;
      if (sscanf(v, "%d %d %d", &a.a, &a.due, &a.age) == 3 && a.a >= 0) d.village.adopting.push_back(a);
    }
    else if (!strcmp(key, "expect")) {
      Expecting e;
      if (sscanf(v, "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d", &e.a, &e.b, &e.told, &e.due, &e.care, &e.crave, &e.craveDay, &e.restDay, &e.checkup, &e.woman, &e.cloneOf, &e.cloneSecret, &e.n, &e.sexPick, &e.pace, &e.eased, &e.show, &e.bearer, &e.after, &e.eyes, &e.hair, &e.lean) >= 4) {
        e.after = std::clamp(e.after, 0, 2); e.eyes = std::clamp(e.eyes, -1, kShapeEyeN - 1); e.hair = std::clamp(e.hair, -1, kShapeHairN - 1); e.lean = std::clamp(e.lean, -1, kShapeLeanN - 1);
        if (e.bearer < -3) e.bearer = -3;
        if (e.crave < -1 || e.crave >= kItemKinds) e.crave = -1;
        e.n = std::clamp(e.n, 1, kCloneMax); e.sexPick = std::clamp(e.sexPick, 0, 3); e.pace = std::clamp(e.pace, 0, 2); e.eased = e.eased ? 1 : 0; e.show = std::clamp(e.show, 0, 2);
        d.village.expecting.push_back(e);
      }
    }
    else if (!strcmp(key, "triangle")) {
      Village::Triangle t;
      if (sscanf(v, "%d %d %d %d", &t.a, &t.b, &t.r, &t.day) == 4 && t.a >= 0 && t.b >= 0 && t.r >= 0) d.village.triangles.push_back(t);
    }
    else if (!strcmp(key, "talkq")) {
      int i = -1, kb = 0, sb = 0, op = -1, jk = -1, jn = 0;
      if (sscanf(v, "%d %d %d %d %d %d", &i, &kb, &sb, &op, &jk, &jn) >= 2 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        NpcMemory &m = d.village.mem[size_t(i)];
        m.knowBits = kb; m.saidBits = sb; m.opinionOf = op; m.jokeK = jk >= 0 && jk < kJokes ? jk : -1; m.jokeN = std::clamp(jn, 0, 9);
      }
    }
    else if (!strcmp(key, "youans")) {
      Village &vg = d.village;
      sscanf(v, "%d %d %d %d %d %d %d %d %d %d", &vg.youAns[0], &vg.youAns[1], &vg.youAns[2], &vg.youAns[3], &vg.youAns[4], &vg.youAnsBy[0], &vg.youAnsBy[1], &vg.youAnsBy[2], &vg.youAnsBy[3], &vg.youAnsBy[4]);
      for (int q = 0; q < kQGlobal; ++q) if (vg.youAns[q] < -1 || vg.youAns[q] > 3) vg.youAns[q] = -1;
    }
    else if (!strcmp(key, "rivalsyou")) sscanf(v, "%d %d %d", &d.village.youA, &d.village.youB, &d.village.youDay);
    else if (!strcmp(key, "broke")) {
      int i = -1, hd = -1, hb = -1, hs = 0, ys = 0;
      if (sscanf(v, "%d %d %d %d %d", &i, &hd, &hb, &hs, &ys) >= 2 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        NpcMemory &m = d.village.mem[size_t(i)];
        m.heartDay = hd; m.heartBy = hb; m.heartSaid = hs; m.youSaid = ys;
      }
    }
    else if (!strcmp(key, "heart")) {
      int i = -1, a = -1, b = 0, c = 0, g = 0, y = -1;
      if (sscanf(v, "%d %d %d %d %d %d", &i, &a, &b, &c, &g, &y) >= 2 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        NpcMemory &m = d.village.mem[size_t(i)];
        m.askNoDay = a; m.romanceNo = std::clamp(b, 0, 9); m.sweetSeen = c; m.sweetGone = g; m.youNoDay = b ? y : -1;
      }
    }
    else if (!strcmp(key, "kin")) {
      int i = -1, k = 0, t = 0;
      if (sscanf(v, "%d %d %d", &i, &k, &t) >= 2 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        d.village.mem[size_t(i)].kinTold = k; d.village.mem[size_t(i)].matchTold = t;
      }
    }
    else if (!strcmp(key, "goalheard")) {
      int i = -1, b = 0, ph = 0, ys = 0, ps = 0;
      if (sscanf(v, "%d %d %d %d %d", &i, &b, &ph, &ys, &ps) >= 2 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        d.village.mem[size_t(i)].goalHeard = b; d.village.mem[size_t(i)].projHeard = ph; d.village.mem[size_t(i)].yardSeen = ys;
        d.village.mem[size_t(i)].petSeen = ps;
      }
    }
    else if (!strcmp(key, "strays")) sscanf(v, "%d", &d.village.strayTold);
    else if (!strcmp(key, "pet")) {
      int i = -1; Pet p; char nm[32] = {};
      if (sscanf(v, "%d %d %31s %d %d %d %f %f %f %f %f %f %f %d %d %d %d %d %f %d %d %d", &i, &p.mode, nm, &p.coat, &p.marks, &p.ears, &p.x, &p.y, &p.z,
                 &p.yaw, &p.spotX, &p.spotY, &p.spotZ, &p.trust, &p.fedDay, &p.playDay, &p.pettedDay, &p.moodDay, &p.happy, &p.plays, &p.fedDays,
                 &p.joy) == 22 && i >= 0 && i < kPets) {
        p.kind = i;
        p.mode = std::clamp(p.mode, 0, 3); p.coat = std::clamp(p.coat, 0, kPetCoats - 1); p.marks = std::clamp(p.marks, 0, kPetMarks - 1);
        p.ears = p.ears ? 1 : 0; p.happy = std::clamp(p.happy, 0.f, 100.f);
        p.name = strcmp(nm, "-") ? petName(nm) : "";
        if (p.mode != kPetStray && p.name.empty()) p.name = kPetKindName[i];
        p.post = p.postGoal = p.mode == kPetFollow ? kPoStand : kPoSit; p.postB = 1.f; p.rng = 0x9E3779B1u + 77u * uint32_t(i);
        d.pets[i] = p; d.petsSaved = true;
      }
    }
    else if (!strcmp(key, "fishing")) d.village.rod = sscanf(v, "%d %d", &d.village.fishCaught, &d.village.bigFish) == 2;
    else if (!strcmp(key, "did")) {
      const char *q = v;
      for (int k = 0, n = 0; k < kInterests && sscanf(q, "%d%n", &d.village.did[k], &n) == 1; ++k) { d.village.did[k] = std::max(d.village.did[k], 0); q += n; }
    }
    else if (!strcmp(key, "spiritjoin")) sscanf(v, "%d", &d.village.spiritJoin);
    else if (!strcmp(key, "labjoin")) sscanf(v, "%d", &d.village.labJoin);
    else if (!strcmp(key, "labtold")) sscanf(v, "%d", &d.village.labTold);
    else if (!strcmp(key, "spiritjoin2")) sscanf(v, "%d", &d.village.spiritJoin2);
    else if (!strcmp(key, "spirit")) {
      int k = -1, t = 0, n = -9;
      if (sscanf(v, "%d %d %d", &k, &t, &n) >= 2 && k >= 0 && k < kSpirits) { d.village.spiritTrust[k] = std::clamp(t, 0, kSpiritMax); d.village.spiritNight[k] = n; }
    }
    else if (!strcmp(key, "spells")) sscanf(v, "%d %d %d", &d.village.power, &d.village.powerDay, &d.village.casts);
    else if (!strcmp(key, "options")) {
      int a = 0, b = 0, cc = 0, dm = 20, fp = 1, ap = 1, ro = 0, ng = 0, ni = 0;
      sscanf(v, "%d %d %d %d %d %d %d %d %d", &a, &b, &cc, &dm, &fp, &ap, &ro, &ng, &ni);
      Village &vg = d.village;
      vg.noWolves = a; vg.freeMagic = b; vg.noDrama = cc;
      vg.dayMinutes = dm == 10 || dm == 40 || dm == 60 ? dm : 20; vg.friendPace = std::clamp(fp, 0, 2); vg.askPace = std::clamp(ap, 0, 2);
      vg.romanceOpt = std::clamp(ro, 0, 2); vg.noGrowth = ng != 0; vg.noIllness = ni != 0;
    }
    else if (!strcmp(key, "play")) {
      int a = 0, b = 0, cc = 0, e = 0, g = 0, h = 0;
      sscanf(v, "%d %d %d %d %d %d", &a, &b, &cc, &e, &g, &h);
      Village &vg = d.village;
      vg.creative = a; vg.noOrbs = b; vg.wearOut = cc; vg.spoilFood = e; vg.fadeFast = g; vg.boldWolves = h;
    }
    else if (!strcmp(key, "openplay")) {
      int a = 0, b = 0;
      sscanf(v, "%d %d", &a, &b);
      d.village.allSupplies = a != 0; d.village.allKnown = b != 0;
    }
    else if (!strcmp(key, "wear")) {
      const char *q = v;
      for (int k = 0, w = 0, used = 0; k < kGearKinds && sscanf(q, "%d%n", &w, &used) == 1; ++k, q += used) d.village.gearWear[k] = std::clamp(w, 0, kGearLife);
    }
    else if (!strcmp(key, "spoil")) {
      int it = -1, a = 0, b = 0;
      if (sscanf(v, "%d %d %d", &it, &a, &b) == 3 && it >= 0 && it < kItemKinds) { d.village.spoilBag[it] = std::max(0, a); d.village.spoilChest[it] = std::max(0, b); }
    }
    else if (!strcmp(key, "rival")) {
      int i = -1, k = 0, rd = -1;
      if (sscanf(v, "%d %d %d", &i, &k, &rd) >= 2 && i >= 0 && i < 256) { if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1); d.village.mem[size_t(i)].rival = std::clamp(k, 0, 2); d.village.mem[size_t(i)].rivalDay = rd; }
    }
    else if (!strcmp(key, "lives")) {
      int i = -1; NpcMemory t;
      if (sscanf(v, "%d %d %d %d %d %d %d %d %d %d %d %d", &i, &t.adviceDay, &t.adviceProb, &t.adviceChoice, &t.adviceJ, &t.adviceRes, &t.supperAsked, &t.bestAsked,
                 &t.stoodUp, &t.godAsked, &t.bdayWished, &t.bdayGift) == 12 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        NpcMemory &m = d.village.mem[size_t(i)];
        m.adviceDay = t.adviceDay; m.adviceProb = std::clamp(t.adviceProb, -1, kProbKinds - 1); m.adviceChoice = std::clamp(t.adviceChoice, -1, 2);
        if (m.adviceProb < 0 || m.adviceChoice < 0) { m.adviceProb = m.adviceChoice = -1; }
        m.adviceJ = t.adviceJ; m.adviceRes = m.adviceProb >= 0 ? std::clamp(t.adviceRes, 0, 2) : 0;
        m.supperAsked = t.supperAsked; m.bestAsked = t.bestAsked; m.stoodUp = std::clamp(t.stoodUp, 0, 4); m.godAsked = std::max(0, t.godAsked);
        m.bdayWished = t.bdayWished; m.bdayGift = t.bdayGift;
      }
    }
    else if (!strcmp(key, "lifev")) {
      Village &vg = d.village;
      sscanf(v, "%d %d %d %d %d %d", &vg.dinnerWho, &vg.dinnerDay, &vg.dinnerKind, &vg.myBirthday, &vg.bestFriend, &vg.bestDay);
      vg.dinnerKind = std::clamp(vg.dinnerKind, 0, 3); vg.myBirthday = std::clamp(vg.myBirthday, -1, kYearDays - 1);
    }
    else if (!strcmp(key, "bonds")) {
      Village &vg = d.village;
      sscanf(v, "%d %d %d %d %d %d %d %d %d %d", &vg.housemate, &vg.housemateDay, &vg.mentor[1], &vg.lessons[1], &vg.mentor[2], &vg.lessons[2], &vg.mentor[3], &vg.lessons[3], &vg.mentor[4], &vg.lessons[4]);
      for (int k = 1; k < kJobKinds; ++k) vg.lessons[k] = std::clamp(vg.lessons[k], 0, kLessonsFor[3]);
    }
    else if (!strcmp(key, "love")) { Village &vg = d.village; sscanf(v, "%d %d %d %d %d %d %d", &vg.loveSaid, &vg.loveSaidBy, &vg.loveTooSoon, &vg.noteDay, &vg.replyDue, &vg.gestureDay, &vg.vowsDay); }
    else if (!strcmp(key, "letter")) {
      Village::Letter e; int n = 0;
      if (sscanf(v, "%d %d %n", &e.from, &e.day, &n) >= 2 && n > 0 && e.from >= 0) { e.text = v + n; while (!e.text.empty() && (e.text.back() == '\n' || e.text.back() == '\r')) e.text.pop_back(); d.village.letters.push_back(e); }
    }
    else if (!strcmp(key, "godchild")) { int k = -1; if (sscanf(v, "%d", &k) == 1 && k >= 0) d.village.godchildren.push_back(k); }
    else if (!strcmp(key, "loverival")) sscanf(v, "%d %d %d", &d.village.loveRival, &d.village.loveRivalDay, &d.village.sweetLowDays);
    else if (!strcmp(key, "magic")) { sscanf(v, "%d %d %d %d %d %d %d %d %d %d %d", &d.village.brewed, &d.village.charmsUsed, &d.village.glowDay, &d.village.anglerDay, &d.village.wildDay, &d.village.laughDay,
                                                &d.village.fleetDay, &d.village.featherDay, &d.village.luckDay, &d.village.youthDrunk, &d.village.enchanted);
      d.village.enchanted &= (1 << kEnchKinds) - 1; }  // (older saves: the first 6)
    else if (!strcmp(key, "axe")) d.village.axe = sscanf(v, "%d", &d.village.woodChopped) == 1;
    else if (!strcmp(key, "pick")) { int pk = 0; sscanf(v, "%d %d %d %d %d", &pk, &d.village.mined, &d.village.tinkerTold, &d.village.shopDay, &d.village.wakeHour); d.village.pick = pk != 0; d.village.tinkerTold &= 31;
      d.village.wakeHour = std::clamp(d.village.wakeHour, 5, 10); }
    else if (!strcmp(key, "pump")) {
      Village &vg = d.village;
      sscanf(v, "%d %d %d %d %d %d %d", &vg.pumpStage, &vg.pumpGot[0], &vg.pumpGot[1], &vg.pumpReadyDay, &vg.pumpDay, &vg.pumpTold, &vg.pumpWaterDay);
      vg.pumpStage = std::clamp(vg.pumpStage, -1, 1); vg.pumpTold = vg.pumpTold ? 1 : 0;
      for (int &g : vg.pumpGot) g = std::clamp(g, 0, 20);
    }
    else if (!strcmp(key, "forge")) {
      Village &vg = d.village;
      sscanf(v, "%d %d %d %d %d %d %d", &vg.forgeStage, &vg.forgeGot[0], &vg.forgeGot[1], &vg.forgeReadyDay, &vg.forgeDay, &vg.forgeTold, &vg.iron);
      vg.forgeStage = std::clamp(vg.forgeStage, -1, 1); vg.forgeTold = vg.forgeTold ? 1 : 0; vg.iron &= (1 << kIronKinds) - 1;
      for (int &g : vg.forgeGot) g = std::clamp(g, 0, 20);
    }
    else if (!strcmp(key, "lamps")) {
      Village &vg = d.village;
      sscanf(v, "%d %d %d %d %d %d %d", &vg.lampStage, &vg.lampGot[0], &vg.lampGot[1], &vg.lampReadyDay, &vg.lampDay, &vg.lampTold, &vg.millerTold);
      vg.lampStage = std::clamp(vg.lampStage, -1, 1); vg.lampTold = vg.lampTold ? 1 : 0; vg.millerTold &= 3;
      for (int &g : vg.lampGot) g = std::clamp(g, 0, 20);
    }
    else if (!strcmp(key, "visit")) sscanf(v, "%d %d %d", &d.village.visitor, &d.village.visitDay, &d.village.visitDone);
    else if (!strcmp(key, "chest")) {
      d.village.chest.assign(size_t(kItemKinds), 0);
      int n = 0;
      for (int k = 0; k < kItemKinds; ++k) {
        int c, used;
        if (sscanf(v + n, "%d%n", &c, &used) != 1) break;
        d.village.chest[size_t(k)] = c; n += used;
      }
    }
    else if (!strcmp(key, "bag")) {
      d.village.bag.assign(size_t(kItemKinds), 0);
      int n = 0;
      for (int k = 0; k < kItemKinds; ++k) {
        int c, used;
        if (sscanf(v + n, "%d%n", &c, &used) != 1) break;
        d.village.bag[size_t(k)] = c; n += used;
      }
    } else if (!strcmp(key, "story")) {
      int i = -1, ch = 0, sd = -1;
      if (sscanf(v, "%d %d %d", &i, &ch, &sd) == 3 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        d.village.mem[size_t(i)].story = ch; d.village.mem[size_t(i)].storyDay = sd;
      }
    } else if (!strcmp(key, "rel")) {
      int a = -1, b = -1, dd = 0;
      if (sscanf(v, "%d %d %d", &a, &b, &dd) == 3 && a >= 0 && b >= 0 && a < 256 && b < 256 && a != b) {
        Village &vg = d.village;
        vg.relGrow(std::max(a, b) + 1);
        vg.relD[size_t(a * vg.relN + b)] = vg.relD[size_t(b * vg.relN + a)] = dd;
      }
    } else if (!strcmp(key, "quarrel")) {
      Village::Quarrel q;
      if (sscanf(v, "%d %d %d", &q.a, &q.b, &q.day) == 3 && q.a >= 0 && q.b >= 0 && q.a < 256 && q.b < 256) d.village.quarrels.push_back(q);
    } else if (!strcmp(key, "friend")) {
      int i = -1, fr = 0, td = -1, lk = 0, pd = -1, gd = -1, wd = -1, ld = -1;
      if (sscanf(v, "%d %d %d %d %d %d %d %d", &i, &fr, &td, &lk, &pd, &gd, &wd, &ld) >= 6 && i >= 0 && i < 256) {
        if (d.village.mem.size() <= size_t(i)) d.village.mem.resize(size_t(i) + 1);
        NpcMemory &m = d.village.mem[size_t(i)];
        m.friendship = fr; m.lastTalkDay = td; m.likeKnown = lk; m.presentDay = pd; m.giftDay = gd; m.workGiftDay = wd; m.lentDay = ld;
      }
    }
  }
  fclose(f);
  d.weather = std::min(std::max(d.weather, 0), 3);
  return got == 2;  // position and orbs are required
}
