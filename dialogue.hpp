// What NPCs say when the player presses E (host only).
//
// The game decides WHAT a line is about (talkKind: greeting, a hint toward the
// nearest orb, a tip about an undiscovered place, small talk) and supplies the
// facts (TalkInfo). Then either:
// - npcSay writes it from hand-made templates (always available), or
// - npcPrompt asks the language model (llm.hpp) to say it in the villager's own
//   voice, and npcClean / npcCheck make sure the reply fits the font and states
//   the facts it was given (the right direction, the place's name) and no others.
//   A reply that fails falls back to npcSay, so a hint is never wrong.
#pragma once
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <strings.h>
#include <string>
#include <vector>

// A line about something other than the usual topics (errands, memories, gossip; errand.hpp):
// the written line, the task for the language model, and words its reply must contain.
struct TalkSpecial {
  std::string written, task;
  std::vector<std::string> must;  // case doesn't matter; "orb" also matches "orbs"
  int number = -1;                // the one number the reply may say (-1: none)
  bool writtenOnly = false;       // always the written line: what the player must do or did (errand.hpp)
  bool chat = false;              // a reply to what the player typed (chatTask): looser checks (npcCheck)
  std::string said;               // (chat) what they typed (or, recalled the day after, what they said then)
  bool typed = false;             // (chat) a reply to a line typed just now (main.cpp shows it, and keeps it for the talk's turns)
  std::vector<std::pair<std::string, std::string>> earlier;  // (chat) this talk's last exchanges (typed, answered): turns before this one
  std::vector<std::string> never;  // words the reply mustn't say (lower case: "we're" in others' news)
};

struct TalkInfo {
  const char *name; float age; const char *trait;  // trait: personality, for the model
  bool goingHome;                                  // walking home to bed
  int line, met;                                   // which line of the conversation (0 = greeting); met: talked before
  float hour; int weather; bool rain;              // weather 0 clear .. 3 overcast
  int season = 1;                                  // 0 spring .. 3 winter (errand.hpp seasonOf)
  bool won; int orbsLeft;
  float orbBearing, orbDist;                       // nearest orb from the NPC (degrees, 0 = north); orbDist < 0: none left
  const char *poiName; float poiBearing, poiDist;  // nearest undiscovered point of interest (nullptr: none)
  bool special = false; TalkSpecial sp;            // this line is sp (instead of the topic of `line`)
  const char *job = nullptr;                       // their work ("fisher"; nullptr: retired)
  const char *spirit = nullptr;                    // a spirit, not a villager: who it is (then no age, work or village)
  const char *atWork = nullptr;                    // working right now ("fishing at the lake")
  const char *village = nullptr;                   // their village, when it isn't the traveller's (nullptr: the home village)
  const char *from = nullptr;                      // and the traveller's (the home village's name)
  const char *away = nullptr;                      // the village they're spending the day in (nullptr: at home)
  const char *own = nullptr;                       // their own village's name (with away)
  const char *stall = nullptr;                     // at their market stall: what they sell ("fish", "bread and honey")
  const char *market = nullptr;                    // market day here this morning: where (the village's name)
  const char *boatOut = nullptr;                   // a fisher out in their boat on the lake now (their name; not this villager)
  bool boated = false;                             // this villager was out in their boat this morning
  const char *family = nullptr;                    // their family (errand.hpp Village::familySummary: "Mara (your partner), ...")
  const char *shared = nullptr;                    // what they and the traveller have done together (Village::memorySummary)
  int mood = 0;                                    // how they feel (errand.hpp kMood: 0 content, 1 happy, 2 elated, 3 sad, 4 cross, 5 tired, 6 unwell)
  const char *bond = nullptr;                      // (chat) what the traveller is to them ("a close friend", "your sweetheart")
  const char *likes = nullptr;                     // (chat) their favourite gift and the one they can't stand ("honey; never a mushroom")
  const char *home = nullptr;                      // (chat) their own village's name
  const char *heart = nullptr;                     // (chat) how they are in love and with company (main.cpp, from errand.hpp heartOf, companyOf)
  int heartKind = -1;                              // (chat) errand.hpp kHeart: 0 steady, 1 slow to warm, 2 bold, 3 would rather stay friends (-1: not said)
  const char *told = nullptr;                      // what the traveller has said to them before (Village::toldSummary)
  const char *you = nullptr;                       // your name, once they know it (the game menu's; at a first hello you tell them)
  const char *tastes = nullptr;                    // what they know the traveller loves and can't abide (Village::interestSummary)
};

// Every villager's name, lower case (main.cpp fills it): a reply may name only those it was told of (npcCheck)
inline std::vector<std::string> &npcNames() { static std::vector<std::string> v; return v; }
static inline bool hasWord(const std::string &s, const std::string &w) {  // w as a whole word in s (both lower case)
  for (size_t k = s.find(w); k != std::string::npos; k = s.find(w, k + 1)) {
    const bool a = k == 0 || !std::isalpha((unsigned char)s[k - 1]), b = k + w.size() >= s.size() || !std::isalpha((unsigned char)s[k + w.size()]);
    if (a && b) return true;
  }
  return false;
}

static inline uint32_t talkHash(uint32_t v) {  // small integer hash for picking among lines
  v = v * 747796405u + 2891336453u;
  v = ((v >> ((v >> 28u) + 4u)) ^ v) * 277803737u;
  return (v >> 22u) ^ v;
}

enum { kTalkGreet = 0, kTalkOrb = 1, kTalkPlace = 2, kTalkSmall = 3 };
static inline int talkKind(int line) { return line == 0 ? kTalkGreet : 1 + (line - 1) % 3; }

static inline const char *npcTrait(uint32_t seed) {
  static const char *t[] = {"cheerful and chatty", "grumpy but kind", "shy and gentle", "curious and nosy", "dreamy, loves the sky and stars",
                            "practical and brief", "warm and motherly", "a bit of a joker", "wise and slow-spoken", "worried about everything"};
  return t[seed % 10];
}

static inline const char *compassWord(float bearing) {
  static const char *w[8] = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};
  int k = int(std::floor(std::fmod(bearing + 360.f + 22.5f, 360.f) / 45.f)) & 7;
  return w[k];
}
static inline int roundMeters(float d) {  // rounded the way people say it
  int r = d < 50.f ? int(d / 5.f + 0.5f) * 5 : d < 300.f ? int(d / 10.f + 0.5f) * 10 : int(d / 50.f + 0.5f) * 50;
  return std::max(r, 5);
}
static inline std::string roundDist(float d) { return "about " + std::to_string(roundMeters(d)) + " m"; }
static inline const char *timeOfDay(float h) {
  return h < 5.f ? "the middle of the night" : h < 12.f ? "morning" : h < 17.f ? "afternoon" : h < 21.f ? "evening" : "night";
}

// ---- hand-made lines (and the fallback) ----------------------------------------
static inline std::string npcSayLine(const TalkInfo &t) {
  if (t.special) return t.sp.written;
  char b[200];
  const int kind = talkKind(t.line);
  const uint32_t pick = talkHash(uint32_t(t.line) * 977u + uint32_t(t.name[0]) * 131u + uint32_t(t.age));
  auto one = [&](std::initializer_list<const char *> l) { return *(l.begin() + pick % l.size()); };
  if (kind == kTalkGreet) {
    if (t.stall && t.met) { snprintf(b, sizeof b, one({"Hello again! Anything to swap for my %s?", "Back for some %s? Let's see what you've brought."}), t.stall); return b; }
    if (t.met) switch (t.mood) {  // (how they feel shows in the hello)
      case 2: return one({"Hello, hello! Isn't it a wonderful day?", "There you are! What a day it is!"});
      case 3: return one({"Oh. Hello.", "Hello... sorry, I'm not much company today."});
      case 4: return one({"Hm. Hello.", "What is it?"});
      case 5: return one({"Oh - hello. Long day.", "Hello. I'm half asleep, forgive me."});
      case 6: return one({"Hello... I'm a bit under the weather.", "Oh, hello. Don't come too close - I'm not well."});
      default: return one({"Hello again!", "Back again? Good to see you.", "Oh, it's you again. Hello!"});
    }
    const char *g = t.hour < 5.f || t.hour >= 22.f ? "You're up late." : t.hour < 12.f ? "Good morning!" : t.hour < 18.f ? "Good afternoon!" : "Good evening!";
    if (t.stall) {  // at the market
      snprintf(b, sizeof b, "%s I'm %s%s%s%s. Fresh %s today - bring me something to swap!", g, t.name, t.own ? " from " : "", t.own ? t.own : "",
               t.own ? "" : t.job ? (std::string(", the ") + t.job).c_str() : "", t.stall);
      return b;
    }
    if (t.away && t.own) {  // met on a day out
      snprintf(b, sizeof b, "%s I'm %s%s%s, from %s. Just over in %s for the day.", g, t.name, t.job ? ", the " : "", t.job ? t.job : "", t.own, t.away);
      return b;
    }
    if (t.village && t.from) {  // a visitor from the home village
      snprintf(b, sizeof b, "%s Welcome to %s! I'm %s%s%s. Come up the shore from %s, have you?", g, t.village, t.name, t.job ? ", the " : "", t.job ? t.job : "", t.from);
      return b;
    }
    if (t.job) snprintf(b, sizeof b, "%s I'm %s, the %s round here.%s", g, t.name, t.job, t.goingHome ? " I was just heading home." : " Nice to meet you.");
    else snprintf(b, sizeof b, "%s I'm %s.%s", g, t.name, t.goingHome ? " I was just heading home." : " Nice to meet you.");
    return b;
  }
  if (kind == kTalkOrb) {
    if (t.won) return "You found every orb! The whole village is talking about it.";
    if (t.orbDist < 0.f) return "I haven't seen any glowing things lately.";
    if (t.orbDist < 25.f) { snprintf(b, sizeof b, "There's a glowing orb close by, just to the %s!", compassWord(t.orbBearing)); return b; }
    snprintf(b, sizeof b, one({"I saw something glowing to the %s, %s from here.", "There's an orb out to the %s, %s away. %d still out there, they say.",
                               "Look %s. There's a light out there, %s off."}),
             compassWord(t.orbBearing), roundDist(t.orbDist).c_str(), t.orbsLeft);
    return b;
  }
  if (kind == kTalkPlace) {
    if (!t.poiName) return "You've seen every place I know of. Well travelled!";
    snprintf(b, sizeof b, one({"Have you been to %s? It's to the %s, %s.", "You should see %s, %s of here, %s.", "%s is worth the walk: %s, %s."}),
             t.poiName, compassWord(t.poiBearing), roundDist(t.poiDist).c_str());
    return b;
  }
  if (t.goingHome) return one({"It's getting late. I'm off to bed.", "Time I was home. Goodnight!"});
  if (t.stall) {  // at the market stall
    switch ((pick >> 4) % 3u) {
      case 0: return "Busy morning! Everyone's out for the market.";
      case 1: snprintf(b, sizeof b, "The %s go quickest - people come early for them.", t.stall); return b;
      default: return "Something you made yourself, or cooked? I'll give you two for that.";
    }
  }
  if (t.boated && (pick & 1u)) {  // back from the lake in their boat
    switch ((pick >> 4) % 3u) {
      case 0: return "Out on the lake since first thing! The fish bite better out in the middle.";
      case 1: return "Did you see me out in the boat? Rowing's hard work, but it's so quiet out there.";
      default: return "A good catch this morning. Rowed home with a full basket!";
    }
  }
  if (t.boatOut && (pick & 2u)) {  // the fisher out in the boat
    switch ((pick >> 4) % 3u) {
      case 0: snprintf(b, sizeof b, "See the boat out on the lake? That's %s, after the big ones.", t.boatOut); return b;
      case 1: snprintf(b, sizeof b, "%s rowed out this morning. There'll be fish for supper.", t.boatOut); return b;
      default: snprintf(b, sizeof b, "%s's out on the water. I'd get seasick, myself!", t.boatOut); return b;
    }
  }
  if (t.market && t.hour < 13.f && (pick & 2u)) {  // market day
    switch ((pick >> 4) % 3u) {
      case 0: snprintf(b, sizeof b, "It's market day in %s! The stalls are out on the green till one.", t.market); return b;
      case 1: return "Have you looked round the stalls? Bring something to swap.";
      default: return "I love market mornings. Everyone's news, and fresh bread.";
    }
  }
  if (t.away && t.own) {  // a day out
    switch ((pick >> 4) % 3u) {
      case 0: snprintf(b, sizeof b, "It makes a change, a day in %s. I'll walk back to %s before dark.", t.away, t.own); break;
      case 1: snprintf(b, sizeof b, "I like the walk along the shore to %s. You see deer sometimes.", t.away); break;
      default: snprintf(b, sizeof b, "Everyone in %s says hello, by the way.", t.own); break;
    }
    return b;
  }
  if (t.atWork) { snprintf(b, sizeof b, one({"Can't stop long, I'm %s.", "All morning I've been %s. Hard work!"}), t.atWork); b[0] = char(std::toupper((unsigned char)b[0])); return b; }
  if (t.rain && (t.season & 3) == 3) return one({"Look at it coming down! We'll be snowed in by morning.", "Snowflakes on my eyelashes. I feel like a child again."});
  if (t.rain) return one({"This rain! My boots will never dry.", "Wet enough for you?"});
  if (t.weather == 3) return "Looks like rain's coming.";
  if (t.village && t.from && (pick & 1u)) {  // the hamlet and the village down the shore
    switch ((pick >> 4) % 4u) {
      case 0: snprintf(b, sizeof b, "It's quiet up here in %s. %s's a busy place by comparison.", t.village, t.from); break;
      case 1: snprintf(b, sizeof b, "We don't get many visitors in %s. Come again!", t.village); break;
      case 2: snprintf(b, sizeof b, "Folk from %s come up the shore for our fish now and then.", t.from); break;
      default: snprintf(b, sizeof b, "Give my best to everyone in %s, will you?", t.from); break;
    }
    return b;
  }
  if (t.hour >= 20.f || t.hour < 5.f) return "I love the lamps along the path at night.";
  if (t.hour >= 17.f) return "We all meet here on the green in the evenings.";
  if (t.hour < 9.f) return one({"I'm up with the sun every day.", "Morning mist on the lake. Best time of day."});
  if (t.age > 60.f) return one({"When I was young, nobody ever found those orbs either.", "My knees don't like the hills anymore."});
  if (t.age < 30.f) return one({"I'm going to climb High Peak one day.", "Nothing ever happens here. Except you, I suppose."});
  static const char *kSeasonTalk[4][2] = {{"Lovely day for a walk.", "Have you seen the flowers on the meadow? Spring at last."},
                                          {"Lovely day for a walk.", "Warm enough for a swim in the lake, nearly."},
                                          {"The trees are turning on the hill already.", "Smell that? Autumn's here."},
                                          {"Mind the ice on the path.", "Snow on every roof. I do love winter, from indoors."}};
  const int sn = t.season & 3;
  return one({kSeasonTalk[sn][0], kSeasonTalk[sn][1]});
}

// Your name in a hello, now and then (always in a first hello's "Nice to meet you"): put after the
// first sentence that can take it ("Hello again, Ada!"), not one where they give their own name
static inline std::string withYou(const std::string &s, const char *you, uint32_t pick) {
  if (!you || !*you || s.find(you) != std::string::npos) return s;
  if (size_t k = s.find("Nice to meet you."); k != std::string::npos) return s.substr(0, k) + "Nice to meet you, " + you + "." + s.substr(k + 17);
  if (pick % 5 >= 3) return s;  // (three hellos in five)
  size_t st = 0;
  for (int n = 0; n < 2 && st < s.size(); ++n) {
    const size_t e = s.find_first_of(".!?", st);
    if (e == std::string::npos) break;
    const size_t a = s.find_first_not_of(' ', st);
    const std::string sent = s.substr(a, e - a);
    if (sent.size() >= 5 && sent.back() != '-' && sent.back() != ',' && sent.find("I'm ") == std::string::npos &&
        sent.find("I am ") == std::string::npos && sent.find("name") == std::string::npos && sent.find('"') == std::string::npos) {
      const std::string out = s.substr(0, e) + ", " + you + s.substr(e);
      return out.size() <= 168 ? out : s;
    }
    st = s.find_first_not_of(".!?", e);
    if (st == std::string::npos) break;
  }
  return s;
}
static inline std::string npcSay(const TalkInfo &t) {
  const std::string s = npcSayLine(t);
  if (t.line != 0 || !t.you || (t.special && t.sp.chat)) return s;
  return withYou(s, t.you, talkHash(uint32_t(t.name[0]) * 131u + uint32_t(t.age) * 7u + uint32_t(t.hour * 4.f)));
}

// ---- the language model's version ----------------------------------------------
// Qwen3 chat format (Bonsai 8B is a 1-bit Qwen3-8B) with thinking switched off by
// an empty <think> block. The instructions and examples come first and never
// change, so llm.hpp keeps them in its cache and only reads the last turn.
static inline std::string npcPrompt(const TalkInfo &t) {
  static const char *kSystem =
      "You write the spoken lines of villagers in a cozy island adventure game. The traveller (the player) is looking for "
      "glowing orbs hidden around the island. The village is a small green with lamps and five houses around it, beside a "
      "path, near a lake, with mountains beyond.\n"
      "Rules: reply with only the villager's words, one or two short sentences, at most 30 words. Speak in the villager's "
      "own voice and personality. Say what the TASK asks. Use only the facts given: never invent other directions, "
      "distances, places or orbs. The traveller runs the errands; the villager stays in the village and never finds or "
      "fetches anything. No narration, no actions, no emoji, no quotation marks.";
  auto turn = [](const char *role, const std::string &s) { return std::string("<|im_start|>") + role + "\n" + s + "<|im_end|>\n"; };
  auto answer = [&](const std::string &s) { return turn("assistant", "<think>\n\n</think>\n\n" + s); };
  std::string p = turn("system", kSystem);
  // examples: one of each kind of task
  p += turn("user", "Villager: Rosa, 38, warm and motherly. Afternoon, rain.\nTASK: greet the traveller for the first time and say your name.");
  p += answer("Oh, hello, love! I'm Rosa. Come out of the rain a minute, you're soaked through.");
  p += turn("user", "Villager: Bram, 60, grumpy but kind. Morning, clear.\nTASK: tell the traveller there is a glowing orb to the south-west, about 200 m from here.");
  p += answer("Orbs, is it? Go south-west, about two hundred metres. Mind the rocks on the way.");
  p += turn("user", "Villager: Ida, 23, a bit of a joker. Evening, cloudy.\nTASK: suggest a place to visit: Grey Crags, to the east, about 600 m.");
  p += answer("Ever been to Grey Crags? East of here, about six hundred metres. Great view, terrible climb.");
  p += turn("user", "Villager: Olav, 45, shy and gentle. Night, clear.\nTASK: make small talk.");
  p += answer("The stars are bright tonight. I like how quiet it gets.");
  p += turn("user", "Villager: Leif, 30, curious and nosy. Afternoon, clear.\nTASK: ask the traveller a favor: find 2 more of the glowing orbs and come back to show you.");
  p += answer("Could you find two more of those orbs and bring them by? I'd love to see one up close.");
  p += turn("user", "Villager: Maud, 52, practical and brief. Morning, fair.\nTASK: thank the traveller warmly: they just brought you a loaf of bread from Erik.");
  p += answer("Bread from Erik? Thank you, that's kind of you both.");
  p += turn("user", "Villager: Bram, 60, grumpy but kind. Evening, clear.\nTASK: the traveller says to you: \"do you like living here?\" Reply to what they said.");
  p += answer("Forty years I've lived here. Quiet, good fish, nobody bothers me. Mostly.");
  // this request
  static const char *kSky[4] = {"clear", "fair", "cloudy", "overcast"};
  char head[400];
  static const char *kSeasonWord[4] = {"spring", "summer", "autumn", "winter"};
  snprintf(head, sizeof head, "Villager: %s, %d, %s. %s in %s, %s%s.%s\n", t.name, int(t.age), t.trait, timeOfDay(t.hour), kSeasonWord[t.season & 3],
           t.rain ? ((t.season & 3) == 3 ? "snowing" : "rain") : kSky[std::min(std::max(t.weather, 0), 3)],
           t.goingHome ? "; walking home to bed" : "", t.met && t.line == 0 ? " You have met the traveller before." : "");
  if (t.spirit)
    snprintf(head, sizeof head, "You are %s, named %s; not a villager. %s in %s.%s\n", t.spirit, t.name, timeOfDay(t.hour), kSeasonWord[t.season & 3],
             t.met && t.line == 0 ? " You have met the traveller before." : "");
  std::string who = head;
  if (t.you && (t.line == 0 || (t.special && t.sp.chat))) {  // your name, in a hello or a talk (the topics: it crowded them out)
    who.pop_back();
    who += t.met ? std::string(" The traveller's name is ") + t.you + "; you may use it now and then.\n"
                 : std::string(" The traveller has just told you their name: ") + t.you + ".\n";
  }
  static const char *kMoodSay[7] = {"", "happy", "in high spirits", "a little low", "cross and short-tempered", "tired", "unwell"};
  if (t.mood > 0 && t.mood < 7) { who.pop_back(); who += std::string(" Right now you feel ") + kMoodSay[t.mood] + ": let it show.\n"; }
  if (t.job) {  // the village's fisher, farmer...; working now?
    who.pop_back();
    who += std::string(" You are the village ") + t.job + (t.atWork ? std::string(", ") + t.atWork + " right now." : ".") + "\n";
  }
  if (t.away && t.own)
    who += std::string("You live in ") + t.own + " and are spending the day in " + t.away + ", a walk along the lake shore.\n";
  if (t.stall)
    who += std::string("It is market day: you are at your stall selling ") + t.stall + "; the traveller can swap things from their bag for them.\n";
  else if (t.market && t.hour < 13.f)
    who += std::string("It is market day in ") + t.market + ": stalls are out on the green this morning.\n";
  if (t.family) who += std::string("Your family: ") + t.family + ".\n";
  if (t.shared) who += std::string("Things you and the traveller have done together: ") + t.shared + ".\n";
  if (t.told) who += std::string("Things the traveller has said to you before: ") + t.told + ".\n";
  if (t.tastes)
    who += std::string("What you know of the traveller's tastes: ") + t.tastes +
           ". When it fits, suggest or mention what they love; never suggest what they can't abide.\n";
  if (t.boated) who += "You rowed out on the lake in your boat this morning to fish, and came back with a good catch.\n";
  else if (t.boatOut) who += std::string(t.boatOut) + ", the fisher, is out on the lake in their rowing boat right now.\n";
  else if (t.village && t.from)
    who += std::string("You live in ") + t.village + ", a small hamlet by a lake, up the shore from " + t.from + ", where the traveller comes from.\n";
  if (t.special && t.sp.chat) {  // a typed line could be about anything: what else they know
    if (t.home) who += std::string("You live in ") + t.home + (t.away ? "" : ", the village you are in now") + ". You are " + std::to_string(int(t.age)) + " years old.\n";
    if (t.bond) who += std::string("The traveller is ") + t.bond + ".\n";
    if (t.likes) who += std::string("Your favourite gift: ") + t.likes + ".\n";
    if (t.heart) who += std::string(t.heart) + "\n";
    if (t.won) who += "The traveller has found every orb on the island.\n";
    else if (t.orbDist >= 0.f)
      who += std::string("If asked the way to an orb: the nearest is to the ") + compassWord(t.orbBearing) + ", " +
             (t.orbDist < 25.f ? std::string("very close") : roundDist(t.orbDist)) + ".\n";
    if (t.poiName)
      who += std::string("A place the traveller hasn't seen: ") + t.poiName + ", to the " + compassWord(t.poiBearing) + ", " + roundDist(t.poiDist) + ".\n";
  }
  std::string task;
  char b[256];
  switch (t.special ? -1 : talkKind(t.line)) {
    case -1:
      task = t.sp.task;
      break;
    case kTalkGreet:
      task = t.met ? "greet the traveller again." : "greet the traveller for the first time and say your name.";
      break;
    case kTalkOrb:
      if (t.won) task = "congratulate the traveller: they found every orb on the island.";
      else if (t.orbDist < 0.f) task = "say you haven't seen any glowing orbs lately.";
      else {
        snprintf(b, sizeof b, "tell the traveller there is a glowing orb to the %s, %s from here.", compassWord(t.orbBearing),
                 t.orbDist < 25.f ? "very close" : roundDist(t.orbDist).c_str());
        task = b;
      }
      break;
    case kTalkPlace:
      if (!t.poiName) task = "say the traveller has already seen every place you know of.";
      else {
        snprintf(b, sizeof b, "suggest a place to visit: %s, to the %s, %s.", t.poiName, compassWord(t.poiBearing), roundDist(t.poiDist).c_str());
        task = b;
      }
      break;
    default:
      task = t.goingHome ? "say you are heading home to bed." : "make small talk.";
  }
  if (t.special && t.sp.chat && !t.sp.earlier.empty()) {  // the talk so far, as turns: the facts with the first, then just the words
    bool first = true;
    for (auto &e : t.sp.earlier) {
      p += turn("user", (first ? who : std::string()) + "TASK: the traveller says to you: \"" + e.first + "\" Reply to what they said.");
      p += answer(e.second);
      first = false;
    }
    p += turn("user", "TASK: " + task);
  } else p += turn("user", who + "TASK: " + task);
  p += "<|im_start|>assistant\n<think>\n\n</think>\n\n";
  return p;
}

// Make a reply drawable: the font has capitals, digits and . , ! ? ' - : / + = [ ]
static inline std::string npcClean(const std::string &in, const char *name) {
  std::string s;
  for (size_t k = 0; k < in.size(); ++k) {
    unsigned char c = (unsigned char)in[k];
    if (c == 0xE2 && k + 2 < in.size()) {  // UTF-8 punctuation: quotes, dashes, ellipsis
      unsigned char c2 = (unsigned char)in[k + 1], c3 = (unsigned char)in[k + 2];
      k += 2;
      if (c2 == 0x80 && (c3 == 0x98 || c3 == 0x99)) s += '\'';
      else if (c2 == 0x80 && (c3 == 0x93 || c3 == 0x94)) s += " - ";
      else if (c2 == 0x80 && c3 == 0xA6) s += "...";
      continue;
    }
    if (c >= 0x80) continue;  // other non-ASCII (emoji, accents): drop
    if (c == '"' || c == '*' || c == '_' || c == '#' || c == '`') continue;
    if (c == ';') c = ',';
    if (c == '(' || c == ')') c = ',';
    if (std::isalnum(c) || std::strchr(" .,!?'-:/+=", c)) s += char(c);
  }
  // drop a leading "Name:" and squeeze spaces
  std::string nm = std::string(name) + ":";
  if (s.size() > nm.size() && strncasecmp(s.c_str(), nm.c_str(), nm.size()) == 0) s = s.substr(nm.size());
  std::string o;
  for (char c : s) if (!(c == ' ' && (o.empty() || o.back() == ' '))) o += c;
  while (!o.empty() && (o.back() == ' ' || o.back() == ',')) o.pop_back();
  // at most two sentences
  int ends = 0;
  for (size_t k = 0; k < o.size(); ++k)
    if ((o[k] == '.' || o[k] == '!' || o[k] == '?') && (k + 1 == o.size() || o[k + 1] == ' ') && ++ends == 2) { o.resize(k + 1); break; }
  return o;
}

// Does the reply say what it should, and nothing misleading? (lowercase compare)
static inline bool npcCheck(const TalkInfo &t, const std::string &reply) {
  if (reply.size() < 6 || reply.size() > 170) return false;
  std::string r;
  for (char c : reply) r += char(std::tolower((unsigned char)c));
  if (t.you) {  // they know your name: not "traveller"; and your name is no direction or number ("Weston")
    if (r.find("travel") != std::string::npos) return false;
    std::string y; for (const char *c = t.you; *c; ++c) y += char(std::tolower((unsigned char)*c));
    for (size_t k; (k = r.find(y)) != std::string::npos;) r.replace(k, y.size(), "you");
  }
  {  // the villagers it names: only ones it was told of (a 1-bit model swaps names: "Elin and Olav" for Liv and Olav)
    std::string known;
    auto add = [&](const char *x) { if (x) { known += ' '; for (const char *c = x; *c; ++c) known += char(std::tolower((unsigned char)*c)); } };
    add(t.name); add(t.family); add(t.shared); add(t.told); add(t.boatOut); add(t.tastes); add(t.bond);
    if (t.special) { add(t.sp.task.c_str()); add(t.sp.written.c_str()); add(t.sp.said.c_str()); for (auto &e : t.sp.earlier) { add(e.first.c_str()); add(e.second.c_str()); } }
    else add(npcSayLine(t).c_str());
    for (const std::string &n : npcNames())
      if (hasWord(r, n) && !hasWord(known, n)) return false;
  }
  for (const char *bad : {"assistant", "traveller:", "task", "villager:", "<", "/think"})
    if (r.find(bad) != std::string::npos) return false;
  if (r.compare(0, 5, "think") == 0) return false;  // (a <think> block leaking through: npcClean drops the brackets; "I think" is fine)
  // directions: every one mentioned must be the one given (north-east also matches "north")
  auto has = [&](const std::string &w) { return r.find(w) != std::string::npos; };
  std::string norm = r;  // "northeast" / "north east" -> "north-east"
  for (const char *a : {"north", "south"})
    for (const char *b : {"east", "west"}) {
      for (const char *sep : {"", " "}) {
        std::string from = std::string(a) + sep + b, to = std::string(a) + "-" + b;
        for (size_t k; (k = norm.find(from)) != std::string::npos && from != to;) norm.replace(k, from.size(), to);
      }
    }
  r = norm;
  if (t.special && t.sp.chat) {  // a reply to a typed line: no made-up ways or distances, and in character
    for (const char *w : {"as an ai", "language model", "i'm an ai", "i am an ai", "chatbot", "the player", "the game", "npc"})
      if (r.find(w) != std::string::npos) return false;
    std::string said;
    for (char c : t.sp.said) said += char(std::tolower((unsigned char)c));
    for (auto &e : t.sp.earlier) {  // not what they said a moment ago (the first four words the same, or all of it)
      std::string a, b;
      for (char c : e.second) if (std::isalnum((unsigned char)c) || c == ' ') a += char(std::tolower((unsigned char)c));
      for (char c : r) if (std::isalnum((unsigned char)c) || c == ' ') b += c;
      int words = 0; size_t k = 0;
      while (k < a.size() && k < b.size() && a[k] == b[k]) { if (a[k] == ' ') ++words; ++k; }
      if (words >= 4 || (k == a.size() && k == b.size())) return false;
    }
    {  // not an echo: a reply that opens with the traveller's own words (three or more, as said)
      std::string a, b;
      for (char c : said) if (std::isalnum((unsigned char)c) || c == ' ') a += c;
      for (char c : r) if (std::isalnum((unsigned char)c) || c == ' ') b += c;
      int words = 0; size_t k = 0;
      while (k < a.size() && k < b.size() && a[k] == b[k]) { if (a[k] == ' ') ++words; ++k; }
      if (k == a.size() && k <= b.size() && (k == b.size() || b[k] == ' ')) ++words;  // (the whole of what they said)
      if (words >= 3) return false;
    }
    {  // their own name only as "I'm Anton" (the model sometimes answers as if it were the traveller: "Goodbye, Anton")
      std::string nm;
      for (const char *c = t.name; *c; ++c) nm += char(std::tolower((unsigned char)*c));
      for (size_t k = r.find(nm); k != std::string::npos; k = r.find(nm, k + 1)) {
        const std::string before = r.substr(k >= 8 ? k - 8 : 0, k >= 8 ? 8 : k);
        if (before.find("i'm ") == std::string::npos && before.find("i am ") == std::string::npos && before.find("name is ") == std::string::npos &&
            before.find("call me ") == std::string::npos) return false;
      }
    }
    if (t.poiName) {  // (the place's name is no direction)
      std::string pn;
      for (const char *c = t.poiName; *c; ++c) pn += char(std::tolower((unsigned char)*c));
      for (size_t k; (k = r.find(pn)) != std::string::npos;) r.erase(k, pn.size());
    }
    const char *dirs[2] = {!t.won && t.orbDist >= 0.f ? compassWord(t.orbBearing) : nullptr, t.poiName ? compassWord(t.poiBearing) : nullptr};
    // every way said must be one they were given, whole (the two-part ones go first, so a lone "north" is checked as itself)
    for (const char *w : {"north-east", "north-west", "south-east", "south-west", "north", "south", "east", "west"})
      for (size_t k; (k = r.find(w)) != std::string::npos;) {
        if (!((dirs[0] && std::strcmp(dirs[0], w) == 0) || (dirs[1] && std::strcmp(dirs[1], w) == 0))) return false;
        r.erase(k, std::strlen(w));
      }
    {  // spelled-out numbers: none but their age's ("thirty" for 34), unless the traveller said it
      static const char *kTens[] = {"twenty", "thirty", "forty", "fifty", "sixty", "seventy", "eighty", "ninety"};
      const int tens = int(t.age) / 10;
      for (int k = 0; k < 8; ++k)
        if (k + 2 != tens && r.find(kTens[k]) != std::string::npos && said.find(kTens[k]) == std::string::npos) return false;
      for (const char *w : {"hundred", "thousand", "kilomet", " km", "metre", "meter", "miles"})  // distances only when they know one
        if (r.find(w) != std::string::npos && t.orbDist < 0.f && !t.poiName) return false;
    }
    for (size_t k = 0; k < r.size();) {  // numbers: their age, a distance they know, or one the traveller said
      if (!std::isdigit((unsigned char)r[k])) { ++k; continue; }
      size_t k0 = k;
      int v = 0;
      while (k < r.size() && std::isdigit((unsigned char)r[k])) v = v * 10 + (r[k++] - '0');
      const std::string num = r.substr(k0, k - k0);
      bool fits = v == int(t.age) || said.find(num) != std::string::npos;
      for (float d : {t.orbDist, t.poiName ? t.poiDist : -1.f})
        if (d >= 0.f && std::fabs(v - d) <= 0.35f * d + 10.f) fits = true;
      if (!fits) return false;
    }
    return true;
  }
  if (t.special) for (const std::string &w : t.sp.never) if (r.find(w) != std::string::npos) return false;
  if (t.special) {  // the words it must say; then no directions, distances or other numbers
    for (const std::string &w : t.sp.must) {
      std::string lw;
      for (char c : w) lw += char(std::tolower((unsigned char)c));
      size_t k = r.find(lw);
      if (k == std::string::npos) return false;
      r.erase(k, lw.size());  // (a place called North Cape is no direction)
    }
    for (const char *w : {"north", "south", "east", "west", "hundred", "thousand", "kilomet", " km", "metre", "meter", "miles"})
      if (r.find(w) != std::string::npos) return false;
    // roles the other way round (the model sometimes has the villager do the errand)
    for (const char *w : {"you mentioned", "you told me", "you asked me", "i'll do it", "i will do it", "i'll take", "i found", "i'll find",
                          "i'll show you", "i'll bring", "you're welcome", "you are welcome", "the traveller", "the traveler"})
      if (r.find(w) != std::string::npos) return false;
    for (size_t k = 0; k < r.size();) {
      if (!std::isdigit((unsigned char)r[k])) { ++k; continue; }
      int v = 0;
      while (k < r.size() && std::isdigit((unsigned char)r[k])) v = v * 10 + (r[k++] - '0');
      if (v != t.sp.number) return false;
    }
    return true;
  }
  const int kind = talkKind(t.line);
  if (kind == kTalkPlace && t.poiName) {  // the place's name must be there; then take it out (North Cape is no direction)
    std::string pn;
    for (const char *c = t.poiName; *c; ++c) pn += char(std::tolower((unsigned char)*c));
    size_t k = r.find(pn);
    if (k == std::string::npos) return false;
    r.erase(k, pn.size());
  }
  const char *given = nullptr;
  if (kind == kTalkOrb && !t.won && t.orbDist >= 0.f) given = compassWord(t.orbBearing);
  if (kind == kTalkPlace && t.poiName) given = compassWord(t.poiBearing);
  for (const char *w : {"north-east", "north-west", "south-east", "south-west", "north", "south", "east", "west"}) {
    size_t k = r.find(w);
    if (k == std::string::npos) continue;
    if (!given) return false;  // no direction was given: none may be said
    std::string g = given;
    if (g != w && g.find(w) == std::string::npos) return false;  // a different direction
    if (g.find('-') != std::string::npos && !has(g)) return false;  // "north" alone when it's north-east
  }
  if (given && !has(given)) return false;  // the hint must be there
  // distance words must fit: nothing "a few hundred meters" away when it's 20 m, or "nearby" at 300 m
  {
    float want = kind == kTalkOrb && given ? t.orbDist : kind == kTalkPlace && t.poiName ? t.poiDist : -1.f;
    if (want < 0.f) { for (const char *w : {"hundred", "thousand", "kilomet", " km", "metre", "meter"}) if (has(w)) return false; }
    else if (want < 60.f) { for (const char *w : {"hundred", "thousand", "kilomet", " km", "far ", "long way", "trek", "miles"}) if (has(w)) return false; }
    else {
      for (const char *w : {"few met", "nearby", "close by", "right here", "right there", "steps away", "very close", "just over there"}) if (has(w)) return false;
      if (want < 1000.f && (has("thousand") || has("kilomet") || has(" km") || has("miles"))) return false;
    }
  }
  // numbers: only the distance it was given (digits or words are both fine; digits must be close)
  for (size_t k = 0; k < r.size();) {
    if (!std::isdigit((unsigned char)r[k])) { ++k; continue; }
    int v = 0;
    while (k < r.size() && std::isdigit((unsigned char)r[k])) v = v * 10 + (r[k++] - '0');
    float want = kind == kTalkOrb ? t.orbDist : kind == kTalkPlace ? t.poiDist : -1.f;
    if (want < 0.f || std::fabs(v - want) > 0.35f * want + 10.f) return false;
  }
  return true;
}

// ---- typed lines (the player's own words, answered by the model) ---------------
// What the player typed, made safe for the prompt: printable ASCII, no markup, at most 120 characters.
static inline std::string chatSaid(const std::string &in) {
  std::string s;
  for (char c : in) {
    unsigned char u = (unsigned char)c;
    if (u < 32 || u >= 127 || c == '<' || c == '>' || c == '|' || c == '"' || c == '\\' || c == '`') continue;
    if (!(c == ' ' && (s.empty() || s.back() == ' '))) s += c;
  }
  while (!s.empty() && s.back() == ' ') s.pop_back();
  if (s.size() > 120) s.resize(120);
  return s;
}
// The model's task for a typed line; earlier: this talk's last exchanges (what you said, what they said), oldest first.
// Whether a typed line asks what to do, or about the traveller themselves ("what should we do together?",
// "what do I like?"): then chatTask hears what they love and can't abide (not otherwise: it leaks into every reply)
static inline bool chatAsksPlans(const std::string &said) {
  std::string l = " ";
  for (char ch : said) l += std::isalnum((unsigned char)ch) || ch == '\'' ? char(std::tolower((unsigned char)ch)) : ' ';
  l += " ";
  for (const char *k : {" together ", " should we ", " shall we ", " could we ", " can we ", " let's ", " lets ", " fun ", " suggest ", " plans ",
                        " about me ", " do i like ", " i like ", " i love ", " i enjoy ", " me to do ", " we do ", " we could "})
    if (l.find(k) != std::string::npos) return true;
  return false;
}
// love, hate: what you know the traveller loves and can't abide (kInterestWord), for suggesting things to do
static inline std::string chatTask(const std::string &said, const char *how = nullptr, const char *love = nullptr, const char *hate = nullptr) {
  std::string t = "the traveller says to you: \"" + said + "\"";
  if (how) t += std::string(" (") + how + ")";
  if (love) t += std::string(" You know they love ") + love + ": if you suggest something to do, suggest " + love + ".";
  if (hate) t += std::string(" They can't abide ") + hate + ": never suggest it.";
  t += " Reply to what they said, in your own voice, from what you know, with something new: don't repeat yourself. "
       "If you don't know, say so: never make up places, people, ways or distances.";
  return t;
}
// The written answer when the model's isn't fit to show (or is too slow), by how it came across (chatTone)
static inline std::string chatFallback(const TalkInfo &t, uint32_t pick, int tone = 0) {
  auto one = [&](std::initializer_list<const char *> l) { return std::string(*(l.begin() + pick % l.size())); };
  switch (tone) {
    case 1: return t.mood == 4 ? one({"Hm. Well. Thank you.", "...Thanks."}) : one({"That's kind of you. Thank you.", "Oh, you're sweet. Thank you.", "Ha - you've made my day."});
    case 2: return t.mood == 3 ? one({"That's... not a kind thing to say.", "Oh. I see."}) : one({"Well! There's no need for that.", "Charming. Really.", "That's not very nice, you know."});
    case 3:
      if (t.heartKind == 2 && !(t.bond && std::strstr(t.bond, "stranger"))) return one({"Ha! Careful - I might start believing you.", "Oh, go on. Say it again - I liked that."});
      if (t.heartKind == 3) return one({"Ha - you're sweet. But let's stay friends, eh?", "Oh, you charmer. Friends, though - that suits me best."});
      if (t.heartKind == 1) return one({"Oh! I... goodness. I don't know where to look.", "I - well. You'll have me blushing."});
      return one({"Oh! I... don't know what to say.", "Ha - you're a flatterer, you are.", "Goodness. Well."});
    default: break;
  }
  if (t.mood == 4) return one({"Hm. Not now.", "I'm not in the mood for riddles."});
  return one({"Hm. I'm not sure what to say to that.", "Oh! I'll have to think about that one.", "Ha - you've lost me there, I'm afraid.",
              "I couldn't tell you, honestly.", "Now there's a question. Ask me another day?"});
}

// How a typed line comes across (Village::chatTone in errand.hpp acts on it; chatTask tells the model):
// rude, sorry, offering help, goodbye, flirting, kind, or none of those. Word lists, first match in that order;
// "not"/"don't"/"never" just before a phrase cancels it ("you're not stupid").
enum { kToneNone = 0, kToneKind, kToneRude, kToneFlirt, kToneHelp, kToneSorry, kToneBye, kTones };
static_assert(kToneKind == 1 && kToneRude == 2 && kToneFlirt == 3, "chatFallback's cases");
[[maybe_unused]] static const char *kToneName[kTones] = {"none", "kind", "rude", "flirt", "help", "sorry", "bye"};
static inline int chatTone(const std::string &said) {
  std::string s = " ";
  for (char c : said) {
    const char l = char(std::tolower((unsigned char)c));
    if (std::isalnum((unsigned char)l) || l == '\'') s += l;
    else if (s.back() != ' ') s += ' ';
  }
  if (s.back() != ' ') s += ' ';
  for (size_t k; (k = s.find(" you re ")) != std::string::npos;) s.replace(k, 8, " you're ");
  auto any = [&](std::initializer_list<const char *> l) {
    for (const char *w : l) {
      const std::string p = std::string(" ") + w + " ";
      for (size_t k = s.find(p); k != std::string::npos; k = s.find(p, k + 1)) {
        const std::string before = s.substr(0, k + 1);
        bool neg = false;
        for (const char *n : {" not ", " don't ", " dont ", " never ", " isn't ", " aren't ", " no "})
          if (before.size() >= std::strlen(n) && before.compare(before.size() - std::strlen(n), std::strlen(n), n) == 0) neg = true;
        if (!neg) return true;
      }
    }
    return false;
  };
  int words = 0;
  for (size_t k = 1; k < s.size(); ++k) if (s[k] == ' ' && s[k - 1] != ' ') ++words;
  if (any({"stupid", "idiot", "idiots", "dumb", "ugly", "shut up", "hate you", "go away", "get lost", "boring", "loser", "fool", "useless",
           "pathetic", "moron", "you smell", "you stink", "annoying", "worthless", "leave me alone", "nobody likes you", "weirdo", "freak",
           "jerk", "screw you", "dumbass", "hideous", "disgusting", "you're fat", "ignorant", "lazy", "coward", "liar", "creep", "creepy"}))
    return kToneRude;
  if (any({"sorry", "apologise", "apologize", "apologies", "forgive me", "my fault", "my bad"})) return kToneSorry;
  if (any({"need help", "need a hand", "need any help", "can i help", "could i help", "may i help", "help you", "anything i can do",
           "something i can do", "any errands", "an errand", "a favor", "a favour", "what do you need", "do you need anything", "lend a hand"}))
    return kToneHelp;
  if (words <= 6 && any({"goodbye", "bye", "see you", "farewell", "good night", "goodnight", "take care", "see ya", "see you later"})) return kToneBye;
  if (any({"love you", "i love you", "beautiful", "lovely eyes", "pretty eyes", "nice eyes", "lovely smile", "pretty smile", "handsome", "gorgeous", "cute", "you're pretty", "you are pretty", "so pretty", "kiss",
           "a date", "date with", "go out with", "marry me", "darling", "my love", "adore you", "crush on", "attractive", "sexy",
           "your eyes", "your smile", "sweetheart", "be mine", "fancy you", "i like you a lot"}))
    return kToneFlirt;
  if (any({"thank", "thanks", "thank you", "cheers"})) return kToneKind;
  const bool question = said.find('?') != std::string::npos;  // (a question isn't a compliment: "is the lake nice?")
  if (!question && any({"you're kind", "you are kind", "nice", "great", "wonderful", "amazing", "awesome", "good job", "well done", "i like you",
                        "like your", "love your", "my friend", "be friends", "appreciate", "you're the best", "glad", "happy to see", "good to see",
                        "nice to see", "miss you", "missed you", "proud of you", "you're smart", "so smart", "you're clever", "so clever",
                        "you're funny", "so funny", "kind of you", "sweet of you", "helpful", "brilliant", "lovely", "you're great",
                        "good work", "fantastic", "you're wise", "you're sweet"}))
    return kToneKind;
  return kToneNone;
}
// How the villager should take it, for the model (who: what the traveller is to them, from Village::chatTone's effect)
static inline const char *chatToneTask(int tone, bool sweet, int level, bool upset, int heart = -1) {
  switch (tone) {
    case kToneKind: return upset ? "They are being kind, but you are still hurt: soften a little, no more." : "They are being kind to you: take it warmly, in your own way.";
    case kToneRude: return "They are being rude to you: you are hurt or cross, so react in character, briefly.";
    case kToneFlirt:
      return sweet ? "They are flirting with you, and you are sweet on each other: be warm and a little flustered."
           : heart == 3 ? "They are flirting with you: you would rather stay friends, so turn it aside kindly, with a smile."
           : heart == 2 && level >= 1 ? "They are flirting with you, and you enjoy it: flirt back, playfully."
           : heart == 1 ? "They are flirting with you: you are slow to warm, so be flustered and shy."
           : level >= 2 ? "They are flirting with you: be flustered and kind, but don't promise anything."
                        : "They are flirting with you, though you hardly know each other: be taken aback, politely.";
    default: return nullptr;
  }
}
