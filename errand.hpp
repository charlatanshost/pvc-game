// Errands and the villagers' memory (host only, no GPU work).
//
// Villagers have needs (NpcNeed): each morning some of them get one, and it lasts
// until you help or a few days pass. A villager with a need asks the player a favor
// (one errand at a time) that meets it:
//   gift     deliver: take something to a friend (done when you talk to them)
//   lonely   deliver a letter to a friend they miss; the friend then spends the day
//            with them (Village::meeting, npc.hpp)
//   borrow   ask a neighbor for some food, then bring it back (two talks)
//   lost     fetch: they left something at a point of interest; it lies on the ground
//            a few meters from it; walk up to it to pick it up, then bring it back
//   sick     fetch a bundle of herbs from near a point of interest; until then they
//            stay by their door and move slowly (Village::ailing)
//   curious  visit: go to a point of interest, then come back and tell them (done when
//            you walk within 12 m of it, then talk to them)
//   orbs     find N more orbs, then come back and show them
//   gather   bring N of something that grows wild (herbs, mushrooms, wildflowers,
//            berries; forage.hpp): pick them, then talk to them with enough in the bag
//   meal     too tired to cook: cook them a dish at the village fire (Village::cook,
//            from what's in the bag), then talk to them with it, or give it
// Villagers without a need may tell you about someone who has one.
//
// Friendship (NpcMemory::friendship, 0-100): up a little on the first talk each day, more
// for help and for a gift they like (each has a liked and a disliked thing, which
// others let slip), down for one they dislike and for staying away. Levels: stranger,
// friendly, friend, close friend; friends greet you warmly, close friends give you a
// present every few days. Helping often earns a gift too. What you're given goes in
// your bag (Village::bag); give from it while talking (Village::give). Food a villager
// needs to borrow, or herbs for the ill, meet their need on the spot.
// Villagers remember what they told you (the orb or place they pointed you to) and
// what you did for them, and the village gossips: after an errand is done, everyone
// else mentions it once.
//
// Each line is a Special: the written line (always available), the task for the
// language model, and the words its reply must contain (dialogue.hpp checks them).
// Village::greeting / Village::secondLine pick the line and update the state;
// main.cpp shows it. Saved with the game (savegame.hpp).
#pragma once
#include "dialogue.hpp"
#include "expr.hpp"
#include "wardrobe.hpp"  // (ItemUse: what villagers make of what you carry)
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#include "family.hpp"

enum { kErrNone = 0, kErrDeliver = 1, kErrVisit = 2, kErrOrbs = 3, kErrFetch = 4, kErrBorrow = 5, kErrGather = 6, kErrMeal = 7,
       kErrBring = 8,   // a story chapter: bring `count` of `item` to the giver
       kErrAsk = 9,     // a story chapter: ask the target for something (kStory thing), bring it to the giver
       kErrStory = 10 };  // (news only: a story finished)
enum { kNeedNone = 0, kNeedGift = 1, kNeedBorrow = 2, kNeedLost = 3, kNeedSick = 4, kNeedLonely = 5, kNeedCurious = 6, kNeedOrbs = 7,
       kNeedGather = 8, kNeedMeal = 9, kNeedMend = 10, kNeedKinds = 11 };  // (mend: once you have the tinker's pick)
constexpr int kNeedDays = 3;  // an unmet need fades after this many days (the sick get better on their own)

// What a villager needs (kind kNeedNone: nothing).
struct NpcNeed {
  int kind = kNeedNone;
  int other = -1;   // gift, lonely: the friend; borrow: the neighbor to ask
  int item = 0;     // gift, borrow, gather: what
  int day = 0;      // the day it came up
  int hinted = 0;   // someone has told the player about it
};

struct Errand {
  int kind = kErrNone;
  int giver = -1, target = -1;  // villagers (deliver: from giver to target)
  int poi = -1;                 // visit, fetch: which point of interest
  int item = 0;                 // deliver, fetch: what (kErrandItems)
  int count = 0, start = 0;     // orbs: how many more, and the orbs collected when asked; gather: how many
  int reached = 0;              // visit: been there; fetch: picked it up; borrow: the neighbor gave it
  float ix = 0.f, iz = 0.f;     // fetch: where it lies
  int need = kNeedNone;         // the need it meets (the giver's)
  int story = -1;               // a story chapter: story kind * 4 + chapter (1..3); -1: not a story (news: the story kind)
};
constexpr float kPickupReach = 1.6f;  // fetch: walk this close (m) to pick the item up

// Shared memories (Village::remember): things you and a villager did together, one per kind (the
// latest of it, and how many times); brought up now and then later on (Village::memoryLine) and shown
// in the villager book. a, b: what it was about (kMem below: an item, a job, another villager).
enum { kMemPicnic = 0, kMemCatch, kMemSong, kMemDance, kMemHug, kMemJoke, kMemCheer, kMemPeace, kMemGift, kMemLend,
       kMemHelp, kMemWalk, kMemWedding, kMemSweet, kMemOurWedding, kMemMatch, kMemMadeUp, kMemAnniv, kMemParty, kMemSpirit, kMemDate, kMemKiss, kMemGame, kMemStories, kMemCooked, kMemSupper, kMemBirthday, kMemAdvice, kMemBest, kMemLove, kMemVows, kMemCare, kMemKinds };
[[maybe_unused]] static const char *kMemName[] = {"A PICNIC", "A GAME OF CATCH", "A SONG BY THE FIRE", "A DANCE", "A HUG WHEN IT MATTERED",
                                                  "YOUR JOKE", "CHEERING THEM UP", "MAKING PEACE", "A GIFT", "A HAND AT WORK",
                                                  "YOUR HELP", "A WALK", "THEIR WEDDING", "THE DAY THEY SAID YES", "YOUR WEDDING", "MATCHMAKING", "MAKING UP", "YOUR ANNIVERSARY", "YOUR PARTY", "A NIGHT TOGETHER", "A DATE", "YOUR FIRST KISS", "A GAME TOGETHER", "STORIES BY THE FIRE", "COOKING TOGETHER", "SUPPER AT THEIR HOME", "THEIR BIRTHDAY PARTY", "YOUR GOOD ADVICE", "BECOMING BEST FRIENDS", "SAYING I LOVE YOU", "RENEWING YOUR VOWS", "NURSING THEM BACK TO HEALTH"};
struct SharedMem { int kind = 0, day = -1, a = -1, b = -1, n = 0, told = -1; };  // told: the day they last brought it up
// Something you typed to them that they remember (Village::noteSaid): your words, the day, how it came
// across (dialogue.hpp chatTone), and whether they've brought it up since (toldLine)
struct ChatNote { int day = -1, tone = 0, recalled = 0; std::string text; };
struct NpcMemory {
  int talks = 0;        // lines heard from them (0 = never met)
  int orbTold = -1;     // the orb they last pointed you to
  int poiTold = -1;     // the place they last suggested
  int helped = 0;       // errands you did for them
  int heardNews = 0;    // the latest village news they've passed on (news id)
  int errands = 0;      // errands they've given
  int metFriend = -1;   // a friend came to see them thanks to you (not yet mentioned)
  int friendship = 0;   // 0-100 (friendLevel)
  int lastTalkDay = -1; // the last day you talked (friendship: once a day; fades when you stay away)
  int likeKnown = 0;    // someone has told the player what they like
  int presentDay = -1;  // the last day they gave you a present (close friends)
  int partyFor = -1;    // the evening of your party they said yes to (-1: none)
  int partyHow = -1;    // how your last party went for them (Village::partyEnd: 0 dull .. 3 a great night; -1 not there)
  int partyWhen = -1;   // the day of that party
  int partySaid = -1;   // the day they last spoke of a party (theirs to you, or one they weren't asked to)
  int partyAsked = -1;  // the evening of the last party you asked them to (yes or no)
  int giftDay = -1;     // the last day you gave them something
  int workGiftDay = -1; // the last day they gave you some of their work (fish, vegetables, firewood)
  int lentDay = -1;     // the last day you lent them a hand at their work
  int wreathDay = -1;   // the last day they mentioned the wreath on your door (not saved)
  int festDay = -1;     // the last day they talked about lantern night (not saved)
  int feastDay = -1;    // ... and the harvest feast (not saved)
  int winterDay = -1;   // ... and midwinter night (not saved)
  int tradeDay = -1;    // the last day you swapped something at their market stall (not saved)
  int story = 0;        // chapters of their stories done (kStoryChapters: the first, its result in the world; twice that: the second too)
  int storyDay = -1;    // the day the last one was done (the next waits for the next day)
  // moods (not saved): a lift (or a sting) from something that happened, wearing off over kMoodFade hours
  int lift = 0, liftKind = 0;  // how much (-40..40), and the mood it brings (kMood)
  float liftAt = -1e9f;        // when (hours since the game began: day * 24 + hour)
  int socialDay = -1, socialN = 0, socialGain = 0;  // doing things together today: how many, the friendship from them
  int socialTimes[64] = {};    // ... and how many times each (kSoc)
  int spark = 0, sparkDay = -1;  // flirting that went well: readier to walk out with you (fades kSparkFade a day; not saved)
  int dateDay = -1;              // the last day you went on a date or outing together (one a day; not saved)
  // the first time you met (saved: impress): how it went (-2..2), why (bits: your opener + 1 in the low 3, 8 their color, 16 your
  // unusual looks, 32 soaked, 64 armed, 128 they took to you at once), the day; your chemistry known (after a few talks, or felt at once)
  int impress = 0, impressWhy = 0, metDay = -1; bool chemKnown = false;
  int repHeard = 0, deedHeard = -1;
  int calledIn = 0, secretDay = -1, favourDay = -1;  // favours of theirs you've called in; the last day they confided in you, asked a favour (saved: favour)  // what they've told you of your reputation (bits: kind * 2 + level - 2), the last deed they spoke of (saved: repheard)
  int heartDay = -1, heartBy = -1, heartSaid = 0;  // their heart broken (the day, for whom; -1 a parting), spoken of (saved: broke)
  int youSaid = 0;             // sweet on you, as is another: they've let it show (saved: broke)
  // talking and reactions (saved: talkq): your answers they know (bits, kQ; asked or heard), the ones they've spoken of,
  // whom they asked your opinion of (-1: not yet); an inside joke with you (kJokes, -1 none), how often it's come up
  int knowBits = 0, saidBits = 0, opinionOf = -1, jokeK = -1, jokeN = 0;
  int qDay = -1, aboutDay = -1, jokeDay = -1, reactDay = -1, reactK = -1, comfortDay = -1, wavedDay = -1;  // (the last day of each; not saved)
  int heardGossip = 0;         // the latest gossip about villagers among themselves they've passed on (Village::gossip id; not saved)
  int proposeDay = -1;         // the last day they came to you with something to do (not saved)
  uint32_t outfitSeen = 0;     // what you wore when they last saw you (Village::outfitHash; 0: not yet)
  int projHeard = 0;           // the village project's stages they've remarked on being done (Village::projStage)
  int yardSeen = 0;            // the kinds of thing in your yard they've remarked on (bits by kind - kPieceYard0)
  int petSeen = 0;             // your pets they've met (bits by pet.hpp PetKind)
  int goalHeard = 0;           // the life goals you'd finished when they last remarked on them (bits; Village::goalsDone)
  int outfitDay = -1;          // the last day your clothes pleased them (not saved)
  int giftSaidDay = -1, favSaidDay = -1;  // the last day they spoke of you wearing what they made you, their favorite color (not saved)
  int giftWornDay = -1, giftMissDay = -1; // the last day they saw you in what they made you; spoke of not seeing it (not saved)
  int sewnFor = 0;             // they've made you something to wear (once, at FRIEND)
  int kinTold = 0;             // how many things about their family they've told you (Village::familyFacts)
  int matchTold = 0;           // they've thanked you for the evening by the fire (or told you how it went)
  int wedHeard = -1;           // the wedding day they last told you about (not saved)
  int askNoDay = -1;           // the day they last said no to you asking them out (or to marry)
  int youNoDay = -1;           // the day you last said no to them asking you out
  int romanceNo = 0;           // how many times you said no when they asked you out (most won't again; the bold may: romanceBold)
  int sweetSeen = 0;           // what they've said about you and your sweetheart (1 + kCourting.. stage)
  int sweetDay = -1;           // your sweetheart: the day they last greeted you as one (not saved)
  int annivTold = -1;          // the day they last told you it's their own wedding anniversary (not saved)
  int sweetGone = 0;           // your courting ended: they've a word to say about it
  int kidHeard = 0, kidBorn = 0; // baby news they've told you: on the way (the latest due day + 1), born (the latest child + 1)
  int shapeHeard = 0;          // their word on the lab shaping a baby of yours (that baby's news day + 1)
  int lossHeard = 0;           // passings they've spoken of (Village::passings, how many)
  int habitDay = -1, coupleDay = -1, griefDay = -1, lossYear = -1, remDay = -1;  // growing old together: your partner spoke of your ways; an old villager of how they met; came to comfort you; spoke of your loss a year on; you last reminisced
  int homeHeard = 0;           // moves and newcomers they've spoken of (Village::homeNews, how many)
  int awayDays = 0;            // days since you'd last talked, as this day's first talk began (not saved)
  int streak = 0;              // days in a row you've talked, this day's included (not saved)
  // falling out with you (Village::hurtBy): hurt builds from what they didn't like and fades by the day;
  // at kUpsetAt they're upset with you (upsetDay, why: a kSoc act, kWhyDeclined or kWhyGift) until you
  // say sorry and they accept, or they let it go
  int hurt = 0, upsetDay = -1, upsetWhy = 0, amends = 0;
  int tasteKnown = 0;          // what they've let you know of their tastes in things to do (bits: 1 the one they love, 2 the one they can't abide; 4 how their heart goes; 256 what they're proud of (prideOf);
                               // 8 they've told you about themselves (age, nature); 16 their favorite color; 32 how they like your company;
                               // 64 they're not the jealous sort)
  int jealousOf = -1;          // your sweetheart saw you being sweet on this villager (jealousLine; saved with hurt)
  int rival = 0, rivalDay = -1;   // drama (Village::noDrama off): 1 your rival (since rivalDay), 2 your rival in love (saved)
  int argueDay = -1, argues = 0;  // the last day you argued, and how many arguments lately (not saved)
  int grudgeOf = -1, grudgeDay = -1, grudgeSaid = -1;  // one of theirs fell out with you: who, when, said so (not saved)
  int rivalSaid = -1;             // the day they last greeted you as a rival (not saved)
  int jealousBy = -1;          // ...or heard it from this one, who saw (-1: saw it themselves; saved with hurt)
  int sorryDay = -1;           // the last day you said sorry (not saved)
  int coldDay = -1;            // the last day they greeted you coldly (not saved)
  int forgave = 0;             // 2: they let it go on their own and have a word to say about it (not saved: then it's gone)
  int falloutHeard = 0;        // the falling-out (Village::fallouts, how many) they last told you about (not saved)
  int workTold = 0;            // retiring or taking over a job: told you (1: retired, 2: took over)
  int elderDay = -1;           // an elder's memory of the old days: the day of the last one
  std::vector<SharedMem> shared; // things you did together (kMem; one each)
  int recallDay = -1;          // the last day they brought one up
  std::vector<ChatNote> told;  // what you've said to them that stuck (the latest kToldKeep)
  // they bring you their lives (relations stage 2; saved as "lives"): advice asked (the day, the problem kProb,
  // your answer, who it was about, how it went: 1 well, 2 badly, told in their next greeting), the day they
  // last asked you to supper and to be their best friend, a supper you missed (1 supper, 2 their party),
  // the newest child they asked you to be godparent to (+1), the day you wished them happy birthday
  // and the day they gave you a birthday present
  int adviceDay = -1, adviceProb = -1, adviceChoice = -1, adviceJ = -1, adviceRes = 0;
  int supperAsked = -1, bestAsked = -1, stoodUp = 0, godAsked = 0, bdayWished = -1, bdayGift = -1;
  int interestSaid = 0;        // the interests of yours (kInterest bits) they've acted on: asked you to lend a hand (saved)
  int spiritTold = 0;          // the spirits' stories, a bit each (spiritToldBit, spiritMarvBit, spiritFirstBit; the first three: 1 << k told you where spirit k is, 8 << k marvelled that you're its friend; for spirit k itself, 64 << k: you've met it as a person; 512: had their say about you courting a spirit, 1024: marrying one (saved)
};
// Moods: how a villager feels right now (Village::mood), from their nature, their day and what's
// happened. Social actions: things to do together beyond talk (Village::social), which go well or
// not depending on friendship, mood, their nature, and how often you've tried today.
enum { kMoodContent = 0, kMoodHappy, kMoodElated, kMoodSad, kMoodCross, kMoodTired, kMoodUnwell, kMoodKinds };
static_assert(kMoodKinds == 7, "dialogue.hpp TalkInfo::mood: the same moods");
[[maybe_unused]] static const char *kMoodName[] = {"CONTENT", "HAPPY", "IN HIGH SPIRITS", "SAD", "CROSS", "TIRED", "UNWELL"};
[[maybe_unused]] static const char *kMoodWords[] = {"content", "happy", "in high spirits", "a little low", "cross", "tired", "unwell"};
enum { kSocChat = 0, kSocJoke, kSocCompliment, kSocHug, kSocDance, kSocCheer, kSocAsk, kSocTease,
       kSocHighFive, kSocCatch, kSocSing, kSocPicnic, kSocPeace, kSocRomance, kSocPart, kSocFamily,
       kSocFlirt, kSocSecret, kSocGossip, kSocDeep, kSocDate,  // (deeper talks and dates: the menu's third page)
       kSocHands, kSocKiss, kSocCuddle, kSocSlow, kSocNight,  // (romance: only with your sweetheart; Village::intimateAct)
       kSocArgue, kSocShove,  // (drama: Village::dramaAct)
       kSocGame, kSocStories, kSocCook, kSocGarden, kSocSpar, kSocPrank,  // (more to do together)
       kSocBestAsk, kSocMentor, kSocMoveIn,  // (bonds: Village::bondAct)
       kSocLoveYou, kSocLoveNote, kSocVows,  // (deeper romance, your sweetheart's: Village::loveAct)
       kSocIntroduce, kSocGroupPicnic, kSocSpeech,  // (group moments: Village::groupAct)
       kSocPlay, kSocRead, kSocTeach, kSocPraise, kSocScold, kSocHold,
       kSocJoinGame, kSocFamMeal, kSocAdopt, kSocSpill, kSocCallFavour, kSocReminisce, kSocTend, kSocAskHair, kSocTakeHair, kSocCloneBaby, kSocCloneAdult, kSocCloneCarry, kSocRest, kSocCheckup, kSocLabCare, kSocKinds };  // (carrying a baby: Village::carryAct)  // (a clone: Village::cloneAct, with the lab's staff)  // (a hair for the lab: Village::sampleAct)  // (join the children's game of tag or hide and seek)  // (your own child; HOLD THE BABY: your partner's arms. Village::parentAct)
static inline bool socParent(int a) { return a >= kSocPlay && a <= kSocAdopt; }
static inline bool socSample(int a) { return a == kSocAskHair || a == kSocTakeHair; }
static inline bool socClone(int a) { return a == kSocCloneBaby || a == kSocCloneAdult || a == kSocCloneCarry; }
static inline bool socCarry(int a) { return a == kSocRest || a == kSocCheckup; }
static inline bool socSecret(int a) { return a == kSocSpill || a == kSocCallFavour; }
static inline bool socAge(int a) { return a == kSocReminisce || a == kSocTend; }  // (growing old together: Village::ageAct)  // (secrets and favours: Village::secretAct)
// What you teach your child (TEACH THEM, from 4): skills 0..kKidSkillMax, saved with them
enum { kKidFish = 0, kKidCook, kKidGarden, kKidMagic, kKidSkills };
constexpr int kKidSkillMax = 10;
[[maybe_unused]] static const char *kKidSkillName[kKidSkills] = {"FISHING", "COOKING", "GARDENING", "MAGIC"};
static inline bool socLove(int a) { return a >= kSocLoveYou && a <= kSocVows; }
constexpr int kHoneymoonDays = 3;
static inline bool socBond(int a) { return a >= kSocBestAsk && a <= kSocMoveIn; }
static inline bool socGroup(int a) { return a >= kSocIntroduce && a <= kSocSpeech; }
constexpr int kLessonsFor[4] = {0, 2, 5, 9};  // lessons from your teacher to be an apprentice, skilled, a master (Village::tradeSkill)
static_assert(kSocKinds <= 64, "NpcMemory::socialTimes");
// Villagers bring you their lives (Village::propose; not on the social menu): a problem they want your advice
// on, supper at their home tonight, their birthday party tonight, being their best friend, godparent to their baby
enum { kAskAdvice = 100, kAskSupper, kAskParty, kAskBest, kAskGodparent, kAskQuestion, kAskJoin, kAskCrush, kAskScrape, kAskIntro, kAskSecret, kAskFavour, kAskSide, kAskHost, kAskComfort };  // (intro: meeting someone for the first time)  // (join: two chatting, you joined them; crush: your teen's)
static inline bool isLifeAsk(int a) { return a >= kAskAdvice && a <= kAskComfort; }
// The children's games out on the green (main.cpp runs them): none, tag, hide and seek
enum { kKidGameNone = 0, kKidGameTag, kKidGameHide };
// Your teen's first crush (Child::crushState): none, sweet on someone, sweethearts, heartbroken, over; told
// tomorrow: it went well, it didn't
enum { kCrushNone = 0, kCrushOn, kCrushTogether, kCrushBroken, kCrushOver, kCrushYes, kCrushNo };
[[maybe_unused]] static const char *kAskWhat[] = {"ADVICE", "SUPPER", "BIRTHDAY PARTY", "BEST FRIEND", "GODPARENT", "A QUESTION", "JOINING IN", "A CRUSH", "YOUR CHILD'S SCRAPE", "MEETING YOU", "A SECRET", "A FAVOUR", "WHOSE SIDE", "THEIR PARTY", "COMFORT"};
// Group moments (relationships round 2, stage 4). Joining two villagers who are chatting: what they're on about, each
// taking a side (Village::joinStart); a few words to everyone at a gathering (kSocSpeech: Village::socTopic is the kind)
constexpr int kJoinTopics = 8;
[[maybe_unused]] static const char *kJoinTopic[kJoinTopics][3] = {
    {"the best way to cook fish", "grilled, over the fire", "in a stew, with herbs"},
    {"whether it'll rain tomorrow", "it'll pour, mark my words", "it'll be fine all day"},
    {"the old stories of the spirits", "every word of them is true", "they're stories for children"},
    {"the best time of day", "early morning, before anyone's up", "evening, by the fire"},
    {"whether there's something in the lake", "something big's down there", "it's only fish"},
    {"the best season", "summer, every time", "winter, by a long way"},
    {"how to grow the biggest pumpkin", "talk to it every morning", "plenty of muck, and leave it be"},
    {"what to call the new lamb", "Clover", "Biscuit"}};
enum { kSpeechToast = 0, kSpeechStory, kSpeechThanks, kSpeechSong, kSpeechKinds };
[[maybe_unused]] static const char *kSpeechName[kSpeechKinds] = {"A TOAST TO THE VILLAGE", "A FUNNY STORY", "THANKS TO EVERYONE", "A SONG"};
// how each nature takes each (kTrait order: cheerful, grumpy, shy, curious, dreamy, practical, warm, joker, wise, worrier): -1..2
static const int kSpeechLike[kSpeechKinds][10] = {{2, 0, 1, 1, 1, 1, 2, 1, 1, 1}, {2, -1, 1, 1, 1, 0, 1, 2, 0, 1},
                                                  {1, 0, 2, 1, 1, 1, 2, 0, 2, 2}, {2, -1, 0, 1, 2, 0, 1, 1, 1, 1}};
// Talking and reactions (relationships round 2, stage 3). Questions villagers ask about you (Village::youAns: your
// answers, known to whoever asked and to those they tell); the last is about someone, asked by each villager once.
enum { kQFrom = 0, kQSeason, kQHope, kQPets, kQSpirits, kQOpinion, kQKinds };
constexpr int kQGlobal = kQOpinion;  // (the questions about you: answered once, for everyone)
[[maybe_unused]] static const char *kQText[kQKinds] = {
    "Can I ask - where were you, before you came over the water?", "Tell me something. What's your favourite time of year?",
    "What brought you here, really? What are you hoping for?", "Important question. Cats or dogs? Be honest.",
    "Do you believe in the spirits? Some say they walk the hills at night.", "What do you make of %s?"};
[[maybe_unused]] static const char *kQOpt[kQKinds][4] = {
    {"A CITY ACROSS THE SEA", "A FARM INLAND", "THE MOUNTAINS", "I'D RATHER NOT SAY"}, {"SPRING", "SUMMER", "AUTUMN", "WINTER"},
    {"A HOME OF MY OWN", "TO LEARN MAGIC", "TO FIND LOVE", "TO SEE EVERY CORNER OF IT"}, {"CATS", "DOGS", "BOTH!", "NEITHER"},
    {"I DO", "NOT REALLY", "I'VE MET THEM", "I'M NOT SURE"}, {"A GOOD SORT", "HARD TO READ", "NOT MY FAVOURITE", "I DON'T KNOW THEM YET"}};
// what they know of you, said in the villager book after "you" ("came from the mountains")
[[maybe_unused]] static const char *kQFact[kQGlobal][4] = {
    {"came from a city across the sea", "grew up on a farm", "came from the mountains", "keep your past to yourself"},
    {"love spring", "love summer", "love autumn", "love winter"},
    {"hope for a home", "hope to learn magic", "hope to find love", "mean to see every corner"},
    {"are a cat person", "are a dog person", "love cats and dogs", "don't care for pets"},
    {"believe in the spirits", "doubt the spirits", "have met the spirits", "aren't sure about the spirits"}};
// Compliments and teasing on a topic (main.cpp: the social menu asks "on what?"; Village::socTopic); what each is proud of
enum { kTopicLooks = 0, kTopicCook, kTopicWork, kTopicMagic, kTopics };
[[maybe_unused]] static const char *kTopicName[kTopics] = {"THEIR LOOKS", "THEIR COOKING", "THEIR WORK", "THEIR WAY WITH MAGIC"};
// Inside jokes (NpcMemory::jokeK): what it's about, recalled, and once it's a running joke (jokeN >= kJokeRunning)
constexpr int kJokes = 12, kJokeRunning = 3;
[[maybe_unused]] static const char *kJokeName[kJokes] = {"the goose", "the soup", "the wobbly bench", "the runaway hat", "the singing frog", "the lost boot",
                                                          "the turnip", "the bucket", "the rain dance", "the stuck door", "the sneezing cow", "the upside-down boat"};
[[maybe_unused]] static const char *kJokeRecall[kJokes][2] = {
    {"Seen any geese lately? Ha! I still think about that goose.", "Mind your back - goose! Ha ha! Never gets old, that one."},
    {"Ha - I made soup last night. Didn't think of you at all. Ha ha!", "Fancy some soup? Ha! Oh, your face - every time."},
    {"I sat on a bench today and thought of you. Ha! It held, this time.", "Careful where you sit! Ha ha! The bench, remember?"},
    {"Got a good grip on your hat today? Ha!", "Hold onto your hat! Ha ha! Oh, I'll never let that go."},
    {"Heard a frog singing by the lake. Thought of you! Ha!", "Shh - is that a frog singing? Ha ha! Oh, our frog."},
    {"Both boots on today, I see? Ha! Just checking.", "Count your boots! Ha ha! Two? Good, good."},
    {"I saw a turnip today and laughed out loud. People stared. Your fault! Ha!", "Turnip! Ha ha! That's all I have to say. Turnip."},
    {"Watch out for buckets today! Ha!", "Ha - bucket! Oh, I'm sorry. Bucket. Ha ha!"},
    {"Ha - looks like rain. Going to do your dance?", "Do the rain dance! Go on! Ha ha! Oh, I'll never forget it."},
    {"Doors behaving themselves today? Ha!", "Push, don't pull! Ha ha! Our door, remember?"},
    {"A cow sneezed at me today and I thought of you. Ha!", "Bless you! Ha ha! Oh - not you. The cow. Ha!"},
    {"Boats the right way up today? Ha!", "Which way up does a boat go again? Ha ha! I'm only teasing."}};
// Their problems, and the three things you can tell them (a fourth: you don't know what to say)
enum { kProbQuarrel = 0, kProbCrush, kProbWork, kProbLonely, kProbKinds };
static const char *kProbOpt[kProbKinds][3] = {{"SAY SORRY FIRST", "GIVE IT A FEW DAYS", "YOU'RE BETTER OFF WITHOUT THEM"},
                                              {"TELL THEM HOW YOU FEEL", "GET TO KNOW THEM BETTER FIRST", "FORGET THEM"},
                                              {"TAKE A DAY OFF", "KEEP AT IT", "TRY SOMETHING NEW"},
                                              {"COME TO THE DANCES", "SEE MORE OF YOUR FRIENDS", "I'LL COME BY MORE OFTEN"}};
// the answer that suits each nature (kTrait order: cheerful, grumpy, shy, curious, dreamy, practical, warm, joker, wise, worrier)
static const int kProbRight[kProbKinds][10] = {{0, 1, 0, 0, 1, 1, 0, 0, 0, 0},
                                               {0, 1, 1, 0, 1, 1, 0, 0, 1, 1},
                                               {0, 1, 2, 2, 0, 1, 0, 0, 1, 0},
                                               {0, 1, 1, 0, 2, 1, 1, 0, 1, 1}};
constexpr bool socIntimate(int act) { return act >= kSocHands && act <= kSocNight; }
constexpr bool socDrama(int act) { return act == kSocArgue || act == kSocShove; }
constexpr int kSparkMax = 20, kSparkFade = 4, kSparkGain = 7;  // flirting's spark: at most, lost a day, a good flirt's
[[maybe_unused]] static const char *kSocName[] = {"CHAT A WHILE", "TELL A JOKE", "PAY A COMPLIMENT", "HUG", "DANCE",
                                                  "CHEER THEM UP", "ASK HOW THEY ARE", "TEASE",
                                                  "HIGH FIVE", "PLAY CATCH", "SING A SONG", "HAVE A PICNIC", "MAKE PEACE",
                                                  "ASK THEM OUT", "END IT KINDLY", "START A FAMILY",
                                                  "FLIRT", "SHARE A SECRET", "SWAP GOSSIP", "TALK ABOUT LIFE", "ASK ON A DATE",
                                                  "HOLD HANDS", "KISS", "CUDDLE", "SLOW DANCE", "SPEND THE NIGHT", "ARGUE", "SHOVE",
                                                  "PLAY A BOARD GAME", "SHARE STORIES", "COOK TOGETHER", "TEND THE GARDEN", "SPAR", "PLAY A PRANK", "ASK TO BE BEST FRIENDS", "ASK TO LEARN THEIR TRADE", "ASK TO SHARE YOUR HOME", "SAY \"I LOVE YOU\"", "SLIP THEM A LOVE NOTE", "RENEW YOUR VOWS", "INTRODUCE A FRIEND", "PICNIC WITH FRIENDS", "SAY A FEW WORDS",
                                                  "PLAY TOGETHER", "READ A STORY", "TEACH THEM", "PRAISE THEM", "TELL THEM OFF", "HOLD THE BABY", "JOIN THEIR GAME", "A FAMILY MEAL", "ADOPT A CHILD", "LET A SECRET SLIP", "CALL IN A FAVOUR", "REMINISCE", "LOOK AFTER THEM", "ASK FOR A HAIR", "TAKE A HAIR, SECRETLY", "GROW A CLONE: A BABY", "GROW A CLONE: GROWN", "GROW A CLONE: CARRIED", "TELL HER TO PUT HER FEET UP", "TAKE HER FOR A CHECK-UP", "THE LAB'S BABY CARE"};
// Dates and outings (Village::dateCan..dateEnd; main.cpp walks you there and runs the moments): a place, its hours
// (to < from: past midnight), three moments each with three choices in a style; how a style lands goes by nature
enum { kDateWalk = 0, kDateStars, kDateDinner, kDateDance, kDatePlaces };
enum { kStyleSweet = 0, kStyleFunny, kStyleDeep, kStyleBold, kStyleQuiet, kStyles };
[[maybe_unused]] static const char *kDateName[kDatePlaces] = {"A MOONLIT WALK BY THE LAKE", "STARGAZING ON THE HILL", "DINNER AT YOUR HOME", "A DANCE BY THE FIRE"};
[[maybe_unused]] static const char *kDateWhere[kDatePlaces] = {"THE LAKE SHORE", "THE HILLTOP", "YOUR HOME", "THE FIRE"};
static const float kOutFrom[kDatePlaces] = {18.5f, 20.f, 17.f, 18.f}, kOutTo[kDatePlaces] = {1.f, 3.f, 22.5f, 23.5f};
struct DateMoment { const char *scene; const char *opt[3]; int style[3]; };
static const DateMoment kDateMoments[kDatePlaces][3] = {
    {{"The lake lies silver under the moon.", {"Take their hand", "Skip a stone and make a wish", "Say what the moon makes you think of"}, {kStyleSweet, kStyleFunny, kStyleDeep}},
     {"A cool breeze comes in off the water.", {"Offer them your coat", "Dare them to dip their toes in", "Walk on in easy silence"}, {kStyleSweet, kStyleBold, kStyleQuiet}},
     {"You come to the end of the shore path.", {"Tell them you're glad they came", "Race them back", "Ask what they want from life"}, {kStyleSweet, kStyleFunny, kStyleDeep}}},
    {{"You lie back in the grass, side by side.", {"Name the stars you know", "Make up silly constellations", "Just look up, quietly"}, {kStyleDeep, kStyleFunny, kStyleQuiet}},
     {"A shooting star streaks across the sky!", {"Make a wish together", "Tell them your wish out loud", "Pretend to catch it"}, {kStyleSweet, kStyleBold, kStyleFunny}},
     {"The hill grows cold as the night goes on.", {"Sit shoulder to shoulder for warmth", "Wonder aloud what's out there", "Hum a quiet tune"}, {kStyleSweet, kStyleDeep, kStyleQuiet}}},
    {{"You set the table and serve the meal.", {"Light a candle", "Tell how the cooking nearly went wrong", "Let the food speak for itself"}, {kStyleSweet, kStyleFunny, kStyleQuiet}},
     {"They take the first bite.", {"Ask what they really think", "Say you made it just for them", "Ask about the meals of their childhood"}, {kStyleBold, kStyleSweet, kStyleDeep}},
     {"The plates are empty and the fire is low.", {"Raise a toast to the evening", "Do the washing-up with a splash fight", "Talk late into the night"}, {kStyleSweet, kStyleFunny, kStyleDeep}}},
    {{"Music drifts over from the fire.", {"Pull them into a lively reel", "Ask them to dance with a bow", "Dance badly on purpose"}, {kStyleBold, kStyleSweet, kStyleFunny}},
     {"A slow tune begins.", {"Dance close", "Sway gently, saying nothing", "Twirl them till they're dizzy"}, {kStyleSweet, kStyleQuiet, kStyleFunny}},
     {"The fire burns down to embers.", {"Sit and watch the sparks rise", "Tell them it was a perfect night", "One more dance!"}, {kStyleDeep, kStyleSweet, kStyleBold}}}};
// how each nature (kTrait) takes each style: sweet, funny, deep, bold, quiet
static const int kStyleTaste[10][kStyles] = {{1, 2, 0, 1, 0}, {0, 0, 1, -1, 2}, {1, 0, 1, -2, 2}, {0, 1, 2, 1, 0}, {2, 0, 2, 0, 1},
                                             {-1, 1, 0, 1, 1}, {2, 1, 1, 0, 1}, {0, 3, -1, 1, -1}, {0, 0, 3, -1, 1}, {1, 0, 1, -2, 2}};  // (kSocRomance's name changes: Village::romanceName)
constexpr int kSocPage = 8;  // the social menu's first page: acts 0..7; the second: the rest
// ASK ABOUT... in the talk menu (Village::askAbout): what you can ask a villager about, 1-5
enum { kAskFamily = 0, kAskSelf, kAskFriends, kAskYou, kAskCourting, kAskKinds };
[[maybe_unused]] static const char *kAskName[] = {"YOUR FAMILY", "YOURSELF", "YOUR FRIENDS", "WHAT THEY MAKE OF YOU", "WHO'S COURTING WHO"};
// Activities that take a while (main.cpp runs them: the pair placed, the gesture held): how long (s)
static inline float socialSecs(int act) {
  return act == kSocCatch || act == kSocStories ? 12.f : act == kSocPicnic || act == kSocCuddle || act == kSocGame ? 14.f
       : act == kSocSing || act == kSocSlow || act == kSocCook || act == kSocSpar ? 10.f : 0.f;
}
// How villagers get on among themselves (Village::rel, -100..100): kRelFriend and up seek each other
// out for a chat; below kRelRival they're at odds.
constexpr int kRelFriend = 35, kRelRival = -20, kRelClose = 70;
enum { kGossipQuarrel = 0, kGossipMadeUp, kGossipFriends, kGossipCourting, kGossipEngaged, kGossipParted, kGossipTriangle, kGossipLeftFor, kGossipStayed };
// Love (Village::couples): courting, then engaged (the wedding kEngagedDays on, on the green from
// kWedFrom to kWedTo), then married. Courting may lead on after kCourtDays.
enum { kCourting = 0, kEngaged, kMarried };
constexpr int kCourtDays = 4, kEngagedDays = 3;
constexpr float kWedFrom = 15.f, kWedVows = 15.6f, kWedTo = 17.5f;
constexpr float kDateFrom = 18.5f, kDateAsk = 20.5f, kDateTo = 21.5f;
constexpr float kCoupleDateFrom = 19.f, kCoupleDateTo = 21.f;  // villager couples' own dates by the fire (Village::coupleDate)  // the evening by the fire (kStoryCrush)
constexpr int kFriendMatch = 12;  // the two you brought together: this much more, each
constexpr int kSocialFriendMax = 8;  // friendship from doing things together: at most this much a day, each
constexpr float kMoodFade = 6.f;     // game hours for a lift to wear off
// Traits (dialogue.hpp npcTrait): 0 cheerful, 1 grumpy, 2 shy, 3 curious, 4 dreamy, 5 practical,
// 6 warm, 7 joker, 8 wise, 9 worrier.
enum { kTraitCheerful = 0, kTraitGrumpy, kTraitShy, kTraitCurious, kTraitDreamy, kTraitPractical, kTraitWarm, kTraitJoker,
       kTraitWise, kTraitWorrier };
// The face a mood shows (expr.hpp kExpr)
static inline int moodFace(int kind) {
  static const int f[kMoodKinds] = {kExprNeutral, kExprHappy, kExprHappy, kExprSad, kExprCross, kExprTired, kExprSad};
  return kind >= 0 && kind < kMoodKinds ? f[kind] : kExprNeutral;
}
struct Mood { int kind = kMoodContent; int score = 0; std::string why; };  // why: the main reason, as they'd say it
struct SocialResult {
  int res = 0;                          // 0 it went well, 1 it didn't, 2 not now (not friends enough, nothing to cheer up)
  int friendDelta = 0;
  int npcMood = kMoodContent;           // their mood after it
  int npcExpr = 0, npcGest = 0;         // character.hpp kExpr, kGest: how they react
  int playerExpr = 0, playerGest = 0;   // and what you do
  std::string line;                     // what they say
  bool shoved = false, rivalNow = false; // drama: they shoved you; they've just become your rival
  std::string toast;                    // a word on screen for it (bonds: "X IS YOUR BEST FRIEND")
  int won = -1, target = -1, count = 0;  // a game or a spar: 1 you won, 0 they did, 2 a draw; a prank: on whom; the garden: beds watered
  int food = -1;                        // a picnic: what of yours you shared (gone from the bag)
  int other = -1;                       // making peace: who they made up with
  std::vector<int> group;               // group moments: who else (introduce: the one introduced; a picnic: who came; a speech: who loved it)
  std::vector<int> cool;                // (a speech: who didn't care for it)
};

// Friendship levels: 0 stranger, 1 friendly (20+), 2 friend (50+), 3 close friend (80+).
static inline int friendLevel(int f) { return f >= 80 ? 3 : f >= 50 ? 2 : f >= 20 ? 1 : 0; }
[[maybe_unused]] static const char *kFriendLevel[] = {"STRANGER", "FRIENDLY", "FRIEND", "CLOSE FRIEND"};
// Falling out with you: hurt (0-100) from what they didn't like, fading kHurtFade a day; kUpsetAt and over: upset with you
constexpr int kUpsetAt = 40, kHurtFade = 6, kWhyDeclined = 16, kWhyGift = 17, kWhyJealous = 18, kWhyForgot = 19, kWhyRude = 20, kWhySecret = 21, kWhySample = 22;
// How a villager's heart goes (Village::heartOf): steady; slow to warm; bold; or they'd rather stay friends
enum { kHeartSteady = 0, kHeartSlow, kHeartBold, kHeartFriends };
// A villager's nature in their own words (Village::askSelf; c.traitOf % 10)
[[maybe_unused]] static const char *kNatureWords[10] = {"a cheerful sort", "a bit of a grump", "on the shy side", "curious about everything", "a dreamer",
                                                         "a practical sort", "soft-hearted", "a joker", "wiser than I look", "a worrier"};
[[maybe_unused]] static const char *kHeartName[] = {"STEADY IN LOVE", "SLOW TO WARM", "BOLD IN LOVE", "WOULD RATHER STAY FRIENDS"};
// How much of your company a villager wants (Village::companyOf): a visit now and then; close (they love to see
// you every day, miss you sooner, drift sooner); free (they like some room: miss you later, drift later, and
// seeing you day after day is a bit much)
enum { kCompanyEasy = 0, kCompanyClose, kCompanyFree };
[[maybe_unused]] static const char *kCompanyName[] = {"LIKES A VISIT NOW AND THEN", "LOVES TO SEE YOU OFTEN", "LIKES SOME ROOM"};
// ...per kind: days away before a friend misses you; before your friendship starts to fade (kFriendAway)
static const int kCompanyMiss[3] = {3, 2, 5}, kCompanyAway[3] = {3, 2, 6};
constexpr int kCompanyStreak = 4;
// What you've told a villager you love (Village::interestOf: from what you said, ChatNote): what they invite you
// to, the presents they save you, and a worker asking you to lend a hand at it
enum { kIntFishing = 0, kIntCooking, kIntFlowers, kIntMusic, kIntDancing, kIntGames, kIntBooks, kIntWalking, kIntWood, kInterests };
[[maybe_unused]] static const char *kInterestWord[kInterests] = {"fishing", "cooking", "flowers", "singing", "dancing", "games", "reading", "walking", "woodwork"};
// ...the words that mean it (whole words), the present it brings (kErrandItems), the act they'd invite you to (kSoc, -1 none), the work (kJob)
static const char *const kInterestWords[kInterests][8] = {
    {"fish", "fishing", "lake", "boat", "boats", "rowing", nullptr},
    {"cook", "cooking", "bake", "baking", "bread", "pie", "pies", "food"},
    {"flower", "flowers", "garden", "gardening", "plants", "growing", nullptr},
    {"sing", "singing", "song", "songs", "music", "fiddle", nullptr},
    {"dance", "dancing", nullptr},
    {"ball", "games", "catch", "sport", "sports", "running", nullptr},
    {"read", "reading", "book", "books", "stories", "poems", nullptr},
    {"walk", "walks", "walking", "hike", "hiking", "mountains", "exploring", "forest"},
    {"wood", "woodwork", "carving", "carve", "whittling", nullptr}};
static const int kInterestGift[kInterests] = {12, 3, 10, -1, -1, -1, 7, 11, 22};  // fish, bread, wildflowers, -, -, -, a book, berries, a carved bird
static const int kInterestJob[kInterests] = {1, -1, 2, -1, -1, -1, -1, -1, 3};    // fisher, farmer (flowers, growing), woodcutter
static_assert(kInterests == 9, "Village::did");
constexpr int kInterestSeen = 8;  // done this often (and most of all): the village has seen you love it
// ...and seen at it, the words: "I've seen you %s so often - you must love %s!"
[[maybe_unused]] static const char *kInterestSeenAt[kInterests] = {"out fishing", "at the cooking fire", "picking flowers", "singing", "dancing",
                                                                   "playing catch", "with a book", "out walking", "splitting wood"};  // free: this many days in a row and it's a bit much (no friendship for that day's talk)
// What each nature loves to do with you and can't abide (kSoc; a villager's own pick of each, Village::loveAct, hateAct)
static const int kTraitLoves[10][3] = {{kSocDance, kSocHighFive, kSocCatch}, {kSocAsk, kSocPicnic, kSocChat}, {kSocCompliment, kSocPicnic, kSocAsk},
                                       {kSocChat, kSocCatch, kSocAsk}, {kSocSing, kSocPicnic, kSocChat}, {kSocAsk, kSocPicnic, kSocCompliment},
                                       {kSocHug, kSocCheer, kSocPicnic}, {kSocJoke, kSocTease, kSocHighFive}, {kSocChat, kSocAsk, kSocSing},
                                       {kSocAsk, kSocCheer, kSocHug}};
static const int kTraitHates[10][3] = {{kSocTease, kSocCompliment, kSocTease}, {kSocHug, kSocHighFive, kSocJoke}, {kSocDance, kSocTease, kSocSing},
                                       {kSocTease, kSocHug, kSocTease}, {kSocCatch, kSocHighFive, kSocTease}, {kSocJoke, kSocDance, kSocHug},
                                       {kSocTease, kSocTease, kSocJoke}, {kSocCompliment, kSocSing, kSocCompliment}, {kSocHighFive, kSocTease, kSocDance},
                                       {kSocTease, kSocJoke, kSocCatch}};
// ...in words: "I love a good dance" / "I can't abide being teased"
static const char *kLoveWords[kSocKinds] = {"a good long chat", "a good joke", "a kind word", "a hug", "a dance", "being cheered up", "being asked how I am",
                                            "a bit of teasing", "a high five", "a game of catch", "a song", "a picnic", "", "", "", "",
                                            "a little flirting", "a secret shared", "a bit of gossip", "a real heart-to-heart", ""};
static const char *kHateWords[kSocKinds] = {"idle chatter", "jokes", "flattery", "being hugged", "dancing", "being jollied along", "being fussed over",
                                            "being teased", "high fives", "ball games", "singing", "picnics", "", "", "", "",
                                            "flirting", "being told secrets", "gossip", "heavy talk", ""};
// How long a nature takes to forgive after you say sorry (days), and how far hurt counts with them (percent)
static const int kForgiveDays[10] = {0, 2, 1, 0, 1, 1, 0, 0, 1, 2};
static const int kHurtTake[10] = {70, 120, 130, 90, 100, 100, 70, 80, 90, 130};
// (A friend, FRIEND or more, you've not talked to has missed you after kCompanyMiss days, as they are; your sweetheart after 2, 3 if free.)
// A close friend's hello, by their nature (kTrait)
static const char *kCloseHello[10] = {
    "There's my favorite person! Oh, it's good to see you.",
    "Hmph. You. ...Well, you're the one person I never mind seeing.",
    "Oh! Hello... I was hoping you'd come by. I'm glad you did.",
    "There you are! I've been saving up questions for you all day.",
    "I was just wondering about you, and here you are. Funny how that happens.",
    "Good, you're here. The day goes better with you in it.",
    "Come here, you! It's always good to see you.",
    "Well, if it isn't my partner in mischief! What are we up to today?",
    "Ah, my good friend. Stay a moment - tell me how you are.",
    "Oh, there you are. I always feel better once I've seen you."};
static inline const char *dayWord(int d) {
  static const char *k[] = {"no", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten"};
  return d >= 0 && d <= 10 ? k[d] : "so many";
}
constexpr int kFriendTalk = 2, kFriendHelp = 15, kFriendHelped = 5, kFriendLiked = 12, kFriendGift = 5, kFriendDisliked = -5;
constexpr int kFriendAway = 3, kFriendFade = 2;  // after this many days without a talk, this much less a day
constexpr int kBagMax = 9;                       // of each kind (Village::bagMax: more with a bag carried)
constexpr int kBagBig = 12;                      // ... with one (a handbag, a shopping bag, a suitcase: main.cpp's gear)
// What you have on that helps (Village::gear, set by main.cpp from the items worn: wardrobe.hpp itemUse)
enum { kGearBag = 1, kGearCook = 2, kGearSceptre = 4, kGearMagicHat = 8, kGearHammer = 16, kGearFish = 32, kGearGloves = 64,
       kGearRacket = 128, kGearHealer = 256, kGearDive = 512, kGearRig = 1024 };
constexpr int kGearKinds = 11;  // (bits of kGear)
[[maybe_unused]] static const char *kGearWord[kGearKinds] = {"bag", "apron", "sceptre", "wizard's hat", "hammer", "fishing hat", "gloves", "racket", "healer's kit", "goggles", "diving rig"};
[[maybe_unused]] static const bool kGearPlural[kGearKinds] = {false, false, false, false, false, false, true, false, false, true, false};
constexpr int kGearLife = 7, kPieceUses = 25, kMendWood = 2;  // challenge: days a tool lasts carried; uses an invention lasts; firewood to mend one
constexpr int kBagCreative = 99;  // creative: the bag holds everything  // (racket: catch is tennis; healer: tend the sick; dive: goggles or the rig; rig: no need to come up for air)
constexpr int kChestMax = 99;                    // the chest at home: of each kind
constexpr int kFriendLent = 5;                    // lending a worker a hand (once a day each)
constexpr float kLendTime = 15.f;                // seconds of work beside them
constexpr int kErrandMax = 3;                    // errands held at once (the one you're on and two waiting)
constexpr int kHomeFriends = 3;                  // friendly with this many villagers: the empty house is yours

static const char *kErrandItems[][2] = {  // what, and the word a reply must contain
    {"jar of honey", "honey"}, {"letter", "letter"}, {"basket of eggs", "eggs"}, {"loaf of bread", "bread"},
    {"wool scarf", "scarf"},   {"bag of apples", "apples"}, {"pot of jam", "jam"}, {"book", "book"},
    {"bundle of herbs", "herbs"}, {"bunch of mushrooms", "mushrooms"}, {"bunch of wildflowers", "flowers"},
    {"handful of berries", "berries"},
    {"fresh fish", "fish"}, {"basket of vegetables", "vegetables"}, {"bundle of firewood", "firewood"},
    {"bowl of mushroom soup", "soup"}, {"berry pie", "pie"}, {"grilled fish", "fish"}, {"cup of herb tea", "tea"},
    {"pot of vegetable stew", "stew"},
    {"flower wreath", "wreath"}, {"herb sachet", "sachet"}, {"carved wooden bird", "bird"}, {"wooden spoon", "spoon"},
    {"bunch of carrots", "carrots"}, {"basket of tomatoes", "tomatoes"}, {"pumpkin", "pumpkin"},
    {"bloom tonic", "tonic"}, {"fair-weather charm", "charm"}, {"friendship brew", "brew"}, {"glow charm", "glow"},
    {"angler's charm", "angler"},
    {"wildwood draught", "draught"}, {"moonwater", "moonwater"}, {"laughing charm", "laughing"},
    {"chunk of stone", "stone"}, {"lump of iron ore", "ore"},
    {"elixir of youth", "elixir"}, {"fleetfoot tonic", "fleetfoot"}, {"featherleaf draught", "featherleaf"}, {"cup of truth tea", "tea"},
    {"heartmend", "heartmend"}, {"four-leaf tonic", "four-leaf"},
    {"sack of flour", "flour"},
    {"plate of griddle cakes", "cakes"}, {"pumpkin pie", "pumpkin pie"}, {"apple turnover", "turnover"}, {"fish pie", "fish pie"},
    {"herb flatbread", "flatbread"},
    {"love potion", "love potion"},
    {"pearl", "pearl"},
    {"cut of meat", "meat"}, {"hide", "hide"},
    {"venison stew", "stew"}, {"roast", "roast"}};
constexpr int kErrandItemCount = 8;  // given, lent and lost: the first 8
constexpr int kItemHerbs = 8, kItemMushrooms = 9, kItemFlowers = 10, kItemBerries = 11;  // 8-11 grow wild
constexpr int kItemFish = 12, kItemVegetables = 13, kItemFirewood = 14;   // 12-14 from villagers' work
constexpr int kItemDish = 15, kDishBase = 5, kDishCount = 12;            // 15-19 cooked at the fire; the rest at kItemDish2, kItemDish3 (dishItem)
constexpr int kItemCraft = 20, kCraftCount = 4;                          // 20-23 made at the workbench at home
constexpr int kItemCarrots = 24, kItemTomatoes = 25, kItemPumpkin = 26;   // 24-26 grown in your garden
constexpr int kItemPotion = 27, kPotionCount = 15;                        // 27-34 brewed at the fire (hedge magic; 5-7 a spirit teaches), then 37-42
enum { kPotBloom = 0, kPotFair, kPotFriend, kPotGlow, kPotAngler, kPotWild, kPotMoon, kPotLaugh,
       kPotYouth, kPotFleet, kPotFeather, kPotTruth, kPotMend, kPotLuck, kPotLove };  // (8-14: learned as you brew, kBrewAfter)
constexpr int kItemStone = 35, kItemOre = 36;                             // 35-36 mined with the tinker's pick (forage.hpp outcrops)
constexpr int kItemPotion2 = 37;                                          // 37-42: the brews from kPotYouth on
constexpr int kItemFlour = 43;                                            // 43 ground at the tinker's mill (E at its door, once a day)
constexpr int kItemDish2 = 44;                                            // 44-48: the dishes made with flour (recipes kDishBase on)
constexpr int kItemPotion3 = 49;                                          // 49: the brews from kPotLove on
constexpr int kItemPearl = 50;                                            // 50 found diving on the lake bed (main.cpp)
constexpr int kItemMeat = 51, kItemHide = 52;                             // 51-52 hunted (a bow, or a blade up close: main.cpp)
constexpr int kItemDish3 = 53, kDishMeat = 10;                            // 53-54: the dishes made with meat (recipes kDishMeat on)
constexpr int kItemKinds = 55;
// Brew k's item, and the brew an item is (-1: not one): the first 8 at kItemPotion, the rest at kItemPotion2.
static inline int potionItem(int k) { return k < kPotYouth ? kItemPotion + k : k < kPotLove ? kItemPotion2 + (k - kPotYouth) : kItemPotion3 + (k - kPotLove); }
static inline int potionOf(int item) {
  return item >= kItemPotion && item < kItemPotion + kPotYouth ? item - kItemPotion
       : item >= kItemPotion2 && item < kItemPotion2 + (kPotLove - kPotYouth) ? kPotYouth + (item - kItemPotion2)
       : item >= kItemPotion3 && item < kItemPotion3 + (kPotionCount - kPotLove) ? kPotLove + (item - kItemPotion3) : -1;
}
static inline bool isMined(int item) { return item == kItemStone || item == kItemOre; }
static inline bool isGrown(int item) { return item >= kItemCarrots && item <= kItemPumpkin; }
// Challenge (food spoils): days food keeps in the bag (0: keeps; the chest, twice as long)
static inline int shelfLife(int it) {
  if (it == kItemFish || it == kItemMeat) return 2;
  if (it == kItemFlowers || it == kItemBerries || (it >= kItemDish && it < kItemDish + kDishBase) || (it >= kItemDish2 && it < kItemDish2 + 5) || it == kItemDish3 || it == kItemDish3 + 1) return 3;
  if (it == kItemMushrooms) return 4;
  if (it == kItemVegetables || it == kItemCarrots || it == kItemTomatoes) return 6;
  if (it == kItemPumpkin) return 12;
  return 0;
}
static inline int dishItem(int r) { return r < kDishBase ? kItemDish + r : r < kDishMeat ? kItemDish2 + (r - kDishBase) : kItemDish3 + (r - kDishMeat); }  // recipe r's dish
static inline int dishOf(int item) {  // the recipe of a dish (-1: not a dish)
  return item >= kItemDish && item < kItemDish + kDishBase ? item - kItemDish
       : item >= kItemDish2 && item < kItemDish2 + (kDishMeat - kDishBase) ? kDishBase + (item - kItemDish2)
       : item >= kItemDish3 && item < kItemDish3 + (kDishCount - kDishMeat) ? kDishMeat + (item - kItemDish3) : -1;
}
static inline bool isDish(int item) { return dishOf(item) >= 0; }
static inline bool isCraft(int item) { return item >= kItemCraft && item < kItemCraft + kCraftCount; }
static inline bool isPotion(int item) { return potionOf(item) >= 0; }
// Recipes, one per dish (kItemDish + k): up to 3 ingredients and how many of each.
struct Recipe { int in[3], n[3]; const char *words; };  // words: the ingredients, as said ("mushrooms and vegetables")
// Rebuilding your home (the workbench's home designer): colors are free. A new shape costs two firewood,
// more of it and stone for every extra square meter of floor, stone for a new chimney or flagstones and
// wood for floorboards (each at most a bagful).
// A new porch: 3 firewood more; each new inner wall: 2.
inline Recipe homeBuildCost(float area0, float area1, bool reshaped, bool chimneyAdded, int floor0, int floor1, bool porchAdded = false,
                            int innerAdded = 0) {
  const float grow = std::max(0.f, area1 - area0);
  int wood = reshaped ? 2 + int(std::ceil(grow / 6.f)) + (porchAdded ? 3 : 0) + 2 * std::max(0, innerAdded) : 0, stone = int(std::ceil(grow / 8.f));
  if (floor1 == 1 && floor0 != 1) wood += 2;
  if (floor1 == 2 && floor0 != 2) stone += 3;
  if (chimneyAdded) stone += 3;
  return {{kItemFirewood, kItemStone, -1}, {std::min(wood, kBagMax), std::min(stone, kBagMax), 0}, "firewood and stone"};
}
static const Recipe kRecipes[kDishCount] = {
    {{kItemMushrooms, kItemVegetables, -1}, {1, 1, 0}, "mushrooms and vegetables"},
    {{kItemBerries, 2, -1}, {2, 1, 0}, "berries and eggs"},
    {{kItemFish, kItemHerbs, -1}, {1, 1, 0}, "a fish and some herbs"},
    {{kItemHerbs, kItemFlowers, -1}, {1, 1, 0}, "herbs and wildflowers"},
    {{kItemVegetables, kItemFirewood, -1}, {2, 1, 0}, "vegetables and firewood"},
    // (with flour from the mill: kDishBase on)
    {{kItemFlour, 2, 0}, {1, 1, 1}, "flour, eggs and honey"},
    {{kItemFlour, kItemPumpkin, 2}, {1, 1, 1}, "flour, a pumpkin and eggs"},
    {{kItemFlour, 5, -1}, {1, 1, 0}, "flour and apples"},
    {{kItemFlour, kItemFish, kItemVegetables}, {1, 1, 1}, "flour, a fish and vegetables"},
    {{kItemFlour, kItemHerbs, -1}, {2, 1, 0}, "flour and herbs"},
    // (with meat you've hunted: kDishMeat on)
    {{kItemMeat, kItemVegetables, kItemHerbs}, {1, 1, 1}, "meat, vegetables and herbs"},
    {{kItemMeat, kItemFirewood, -1}, {1, 1, 0}, "meat and firewood"}};
static inline bool recipeFlour(int r) { for (int k = 0; k < 3; ++k) if (kRecipes[r].in[k] == kItemFlour) return true; return false; }
static inline bool recipeMeat(int r) { return r >= kDishMeat; }
constexpr int kFriendDish = 9;  // a dish you cooked: liked by everyone, nearly as much as their favorite thing
constexpr int kFriendWalk = 4;  // a walk with a close friend (a minute or more), once a day
constexpr int kFriendMeal = 14;  // a dish shared with a guest at your table, eaten together: more than handing it over
// What the workbench makes, one per crafted thing (kItemCraft + k).
static const Recipe kCrafts[kCraftCount] = {
    {{kItemFlowers, kItemHerbs, -1}, {3, 1, 0}, "wildflowers and herbs"},
    {{kItemHerbs, kItemFlowers, -1}, {2, 1, 0}, "herbs and a few flowers"},
    {{kItemFirewood, -1, -1}, {2, 0, 0}, "firewood"},
    {{kItemFirewood, -1, -1}, {1, 0, 0}, "firewood"}};
constexpr int kFriendCraft = 8;  // something you made: liked by everyone, a little less than a dish
// Hedge magic, stage 1: brews and charms (potionItem(k)), brewed at a fire or your stove (the
// cook menu's 0 page) from what grows wild. Used from the bag with C (Village::useCharm) except
// the friendship brew, which is a gift (giveOne). What each does: kCharmWhat.
static const Recipe kBrews[kPotionCount] = {
    {{kItemHerbs, kItemFlowers, -1}, {2, 1, 0}, "herbs and a wildflower"},
    {{kItemFlowers, kItemBerries, kItemHerbs}, {1, 1, 1}, "a flower, berries and herbs"},
    {{kItemBerries, kItemFlowers, -1}, {2, 1, 0}, "berries and a wildflower"},
    {{kItemMushrooms, kItemFirewood, -1}, {2, 1, 0}, "mushrooms and firewood"},
    {{kItemFish, kItemHerbs, kItemMushrooms}, {1, 1, 1}, "a fish, herbs and a mushroom"},
    {{kItemMushrooms, kItemBerries, kItemHerbs}, {1, 1, 1}, "a mushroom, berries and herbs"},
    {{kItemFish, kItemFlowers, -1}, {1, 2, 0}, "a fish and two wildflowers"},
    {{kItemFirewood, kItemBerries, kItemHerbs}, {1, 1, 1}, "firewood, berries and herbs"},
    {{kItemPumpkin, kItemFlowers, kItemHerbs}, {1, 2, 1}, "a pumpkin, two wildflowers and herbs"},
    {{kItemCarrots, kItemHerbs, -1}, {2, 1, 0}, "two carrots and herbs"},
    {{kItemFlowers, kItemBerries, kItemFirewood}, {2, 1, 1}, "two wildflowers, berries and firewood"},
    {{kItemHerbs, kItemTomatoes, -1}, {2, 1, 0}, "herbs and a tomato"},
    {{kItemBerries, kItemFlowers, kItemTomatoes}, {1, 1, 1}, "berries, a wildflower and a tomato"},
    {{kItemStone, kItemHerbs, kItemFlowers}, {1, 1, 1}, "a chunk of stone, herbs and a wildflower"},
    {{kItemFlowers, kItemBerries, -1}, {3, 2, 0}, "three wildflowers and two berries"}};
[[maybe_unused]] static const char *kCharmWhat[kPotionCount] = {"ripens what grows in your garden", "clears the sky", "a gift: warms a heart",
                                               "a soft light about you until dawn", "the fish bite sooner and bigger, today",
                                               "all you forage comes in twos, today", "your power full, and one more, today",
                                               "every joke and tease lands, today", "you, a year younger",
                                               "you run like the wind, today", "you leap high and land like a leaf, today",
                                               "a gift: they tell you their tastes, all of them", "a gift: mends a falling-out at once",
                                               "every gift you give is just the thing, today",
                                               "a gift: they're sweet on you, today"};
// Who teaches each brew (a spirit, at full trust: its own brew; -1 known from the start)
constexpr int kBrewTeacher[kPotionCount] = {-1, -1, -1, -1, -1, 0, 1, 2, -1, -1, -1, -1, -1, -1, -1};  // (0-2: kSpiritForest, kSpiritLake, kSpiritHearth)
// How many brews you've made before you work out each (the hedge craft deepening; 0: from the start)
constexpr int kBrewAfter[kPotionCount] = {0, 0, 0, 0, 0, 0, 0, 0, 12, 4, 5, 7, 9, 10, 11};
// Hedge magic, stage 2: spells cast with M (main.cpp does what each does). The magic wakes with
// your first brew; each spell is learned after so many brews (kSpellLearn); casting spends power
// (kSpellCost), which comes back overnight (Village::refill).
enum { kSpellLight = 0, kSpellGrow, kSpellSky, kSpellBeasts, kSpellHome, kSpellBlossom, kSpellCharm, kSpellPrank, kSpellSpark, kSpellFloat,
       kSpellCall, kSpellSwap, kSpellUnearth, kSpellTailwind, kSpellDream, kSpells };
[[maybe_unused]] static const char *kSpellName[kSpells] = {"light", "growth", "call the weather", "speak with animals", "homeward", "blossom",
                                                           "charm", "prank", "sparks", "float", "come hither", "body swap",
                                                           "unearth", "tailwind", "sweet dreams"};
[[maybe_unused]] static const char *kSpellWhat[kSpells] = {"an orb of light ahead of you, for a few minutes", "what's been picked near you grows back",
                                          "rain on a clear day, sun on a grey one", "animals stay calm by you; your pets talk",
                                          "home to your door in a whirl of leaves", "wildflowers spring up at your feet, whatever the season",
                                          "the villager nearest you brightens, and warms to you", "a harmless trick on the villager nearest you",
                                          "a fountain of colored sparks over your head", "you leap, and drift down slow as thistledown, for a while",
                                          "the villager you're looking at hears you call, and comes", "you and the villager nearest you trade looks, until dawn",
                                          "the stone and ore dug near you are whole again", "the wind at your back: you run like it for two minutes",
                                          "the villagers near you dream sweetly tonight, and wake happy"};
constexpr int kSpellCost[kSpells] = {1, 1, 2, 1, 2, 1, 1, 1, 1, 2, 1, 2, 1, 1, 2};
constexpr int kSpellLearn[kSpells] = {1, 2, -1, -1, 3, 5, -1, -1, -1, -1, -1, -1, -1, -1, -1};  // brews made (-1: taught by a spirit, or by casting: kSpellCasts)
constexpr int kSpellCasts[kSpells] = {-1, -1, -1, -1, -1, -1, 4, 6, 8, 10, 12, 15, -1, -1, -1};  // spells cast before you learn it (the craft growing with use)
constexpr float kTailwindSecs = 120.f, kTailwind = 1.45f, kDreamRange = 20.f;  // tailwind: how long, how much faster; sweet dreams: how far
constexpr float kSpellReach = 15.f;  // (charm, prank, body swap: how far off the one you cast on may be, m)
constexpr float kSparkSecs = 7.f, kFloatSecs = 25.f, kCallRange = 60.f;  // (come hither: how far your call carries, m)  // how long the sparks and the float last (seconds)
// Enchanting (learned after kEnchantAfter brews): a charm and kEnchantPower power bound into one kind
// of thing you own, for good (every one of that kind: all your lamp posts). The spells menu's 0 page.
enum { kEnchLamp = 0, kEnchMusic, kEnchScope, kEnchPick, kEnchAxe, kEnchRod, kEnchPlanter, kEnchGarden, kEnchBed, kEnchStove, kEnchKinds };
[[maybe_unused]] static const char *kEnchName[kEnchKinds] = {"lamp posts", "music box", "telescope", "pick", "axe", "fishing rod", "planters",
                                                             "garden beds", "bed", "stove"};
[[maybe_unused]] static const char *kEnchWhat[kEnchKinds] = {"lit day and night, a soft violet", "the whole village hears it, and comes to dance",
                                                             "by night it finds the spirits", "digs twice as fast", "chops twice as fast",
                                                             "the fish always bite sooner", "a wildflower from each, every morning",
                                                             "what you plant grows twice as fast", "you wake with one more power", "every dish cooked there makes two"};
constexpr int kEnchCharm[kEnchKinds] = {kPotGlow, kPotLaugh, kPotMoon, kPotFleet, kPotFleet, kPotAngler, kPotBloom, kPotWild, kPotFeather, kPotFriend};
constexpr int kEnchantAfter = 6, kEnchantPower = 2;
constexpr int kPowerMax = 3;
constexpr float kLightSecs = 150.f, kCalmSecs = 180.f;  // how long the light orb and calm animals last (seconds)
// Magic, stage 3: the spirits. Each is out at night in its own place (main.cpp finds it and
// draws it: a glowing light); shy at first, it warms to you a night at a time when you bring
// what it likes (Village::visitSpirit), and teaches you as it does.
//   Forest: a glade in the woods; teaches speak with animals; its friend: animals don't flee you at a walk.
//   Lake: over the water by a shore; teaches call the weather; its friend: fish bite sooner, and
//     with the angler's charm every one is a big one.
//   Hearth: in your own stove, once you have a home; it isn't shy of you (it's yours), and it
//     gives you power: one more at trust 2, another at 4.
//   Mountain (2026-12-23): on the summit of Grey Crags, any night; teaches unearth; its friend: you dig twice as fast.
//   Wind: on the top of Sunrise Hill, on blowy nights (cloudy or grey, not clear); teaches tailwind; its friend: you run faster.
//   Moon: in an open meadow, on clear nights only; teaches sweet dreams; its friend: you dream of a villager's heart's wish.
// The last three came later: they join the villagers on their own day (spiritJoin2), after everyone already there.
enum { kSpiritForest = 0, kSpiritLake, kSpiritHearth, kSpiritMountain, kSpiritWind, kSpiritMoon, kSpirits };
constexpr int kSpiritsOld = 3;  // the first three (spiritJoin); the rest joined later (spiritJoin2)
// What villagers have told you of spirit k, as bits of NpcMemory::spiritTold (the first three kept their old bits for old saves)
static inline int spiritToldBit(int k) { return k < kSpiritsOld ? 1 << k : 1 << (11 + k - kSpiritsOld); }    // told you where it is
static inline int spiritMarvBit(int k) { return k < kSpiritsOld ? 8 << k : 1 << (14 + k - kSpiritsOld); }    // marvelled that you're its friend
static inline int spiritFirstBit(int k) { return k < kSpiritsOld ? 64 << k : 1 << (17 + k - kSpiritsOld); }  // (on the spirit: met as a person)
constexpr int kSpiritToldMax = (1 << 20) - 1;
constexpr int kSpiritMax = 4;  // trust: one a night, with a gift
[[maybe_unused]] static const char *kSpiritName[kSpirits] = {"the forest spirit", "the lake spirit", "the hearth spirit", "the mountain spirit", "the wind spirit", "the moon spirit"};
static const int kSpiritLikes[kSpirits][2] = {{kItemMushrooms, kItemBerries}, {kItemFish, kItemFlowers}, {kItemFirewood, -1},
                                              {kItemOre, kItemStone}, {kItemFlowers, kItemBerries}, {kItemHerbs, kItemMushrooms}};  // (-1: any dish you've cooked)
// The spirits as people (once they trust you, they take a shape you can talk to: villagers at the end of
// the list, joined the day your magic woke, main.cpp). Their names, natures (kTrait), what they can't
// abide, and their shape: the forest's a tall antlered woman with moth wings, the lake's a pale man, the
// hearth's a short, ember-skinned woman with faun horns (bold: she may ask you first).
// The later three: the mountain's a huge grey-skinned man, bearded, in a Norse tunic (grumpy, kind under it); the
// wind's a slight, white-haired woman with dragonfly wings (curious, restless); the moon's a silver-skinned man
// in a dark kimono (shy).
static const char *kSpiritPerson[kSpirits] = {"Sylva", "Marin", "Ember", "Tor", "Skye", "Lune"};
constexpr int kSpiritTrait[kSpirits] = {kTraitDreamy, kTraitWise, kTraitJoker, kTraitGrumpy, kTraitCurious, kTraitShy};
constexpr int kSpiritDislikes[kSpirits] = {kItemFirewood, kItemMushrooms, kItemFish, kItemFlowers, kItemStone, kItemVegetables};
static const char *kSpiritHim[kSpirits] = {"her", "him", "her", "him", "her", "him"};
static const char *kSpiritHe[kSpirits] = {"she", "he", "she", "he", "she", "he"};
// Each spirit's own thing to do together (it takes kSocPicnic's place in DO SOMETHING...: spirits don't
// eat): once a night, sitting with them a while (socialSecs) as they talk
[[maybe_unused]] static const char *kSpiritAct[kSpirits] = {"WATCH THE STARS", "LISTEN TO THE LAKE", "TELL FIRE STORIES", "WATCH THE VALLEY", "LISTEN TO THE WIND", "WATCH THE MOON"};
[[maybe_unused]] static const char *kSpiritActDoing[kSpirits] = {"STARGAZING WITH ", "LISTENING TO THE LAKE WITH ", "FIRE STORIES WITH ", "WATCHING THE VALLEY WITH ",
                                                                 "LISTENING TO THE WIND WITH ", "WATCHING THE MOON WITH "};
[[maybe_unused]] static const char *kSpiritActDone[kSpirits] = {"YOU WATCHED THE STARS WITH ", "YOU LISTENED TO THE LAKE WITH ", "YOU TRADED FIRE STORIES WITH ",
                                                                "YOU WATCHED THE VALLEY WITH ", "YOU LISTENED TO THE WIND WITH ", "YOU WATCHED THE MOON WITH "};
[[maybe_unused]] static const char *kSpiritActMem[kSpirits] = {"STARGAZING", "LISTENING TO THE LAKE", "FIRE STORIES", "WATCHING THE VALLEY", "LISTENING TO THE WIND", "WATCHING THE MOON"};
static const char *kSpiritActSays[kSpirits][4] = {
    {"Sit. No - lie back, the grass won't mind. Now look up.",
     "That bright one is the Heron. She walks the sky all summer, looking for the moon's lost fish.",
     "And those seven, close together? Sisters. They were trees once, in a wood older than this one.",
     "Look, a falling star! Quick - wish. Don't tell me what. I'll know if it comes true."},
    {"Sit by the edge with me. Close your eyes. Now listen.",
     "That lapping? It's the shore telling the stones about the rain upstairs. It gossips terribly.",
     "Deeper down, the old pike is turning over in his sleep. He's dreamed of the same frog for forty years.",
     "And under all of it... the spring, where the water starts. It sounds like someone humming."},
    {"Stories! Sit close. Fire stories have to be told near the coals or they go cold.",
     "Once a spark got out of a chimney and flew all the way to the moon. That's why it's so pale. It's scorched.",
     "Your turn. ...No? Then I'll tell another. The one about the kettle who wanted to be a dragon.",
     "...and he never boiled over again. The end! You laughed. I saw it. I'm counting that."},
    {"Sit. Here, on the flat stone. Don't fidget. Look down there.",
     "Every light in the valley is a hearth. I count them each night. There were eleven, once. Now look.",
     "That dark line is the old road. I felt every cart that ever went up it, in my knees.",
     "...Hm. You sat still a long while. Most can't. Come back, if you like. I'll be here. I'm always here."},
    {"Shh! Hear that? No - don't look, listen. Up there, in the grass.",
     "That's a gust coming in off the sea. It's been to places you'd never believe. It brought sand from somewhere hot.",
     "Now the pines are answering it. They're terrible at keeping secrets. Everyone hears what the wind tells them.",
     "Gone again! Off over the hills. It'll be back. It always comes back. So will you, won't you?"},
    {"You came. I... I hoped you would. Sit, if you like. Quietly.",
     "There. See how she rises out of the hills? Slowly. She's never in a hurry. I like that about her.",
     "The silver on the grass is her light. I walk in it. It's... the only time I feel I'm all the way here.",
     "She's high now. You stayed the whole time. Thank you. It's less lonely, watching with someone."}};
static const char *kSpiritSays[kSpirits][kSpiritMax + 1] = {
    {"The light shrinks back among the trees, watching you. Perhaps it would like something from the woods.",
     "The light trembles, then a voice like leaves: 'You came gently. Come again.'",
     "'The deer and the foxes are my children. Speak softly, and they will listen.' You learned speak with animals!",
     "'Take these. They grew in my shade.' It leaves a bloom tonic and a friendship brew at your feet.",
     "'You are a friend of the wood now. Walk softly, and nothing here will run from you.'"},
    {"The shimmer sinks low over the water, wary. Perhaps it would like something from the lake, or the meadow.",
     "Ripples ring out from it, and a voice like rain: 'You waited at the water's edge. I like that.'",
     "'The clouds drink from me, and come when I call. Now they'll come for you.' You learned call the weather!",
     "'For your line.' Two angler's charms wash up at your feet, dripping.",
     "'Friend of the lake. My fish will come to you sooner now, and the big ones won't hide.'"},
    {"A face flickers in the flames and is gone. Perhaps it would like something for the fire, or a good meal.",
     "The embers glow brighter, and a crackling voice: 'Oh, you fed me. Nobody's fed me in years.'",
     "'Warm hands, warm heart. Take a little of my fire.' Your magic grows: one more power!",
     "'For dark nights.' Two glow charms and a friendship brew sit warm on the hearthstone.",
     "'This is a happy home. I'll keep it so.' Your magic grows again: one more power!"},
    {"The light on the summit dims, unimpressed. Perhaps it would like something from the hills: ore, or stone.",
     "A voice like grinding rock: 'Hm. You climbed all this way. ...And didn't come empty-handed. Come again, then.'",
     "'The hills give up their bones to those I favour. Say the word, and the dug ground fills again.' You learned unearth!",
     "'Here. Don't drop it on your foot.' Three lumps of ore and two good stones sit at your feet.",
     "'You're a friend of the mountain now. Your pick will bite deep: the stone gives way for you.'"},
    {"The light whirls off over the grass, laughing. Perhaps it would like wildflowers, or berries.",
     "The light spins round you twice: 'Oh, it's you! You found the hill! Come back on a blowy night!'",
     "'Here - catch hold of me!' A gust lifts your hair. 'Now you can call me when you want to run!' You learned tailwind!",
     "'For leaping!' Two featherleaf draughts tumble out of the air into your hands.",
     "'Friend! Best friend of the wind! I'll always be at your back now - you'll see how fast you go.'"},
    {"The silver light drifts back to the far edge of the meadow, wary. Perhaps it would like herbs, or mushrooms picked by night.",
     "A soft voice, barely there: 'You came on a clear night, and you came quietly. Thank you.'",
     "'Sleep is when she visits the people below. I can send her gently to anyone you choose.' You learned sweet dreams!",
     "'For finding us, after dark.' Two moon charms lie on the grass, glowing faintly.",
     "'You're my friend, now. I'll tell her about you - she'll bring you dreams of the ones you care for.'"}};
static inline int nightOf(int day, float hour) { return hour < 12.f ? day - 1 : day; }  // the night a moment belongs to
static inline bool spiritHour(float hour) { return hour >= 20.5f || hour < 4.5f; }
constexpr int kFriendBrew = 15;  // a friendship brew given: more than a dish (once a day, like any gift)
constexpr int kAnglerOdds = 2;   // with the angler's charm, one fish in this many is a big one
// Who takes to magic (by nature, kTrait): curious, dreamy and wise villagers love it; the
// practical, the grumpy and worriers are wary of it; the rest just find it pretty.
static inline int magicTaste(int trait) {
  switch (trait % 10) { case kTraitCurious: case kTraitDreamy: case kTraitWise: return 1; case kTraitPractical: case kTraitGrumpy: case kTraitWorrier: return -1; default: return 0; }
}
// Clothes you own (Village::clothes). What you wear is chosen from them at the wardrobe at home
// (main.cpp: the customizer's CLOTHES tab). Slots and styles are the character's
// (character.hpp TopStyle, BottomStyle, ShoeStyle, HatStyle). Clothes are sewn at the wardrobe
// from herbs (nettle and flax: the fibre; a straw hat from wildflowers), dyed with what grows,
// and given by friends in their favorite color.
enum { kWearTop = 0, kWearBottom, kWearShoes, kWearHat, kWearSlots };
struct Garment { int slot = 0, style = 0; float rgb[3] = {0.78f, 0.72f, 0.6f}; int from = -1; };  // from: who made it for you (-1: you)
constexpr int kClothesMax = 24;
constexpr int kWearStyles[kWearSlots] = {5, 4, 2, 4};  // styles per slot that are garments (shoes: not bare; hats: 0 is none)
static const char *kStyleWord[kWearSlots][5] = {{"tee", "long-sleeved shirt", "tank top", "hoodie", "jacket"},
                                                {"pair of trousers", "pair of shorts", "skirt", "dress", ""},
                                                {"pair of sneakers", "pair of boots", "", "", ""},
                                                {"", "beanie", "cap", "straw hat", ""}};
static const float kLinen[3] = {0.78f, 0.72f, 0.6f};  // sewn, not yet dyed
static const float kStraw[3] = {0.62f, 0.5f, 0.27f};  // a straw hat, woven (character.hpp kPartStraw)
struct Dye { int item; const char *name; float rgb[3]; };
constexpr int kDyeCount = 8;
static const Dye kDyes[kDyeCount] = {
    {kItemBerries, "bilberry blue", {0.17f, 0.22f, 0.48f}}, {kItemFlowers, "buttercup yellow", {0.86f, 0.72f, 0.2f}},
    {kItemHerbs, "nettle green", {0.22f, 0.42f, 0.2f}},     {kItemMushrooms, "mushroom brown", {0.45f, 0.3f, 0.17f}},
    {25, "tomato red", {0.66f, 0.14f, 0.12f}},              {24, "carrot orange", {0.85f, 0.42f, 0.12f}},
    {kItemFirewood, "charcoal grey", {0.12f, 0.12f, 0.13f}}, {2, "eggshell white", {0.88f, 0.86f, 0.8f}}};  // (24, 25: carrots, tomatoes; 2: eggs)
// What sewing a style takes: how many of which (-1: it can't be sewn: shoes are a cobbler's work)
static inline int sewCost(int slot, int style, int &item) {
  item = kItemHerbs;
  if (slot == kWearHat) { if (style == 3) { item = kItemFlowers; return 3; } return style >= 1 && style <= 2 ? 2 : -1; }
  if (slot == kWearTop) { static const int n[5] = {2, 3, 2, 4, 5}; return style >= 0 && style < 5 ? n[style] : -1; }
  if (slot == kWearBottom) { static const int n[4] = {3, 2, 3, 5}; return style >= 0 && style < 4 ? n[style] : -1; }
  return -1;
}
// The dye nearest a color, if it's that color (-1: none of them)
static inline int dyeOf(const float *rgb) {
  for (int d = 0; d < kDyeCount; ++d)
    if (std::fabs(rgb[0] - kDyes[d].rgb[0]) + std::fabs(rgb[1] - kDyes[d].rgb[1]) + std::fabs(rgb[2] - kDyes[d].rgb[2]) < 0.06f) return d;
  return -1;
}
constexpr int kFriendOutfit = 3;
// Life goals: what you're making of your life here. Each is five milestones, done in order; each
// is a count read from the game (Village::goalMetric) against a target. Progress counts for every
// goal; the one you've chosen (Village::lifeGoal) is what the HUD follows. Each milestone gives a
// reward (into the bag; the last a little more), and the villagers talk about a goal you finish.
enum { kGoalFriends = 0, kGoalHome, kGoalCook, kGoalNature, kGoalTailor, kGoalExplore, kGoalBuild, kGoalYard, kGoalPet, kGoalMatch, kGoalKinds };
constexpr int kGoalSteps = 5;
enum { kMetFriendly, kMetFriends, kMetClose, kMetPeace, kMetAwayFriend, kMetHome, kMetPlaced, kMetShow, kMetGuests, kMetMeals,
       kMetCooked, kMetDishGifts, kMetRecipes, kMetFeast, kMetGathered, kMetFish, kMetHarvests, kMetFishSeasons, kMetSewn,
       kMetDyes, kMetWornGift, kMetClothes, kMetOrbs, kMetPlaces, kMetAwayMet, kMetOrbsAll, kMetProject, kMetProjHelp,
       kMetYard, kMetYardLamp, kMetYardFence, kMetYardPraise, kMetPetAdopt, kMetPetFed, kMetPetPlay, kMetPetMet, kMetPetJoy,
       kMetFamily, kMetCrush, kMetAsked, kMetMatched, kMetWedding };
struct GoalStep { const char *what; int metric, need; int reward, rewardN; };
[[maybe_unused]] static const char *kGoalName[kGoalKinds] = {"Friend to all", "Homemaker", "Cook", "Naturalist", "Tailor", "Explorer", "Builder", "Homesteader", "Animal friend", "Matchmaker"};
[[maybe_unused]] static const char *kGoalAbout[kGoalKinds] = {"make friends here, and in the next village", "a home of your own, and guests in it",
                                             "cook every dish, and share them", "live off the land and the lake",
                                             "make your own clothes, in every color", "the glowing orbs, and every place on the island",
                                             "help the village build a bridge across the narrows",
                                             "make your yard your own: fences, lamps and flowers",
                                             "take in a stray, and make it the happiest pet on the island",
                                             "the village's families, and a sweetheart or two brought together"};
static const GoalStep kGoals[kGoalKinds][kGoalSteps] = {
    {{"Be friendly with 3 villagers", kMetFriendly, 3, 6, 1}, {"Become friends with 2 villagers", kMetFriends, 2, 3, 2},
     {"Help two who've quarreled make peace", kMetPeace, 1, 0, 2}, {"Make a friend in another village", kMetAwayFriend, 1, 5, 3},
     {"Become close friends with 3 villagers", kMetClose, 3, 7, 1}},
    {{"Get a house of your own", kMetHome, 1, 14, 4}, {"Make and place 2 pieces of furniture", kMetPlaced, 2, 14, 4},
     {"Put 3 things you made on show", kMetShow, 3, 10, 3}, {"Have a friend call on you", kMetGuests, 1, 3, 2},
     {"Share a meal at your table", kMetMeals, 1, 0, 3}},
    {{"Cook a dish", kMetCooked, 1, 13, 2}, {"Give someone a dish you cooked", kMetDishGifts, 1, 8, 3},
     {"Cook 10 dishes", kMetCooked, 10, 9, 3}, {"Cook every recipe", kMetRecipes, kDishBase, 12, 2},
     {"Bring a dish to the harvest feast", kMetFeast, 1, 6, 3}},
    {{"Gather 4 kinds of wild plants", kMetGathered, 4, 8, 3}, {"Catch a fish", kMetFish, 1, 11, 3},
     {"Harvest your garden", kMetHarvests, 1, 10, 3}, {"Catch 10 fish", kMetFish, 10, 9, 4},
     {"Catch fish in every season", kMetFishSeasons, 4, 0, 3}},
    {{"Sew something", kMetSewn, 1, 8, 4}, {"Dye something", kMetDyes, 1, 11, 2},
     {"Wear something a friend made you", kMetWornGift, 1, 8, 5}, {"Own 10 pieces of clothing", kMetClothes, 10, 25, 2},
     {"Dye with every color", kMetDyes, kDyeCount, 8, 9}},
    {{"Find 5 orbs", kMetOrbs, 5, 3, 2}, {"Discover 5 places", kMetPlaces, 5, 5, 3},
     {"Meet someone from another village", kMetAwayMet, 1, 0, 2}, {"Find 15 orbs", kMetOrbs, 15, 6, 2},
     {"Find every orb", kMetOrbsAll, 1, 7, 1}},
    {{"Hear about the bridge", kMetProject, 1, 14, 3}, {"See the posts put in", kMetProject, 2, 8, 3},
     {"Lend a hand at the bridge", kMetProjHelp, 1, 3, 2}, {"See the deck laid", kMetProject, 3, 0, 2},
     {"Finish the bridge", kMetProject, 4, 6, 3}},
    {{"Build something for your yard", kMetYard, 1, 14, 3}, {"Light a lamp post", kMetYardLamp, 1, 10, 3},
     {"Have a villager admire your yard", kMetYardPraise, 1, 3, 2}, {"Put up 8 fences or gates", kMetYardFence, 8, 14, 4},
     {"Make your yard: 15 pieces", kMetYard, 15, 6, 3}},
    {{"Take in a stray", kMetPetAdopt, 1, 12, 3}, {"Feed your pet on 3 days", kMetPetFed, 3, 2, 4},
     {"Play with your pet 5 times", kMetPetPlay, 5, 17, 2}, {"Introduce your pet to 4 villagers", kMetPetMet, 4, 6, 3},
     {"Make your pet overjoyed", kMetPetJoy, 1, 12, 5}},
    {{"Meet every member of a family", kMetFamily, 1, 10, 3}, {"Hear someone's secret", kMetCrush, 1, 5, 3},
     {"Help someone ask their sweetheart", kMetAsked, 1, 6, 2}, {"See your matchmaking come good", kMetMatched, 1, 0, 1},
     {"Go to a wedding", kMetWedding, 1, 3, 3}}};
// What you've done that the goals count (saved as a `life` line)
struct LifeStats {
  int cooked = 0, dishes = 0;      // dishes cooked; which recipes (bits)
  int dishGifts = 0, meals = 0;    // dishes given; meals shared at your table
  int guests = 0, peace = 0;       // friends who called on you; quarrels you made peace in
  int gathered = 0;                // wild things picked (bits by item kind)
  int harvests = 0, fishSeasons = 0;  // garden beds harvested; seasons you've caught a fish in (bits)
  int sewn = 0, dyes = 0;          // garments sewn; dyes used (bits)
  int wornGift = 0, feasts = 0;    // worn something a villager made you; dishes brought to the feast
  int projHelp = 0;                // spells of work you've put in at the village project
  int yardPraise = 0;              // villagers who've remarked on something in your yard
  int petMet = 0;                  // villagers who've met your pet (and said so)
  int crushes = 0, asked = 0;      // secrets confided in you (a villager's sweetheart); dates you set up that happened
  int matched = 0, weddings = 0;   // ... that ended in a yes; weddings you were at
};
// The village project: a bridge across the lake's narrows, on the way to the next village (main.cpp
// places it from the scene's `bridge` line). The woodcutter (or a friend) brings it up; it's built in
// kProjStages stages, each of materials you bring to the site (E there), then a day's work by the
// village (kProjHours of daylight), less for each spell you lend a hand there (kProjLend).
constexpr int kProjStages = 3;
struct ProjStage { const char *name; int item[2], n[2]; };
static const ProjStage kProj[kProjStages] = {{"the posts", {kItemFirewood, -1}, {6, 0}},
                                            {"the deck", {kItemFirewood, -1}, {8, 0}},
                                            {"the railings", {kItemFirewood, kItemHerbs}, {4, 4}}};
constexpr float kProjHours = 8.f, kProjLend = 0.3f;
// The mill (tinkering, stage 3): once the tinker has taught you both inventions and you've made one, they
// want a water wheel on the lake shore by the first village (main.cpp finds the spot) to grind the village's
// flour. Built in kMillStages stages of what you bring to its site (E there); each stands the morning after
// the last of it is in. Done, the wheel turns, and the miller leaves you a fresh loaf each morning.
constexpr int kMillStages = 3;
// A new house (the plot behind the first village's houses, main.cpp): you design it at the plot's board (the home
// designer, a cottage), then it goes up in kPlotStages stages of what you bring there (E at the board), each standing
// the morning after the last of it is in: the footings (stone), the walls (firewood and stone), the roof (firewood).
// How much goes by its floor area. The morning after it's done, newcomers come over the water to live in it.
constexpr int kPlotStages = 3;
static const char *kPlotStageName[kPlotStages] = {"the footings", "the walls", "the roof"};
inline int plotNeed(int stage, int k, float area) {  // stage's item k (0, 1): how many (plotItem: which)
  const float a = std::max(area, 10.f);
  static const float kPer[kPlotStages][2] = {{4.f, 0.f}, {4.f, 10.f}, {5.f, 0.f}};
  return stage < 0 || stage >= kPlotStages || kPer[stage][k] <= 0.f ? 0 : std::clamp(int(std::ceil(a / kPer[stage][k])), 3, 14);
}
inline int plotItem(int stage, int k) {
  static const int kIt[kPlotStages][2] = {{kItemStone, -1}, {kItemFirewood, kItemStone}, {kItemFirewood, -1}};
  return stage < 0 || stage >= kPlotStages ? -1 : kIt[stage][k];
}
static const ProjStage kMill[kMillStages] = {{"the footings", {kItemStone, -1}, {8, 0}},
                                            {"the wheel", {kItemFirewood, kItemOre}, {6, 3}},
                                            {"the millhouse", {kItemStone, kItemOre}, {8, 2}}};
// Lamp posts along the village's footpaths (tinkering, stage 3): once the tinker has their workshop and has
// taught you the weathervane, they ask for what the lamps take, brought to the workshop (E there); the morning
// after it's all in, kPathLampsMax lamp posts stand along the paths (main.cpp places them), lit at dusk.
static const ProjStage kPathLamps = {"the lamp posts", {kItemOre, kItemFirewood}, {4, 4}};
constexpr int kPathLampsMax = 8;
// The forge (tinkering, stage 3): once the path lamps are up and the tinker has thanked you, they want a forge
// beside the workshop: what it takes, brought as for the lamps; it stands the next morning. At it (E) you forge
// iron tools, one at a time, for the old tools you have: an iron axe and an iron pick (kIronSpeed times as
// fast) and an iron hook for your rod (fish bite in kIronHookWait of the time).
static const ProjStage kForge = {"the forge", {kItemStone, kItemOre}, {6, 2}};
enum { kIronAxe = 0, kIronPick = 1, kIronHook = 2, kIronKinds = 3 };
[[maybe_unused]] static const char *kIronName[kIronKinds] = {"iron axe", "iron pick", "iron fish hook"};
static const int kIronCost[kIronKinds][2] = {{3, 1}, {3, 1}, {2, 0}};  // ore, firewood
constexpr float kIronSpeed = 1.6f, kIronHookWait = 0.75f;
// The village pump (tinkering, stage 3): once the forge is built and the tinker has shown it you, they want a
// hand pump on the green (main.cpp finds the spot): what it takes, brought as for the lamps; it stands the next
// morning. Villagers stroll over to it by day and linger (npc.hpp Crowd::setPump), and once a day E at it fills
// buckets enough to water every planted bed in your garden.
static const ProjStage kPump = {"the pump", {kItemStone, kItemOre}, {4, 3}};  // wearing a friend's favorite color, or what they made you: once a day each
// Furniture the workbench makes for your house and your yard (main.cpp places it): not bag things,
// made straight into your arms to be put down anywhere inside (chair, table, rug) or anywhere in
// the yard round the house (kPieceYard0 on: fence, gate, garden bench, lamp post, planter, arbor).
// Up to kPieceMax of a kind; kPiecesMax in the house, kYardMax in the yard.
enum { kPieceChair = 0, kPieceTable = 1, kPieceRug = 2, kPieceFence = 3, kPieceGate = 4, kPieceBench = 5, kPieceLamp = 6,
       kPiecePlanter = 7, kPieceArbor = 8, kPieceMusicBox = 9, kPieceTelescope = 10, kPieceClock = 11, kPieceVane = 12, kPieceCart = 13,
       kPieceBall = 14, kPieceMirror = 15,
       kPieceKinds = 16, kPieceYard0 = 3, kPieceYardEnd = 9,
       kPieceInvent0 = 9, kPieceMagic0 = 14 };  // (yard pieces: kPieceYard0..kPieceYardEnd-1, and the weathervane and the cart; inventions from kPieceInvent0,
                                                //  made from the workbench's tinker page; from kPieceMagic0 enchanted ones, known once you can enchant)
[[maybe_unused]] static const char *kPieceName[] = {"chair", "table", "rug", "fence", "gate", "garden bench", "lamp post", "planter", "arbor",
                                                    "music box", "telescope", "clock", "weathervane", "cart", "crystal ball", "magic mirror"};
[[maybe_unused]] static const int kPieceShape[] = {30, 31, 32, 50, 51, 25, 53, 52, 54, 59, 60, 63, 64, 65, 69, 70};  // scene.hpp itemShape (the bench: the story bench's)
static const int kPieceMax[] = {4, 2, 2, 16, 2, 2, 4, 4, 1, 1, 1, 1, 1, 1, 1, 1};
constexpr int kPiecesMax = 8, kYardMax = 28;
static inline bool pieceYard(int k) { return (k >= kPieceYard0 && k < kPieceYardEnd) || k == kPieceVane || k == kPieceCart; }
static inline bool pieceInvention(int k) { return k >= kPieceInvent0 && k < kPieceKinds; }
static inline bool pieceMagic(int k) { return k >= kPieceMagic0 && k < kPieceKinds; }
constexpr int kYardSeenBits = ((1 << (kPieceYardEnd - kPieceYard0)) - 1) | (1 << (kPieceVane - kPieceYard0)) | (1 << (kPieceCart - kPieceYard0));  // (NpcMemory::yardSeen: the yard's kinds)
static const Recipe kPieceRecipe[kPieceKinds] = {
    {{kItemFirewood, -1, -1}, {2, 0, 0}, "firewood"},
    {{kItemFirewood, -1, -1}, {4, 0, 0}, "firewood"},
    {{kItemFlowers, kItemHerbs, kItemBerries}, {3, 2, 1}, "wildflowers, herbs and berries"},  // woven, dyed with the berries
    {{kItemFirewood, -1, -1}, {2, 0, 0}, "firewood"},                                         // a fence: a length of pickets
    {{kItemFirewood, -1, -1}, {3, 0, 0}, "firewood"},
    {{kItemFirewood, -1, -1}, {4, 0, 0}, "firewood"},
    {{kItemFirewood, 0, -1}, {2, 1, 0}, "firewood and honey"},                                // a lamp post: its candle of beeswax
    {{kItemFirewood, kItemFlowers, -1}, {2, 3, 0}, "firewood and wildflowers"},
    {{kItemFirewood, kItemFlowers, -1}, {4, 4, 0}, "firewood and wildflowers"},
    {{kItemOre, kItemFirewood, -1}, {1, 2, 0}, "iron ore and firewood"},                      // a music box: an iron comb and drum in a wooden case
    {{kItemOre, kItemStone, kItemFirewood}, {2, 1, 1}, "iron ore, stone and firewood"},       // a telescope: an iron tube, a polished-stone mirror, a wooden stand
    {{kItemOre, kItemFirewood, -1}, {2, 3, 0}, "iron ore and firewood"},                      // a clock: iron wheels and a pendulum in a tall wooden case
    {{kItemOre, kItemFirewood, -1}, {2, 1, 0}, "iron ore and firewood"},                      // a weathervane: an iron rooster and arrow on a post
    {{kItemFirewood, kItemOre, -1}, {6, 2, 0}, "firewood and iron ore"},                      // a cart: a wooden bed, iron-rimmed wheels
    {{kItemStone, 30, kItemFirewood}, {2, 1, 1}, "two chunks of stone, a glow charm and firewood"},  // a crystal ball: a stone ground clear, its glow bound in; a wooden stand
    {{kItemOre, 40, kItemFirewood}, {2, 1, 2}, "iron ore, truth tea and firewood"}};               // a magic mirror: iron silvered, truth tea in the glass; a wooden frame
static_assert(30 == kItemPotion + kPotGlow && 40 == kItemPotion2 + (kPotTruth - kPotYouth), "the enchanted pieces' charms");
// The weather (main.cpp): each morning a new day's, from the world seed and the day: 0 clear, 1 fair,
// 2 cloudy, 3 overcast (rain; snow in winter). Spring and autumn are wetter; summer's drier.
static inline int dayWeather(uint32_t seed, int day, int season) {
  static const int kOdds[4][4] = {{20, 35, 25, 20}, {40, 35, 15, 10}, {20, 30, 28, 22}, {22, 30, 28, 20}};  // per season: clear, fair, cloudy, overcast (in 100)
  int r = int(talkHash(seed * 2654435761u + uint32_t(day) * 40503u + 17u) % 100u);
  for (int w = 0; w < 3; ++w) { if (r < kOdds[season & 3][w]) return w; r -= kOdds[season & 3][w]; }
  return 3;
}
[[maybe_unused]] static const char *kForecast[4] = {"clear skies", "fair weather", "clouds", "rain"};
// A piece of furniture at home, in the house's own frame: x along the door wall, z out of
// it (meters from its center), yaw from the house's. Not placed: you're carrying it.
struct HomePiece { int kind = 0; float x = 0.f, z = 0.f, yaw = 0.f; bool placed = false; int used = 0; };  // (used: times an invention was used, for wear)
constexpr int kFriendGrown = 6;  // something from your garden
static const char *kItemPlural[] = {"bundles of herbs", "bunches of mushrooms", "bunches of wildflowers", "handfuls of berries"};  // 8-11
static inline const char *itemPlural(int item) {  // (what a gather errand asks for: wild things, or stone and ore)
  return item == kItemStone ? "chunks of stone" : item == kItemOre ? "lumps of iron ore" : kItemPlural[item - 8];
}
// Mending (kNeedMend): once you have the tinker's pick, villagers ask you to mend something of theirs
// with stone or iron ore you dig (a gather errand: the thing in Errand::start, picked by mendThing).
struct MendJob { const char *thing; int item; const char *ask, *thanks; };
static const MendJob kMend[] = {
    {"weathervane", kItemOre, "The storm bent my weathervane right over, and it's rusted through besides. Dig me %d lumps of iron ore, and we'll mend it together?",
     "There - the rooster's turning in the wind again! You've a tinker's hands. Thank you!"},
    {"garden wall", kItemStone, "A stretch of my garden wall came down in the rain. Would you bring me %d chunks of stone to set it right?",
     "Good as new, and straighter than it ever was! Thank you."},
    {"kettle", kItemOre, "My old kettle's sprung a leak. Would you dig me %d lumps of iron ore to patch it?", "Not a drop leaking! I'll put the tea on. Thank you."},
    {"clock", kItemOre, "The clock on my mantel stopped, and the tinker says it wants a new spring. Would you dig me %d lumps of iron ore for it?",
     "Tick, tock! I'd forgotten how much I missed that sound. Thank you!"},
    {"hearthstone", kItemStone, "My hearthstone cracked right across. Would you bring me %d chunks of stone for a new one?", "A new hearth! The house feels warm already. Thank you."},
    {"cart wheel", kItemOre, "My cart's lost the iron rim off a wheel. Would you dig me %d lumps of iron ore to make a new one?", "It rolls! No more carrying everything by hand. Thank you!"},
    {"doorstep", kItemStone, "My doorstep's worn right through. Would you bring me %d chunks of stone to lay a new one?",
     "A fine new step. I'll think of you every time I come home! Thank you."}};
constexpr int kMendJobs = int(sizeof kMend / sizeof kMend[0]);
static inline int mendThing(int i, int day, int item) {  // which of kMend (of that material) villager i's need is, the same each time it's asked
  int of[kMendJobs], n = 0;
  for (int k = 0; k < kMendJobs; ++k) if (kMend[k].item == item) of[n++] = k;
  return n ? of[talkHash(uint32_t(i) * 2246822519u + uint32_t(day) * 3266489917u) % uint32_t(n)] : 0;
}
static const int kFoodItems[] = {0, 2, 3, 5, 6};  // what a neighbor lends (honey, eggs, bread, apples, jam)
static const int kGiftItems[] = {0, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};  // what can be liked and given as presents (not letters)
constexpr int kGiftCount = 11;  // (work products are not in it: they come from the workers)

// Jobs: most villagers work part of the day (npc.hpp goes to the spot and works there;
// main.cpp finds the spots); the old are retired. A worker at work chats about it and,
// once a day for a friend, hands over some of what they made.
enum { kJobNone = 0, kJobFisher = 1, kJobFarmer = 2, kJobWoodcutter = 3, kJobKeeper = 4, kJobKinds = 5 };
[[maybe_unused]] static const char *kJobName[] = {"", "fisher", "farmer", "woodcutter", "keeper of the green"};
[[maybe_unused]] static const char *kJobTitle[] = {"", "FISHER", "FARMER", "WOODCUTTER", "KEEPER"};  // (the talk prompt)
static const int kJobProduct[] = {-1, kItemFish, kItemVegetables, kItemFirewood, -1};
static const float kJobHours[][2] = {{0.f, 0.f}, {6.5f, 11.f}, {8.f, 15.f}, {9.f, 16.f}, {7.5f, 10.5f}};
constexpr float kFarmerWinterHours[2] = {10.f, 14.f};  // in winter, at the woodpile (jobPose)
constexpr float kRetireAge = 66.f;
constexpr float kRememberFrom = 19.f, kRememberTo = 21.f;  // the evening someone passes on: their village gathers at its fire
// Each villager's job, from the world seed: the working-age ones share the jobs out
// (every job taken before any is doubled), the old are retired.
static inline std::vector<int> assignJobs(const std::vector<float> &ages, uint32_t seed) {
  std::vector<int> job(ages.size(), kJobNone), order;
  for (size_t i = 0; i < ages.size(); ++i) if (ages[i] < kRetireAge) order.push_back(int(i));
  std::sort(order.begin(), order.end(), [&](int a, int b) { return talkHash(seed * 97u + uint32_t(a) * 7919u) < talkHash(seed * 97u + uint32_t(b) * 7919u); });
  for (size_t k = 0; k < order.size(); ++k) job[size_t(order[k])] = 1 + int((k + seed) % uint32_t(kJobKinds - 1));
  return job;
}

// Lantern night: every kFestivalEvery days (days 3, 8, 13...) the village gathers round the fire
// from kFestivalFrom, and at kFestivalRelease lets paper lanterns rise into the sky (main.cpp).
constexpr int kFestivalEvery = 5;
constexpr float kFestivalFrom = 19.5f, kFestivalRelease = 22.f, kFestivalTo = 23.5f;
static inline bool isMidwinter(int day);
static inline bool isFestivalDay(int day) { return day % kFestivalEvery == kFestivalEvery - 2 && !isMidwinter(day); }
// 0: not soon, 1: tomorrow, 2: tonight (not yet), 3: now
static inline int festivalPhase(int day, float hour) {
  if (isFestivalDay(day)) return hour >= kFestivalFrom && hour < kFestivalTo ? 3 : hour < kFestivalFrom ? 2 : 0;
  return isFestivalDay(day + 1) ? 1 : 0;
}

// The year: four seasons of kSeasonDays days, from the first day of spring (day 0).
constexpr int kSeasonDays = 7, kYearDays = 4 * kSeasonDays;
enum { kSpring = 0, kSummer = 1, kAutumn = 2, kWinter = 3 };
static const char *kSeasonName[] = {"SPRING", "SUMMER", "AUTUMN", "WINTER"};
static inline int seasonOf(int day) { return (day % kYearDays + kYearDays) % kYearDays / kSeasonDays; }
// What grows wild when (forage.hpp): herbs all year, flowers in spring and summer,
// berries in summer and autumn, mushrooms in spring and autumn. Errands only ask for
// what will still be growing two days on.
static inline bool inSeason(int item, int day) {
  const int s = seasonOf(day);
  switch (item) {
    case kItemFlowers: return s == kSpring || s == kSummer;
    case kItemBerries: return s == kSummer || s == kAutumn;
    case kItemMushrooms: return s == kSpring || s == kAutumn;
    default: return true;
  }
}
// The work changes with the season (main.cpp re-sets each worker's job when it turns): the
// pose (character.hpp kWork...), what they're doing (said and given to the language model),
// what a friend is given. The farmer sows in spring, hoes in summer, brings in the harvest
// in autumn and in winter, with nothing to do in the field, splits logs at the woodpile; the
// keeper sweeps up the leaves in autumn and shovels snow in winter; the fisher fishes through
// the ice; the woodcutter stocks up in autumn.
static inline int jobPose(int jb, int season) {  // (character.hpp: 1 fish 2 hoe 3 chop 4 sweep 5 sow 6 harvest 7 shovel)
  switch (jb) {
    case kJobFisher: return 1;
    case kJobFarmer: return season == kSpring ? 5 : season == kAutumn ? 6 : season == kWinter ? 3 : 2;
    case kJobWoodcutter: return 3;
    case kJobKeeper: return season == kWinter ? 7 : 4;
    default: return 0;
  }
}
// What a worker carries home after the day's work (to their door), and to their market stall
// (character.hpp kCarry: 1 logs on the shoulder, 2 a basket of vegetables, 3 a string of fish, 4 a basket of bread).
static inline int jobLoad(int jb, int season, bool stall) {
  switch (jb) {
    case kJobFisher: return 3;
    case kJobFarmer: return stall ? 2 : season == kWinter ? 1 : season == kSpring ? 0 : 2;  // (sowing: nothing to take home yet)
    case kJobWoodcutter: return 1;
    case kJobKeeper: return stall ? 4 : 0;
    default: return 0;
  }
}
static inline const char *jobDoing(int jb, int season) {
  switch (jb) {
    case kJobFisher: return season == kWinter ? "fishing through the ice" : "fishing at the lake";
    case kJobFarmer: return season == kSpring ? "sowing the field" : season == kAutumn ? "bringing in the harvest" : season == kWinter ? "splitting logs for the fire" : "hoeing the field";
    case kJobWoodcutter: return season == kAutumn ? "chopping wood for the winter" : "chopping wood";
    case kJobKeeper: return season == kAutumn ? "sweeping up the leaves on the green" : season == kWinter ? "clearing the snow off the green" : "sweeping the green";
    default: return "";
  }
}
static inline int jobProduct(int jb, int season) { return jb == kJobFarmer && season == kWinter ? kItemFirewood : kJobProduct[jb]; }
static inline bool inSeasonAhead(int item, int day) { return inSeason(item, day) && inSeason(item, day + 2); }
static inline bool recipeInSeason(const Recipe &r, int day) {
  for (int k = 0; k < 3; ++k) if (r.in[k] >= 0 && !inSeasonAhead(r.in[k], day)) return false;
  return true;
}
// The harvest feast: autumn's last day, round midday on the green. Tables by the fire,
// the whole village there; bring a dish of your own to share.
constexpr float kFeastFrom = 12.f, kFeastTo = 16.f;
constexpr int kFriendFeast = 4;  // a dish shared at the feast: this much with everyone
static inline bool isFeastDay(int day) { return day % kYearDays == 3 * kSeasonDays - 1; }
// 0: not soon, 1: tomorrow, 2: today (not yet), 3: now
static inline int feastPhase(int day, float hour) {
  if (isFeastDay(day)) return hour >= kFeastFrom && hour < kFeastTo ? 3 : hour < kFeastFrom ? 2 : 0;
  return isFeastDay(day + 1) ? 1 : 0;
}
// Market day: every kMarketEvery days (days 5, 12, 19, 26), in the morning. The villages take turns
// to hold it (marketHost: every other one at home, the first, day 5, away). The workers of every village set out a
// stall on its green (main.cpp, scene.hpp shape 45), the far village's walking over for it with a
// few of their neighbours, and swap their goods for what you bring (Village::swap).
constexpr int kMarketEvery = 7, kMarketDayOf = 5, kStallStock = 4;
constexpr float kMarketFrom = 9.f, kMarketTo = 13.f, kStallFrom = 8.f;  // (from kStallFrom: setting out)
static inline bool isMarketDay(int day) { return day % kMarketEvery == kMarketDayOf; }
// 0: not soon, 1: tomorrow, 2: today (not yet), 3: now
static inline int marketPhase(int day, float hour) {
  if (isMarketDay(day)) return hour >= kMarketFrom && hour < kMarketTo ? 3 : hour < kMarketFrom ? 2 : 0;
  return isMarketDay(day + 1) ? 1 : 0;
}
static inline int marketHost(int day, int villages) {  // every other week the first village's; between, the others in turn (2 villages: by turns)
  const int w = day / kMarketEvery + 1;
  return villages < 2 || w % 2 == 0 ? 0 : 1 + (w / 2) % (villages - 1);
}
// What a worker sells: good k (0, 1; -1: none), by the season. The farmer's eggs (apples in autumn),
// the woodcutter's spoons, the keeper's bread and honey (jam in summer and autumn).
static inline int stallGood(int job, int season, int k) {
  switch (job) {
    case kJobFisher: return k == 0 ? kItemFish : -1;
    case kJobFarmer: return k == 0 ? kItemVegetables : season == kAutumn ? 5 : 2;
    case kJobWoodcutter: return k == 0 ? kItemFirewood : kItemCraft + 3;
    case kJobKeeper: return k == 0 ? 3 : season == kSummer || season == kAutumn ? 6 : 0;
    default: return -1;
  }
}
// How the stall shows them (scene.hpp shape 45's goods): 1 fish, 2 vegetables, 3 firewood, 4 baking.
static inline int stallLook(int job) { return job == kJobFisher ? 1 : job == kJobFarmer ? 2 : job == kJobWoodcutter ? 3 : job == kJobKeeper ? 4 : 0; }
// Your garden (main.cpp places the beds beside your house; they're yours with it). Each
// season has its crop (winter: none). Plant with E, water once a day (rain does it for you);
// ripe after kGardenGrow watered days, harvested for kGardenYield. A crop still growing when
// its season ends withers. Home-grown vegetables cook like the farmer's.
constexpr int kGardenBeds = 3, kGardenGrow = 3, kGardenYield = 3;
static inline int gardenCrop(int day) {
  switch (seasonOf(day)) { case kSpring: return kItemCarrots; case kSummer: return kItemTomatoes; case kAutumn: return kItemPumpkin; default: return -1; }
}
struct GardenBed {
  int crop = -1;      // what's growing (an item, kItemCarrots..), -1: nothing
  int grown = 0;      // watered days so far (ripe at kGardenGrow)
  int watered = -1;   // the day it was last watered
  bool ripe() const { return crop >= 0 && grown >= kGardenGrow; }
};
enum { kGardenPlanted, kGardenWatered, kGardenHarvested, kGardenAlready, kGardenWinter, kGardenFull };
static const char *kGrownPlural[] = {"carrots", "tomatoes", "pumpkins"};  // kItemCarrots..kItemPumpkin

// Fishing (main.cpp runs it): the fisher gives you their old rod once you're friendly; E facing
// the water casts (in winter, through a hole in the ice); after a wait the float dips, and E
// within kBiteWindow s lands a fish, now and then a big one (two). Missed: it got away, wait on.
constexpr float kCastTime = 0.7f, kBiteWindow = 1.0f;
constexpr int kBigFishOdds = 8;       // one in this many is a big one
constexpr int kBigFishOddsJetty = 4;  // out from a jetty, over deeper water
// Seconds till a bite (h: a hash for this cast): 6-20 s, shorter at dawn and dusk and in rain.
static inline float fishWait(uint32_t h, float hour, bool rain) {
  const float u = float(h & 0xffffu) / 65535.f;
  const bool dusk = (hour >= 5.f && hour < 8.f) || (hour >= 17.f && hour < 20.f);
  return (6.f + 14.f * u * u) * (dusk ? 0.6f : 1.f) * (rain ? 0.7f : 1.f);
}

// Midwinter night: winter's middle day, from dusk round the fire on the green under the
// lanterns (they stay up), and every villager you greet gives you a little present.
constexpr float kMidwinterFrom = 17.f, kMidwinterTo = 22.f;
static inline bool isMidwinter(int day) { return day % kYearDays == 3 * kSeasonDays + 3; }
// 0: not soon, 1: tomorrow, 2: tonight (not yet), 3: now
static inline int midwinterPhase(int day, float hour) {
  if (isMidwinter(day)) return hour >= kMidwinterFrom && hour < kMidwinterTo ? 3 : hour < kMidwinterFrom ? 2 : 0;
  return isMidwinter(day + 1) ? 1 : 0;
}

// How the island looks at year phase ph (0..4: spring .. winter, fractional within each),
// for the shaders (SkyState): a few tints rather than the calendar.
struct SeasonLook { float fresh, dry, turn, wither, snow, bloom; };
static inline SeasonLook seasonLook(float ph) {
  auto ss = [](float a, float b, float x) { float t = std::min(std::max((x - a) / (b - a), 0.f), 1.f); return t * t * (3.f - 2.f * t); };
  const float back = ss(3.82f, 4.f, ph);  // the last hours of winter: spring returns
  SeasonLook l;
  l.fresh = std::max(1.f - ss(0.6f, 1.2f, ph), back);              // spring: bright young green
  l.dry = ss(1.3f, 1.9f, ph) * (1.f - back);                      // late summer on: straw-colored grass
  l.turn = 0.11f + 0.84f * ss(1.95f, 2.6f, ph) * (1.f - back);    // share of broadleaf trees turned (a few already in summer)
  if (ph < 1.f) l.turn *= ss(0.5f, 1.f, ph);                      // (none in spring)
  l.wither = ss(2.75f, 3.15f, ph) * (1.f - back);                 // turned leaves gone brown
  l.snow = ss(3.f, 3.15f, ph) * (1.f - ss(3.72f, 3.95f, ph));     // winter: snow lies, then thaws
  // flowers: most in spring, fewer in summer, the last in early autumn, none in winter
  l.bloom = ph < 1.5f ? 1.3f - 0.4f * ss(0.5f, 1.5f, ph) : ph < 2.5f ? 0.9f * (1.f - ss(1.6f, 2.4f, ph)) : 1.3f * ss(3.85f, 4.f, ph);
  return l;
}

// What the world looks like to the village this moment.
// Villagers' stories: three chapters each, a day apart, offered once you're FRIENDLY. Each
// chapter is an errand (so the compass, the HUD line and reminders work as for any other);
// the last leaves something in the world (main.cpp: the fisher's boat on the lake, the farmer's
// scarecrow by the crops, a bench by the fire on the green, flowers at an old villager's door,
// the woodcutter's signpost by the path, its arms pointing to the island's places). The
// woodcutter also helps in two of the others. A chapter the village can't do
// (no woodcutter for firewood, no fire to cook on, no places) is skipped.
// A second story (kStoryFirsts + their first's kind) follows once they're a FRIEND, a few days
// after the first ends: a jetty for the boat, bees by the crops, a well on the green, a bird
// table by the old villager's door, a carved bear by the woodpile.
enum { kStoryBoat = 0, kStoryScarecrow = 1, kStoryBench = 2, kStoryFriends = 3, kStorySignpost = 4, kStoryFirsts = 5,
       kStoryJetty = 5, kStoryHive = 6, kStoryWell = 7, kStoryBirds = 8, kStoryBear = 9,
       kStoryCrush = 10,  // the matchmaker's (not a job's): a villager's sweetheart, asked out with your help
       kStoryKinds = 11 };
constexpr int kStoryChapters = 3, kFriendStory = 10;  // (the last chapter: this much more friendship)
constexpr int kStoryRest = 2;  // days between the end of the first story and the offer of the second
struct StoryStep {
  int kind;                 // kErrBring, kErrAsk, kErrMeal, kErrVisit or kErrDeliver (a letter)
  int item, count;          // bring: what and how many; meal: the dish
  bool woodcutter;          // ask: ask the woodcutter (else someone else)
  const char *thing;        // ask: what they hand over
  const char *offer, *reminder, *reply, *thanks;  // {G} the giver, {T} the one to ask, {P} the place
};
static const char *kStoryTitle[] = {"a boat of my own", "the scarecrow", "a bench by the fire", "old friends", "the signpost",
                                   "a jetty for the boat", "the bees", "a well on the green", "the bird table", "the carved bear",
                                   "a secret"};
static const StoryStep kStory[kStoryKinds][kStoryChapters] = {
    {{kErrBring, kItemFirewood, 2, false, "",
      "Can I tell you something? I've always wanted a little boat. The fish bite better out in the middle. Could you bring me 2 bundles of firewood? I'll pick out planks.",
      "Any luck with the wood? 2 bundles of firewood and I can start on the hull.", "",
      "Good straight grain, these. That's the keel and the ribs! Come back tomorrow and see."},
     {kErrAsk, 0, 0, true, "pine tar",
      "The hull's taking shape! But a boat leaks without tar. {T} keeps pine tar from the trees. Would you ask them for some?",
      "Did {T} have any pine tar? She'll leak like a basket without it.",
      "Pine tar for {G}'s boat? Ha, so it's really happening! Here you are. Mind, it's sticky.",
      "Pine tar! That'll keep her dry. A day for it to set, and she's ready."},
     {kErrMeal, kItemDish + 2, 0, false, "",
      "She's finished! A crew always shares a meal before the first sail. Would you cook us a grilled fish on the village fire?",
      "That grilled fish! A fish and some herbs, cooked on the village fire. Then we launch her.", "",
      "To the boat! Look out on the water: there she is. I've named her after you, you know. Thank you, friend."}},
    {{kErrBring, kItemFirewood, 2, false, "",
      "The crows are at my seedlings again. I'm going to build a scarecrow! Could you bring me 2 bundles of firewood for the frame?",
      "2 bundles of firewood for the scarecrow's frame, if you can. The crows are laughing at me.", "",
      "Perfect. Arms, legs and a backbone! Come by tomorrow and meet him."},
     {kErrAsk, 0, 0, false, "old straw hat",
      "He's standing, but he looks a bit bare. {T} has an old straw hat they never wear. Would you ask them for it?",
      "Did {T} give you that old straw hat? He can't scare anything bareheaded.",
      "My old straw hat, for a scarecrow? Well, it's seen better days. Take it, and tell {G} the crows can have it!",
      "A hat! Now he looks the part. One more thing, tomorrow."},
     {kErrBring, kItemFlowers, 2, false, "",
      "He needs a buttonhole, or he's no proper gentleman. Would you bring me 2 bunches of wildflowers?",
      "2 bunches of wildflowers for his buttonhole. He's waiting.", "",
      "Meet Old Tom! Look at him out by the beds. Not a crow in sight. I couldn't have done it without you."}},
    {{kErrBring, kItemFirewood, 2, false, "",
      "Folks have nowhere to sit on the green of an evening. I'd love to build a bench by the fire. Could you bring me 2 bundles of firewood for the boards?",
      "2 bundles of firewood for the bench boards, when you can.", "",
      "Fine boards, these. Tomorrow I'll start on the legs."},
     {kErrAsk, 0, 0, true, "plane",
      "The boards are rough enough to give splinters. {T} has a plane to smooth them. Would you ask if I may borrow it?",
      "Did {T} lend you that plane? Nobody wants splinters on the green.",
      "My plane, for {G}'s bench? Of course. Tell them to keep the blade dry!",
      "Smooth as an egg! Nearly there now."},
     {kErrMeal, kItemDish + 1, 0, false, "",
      "It's ready to go out on the green! The first sit should come with something sweet. Would you bake a berry pie on the village fire?",
      "A berry pie for the bench's first sit: berries and some eggs, on the village fire.", "",
      "There it is, by the fire! Sit with me a moment. It's a good spot, isn't it? Thank you."}},
    {{kErrVisit, 0, 0, false, "",
      "When I was young, I'd walk out to {P} with my sweetheart every Sunday. I'm too old for the walk now. Would you go, and tell me if it's still as lovely?",
      "Have you been to {P} yet? I keep wondering if it's changed.", "",
      "Just as I remember it, then. Thank you. That does an old heart good."},
     {kErrBring, kItemFlowers, 3, false, "",
      "My sweetheart loved wildflowers. I'd like to plant some by my door, to remember. Would you bring me 3 bunches?",
      "3 bunches of wildflowers, for the bed by my door.", "",
      "Oh, they're lovely. They'll be in the ground by tonight."},
     {kErrDeliver, 1, 0, false, "",
      "{T} and I fell out years ago, over something so silly I can't even remember it. I've written to say sorry. Would you take them this letter?",
      "Did you give {T} my letter? I can't stop wondering what they'll say.",
      "A letter from {G}? After all these years... Tell them I'll come over today. I've missed them.", ""}},
    {{kErrVisit, 0, 0, false, "",
      "Travellers keep asking me the way. I'd like to carve a signpost for the green. Would you walk out to {P} first, to check the way?",
      "Have you been out to {P}? I want the signpost to point true.", "",
      "Still there, and still the same way round? Good. I'll start carving the arms tonight."},
     {kErrAsk, 0, 0, false, "pot of paint",
      "The arms are carved, but bare wood won't last a winter. {T} has paint left from their shutters. Would you ask them for it?",
      "Did {T} have that paint? The arms need a coat before the rain gets at them.",
      "My leftover paint, for {G}'s signpost? Take it, and welcome. Tell them I want my name on an arm!",
      "Lovely color. It'll want a day to dry, mind."},
     {kErrMeal, kItemDish + 3, 0, false, "",
      "It's up, and the paint's drying. A woodcutter can't sit still without a cup of something. Would you brew me herb tea on the village fire?",
      "A cup of herb tea while the paint dries: herbs and wildflowers, on the village fire.", "",
      "Just the thing. Go and see the signpost by the path: every arm points true. Thank you."}},
    // ---- second stories
    {{kErrBring, kItemFirewood, 3, false, "",
      "The boat's a joy, but I soak my boots every time I climb aboard. A little jetty would fix that. Could you bring me 3 bundles of firewood for the planks?",
      "3 bundles of firewood for the jetty planks, when you can. My boots will thank you.", "",
      "Fine planks. I'll sink the posts at first light."},
     {kErrAsk, 0, 0, false, "coil of rope",
      "The posts are in! I need rope to lash the cross-beams. {T} has a coil of rope in their shed. Would you ask them for it?",
      "Did {T} have that rope? The beams won't hold without lashing.",
      "Rope for {G}'s jetty? Take the whole coil. Tell them a good knot beats two nails!",
      "That'll hold, storm or no storm. Tomorrow we try her out."},
     {kErrMeal, kItemDish + 4, 0, false, "",
      "It's done! Let's sit on the end with our feet over the water and eat. Would you cook a vegetable stew on the village fire?",
      "A vegetable stew to eat on the jetty: vegetables and firewood, on the village fire.", "",
      "Look at that: the boat tied up snug at her own jetty. Dry boots at last! Thank you, friend."}},
    {{kErrBring, kItemFlowers, 3, false, "",
      "My beans set poorly this year. Not enough bees about. I'd like to keep a hive! Would you bring me 3 bunches of wildflowers to plant round it?",
      "3 bunches of wildflowers by the hive, so the bees feel at home.", "",
      "Lovely. Now the hive just needs some bees."},
     {kErrVisit, 0, 0, false, "",
      "They say there's a wild swarm out at {P}. Would you go and see if they're still there? I'll fetch them in a basket at dusk.",
      "Have you been out to {P}? Listen for the humming.", "",
      "Still humming away? I'll go out with my basket at dusk. Wish me luck!"},
     {kErrAsk, 0, 0, false, "honey jars",
      "They've settled in! Come summer's end there'll be honey. {T} has some empty jars put by. Would you ask them for a few?",
      "Did {T} give you those jars? The bees are busy already.",
      "Jars for {G}'s honey? Take them, and tell them I want one back full!",
      "Jars at the ready. Go and look by the beds: hear them humming? The first jar's yours."}},
    {{kErrVisit, 0, 0, false, "",
      "Folk carry every drop up from the lake. I'd like to dig a well by the green. The best stones are out at {P}. Would you go and see if there are enough?",
      "Have you been out to {P} for me? I need to know about those stones.", "",
      "Plenty of good flat stones? Then I start digging tomorrow."},
     {kErrAsk, 0, 0, true, "bucket",
      "The wall's up and the water's coming in sweet. Now it wants a bucket. {T} makes a stout one. Would you ask them for one?",
      "Did {T} have a bucket for the well? A well's no use without one.",
      "A bucket for {G}'s well? Here, with a good rope on it. Watertight, mind: I made it myself!",
      "Down it goes... and up it comes, full! One more day."},
     {kErrMeal, kItemDish + 3, 0, false, "",
      "Clear, cold water, right on the green! Let's drink to it. Would you brew us herb tea with the first bucketful, on the village fire?",
      "Herb tea from the new well: herbs and wildflowers, on the village fire.", "",
      "Go and draw a bucket from the well on the green. The first one's yours. Thank you."}},
    {{kErrBring, kItemFirewood, 2, false, "",
      "I sit out every morning now, watching the birds. I'd love a bird table by my door. Could you bring me 2 bundles of firewood?",
      "2 bundles of firewood for the bird table, dear.", "",
      "Lovely wood. I'll have it built by tomorrow."},
     {kErrBring, kItemBerries, 2, false, "",
      "It's up, but the birds don't know it's there yet. Would you bring me 2 handfuls of berries to tempt them?",
      "2 handfuls of berries for the bird table. They'll come, I'm sure of it.", "",
      "Berries on the table. Now we wait and see."},
     {kErrAsk, 0, 0, false, "bag of seed",
      "A blackbird came for the berries! They'll want seed when the cold comes. {T} keeps seed for the hens. Would you ask them for a little?",
      "Did {T} spare some seed? My blackbird's waiting.",
      "Seed for {G}'s birds? Here's a good scoop. Tell them I'll come and watch too!",
      "Look at them on the bird table, a robin and a finch already! Thank you, dear."}},
    {{kErrVisit, 0, 0, false, "",
      "My grandfather swore a bear lived out by {P} when he was a boy. I've a mind to carve one from an old stump. Would you go and see if there's any sign of it?",
      "Been out to {P} yet? Any sign of that old bear?", "",
      "Not a hair of it? Just as well! I'll carve him from Grandad's stories, then."},
     {kErrAsk, 0, 0, false, "sharp chisel",
      "He's roughed out, but my big chisel's gone blunt. {T} has a fine one. Would you ask if I may borrow it?",
      "Did {T} lend you that chisel? I can't do his face with mine.",
      "My good chisel, for {G}'s bear? Of course. Tell them to bring it back sharp!",
      "Ah, that bites the wood sweetly. Ears and nose tomorrow."},
     {kErrMeal, kItemDish + 2, 0, false, "",
      "He's finished, and every bear deserves a fish! So does a hungry carver. Would you grill one on the village fire?",
      "A grilled fish for me and my bear: a fish and some herbs, on the village fire.", "",
      "Go and meet him by the woodpile, sitting up and keeping watch. Thank you, friend."}},
    // a secret ({T} the one they're sweet on, {P} what {T} likes): find out, bring it if it grows wild
    // (else they've one put by: the chapter's skipped), carry the note; then the evening by the fire
    {{kErrAsk, 0, 0, false, "answer",
      "Can I tell you a secret? It's {T}. I can't get them out of my head. What do they like, I wonder? Would you find out? Don't say it's for me!",
      "Have you found out what {T} likes yet? Not a word about me, mind.",
      "What do I like? Oh, {P}, every time. Why do you ask? ...All right, keep your secrets.",
      "Oh, {P}! Of course. I should have guessed. Thank you. Now, what to do next..."},
     {kErrBring, 0, 2, false, "",
      "Some {P} for {T}... Would you bring me 2 bunches? Picked fresh. Then I'll have something to give them.",
      "2 bunches of {P}, picked fresh, for {T}. When you can.", "",
      "They're perfect. Now I just have to find the nerve."},
     {kErrDeliver, 1, 0, false, "",
      "I've written {T} a note. It asks them to meet me by the fire this evening. Would you take it to them? My hands are shaking too much.",
      "Did you give {T} my note? Oh, I can't bear it.",
      "A note? From {G}? ...By the fire, this evening. Oh! Tell them I'll be there.", ""}}};
static inline std::string storyText(const char *t, const char *g, const char *o, const std::string &p) {
  std::string s = t;
  for (auto [k, v] : {std::pair<const char *, std::string>{"{G}", g ? g : ""}, {"{T}", o ? o : ""}, {"{P}", p}})
    for (size_t at; (at = s.find(k)) != std::string::npos;) s.replace(at, 3, v);
  return s;
}

// Reputation (relationships round 3, stage 2): what each village says of you, from what you do
enum { kRepKind, kRepCharm, kRepHeart, kRepTrouble, kRepWork, kRepMagic, kRepBrave, kRepGossip, kRepTrust, kRepKinds };
[[maybe_unused]] static const char *kRepWord[kRepKinds][3] = {  // a bit, known for it, famous for it
    {"kind", "known for your kindness", "the kindest soul around"},
    {"a bit of a flirt", "a charmer", "a terrible flirt"},
    {"fickle in love", "a heartbreaker", "a famous heartbreaker"},
    {"a little cheeky", "a troublemaker", "a menace"},
    {"handy", "a hard worker", "the hardest worker around"},
    {"dabbling in magic", "the local witch", "a great witch"},
    {"handy with a bow", "brave", "a hero"},
    {"a bit of a gossip", "a gossip", "a terrible gossip"},
    {"discreet", "trustworthy", "as good as your word"}};
static inline bool repBad(int k) { return k == kRepTrouble || k == kRepHeart || k == kRepGossip; }
// Secrets villagers confide in you (relationships round 3, stage 3): what, about whom
enum { kSecBlame, kSecAdmire, kSecCooking, kSecLeave, kSecDark, kSecSong, kSecKinds };
// state: 0 kept, 1 you let it slip (to told; not found out yet), 2 found out, 3 kept a week (thanked), 4 they're going to tell (toldDay),
// 5 they told (told: 1 it went well); news: they've something to tell you about it
struct Secret { int who = -1, kind = 0, about = -1, day = 0, state = 0, told = -1, toldDay = -1; bool news = false; };
struct Cover { int who = -1, from = -1, day = 0, state = 0; bool news = false; };  // you covered for who with from (state: 0 waiting, 1 found out, 2 got away with it)
// Notable deeds, talked about: whom (and a second), in which village, the day
enum { kDeedChild, kDeedWolves, kDeedPeace, kDeedHeart, kDeedPrank, kDeedWed, kDeedParty, kDeedKinds };
// The kinds of party you can throw (relationships round 3, stage 4): a dinner (the food counts most), a dance (the music),
// your birthday (guests bring presents), one for you and your partner (named for your anniversary when it's near)
enum { kPartyDinner = 0, kPartyDance, kPartyBirthday, kPartyCouple, kPartyKinds };
[[maybe_unused]] static const char *kPartyKindName[kPartyKinds] = {"A DINNER", "A DANCE", "YOUR BIRTHDAY", "A PARTY FOR YOU TWO"};
struct Deed { int kind = 0, day = 0, group = 0, who = -1, who2 = -1; };
struct VillageCtx {
  std::vector<const char *> names;   // villager names
  std::vector<float> ages;           // and ages (empty: all 40)
  std::vector<std::string> pois;     // point of interest names, as people say them ("Grey Crags")
  uint32_t discovered = 0;           // bit k: poi k found
  uint32_t alive = 0;                // bit k: orb k still out there
  int collected = 0, orbsLeft = 0;
  bool orbsOff = false;  // (this save: no orb hunt)
  uint32_t seed = 1;                 // varies the choices
  int swapped = -1;                  // the body swap spell: the villager wearing your looks (and you theirs), else -1
  // villagers you know near you (within 15 m, nearest first; not spirits), and which of them could come over now (nearFree);
  // a gathering on (lantern night, the feast, midwinter, your party, a wedding)
  std::vector<int> nearYou; std::vector<char> nearFree; bool gathering = false;
  bool youWoman = false;  // (your child's first word: Mama or Papa)
  int kidGame = kKidGameNone; std::vector<int> kidGameKids;  // the children's game on now (main.cpp), and who's in it
  // what villagers see of you (reactLine): what's in your hands (wardrobe.hpp kUse, 0 nothing) and its name ("guitar"),
  // the unusual about you (bits: 1 horns, 2 wings, 4 a tail, 8 a mask), soaked from the lake
  int youCarry = 0; std::string youCarryName; int youOdd = 0; bool youWet = false;
  std::vector<float> poiX, poiZ;     // where the points of interest are (fetch; empty: no fetch errands)
  std::vector<float> npcX, npcZ;     // where the villagers are now (fetch: places near the giver first)
  float px = 0.f, pz = 0.f;          // the player
  std::function<bool(float x, float z)> clearSpot;  // room for an item there? (unset: anywhere)
  int day = 0;                       // days since the game started
  bool forage = false;               // things grow wild to be gathered (gather errands)
  std::vector<char> atWork;          // villager i is at work right now (empty: nobody)
  std::vector<char> atHome;          // villager i is at home at their table: 1 of an evening, 2 at breakfast (empty: nobody)
  bool cooking = false;              // there's a fire to cook at (meal needs), at fireX, fireZ
  bool byFire = false, byGarden = false;  // you're by a fire (or your stove), by your garden (cook together, tend the garden)
  float fireX = 0.f, fireZ = 0.f;
  bool home = false;                 // there's a house that can be the player's, at homeX, homeZ (its door)
  bool bridge = false;               // there's a bridge to be built (the village project; a `bridge` line)
  bool mill = false;                 // there's a place on the lake shore for the tinker's water mill
  bool shop = false;                 // there's room beside the tinker's house for their workshop
  bool pathLamps = false;            // there are spots along the footpaths for the tinker's lamp posts
  bool forge = false;                // there's room beside the tinker's workshop for a forge
  bool pump = false;                 // there's a spot on the first village's green for a pump
  // your pets (pet.hpp): the one with you near the villager (-1: none), its kind and name; strays still
  // about (bits by kind); for the goal: pets you've taken in, days fed, times played with, ever overjoyed
  int petNear = -1; std::string petName; int strays = 0;
  int petsYours = 0, petFedDays = 0, petPlays = 0, petJoy = 0;
  const Families *fam = nullptr;     // who's related (main.cpp builds it from the crowd; null: no families)
  float homeX = 0.f, homeZ = 0.f;
  int festival = 0;                  // lantern night (festivalPhase): 0 not soon, 1 tomorrow, 2 tonight, 3 now
  int feast = 0;                     // the harvest feast (feastPhase): 0 not soon, 1 tomorrow, 2 today, 3 now
  int midwinter = 0;                 // midwinter night (midwinterPhase): 0 not soon, 1 tomorrow, 2 tonight, 3 now
  std::vector<int> group;            // villager i's village (empty: all in one)
  std::vector<std::string> villages; // the villages' names (may be empty strings)
  int homeGroup = 0;                 // the village your house is in
  float hour = 12.f;                 // the time of day (moods)
  bool rain = false;                 // raining or snowing
  bool market = false;               // market day this morning (anywhere)
  std::vector<int> traits;           // villager i's nature (kTrait; empty: all cheerful)
  std::vector<char> women;           // villager i is a woman (the clone of them is too; empty: none)
  bool womanOf(int i) const { return i >= 0 && size_t(i) < women.size() && women[size_t(i)]; }
  int traitOf(int i) const { return size_t(i) < traits.size() ? traits[size_t(i)] : 0; }
  int groupOf(int i) const { return size_t(i) < group.size() ? group[size_t(i)] : 0; }
  std::vector<signed char> spirits;  // villager i is spirit k (kSpirits), else -1 (empty: none)
  int spiritOf(int i) const { return i >= 0 && size_t(i) < spirits.size() ? spirits[size_t(i)] : -1; }
  // the villagers of i's village (i among them), in order (not the spirits: they keep to their own places)
  std::vector<int> neighbours(int i) const {
    std::vector<int> v;
    for (int j = 0; j < int(names.size()); ++j) if (groupOf(j) == groupOf(i) && (spiritOf(j) < 0 || j == i)) v.push_back(j);
    return v;
  }
  // j's village as people in i's say it ("" if it's the same one, or has no name)
  std::string villageOf(int i, int j) const {
    const int g = groupOf(j);
    return g == groupOf(i) || size_t(g) >= villages.size() ? std::string() : villages[size_t(g)];
  }
};

// Title case for names shown in capitals ("GREY CRAGS" -> "Grey Crags").
static inline std::string titleCase(const std::string &s) {
  std::string o = s;
  for (size_t k = 0; k < o.size(); ++k)
    o[k] = (k == 0 || o[k - 1] == ' ') ? char(std::toupper((unsigned char)o[k])) : char(std::tolower((unsigned char)o[k]));
  return o;
}

// Children (Village::children). A child grows a year a season (kSeasonDays); under one they're carried
// by a parent (main.cpp), from one they're out and about as a villager of their own (npc).
constexpr int kYou = -2;  // a parent who is the player
struct Child {
  std::string name; int woman = 0; uint32_t seed = 0;  // seed: their looks (character.hpp childLook)
  int pa = -1, pb = -1;      // parents: villagers (or kYou)
  int group = 0, house = -1; // their village; their house (main.cpp's NpcHome index; -1: not set yet)
  int born = 0;              // the day they were born (before 0: before the game began)
  int island = 0;            // one of the island's own young (worked out at the start: not saved)
  int npc = -1;              // their villager index once they walk (main.cpp; not saved)
  // yours (saved): what you've taught them (kKidSkill), milestones told (kFirst bits), care given as a baby (held)
  int skill[kKidSkills] = {}; int firsts = 0; int care = 0;
  int after = 0, eyes = -1, hair = -1, lean = -1;  // shaped at the lab before birth (saved): who they take after, eye and hair colour, nature (kShape*)
  int crush = -1, crushState = 0, crushDay = -1;  // yours, a teen: their first crush (villager), how it's going (kCrush), since (saved)
  int taughtDay = -1, toldDay = -1, praiseDay = -1, praiseN = 0, holdDay = -1, playDay = -1, crushAsked = -1;  // (today's: not saved)
};
enum { kFirstWord = 1, kFirstSteps = 2, kFirstNature = 4, kFirstCalling = 8, kFirstAdopted = 16, kFirstClone = 32, kFirstLab = 64 };  // (lab: yours alone, made with the lab's help and a donor's pattern)  // (a clone: grown in the lab from a hair, yours alone: Village::clones)  // (adopted: came over the water, already walking)
struct Adopting { int a = -1, due = 0, age = 6; };  // a child coming to you and your partner a, on day due, age years old
// A child's nature (kTrait): often a parent's (a villager's: traitA, traitB; -1 for you, who have none to give),
// else their own. Born on the island (Child::island) keep the hashed one they always had.
static inline int childNature(const Child &k, int traitA, int traitB) {
  if (k.lean >= 0 && k.lean < 10) return k.lean;  // (the lab's leaning)
  const uint32_t h = talkHash(k.seed * 0x2C1B3C6Du + 77u);
  const int r = int(h % 10u);
  if (r < 4 && traitA >= 0) return traitA;
  if (r < 7 && traitB >= 0) return traitB;
  return int((h >> 8) % 10u);
}
// Newcomers (Village::newcomers): one or two people who come over the water to live in a house that has
// stood empty (main.cpp settleHomes); partner: the other's index in newcomers (-1: alone); npc: their
// villager index once here (main.cpp; not saved). A grown child moving into a house of their own: HomeMove.
struct Newcomer { std::string name, surname; int woman = 0; uint32_t seed = 0; float age = 30.f; int group = 0, house = -1, day = 0, partner = -1, npc = -1; };
struct HomeMove { int i = -1, house = -1, day = 0; };
static const char *kNewNames[2][12] = {{"Ole", "Edvin", "Birger", "Folke", "Holger", "Ture", "Valter", "Elof", "Sten", "Alvar", "Gunnar", "Knut"},
                                       {"Ylva", "Frida", "Sigrid", "Thea", "Ronja", "Linnea", "Elsie", "Juni", "Maja", "Stina", "Hilde", "Wilma"}};
static const char *kNewSurnames[12] = {"Rook", "Quill", "Fenn", "Calder", "Merrow", "Ashdown", "Sedge", "Hallam", "Corrie", "Bramwell", "Tennant", "Lisle"};
// The lab (main.cpp Lab, scene.hpp shape 71): science and magic side by side, out past the first village. Run by
// three people grown in a lab themselves, flawless to look at (main.cpp labLook): ordinary villagers otherwise (friends,
// sweethearts), working at it by day. They join the day the lab is first seen (Village::labJoin, saved).
constexpr int kLabStaff = 3;
// A hair for the lab (Village::samples): whose, the day, taken without asking, found out since, shown to the lab's staff
struct Sample { int who = -1, day = 0, secret = 0, found = 0, shown = 0; };
struct Scandal { int who = -1, day = 0; };  // a hair taken without asking came out (Village::scandals)
// A clone growing in the lab's middle tank (Village::cloning): whose hair, grown (1) or a baby (0), begun, ready on the morning of
// due; the hair was taken without asking (secret: 1 not found out yet, 2 found out already). At most one at once.
struct Cloning { int who = -1, adult = 0, start = 0, due = 0, secret = 0, n = 1; };  // (n: how many at once, 1..kCloneMax)
constexpr int kCloneMax = 4;
// A clone made (Village::clones): of whom, their looks seed (the child's or the newcomer's: how they're found), grown or a baby,
// secret as above, met (bits: 1 the original has reacted, 2 the grown one's first words), the day
struct CloneMade { int of = -1; uint32_t seed = 0; int adult = 0, secret = 0, met = 0, day = 0; };
constexpr int kCloneBabyDays = 3, kCloneAdultDays = 1;
// what it takes (creative: nothing): a baby, 2 iron ore and 2 herbs; grown, 3 ore and a pearl, and all your power at once
static const int kCloneCost[2][2][2] = {{{kItemOre, 2}, {kItemHerbs, 2}}, {{kItemOre, 3}, {kItemPearl, 1}}};
static const char *kLabFirst[kLabStaff] = {"Seraphine", "Lucien", "Aurelia"};
static const char *kLabSurname[kLabStaff] = {"Vale", "Ardent", "Lumen"};
static const int kLabWoman[kLabStaff] = {1, 0, 1};
static const char *kLabRole[kLabStaff] = {"the lab's director", "the lab's geneticist", "the lab's biomancer"};
// A baby on the way to a and b (b may be kYou), told on day told, born on day due. Carried (Village::carrierOf: the woman of
// the two; a clone: a, who offered, a villager or kYou) it shows and wants looking after: care given (a craved food, rest, a
// check-up: an easier birth), today's craving (an item, the day), the day she last rested, a check-up had, the baby's sex once
// a check-up has told it (-1 not yet), said today (pregLine's day); a clone carried instead of grown in the tank: whose hair, and
// taken without asking (as Cloning::secret). Saved: expect.
// The lab's choices (THE LAB'S BABY CARE, for a baby of yours): n babies (1..kCloneMax), sexPick (kSexChance, all girls, all boys,
// one of each), pace (0 as nature, 1 quicker, 2 slower), eased (no sickness, cravings or slow tired steps), show (the belly: 0 as
// it comes, 1 a little, 2 not at all)
struct Expecting { int a = -1, b = -1, told = 0, due = 0; int care = 0, crave = -1, craveDay = -1, restDay = -1, checkup = 0, woman = -1, saidDay = -1, cloneOf = -1, cloneSecret = 0;
                   int n = 1, sexPick = 0, pace = 0, eased = 0, show = 0;
                   int bearer = -3;
                   int after = 0, eyes = -1, hair = -1, lean = -1; };  // (shaped: 0 like both, 1 like you, 2 like the other parent or the donor; colours kShapeEyes/kShapeHair; a nature, kTrait)
// The lab's shaping (stage 3): colours to choose (r, g, b) and natures to lean towards
constexpr int kShapeEyeN = 7, kShapeHairN = 10, kShapeLeanN = 8;
static const char *kShapeEyeName[kShapeEyeN] = {"BROWN", "HAZEL", "GREEN", "BLUE", "GREY", "AMBER", "VIOLET"};
static const float kShapeEye[kShapeEyeN][3] = {{0.25f, 0.13f, 0.05f}, {0.40f, 0.30f, 0.12f}, {0.15f, 0.42f, 0.20f}, {0.12f, 0.32f, 0.65f},
                                               {0.45f, 0.50f, 0.55f}, {0.70f, 0.45f, 0.08f}, {0.45f, 0.20f, 0.65f}};
static const char *kShapeHairName[kShapeHairN] = {"BLACK", "DARK BROWN", "CHESTNUT", "AUBURN", "RED", "GOLDEN", "PLATINUM", "SILVER", "MIDNIGHT BLUE", "ROSE PINK"};
static const float kShapeHair[kShapeHairN][3] = {{0.03f, 0.03f, 0.03f}, {0.12f, 0.07f, 0.04f}, {0.30f, 0.16f, 0.07f}, {0.45f, 0.15f, 0.06f}, {0.65f, 0.18f, 0.06f},
                                                 {0.75f, 0.55f, 0.25f}, {0.88f, 0.85f, 0.78f}, {0.70f, 0.72f, 0.76f}, {0.08f, 0.12f, 0.35f}, {0.85f, 0.45f, 0.60f}};
static const int kShapeLean[kShapeLeanN] = {kTraitCheerful, kTraitWarm, kTraitCurious, kTraitPractical, kTraitDreamy, kTraitJoker, kTraitWise, kTraitShy};
static const char *kShapeLeanName[kShapeLeanN] = {"CHEERFUL", "WARM AND CARING", "CURIOUS", "PRACTICAL", "A DREAMER", "A JOKER", "WISE", "GENTLE AND SHY"};  // (who carries, as the lab arranged: kYou, a villager, -1 the lab's tank; -3 as nature: Village::carrierOf)
enum { kSexChance = 0, kSexGirls, kSexBoys, kSexMixed };
constexpr int kCarryDays = 6;  // (carried: a day longer than a baby that just arrives)
static const int kCravings[6] = {kItemBerries, kItemFish, kItemMushrooms, kItemTomatoes, kItemCarrots, kItemFlour};
static const char *kCravingWord[6] = {"berries", "fish", "mushrooms", "tomatoes", "carrots", "warm bread - well, flour to make it"};
static inline float childAgeAt(const Child &k, int day, float hour) { return (float(day - k.born) + hour / 24.f) / float(kSeasonDays); }
static inline int childWalkDay(const Child &k) { return k.born + kSeasonDays; }  // (one year old)
static const char *kBabyNames[2][10] = {{"Otto", "Nils", "Finn", "Rune", "Linus", "Teo", "Vide", "Bo", "Moss", "Arvid"},   // boys
                                        {"Lily", "Freya", "Elsa", "Ivy", "Astrid", "Saga", "Mira", "Alva", "Ebba", "Wren"}};  // girls
constexpr int kBabyNameCount = 10;
// The island's own young at the start: the children of couples in their twenties to forties, living with them,
// then of some who are bringing one up alone (fam: the grown villagers' families; ages, houses, groups,
// names: theirs). At most kIslandKids.
constexpr int kIslandKids = 5;
static inline std::vector<Child> islandChildren(uint32_t seed, const Families &fam, const std::vector<float> &ages, const std::vector<int> &houses,
                                                const std::vector<int> &groups, const std::vector<std::string> &names) {
  std::vector<Child> out;
  std::vector<std::string> used(names);
  const int n = std::min({fam.n, int(ages.size()), int(houses.size())});
  std::vector<std::pair<int, int>> who;  // couples first, then one parent alone (b -1), in a hashed order
  for (int a = 0; a < n; ++a) {
    const int b = fam.partner[size_t(a)];
    if (b > a && b < n && houses[size_t(a)] >= 0 && houses[size_t(a)] == houses[size_t(b)]) who.push_back({a, b});
  }
  std::vector<int> alone;
  for (int a = 0; a < n; ++a) if (fam.partner[size_t(a)] < 0 && houses[size_t(a)] >= 0) alone.push_back(a);
  std::sort(alone.begin(), alone.end(), [&](int x, int y) { return talkHash(seed * 0x9E37u + uint32_t(x)) < talkHash(seed * 0x9E37u + uint32_t(y)); });
  for (int a : alone) who.push_back({a, -1});
  for (const auto &[a, b] : who) {
    if (int(out.size()) >= kIslandKids) break;
    const float young = b >= 0 ? std::min(ages[size_t(a)], ages[size_t(b)]) : ages[size_t(a)];
    if (young < 24.f || young > 46.f) continue;
    const uint32_t h = talkHash(seed * 0x2F6B1D3Bu + uint32_t(a) * 7919u + uint32_t(b + 1) * 104729u);
    int many = b >= 0 ? int((h & 7u) < 2u ? 0u : (h & 7u) < 6u ? 1u : 2u) : int((h & 7u) < 4u ? 0u : (h & 7u) < 7u ? 1u : 2u);
    float top = std::min(13.f, young - 21.f), last = -10.f;
    for (int k = 0; k < many && int(out.size()) < kIslandKids && top >= 1.f; ++k) {
      const uint32_t g = talkHash(h + uint32_t(k) * 0x9E3779B9u);
      float age = 1.f + float(g % 1000u) / 1000.f * (top - 1.f);
      if (std::fabs(age - last) < 2.f) age = std::max(1.f, last - 2.5f);
      if (std::fabs(age - last) < 2.f) continue;
      last = age;
      Child c; c.pa = a; c.pb = b; c.group = size_t(a) < groups.size() ? groups[size_t(a)] : 0; c.house = houses[size_t(a)];
      c.seed = g * 2654435761u + 0x51u; c.woman = int((g >> 11) & 1u); c.island = 1;
      c.born = -int(age * float(kSeasonDays)) - 1;
      for (int t = 0; t < kBabyNameCount; ++t) {
        const char *nm = kBabyNames[c.woman][(g + uint32_t(t) * 7u) % uint32_t(kBabyNameCount)];
        if (std::find(used.begin(), used.end(), nm) == used.end()) { c.name = nm; break; }
      }
      if (c.name.empty()) continue;
      used.push_back(c.name);
      out.push_back(c);
    }
  }
  return out;
}

struct Village {
  Errand errand;
  std::vector<Errand> queued;  // errands waiting (the one you're on is `errand`; errandCount, focus)
  std::vector<NpcMemory> mem;
  int favors = 0;
  // the latest news: an errand done (its copy) and an id that grows
  Errand news; int newsId = 0;
  std::vector<NpcNeed> needs;  // per villager
  int needDay = -1;            // the last day needs were rolled
  int meetA = -1, meetB = -1, meetDay = -1;  // a friend (A) visiting a villager (B) that day
  std::vector<int> bag = std::vector<int>(kItemKinds, 0);  // what the player carries: a count per item kind
  int feastShared = -1;    // the day the player last brought a dish to the harvest feast (not saved)
  int brewed = 0, charmsUsed = 0;  // hedge magic: brews made, charms used
  int power = kPowerMax, powerDay = -1, casts = 0;  // spells: power left, the day it last came back, spells cast
  // this save's options (the settings menu): no wolf attacks; magic without limit (spells and enchanting cost no power)
  bool noWolves = false, freeMagic = false;
  bool socAlwaysGood = false;  // (tests: PVC_SOCGOOD, every social act lands)
  // villagers bring you their lives (relations stage 2): a supper (dinnerKind 0) or birthday party (1) you said yes to,
  // whose and which day; your birthday (a day of the year; lifeNewDay picks one); your best friend, since; the
  // children you're godparent to (children's indices); morning news (your birthday); a birthday present just
  // given you (main.cpp shows it); tests: propose asks this kAsk when it can (PVC_LIFEASK)
  int dinnerWho = -1, dinnerDay = -1, dinnerKind = 0, myBirthday = -1, bestFriend = -1, bestDay = -1;  // (dinnerKind 2: their dance, 3: their dinner party)
  mutable int hostKind = 2;  // the party villager they're asking you to (kAskHost): 2 a dance, 3 a dinner
  std::vector<int> godchildren;
  std::vector<std::string> lifeNews;
  int lifeGift = -1, lifeGiftFrom = -1, forceAsk = -1;
  int youAns[kQGlobal] = {-1, -1, -1, -1, -1}, youAnsBy[kQGlobal] = {-1, -1, -1, -1, -1};  // your answers to their questions (kQOpt), and who asked (saved: youans)
  std::string labToast;  // (a baby begun with the lab's help: main.cpp says it, once)
  int labWith = 0, labBearer = -3, labPage = 0;  // (labPage: the care choices' page, 1 shaping the baby; not saved)  // the lab's help having a baby, being chosen: 0 with your sweetheart, 1 on your own; who'd carry (not saved)
  int socCount = 1;  // a clone: how many at once (main.cpp asks; 1..kCloneMax, back to 1 after)
  int socTopic = -1;  // a compliment or tease on this (kTopic; main.cpp sets it for the next social; -1: none)
  int forceQ = -1;    // (tests: PVC_QUESTION, the question asked next)
  int groupPick = -1; // (a speech: which, kSpeech; social sets it)
  int joinI = -1, joinJ = -1, joinTopic = 0, joinedOn = -1;  // two chatting whom you joined (kAskJoin), and what about (kJoinTopic; not saved)
  int introDay = -1, speechDay = -1;          // the last day you introduced anyone, said a few words to a gathering (not saved)
  // bonds (stage 3): your housemate, since; your teacher in each trade (kJob; -1 none) and the lessons learned;
  // your best friend's next present (the day; not saved); rolls for your trade's bonus (not saved)
  int housemate = -1, housemateDay = -1, bestGiftDay = -1, skillRolls = 0;
  // deeper romance: the day "I love you" was first said (and by: 1 you, 2 them), the day you said it too soon; your last
  // note and their reply's morning; their last surprise; the day you renewed your vows; their letters to you (the
  // latest 12); the honeymoon greeting given (not saved)
  int loveSaid = -1, loveSaidBy = 0, loveTooSoon = -1, noteDay = -1, replyDue = -1, gestureDay = -1, vowsDay = -1, honeyTold = -1;
  struct Letter { int from = -1, day = 0; std::string text; };
  std::vector<Letter> letters;
  int mentor[kJobKinds] = {-1, -1, -1, -1, -1}, lessons[kJobKinds] = {};
  bool noDrama = false;  // ... and no drama: no rivals, no fights picked with you, no love rival, no one leaving you
  // ... and how you like to play (settings, stage 1): how long a day lasts in real minutes (main.cpp; 10, 20, 40, 60);
  // friendship pace (0 slow: half what you'd gain, 1 normal, 2 fast: double; Village::paceTick); how often villagers need
  // things or come to you (0 rarely, 1 normal, 2 often); romance (0 on, 1 not for you: nobody courts you or is courted
  // by you, 2 off: no new couples at all); no growth (no babies born in the village, no newcomers); no illness
  int dayMinutes = 20, friendPace = 1, askPace = 1, romanceOpt = 0;
  bool noGrowth = false, noIllness = false;
  // ... (settings, stage 2) creative: building, crafting, sewing and dyeing cost nothing, every recipe and invention is
  // known, the bag holds everything; no orb hunt (the orbs still glow, but no counter, errands or win); and the challenge
  // options: tools wear out (kGearLife days carried; mend at the workbench), inventions wear out (kPieceUses uses;
  // E mends), food spoils (shelfLife days in the bag, twice that in the chest), friends drift sooner and faster, and
  // wolves are bolder in winter (out from dusk, coming closer to the village and from further: main.cpp, creatures.hpp)
  bool creative = false, noOrbs = false, wearOut = false, spoilFood = false, fadeFast = false, boldWolves = false;
  // (settings: open play) allSupplies: every kind of thing in the bag, topped up to kSupplyN each frame (stockUp), room for
  // kBagCreative; allKnown: every spell, brew, enchantment and invention known, your magic awake (saved: openplay)
  bool allSupplies = false, allKnown = false;
  static constexpr int kSupplyN = 20;
  void stockUp() {
    if (!allSupplies) return;
    for (int k = 0; k < kItemKinds && size_t(k) < bag.size(); ++k) if (k != 1 && bag[size_t(k)] < kSupplyN) bag[size_t(k)] = kSupplyN;  // (not the letter: errands' own)
  }
  int gearHeld = 0;  // kGear: what you have on that helps, worn out or not (main.cpp sets it; gear = gearHeld minus the worn out)
  int gearWear[kGearKinds] = {};  // days each kind of gear has been carried (saved)
  int spoilBag[kItemKinds] = {}, spoilChest[kItemKinds] = {};  // days the food in the bag and the chest has kept (saved)
  int wornMask() const { int m = 0; if (wearOut) for (int k = 0; k < kGearKinds; ++k) if (gearWear[k] >= kGearLife) m |= 1 << k; return m; }
  // Tools and gear: a day's wear for each carried (the morning); what just wore out, for the news.
  void wearNewDay() {
    if (!wearOut) return;
    for (int k = 0; k < kGearKinds; ++k)
      if ((gearHeld >> k & 1) && gearWear[k] < kGearLife && ++gearWear[k] == kGearLife)
        dramaNews.push_back(caps(std::string("Your ") + kGearWord[k] + (kGearPlural[k] ? " are" : " is") + " worn out: mend " + (kGearPlural[k] ? "them" : "it") + " at your workbench"));
  }
  // Mend every worn-out tool at the workbench: 0 done, 1 nothing to mend, 2 not enough firewood (kMendWood each)
  int mendGear() {
    const int m = wornMask();
    if (!m) return 1;
    const int n = __builtin_popcount(unsigned(m));
    bag.resize(size_t(kItemKinds));
    if (!creative && bag[size_t(kItemFirewood)] < kMendWood * n) return 2;
    if (!creative) bag[size_t(kItemFirewood)] -= kMendWood * n;
    for (int k = 0; k < kGearKinds; ++k) if (m >> k & 1) gearWear[k] = 0;
    return 0;
  }
  std::string wornWords() const {  // "hammer and gloves"
    std::string t; const int m = wornMask(); const int n = __builtin_popcount(unsigned(m)); int i = 0;
    for (int k = 0; k < kGearKinds; ++k) if (m >> k & 1) { t += (i == 0 ? "" : i == n - 1 ? " and " : ", ") + std::string(kGearWord[k]); ++i; }
    return t;
  }
  bool pieceBroken(int i) const { return wearOut && i >= 0 && size_t(i) < pieces.size() && pieceInvention(pieces[size_t(i)].kind) && pieces[size_t(i)].used >= kPieceUses; }
  void pieceUse(int i) { if (wearOut && i >= 0 && size_t(i) < pieces.size()) ++pieces[size_t(i)].used; }
  int mendPiece(int i) {  // 0 mended, 2 not enough firewood
    bag.resize(size_t(kItemKinds));
    if (!creative && bag[size_t(kItemFirewood)] < kMendWood) return 2;
    if (!creative) bag[size_t(kItemFirewood)] -= kMendWood;
    pieces[size_t(i)].used = 0;
    return 0;
  }
  // Food going off (the morning): a stack past its shelf life loses half (rounded up), and keeps on from fresh.
  void spoilNewDay() {
    if (!spoilFood) return;
    bag.resize(size_t(kItemKinds)); chest.resize(size_t(kItemKinds));
    for (int box = 0; box < 2; ++box) {
      std::vector<int> &b = box ? chest : bag;
      int *age = box ? spoilChest : spoilBag;
      for (int it = 0; it < kItemKinds; ++it) {
        const int life = shelfLife(it) * (box ? 2 : 1);
        if (!life || b[size_t(it)] <= 0) { age[it] = 0; continue; }
        if (++age[it] < life) continue;
        const int lost = (b[size_t(it)] + 1) / 2;
        b[size_t(it)] -= lost; age[it] = 0;
        dramaNews.push_back(caps(std::to_string(lost) + " " + kErrandItems[it][lost == 1 ? 0 : 1] + (box ? " in your chest " : " in your bag ") + (lost == 1 ? "has" : "have") + " gone off"));
      }
    }
  }
  // Take up to want of item from the bag for a village project (what went in; creative: all of it, free)
  int projTake(int it, int want) {
    if (want <= 0) return 0;
    if (creative) return want;
    const int n = std::min(bag[size_t(it)], want);
    bag[size_t(it)] -= n;
    return n;
  }
  std::vector<int> paceSeen; std::vector<float> paceFrac;  // (paceTick: friendship as last seen, and the part of a point carried)
  // Friendship gained since the last call, scaled by the pace (losses as they are). main.cpp calls it every frame, so every
  // way of gaining friendship is covered without touching each one.
  void paceTick() {
    if (paceSeen.size() != mem.size()) { paceSeen.resize(mem.size(), 0); paceFrac.resize(mem.size(), 0.f); for (size_t i = 0; i < mem.size(); ++i) paceSeen[i] = mem[i].friendship; return; }
    const float mul = friendPace == 0 ? 0.5f : friendPace == 2 ? 2.f : 1.f;
    for (size_t i = 0; i < mem.size(); ++i) {
      const int d = mem[i].friendship - paceSeen[i];
      if (d > 0 && mul != 1.f) {
        const float add = float(d) * mul + paceFrac[i];
        const int a = int(std::floor(add));
        paceFrac[i] = add - float(a);
        mem[i].friendship = std::clamp(paceSeen[i] + a, 0, 100);
      }
      paceSeen[i] = mem[i].friendship;
    }
  }
  int loveRival = -1, loveRivalDay = -1, sweetLowDays = 0;  // the one courting your sweetheart too; days your partner's been unhappy (saved)
  std::vector<std::string> dramaNews;  // what happened overnight, for a note (main.cpp takes them)
  int gear = 0;      // kGear: what you have on that helps (main.cpp sets it each frame; not saved)
  int tended = 0;
  int hunted = 0, wolvesOff = 0, snatched = 0;  // animals you've hunted; times you drove wolves off; food they snatched from you    // the sick you've tended this session
  int cookN = 0;     // dishes cooked this session (an apron or a chef's hat: an extra one every other)
  int bagMax() const { return creative || allSupplies ? kBagCreative : gear & kGearBag ? kBagBig : kBagMax; }
  int spellCost(int k) const { return kSpellCost[k] - (gear & kGearSceptre && kSpellCost[k] > 1 ? 1 : 0); }  // (a sceptre: the dear ones cheaper)
  int spiritTrust[kSpirits] = {}, spiritNight[kSpirits] = {-9, -9, -9, -9, -9, -9};  // the spirits: trust (0..kSpiritMax), the night of your last gift
  int spiritJoin = -1, spiritJoin2 = -1;  // (spiritJoin2: the day the later three joined: the mountain, wind and moon)  // the day the spirits joined the villagers (your magic woke; saved): their places in the list
  int spiritNpc[kSpirits] = {-1, -1, -1, -1, -1, -1};  // (main.cpp: each one's villager index, once joined; not saved)
  int labJoin = -1;                      // the day the lab's staff joined the villagers (saved)
  int labNpc[kLabStaff] = {-1, -1, -1};  // (main.cpp: each one's villager index, once joined; not saved)
  int labTold = 0;                       // which of them have introduced themselves (bit k; saved)
  std::vector<Sample> samples;           // hairs you hold for the lab (saved: sample)
  std::vector<Scandal> scandals;         // hairs taken without asking that came out (saved: scandal)
  std::vector<Cloning> cloning;          // a clone growing in the lab (saved: cloning)
  std::vector<CloneMade> clones;         // clones made (saved: clone)
  std::vector<CloneMade> adultReady;     // grown clones ready this morning (main.cpp takes them: a newcomer each; not saved)
  std::vector<std::vector<char>> cloneHeard;  // villager i has said their piece about clone k (not saved: they may again after a load)
  std::vector<int> scandalHeard;         // (who's said their piece on which: not saved)
  int labSaidDay[kLabStaff] = {-1, -1, -1};  // (the day each last spoke of the lab: not saved)
  // Which of the lab's staff villager i is (-1: not one)
  int labAt(int i) const { for (int k = 0; k < kLabStaff; ++k) if (i >= 0 && labNpc[k] == i) return k; return -1; }
  std::string spiritWhere, lakeWhere, farWhere[kSpirits - kSpiritsOld];  // (farWhere: the later three's: "on the summit of Grey Crags")
  std::vector<int> dreamDay;  // sweet dreams: villager i wakes happy on this day (the morning after the spell; not saved)  // where villagers say the forest and lake spirits are ("in the woods north-east of the village"; main.cpp, not saved)
  int glowDay = -1, anglerDay = -1;  // the day a glow / angler's charm was used (-1: never)
  int wildDay = -1, laughDay = -1;    // the day a wildwood draught / laughing charm was used (saved on the magic line)
  int fleetDay = -1, featherDay = -1, luckDay = -1;  // the day a fleetfoot tonic / featherleaf draught / four-leaf tonic was used (the magic line)
  int youthDrunk = 0;                 // elixirs of youth drunk (the magic line)
  int enchanted = 0;                  // what you've enchanted (bits by kEnch...; the magic line)
  std::vector<GardenBed> garden = std::vector<GardenBed>(kGardenBeds);  // yours once the house is
  bool rod = false;                 // the fisher's old rod, given to you (fishing)
  int fishCaught = 0, bigFish = 0;  // your catch so far (big ones count once in each)
  bool axe = false;                 // the woodcutter's old axe, given to a friend (deadwood: forage.hpp, main.cpp)
  bool pick = false; int mined = 0; // the tinker's old hammer and pick (stone and ore: forage.hpp outcrops); chunks dug (saved: pick)
  int tinker = -1;                  // the village's tinker (main.cpp sets it: tinkerOf), who teaches the inventions
  int tinkerTold = 0;               // what the tinker has taught: 1 the pick and the music box, 2 the telescope, 4 the clock, 8 the weathervane, 16 the cart (saved: pick)
  int shopDay = -1;                 // the day the tinker opened their workshop (the morning after the mill was finished; saved: pick)
  bool shopMorning = false;         // (transient: it opened this morning)
  int wakeHour = 7;                 // when you wake from a night's sleep (your clock sets it: 5-10; saved: pick)
  // the path lamps (kPathLamps): -1 not asked for, 0 asked for, 1 up; what's been brought; the day the last of it
  // came (they stand the next morning); the day they went up; the tinker's thanks said (saved: lamps)
  int lampStage = -1, lampGot[2] = {}, lampReadyDay = -1, lampDay = -1, lampTold = 0;
  bool lampMorning = false;         // (transient: they went up this morning)
  bool lampsAsked() const { return lampStage == 0; }
  bool lampsUp() const { return lampStage >= 1; }
  bool lampsReady() const {
    if (!lampsAsked()) return false;
    for (int k = 0; k < 2; ++k) if (lampGot[k] < kPathLamps.n[k]) return false;
    return true;
  }
  int lampsGive(int day) {  // E at the workshop: what's still wanted goes in from the bag (how many)
    if (!lampsAsked() || lampsReady()) return 0;
    bag.resize(size_t(kItemKinds));
    int given = 0;
    for (int k = 0; k < 2; ++k) {
      const int it = kPathLamps.item[k], n = projTake(it, kPathLamps.n[k] - lampGot[k]);
      if (n > 0) { lampGot[k] += n; given += n; }
    }
    if (lampsReady()) lampReadyDay = day;
    return given;
  }
  std::string lampsWants() const {  // "4 ore and 2 firewood"; empty when it's all there
    std::string t;
    if (!lampsAsked()) return t;
    for (int k = 0; k < 2; ++k) {
      const int n = kPathLamps.n[k] - lampGot[k];
      if (n <= 0) continue;
      if (!t.empty()) t += " and ";
      t += std::to_string(n) + " " + kErrandItems[kPathLamps.item[k]][1];
    }
    return t;
  }
  // the forge (kForge): -1 not asked for, 0 asked for, 1 built; what's been brought; the day the last of it came;
  // the day it was built; the tinker's word on it said; the iron tools you've forged (bits by kIron*; saved: forge)
  int forgeStage = -1, forgeGot[2] = {}, forgeReadyDay = -1, forgeDay = -1, forgeTold = 0, iron = 0;
  bool forgeMorning = false;        // (transient: it was built this morning)
  bool forgeAsked() const { return forgeStage == 0; }
  bool forgeUp() const { return forgeStage >= 1; }
  bool forgeReady() const {
    if (!forgeAsked()) return false;
    for (int k = 0; k < 2; ++k) if (forgeGot[k] < kForge.n[k]) return false;
    return true;
  }
  int forgeGive(int day) {  // E at the workshop (or handed to the tinker): what's still wanted goes in from the bag
    if (!forgeAsked() || forgeReady()) return 0;
    bag.resize(size_t(kItemKinds));
    int given = 0;
    for (int k = 0; k < 2; ++k) {
      const int it = kForge.item[k], n = projTake(it, kForge.n[k] - forgeGot[k]);
      if (n > 0) { forgeGot[k] += n; given += n; }
    }
    if (forgeReady()) forgeReadyDay = day;
    return given;
  }
  std::string forgeWants() const {
    std::string t;
    if (!forgeAsked()) return t;
    for (int k = 0; k < 2; ++k) {
      const int n = kForge.n[k] - forgeGot[k];
      if (n <= 0) continue;
      if (!t.empty()) t += " and ";
      t += std::to_string(n) + " " + kErrandItems[kForge.item[k]][1];
    }
    return t;
  }
  // the pump (kPump): -1 not asked for, 0 asked for, 1 up; what's been brought; the day the last came; the day it
  // went up; the tinker's word said; the day you last watered your garden from it (saved: pump)
  int pumpStage = -1, pumpGot[2] = {}, pumpReadyDay = -1, pumpDay = -1, pumpTold = 0, pumpWaterDay = -1;
  bool pumpMorning = false;         // (transient: it went up this morning)
  bool pumpAsked() const { return pumpStage == 0; }
  bool pumpUp() const { return pumpStage >= 1; }
  bool pumpReady() const {
    if (!pumpAsked()) return false;
    for (int k = 0; k < 2; ++k) if (pumpGot[k] < kPump.n[k]) return false;
    return true;
  }
  int pumpGive(int day) {
    if (!pumpAsked() || pumpReady()) return 0;
    bag.resize(size_t(kItemKinds));
    int given = 0;
    for (int k = 0; k < 2; ++k) {
      const int it = kPump.item[k], n = projTake(it, kPump.n[k] - pumpGot[k]);
      if (n > 0) { pumpGot[k] += n; given += n; }
    }
    if (pumpReady()) pumpReadyDay = day;
    return given;
  }
  std::string pumpWants() const {
    std::string t;
    if (!pumpAsked()) return t;
    for (int k = 0; k < 2; ++k) {
      const int n = kPump.n[k] - pumpGot[k];
      if (n <= 0) continue;
      if (!t.empty()) t += " and ";
      t += std::to_string(n) + " " + kErrandItems[kPump.item[k]][1];
    }
    return t;
  }
  // E at the pump: water every planted bed in your garden today (how many; 0: none planted, -1 done today, -2 no pump)
  int pumpWater(int day) {
    if (!pumpUp()) return -2;
    if (pumpWaterDay == day) return -1;
    int n = 0;
    for (GardenBed &g : garden) if (g.crop >= 0 && !g.ripe() && g.watered != day) { g.watered = day; ++n; }
    if (n > 0) pumpWaterDay = day;
    return n;
  }
  bool hasIron(int k) const { return (iron >> k) & 1; }
  bool ironBase(int k) const { return k == kIronAxe ? axe : k == kIronPick ? pick : rod; }  // (the old tool it's for)
  int nextIron() const {  // the next iron tool the forge can make you (-1: none: all made, or no old tool for the rest)
    if (!forgeUp()) return -1;
    for (int k = 0; k < kIronKinds; ++k) if (!hasIron(k) && ironBase(k)) return k;
    return -1;
  }
  int forgeIron(int k) {  // 0 forged; 1 not yet built, 2 already have it, 3 no old tool for it, 4 not enough ore or firewood
    if (!forgeUp()) return 1;
    if (hasIron(k)) return 2;
    if (!ironBase(k)) return 3;
    bag.resize(size_t(kItemKinds));
    if (!creative && (bag[size_t(kItemOre)] < kIronCost[k][0] || bag[size_t(kItemFirewood)] < kIronCost[k][1])) return 4;
    if (!creative) { bag[size_t(kItemOre)] -= kIronCost[k][0]; bag[size_t(kItemFirewood)] -= kIronCost[k][1]; }
    iron |= 1 << k;
    return 0;
  }
  static std::string ironCostText(int k) {
    std::string t = std::to_string(kIronCost[k][0]) + " ore";
    if (kIronCost[k][1]) t += ", " + std::to_string(kIronCost[k][1]) + " firewood";
    return t;
  }
  // the miller (main.cpp sets it: millerOf, once the mill's done): works at the mill by day and hands you the
  // flour; what they've said: 1 met you, 2 a fourth sack set by for you each day (FRIEND; saved: lamps)
  int miller = -1, millerTold = 0;
  int woodChopped = 0;              // bundles you've split with it
  int did[9] = {};                  // how often you've done each kInterest (Village::doneInterest: villagers see it; saved)
  LifeStats life;                   // what the life goals count
  int lifeGoal = -1;                // your chosen life goal (-1: none yet)
  int goalSteps[kGoalKinds] = {};   // milestones done, per goal (in order: 0-5)
  int goalsDone() const { int b = 0; for (int g = 0; g < kGoalKinds; ++g) if (goalSteps[g] >= kGoalSteps) b |= 1 << g; return b; }
  // the village project (kProj): the stage under way (-1: not begun; kProjStages: done), what's been
  // brought for it, how far the work is (0-1, once everything's there), the day it was finished
  int strayTold = 0;  // the strays someone has told you about (bits by pet.hpp PetKind)
  int projStage = -1;
  int projGot[2] = {};
  float projWork = 0.f;
  int projDay = -1;
  // the mill (kMill): the stage under way (-1: not begun; kMillStages: done), what's been brought for it, the
  // day the last of it came (the stage stands the next morning), the stages the tinker has remarked on, the
  // day it was finished
  int millStage = -1, millGot[2] = {}, millReadyDay = -1, millTold = 0, millDay = -1;
  int millMorning = 0;  // (not saved: what newDay did, for main.cpp to say: 1 a stage stood, 2 a loaf left you)
  // the new house (kPlotStages): -1 not designed yet; the stage under way; kPlotStages built. What's been brought for
  // this stage, the day the last of it came, the day it was done, the newcomers who moved in (their first's index in
  // newcomers; -1: none yet), its floor area and its design (house.hpp houseDesignText)
  int plotStage = -1, plotGot[2] = {}, plotReadyDay = -1, plotDay = -1, plotFor = -1;
  float plotArea = 0.f;
  std::string plotDesign;
  bool plotMorning = false;  // (not saved: a stage stood this morning)
  bool plotBuilding() const { return plotStage >= 0 && plotStage < kPlotStages; }
  bool plotDone() const { return plotStage >= kPlotStages; }
  bool plotReady() const {
    if (!plotBuilding()) return false;
    for (int k = 0; k < 2; ++k) if (plotItem(plotStage, k) >= 0 && plotGot[k] < plotNeed(plotStage, k, plotArea)) return false;
    return true;
  }
  int plotGive(int day) {  // E at its board: what's still wanted goes in from the bag (how many; 0: nothing to give)
    if (!plotBuilding() || plotReady()) return 0;
    bag.resize(size_t(kItemKinds));
    int given = 0;
    for (int k = 0; k < 2; ++k) {
      const int it = plotItem(plotStage, k);
      if (it < 0) continue;
      const int n = projTake(it, plotNeed(plotStage, k, plotArea) - plotGot[k]);
      if (n > 0) { plotGot[k] += n; given += n; }
    }
    if (plotReady()) plotReadyDay = day;
    return given;
  }
  std::string plotWants() const {  // "8 stone" / "6 firewood and 3 stone"; empty when it's all there
    std::string t;
    if (!plotBuilding()) return t;
    for (int k = 0; k < 2; ++k) {
      const int it = plotItem(plotStage, k), n = it >= 0 ? plotNeed(plotStage, k, plotArea) - plotGot[k] : 0;
      if (n <= 0) continue;
      if (!t.empty()) t += " and ";
      t += std::to_string(n) + " " + kErrandItems[it][1];
    }
    return t;
  }
  int flourDay = -1;    // the day you last took flour at the mill's door
  std::string homeDesign;  // your home as you rebuilt it (house.hpp houseDesignText; empty: as it was built)
  int homeBuiltDay = -1;   // the day you last rebuilt it (villagers remark on it for a few days)
  static constexpr int kFlourADay = 3;
  int flourADay() const { return kFlourADay + ((millerTold & 2) ? 1 : 0); }  // (the miller sets a fourth by for a friend)
  int takeFlour(int day) {  // E at the finished mill's door: the day's flour (how many; 0: had it today, or no room)
    if (!millDone() || flourDay == day) return 0;
    bag.resize(size_t(kItemKinds));
    const int n = std::min(flourADay(), bagMax() - bag[size_t(kItemFlour)]);
    if (n <= 0) return 0;
    bag[size_t(kItemFlour)] += n; flourDay = day;
    return n;
  }
  bool millBuilding() const { return millStage >= 0 && millStage < kMillStages; }
  bool millDone() const { return millStage >= kMillStages; }
  bool millReady() const {
    if (!millBuilding()) return false;
    for (int k = 0; k < 2; ++k) if (kMill[millStage].item[k] >= 0 && millGot[k] < kMill[millStage].n[k]) return false;
    return true;
  }
  int millGive(int day) {  // E at its site: what's still wanted goes in from the bag (how many; 0: nothing to give)
    if (!millBuilding() || millReady()) return 0;
    bag.resize(size_t(kItemKinds));
    int given = 0;
    for (int k = 0; k < 2; ++k) {
      const int it = kMill[millStage].item[k];
      if (it < 0) continue;
      const int n = projTake(it, kMill[millStage].n[k] - millGot[k]);
      if (n > 0) { millGot[k] += n; given += n; }
    }
    if (millReady()) millReadyDay = day;
    return given;
  }
  std::string millWants() const {  // "8 stone" / "6 firewood and 3 ore"; empty when it's all there
    std::string t;
    if (!millBuilding()) return t;
    for (int k = 0; k < 2; ++k) {
      const int it = kMill[millStage].item[k], n = it >= 0 ? kMill[millStage].n[k] - millGot[k] : 0;
      if (n <= 0) continue;
      if (!t.empty()) t += " and ";
      t += std::to_string(n) + " " + kErrandItems[it][1];
    }
    return t;
  }
  bool madeInvention() const { for (const HomePiece &p : pieces) if (p.kind >= kPieceInvent0) return true; return false; }
  bool projBuilding() const { return projStage >= 0 && projStage < kProjStages; }
  bool projReady() const {  // everything for this stage is there: the work's going on
    if (!projBuilding()) return false;
    for (int k = 0; k < 2; ++k) if (kProj[projStage].item[k] >= 0 && projGot[k] < kProj[projStage].n[k]) return false;
    return true;
  }
  // E at the site: what's still wanted goes in from the bag (how many in all; 0: nothing to give)
  int projGive() {
    if (!projBuilding() || projReady()) return 0;
    bag.resize(size_t(kItemKinds));
    int given = 0;
    for (int k = 0; k < 2; ++k) {
      const int it = kProj[projStage].item[k];
      if (it < 0) continue;
      const int n = projTake(it, kProj[projStage].n[k] - projGot[k]);
      if (n > 0) { projGot[k] += n; given += n; }
    }
    return given;
  }
  // The work going on (hours of daylight passed; lend: a spell of yours): true when the stage is done
  bool projWorkOn(float hours, bool lend, int day) {
    if (!projReady()) return false;
    projWork += hours / kProjHours + (lend ? kProjLend : 0.f);
    if (lend) ++life.projHelp;
    if (projWork < 1.f) return false;
    ++projStage; projGot[0] = projGot[1] = 0; projWork = 0.f;
    if (projStage >= kProjStages) projDay = day;
    return true;
  }
  // What the site wants now, said ("6 bundles of firewood" / "4 firewood and 2 herbs"); empty when it's all there
  std::string projWants() const {
    std::string t;
    if (!projBuilding()) return t;
    for (int k = 0; k < 2; ++k) {
      const int it = kProj[projStage].item[k], n = it >= 0 ? kProj[projStage].n[k] - projGot[k] : 0;
      if (n <= 0) continue;
      if (!t.empty()) t += " and ";
      t += std::to_string(n) + " " + kErrandItems[it][1];
    }
    return t;
  }

  // A fish on the line, landed: into the bag (a big one is two); returns how many went in (0: no room)
  int landFish(bool big) {
    int &b = bag[size_t(kItemFish)];
    const int n = std::min(big ? 2 : 1, bagMax() - b);
    doneInterest(kIntFishing);
    if (n <= 0) return 0;
    b += n; ++fishCaught; bigFish += big;
    if (b < bagMax() && tradeBonus(kJobFisher)) { ++b; return n + 1; }  // (a skilled fisher: another one)
    return n;
  }

  // E at garden bed b: plant the season's crop, water it, or harvest it (a kGarden* result).
  int gardenAct(int b, int day, bool rain) {
    if (b < 0 || b >= int(garden.size())) return kGardenAlready;
    GardenBed &g = garden[size_t(b)];
    bag.resize(size_t(kItemKinds));
    if (g.ripe()) {
      if (bag[size_t(g.crop)] + kGardenYield > bagMax()) return kGardenFull;
      bag[size_t(g.crop)] += kGardenYield; ++life.harvests;
      if (bag[size_t(g.crop)] < bagMax() && tradeBonus(kJobFarmer)) ++bag[size_t(g.crop)];  // (a skilled farmer: more)
      g = GardenBed{};
      return kGardenHarvested;
    }
    if (g.crop < 0) {
      if (gardenCrop(day) < 0) return kGardenWinter;
      g = GardenBed{}; g.crop = gardenCrop(day);
      if (rain) g.watered = day;
      return kGardenPlanted;
    }
    if (g.watered == day || rain) { g.watered = day; return kGardenAlready; }
    g.watered = day;
    return kGardenWatered;
  }
  // A day has ended (ended: that day, rained: it rained that day): watered beds grow; a crop
  // out of season tomorrow withers unless it's ripe. Returns how many withered.
  int gardenDayEnd(int ended, bool rained) {
    int withered = 0;
    for (GardenBed &g : garden) {
      if (g.crop < 0) continue;
      if (!g.ripe() && (g.watered == ended || rained)) g.grown = std::min(kGardenGrow, g.grown + (isEnchanted(kEnchGarden) ? 2 : 1));
      if (!g.ripe() && gardenCrop(ended + 1) != g.crop) { g = GardenBed{}; ++withered; }
    }
    return withered;
  }
  // For drawing: 0 nothing, else growth 0..1 (1: ripe)
  float gardenGrowth(int b, int day) const {
    const GardenBed &g = garden[size_t(b)];
    if (g.crop < 0) return 0.f;
    return std::min(1.f, (float(g.grown) + (g.watered == day ? 0.35f : 0.f)) / float(kGardenGrow));
  }
  std::vector<int> jobs;       // per villager (assignJobs; not saved: the same every run)
  // a place of your own: given when you're friendly with kHomeFriends villagers
  int homeDay = -1;            // the day it became yours (-1: not yet)
  // Your party (an evening at your house, 18:00-22:00, Village::invite): who said yes, and how it's going
  int partyDay = -1;           // the evening planned (-1: none)
  int partyEnded = -1;         // the day the last one ended
  int partyDanced = 0;         // tonight: you danced with them (main.cpp)
  std::vector<char> partyCame, partyFed;  // tonight, per villager: arrived; ate something you cooked
  int partyKind = kPartyDinner;           // what kind of party (kParty; saved with it)
  int partyMet = 0, partySour = 0, partyGifts = 0, partyMingles = 0;  // tonight: guests who got on, rows, birthday presents, mingles so far
  int partyGiftNow = -1;                  // the present the guest who just arrived brought you (main.cpp's word on screen)
  int partyEndKind = kPartyDinner;        // the kind of the last one held
  bool partyDancedLast = false;           // ... and whether there was music
  std::vector<std::pair<int, int>> partyPairs;  // tonight: the pairs of guests who've mingled
  std::vector<char> partyRow;             // tonight, per villager: had words with someone
  std::vector<int> chest = std::vector<int>(kItemKinds, 0);  // what's stored in it: a count per item kind
  int visitor = -1, visitDay = -1, visitDone = 0;  // a friend calling on you that afternoon; done: they've said hello
  int onShow[kCraftCount] = {};  // things you made, on show at home: the wreath on the door, the rest on the shelf
  std::vector<HomePiece> pieces;  // furniture you made (kPieceKinds), placed or the one you're carrying

  // What villager i likes and dislikes (gift items, different), from the world seed.
  static int likes(const VillageCtx &c, int i) {
    if (const int k = c.spiritOf(i); k >= 0) return kSpiritLikes[k][0];
    return kGiftItems[talkHash(c.seed * 31u + uint32_t(i) * 7717u) % uint32_t(kGiftCount)]; }
  static int dislikes(const VillageCtx &c, int i) {
    if (const int k = c.spiritOf(i); k >= 0) return kSpiritDislikes[k];
    const uint32_t a = talkHash(c.seed * 31u + uint32_t(i) * 7717u) % uint32_t(kGiftCount),
                   b = 1u + talkHash(c.seed * 53u + uint32_t(i) * 337u) % uint32_t(kGiftCount - 1);
    return kGiftItems[(a + b) % uint32_t(kGiftCount)];
  }
  // Gathering for an errand and not enough yet: what to pick (-1: not gathering).
  int gatherKind() const {
    const bool wild = errand.kind == kErrGather || (errand.kind == kErrBring && errand.item >= kItemHerbs && errand.item <= kItemBerries);
    if (!wild || size_t(errand.item) >= bag.size() || bag[size_t(errand.item)] >= errand.count) return -1;
    return errand.item;
  }
  int level(int i) const { return size_t(i) < mem.size() ? friendLevel(mem[size_t(i)].friendship) : 0; }
  // The errands you hold: `errand` is the one you're on (the compass and HUD follow it), `queued` the
  // others, waiting (kErrandMax in all). Talking to someone a waiting errand is for brings it forward.
  int errandCount() const { return (errand.kind != kErrNone ? 1 : 0) + int(queued.size()); }
  bool errandRoom() const { return errandCount() < kErrandMax; }
  bool givesErrand(int i) const {
    if (errand.kind != kErrNone && errand.giver == i) return true;
    for (const Errand &q : queued) if (q.giver == i) return true;
    return false;
  }
  // Make waiting errand k (0..) the one you're on; the one you were on waits in its place.
  void focus(int k) {
    if (size_t(k) >= queued.size()) return;
    if (errand.kind == kErrNone) { errand = queued[size_t(k)]; queued.erase(queued.begin() + k); }
    else std::swap(errand, queued[size_t(k)]);
  }
  // Talking to villager i: a waiting errand they gave (else one for them) becomes the one you're on.
  void bringForward(int i) {
    auto involves = [&](const Errand &e) { return e.kind != kErrNone && (e.giver == i || e.target == i); };
    if (involves(errand)) return;
    for (int pass = 0; pass < 2; ++pass)
      for (size_t k = 0; k < queued.size(); ++k)
        if (pass ? involves(queued[k]) : queued[k].giver == i) { focus(int(k)); return; }
  }
  // A gift from someone, set when an errand is done or a close friend gives a present;
  // main.cpp shows it once (takeGift) and it is already in the bag.
  int giftItem = -1, giftFrom = -1;
  bool takeGift(int &item, int &from) {
    if (giftItem < 0) return false;
    item = giftItem; from = giftFrom; giftItem = giftFrom = -1;
    return true;
  }
  void lastHelpedReset() { lastHelped_ = -1; }  // (tests: a new conversation)
  // The k-th kind of thing in the bag (k from 0), -1: none.
  int bagSlot(int k) const {
    for (int it = 0; it < int(bag.size()); ++it) if (bag[size_t(it)] > 0 && k-- == 0) return it;
    return -1;
  }

  // Cooking at the fire: can the bag make recipe r (0..kDishCount-1)? cook: 0 done (the
  // ingredients go, the dish goes in the bag), 1 something's missing, 2 no room for another.
  // The workbench at home works the same way (canCraft, craft: kCrafts, items kItemCraft + r).
  // (vegetables: the farmer's, or any from your garden)
  int have(int item) const {
    int n = size_t(item) < bag.size() ? bag[size_t(item)] : 0;
    if (item == kItemVegetables) for (int g = kItemCarrots; g <= kItemPumpkin; ++g) n += size_t(g) < bag.size() ? bag[size_t(g)] : 0;
    return n;
  }
  bool canMake(const Recipe &rc) const {
    if (creative) return true;  // (creative: it all costs nothing)
    for (int k = 0; k < 3; ++k)
      if (rc.in[k] >= 0 && have(rc.in[k]) < rc.n[k]) return false;
    return true;
  }
  int make(const Recipe &rc, int out) {
    if (!canMake(rc)) return 1;
    bag.resize(size_t(kItemKinds));
    if (bag[size_t(out)] >= bagMax()) return 2;
    use(rc);
    ++bag[size_t(out)];
    return 0;
  }
  void use(const Recipe &rc) {  // (canMake first)
    if (creative) return;
    for (int k = 0; k < 3; ++k) {
      if (rc.in[k] < 0) continue;
      int need = rc.n[k];
      const int from = std::min(need, bag[size_t(rc.in[k])]);
      bag[size_t(rc.in[k])] -= from; need -= from;
      if (rc.in[k] == kItemVegetables)  // the rest from the garden's
        for (int g = kItemCarrots; g <= kItemPumpkin && need > 0; ++g) { const int t = std::min(need, bag[size_t(g)]); bag[size_t(g)] -= t; need -= t; }
    }
  }
  bool canCook(int r) const { return r >= 0 && r < kDishCount && canMake(kRecipes[r]); }
  int cook(int r, bool stove = false) {  // stove: at your own (enchanted: a second dish, room permitting)
    const int res = r >= 0 && r < kDishCount ? make(kRecipes[r], dishItem(r)) : 1;
    if (res == 0) { ++life.cooked; life.dishes |= 1 << r; doneInterest(kIntCooking); }
    if (res == 0 && stove && isEnchanted(kEnchStove) && bag[size_t(dishItem(r))] < bagMax()) ++bag[size_t(dishItem(r))];
    if (res == 0 && (gear & kGearCook) && (++cookN & 1) == 0 && bag[size_t(dishItem(r))] < bagMax()) ++bag[size_t(dishItem(r))];  // (an apron, a chef's hat)
    return res;
  }
  // Enchanting: known after kEnchantAfter brews; what can be enchanted (you own one: the caller says
  // which you own, `owns`), and doing it: 0 done, 1 not known, 2 none to enchant, 3 done already,
  // 4 no such charm in the bag, 5 not enough power. day: today (power comes back first).
  bool enchantKnown() const { return allKnown || brewed >= kEnchantAfter; }
  bool isEnchanted(int k) const { return k >= 0 && k < kEnchKinds && (enchanted >> k) & 1; }
  int canEnchant(int k, bool owns, int day) {
    refill(day);
    if (!enchantKnown()) return 1;
    if (k < 0 || k >= kEnchKinds || !owns) return 2;
    if (isEnchanted(k)) return 3;
    bag.resize(size_t(kItemKinds));
    if (bag[size_t(potionItem(kEnchCharm[k]))] <= 0) return 4;
    if (power < kEnchantPower && !freeMagic) return 5;
    return 0;
  }
  int enchant(int k, bool owns, int day) {
    const int r = canEnchant(k, owns, day);
    if (r) return r;
    --bag[size_t(potionItem(kEnchCharm[k]))];
    if (!freeMagic) power -= kEnchantPower;
    enchanted |= 1 << k;
    return 0;
  }
  bool brewKnown(int r) const { return r >= 0 && r < kPotionCount && (creative || allKnown || ((kBrewTeacher[r] < 0 || spiritTrust[kBrewTeacher[r]] >= kSpiritMax) && brewed >= kBrewAfter[r])); }
  // The brew you work out with the brews made now (brewed: already counted), else -1
  int brewLearnedNow() const { for (int r = 0; r < kPotionCount; ++r) if (kBrewAfter[r] > 0 && kBrewAfter[r] == brewed) return r; return -1; }
  bool canBrew(int r) const { return brewKnown(r) && canMake(kBrews[r]); }
  int brew(int r) {  // 0 brewed, 1 missing something, 2 no room, 3 not yet taught (a spirit's), 4 not yet worked out (kBrewAfter)
    if (r >= 0 && r < kPotionCount && !brewKnown(r)) return kBrewTeacher[r] >= 0 && spiritTrust[kBrewTeacher[r]] < kSpiritMax ? 3 : 4;
    const int res = r >= 0 && r < kPotionCount ? make(kBrews[r], potionItem(r)) : 1;
    if (res == 0) ++brewed;
    return res;
  }
  static std::string brewText(int r) { return makeText(kBrews[r]); }
  // Using a charm from the bag (k: kPot...; not the friendship brew, a gift). 0 used, 1 none in
  // the bag, 2 it's a gift, 3 nothing for it to do (bloom: nothing planted; glow, angler: one is
  // already working). The caller does the weather (fair: weather 0) and your age (youth: it checks
  // first that you're older than 18). day: today.
  int useCharm(int k, int day) {
    bag.resize(size_t(kItemKinds));
    if (k < 0 || k >= kPotionCount || bag[size_t(potionItem(k))] <= 0) return 1;
    if (k == kPotFriend || k == kPotTruth || k == kPotMend || k == kPotLove) return 2;
    if ((k == kPotFleet && fleetDay == day) || (k == kPotFeather && featherDay == day) || (k == kPotLuck && luckDay == day)) return 3;
    if (k == kPotFleet) fleetDay = day;
    if (k == kPotFeather) featherDay = day;
    if (k == kPotLuck) luckDay = day;
    if (k == kPotYouth) ++youthDrunk;
    if (k == kPotBloom) {
      bool any = false;
      for (GardenBed &g : garden) if (g.crop >= 0 && !g.ripe()) { g.grown = kGardenGrow; any = true; }
      if (!any) return 3;
    }
    if (k == kPotGlow && glowDay == day) return 3;
    if (k == kPotAngler && anglerDay == day) return 3;
    if (k == kPotWild && wildDay == day) return 3;
    if (k == kPotLaugh && laughDay == day) return 3;
    if (k == kPotMoon) { refill(day); if (power > powerMax()) return 3; power = powerMax() + 1; }  // (full, and one more: till it's spent or a new day)
    if (k == kPotGlow) glowDay = day;
    if (k == kPotAngler) anglerDay = day;
    if (k == kPotWild) wildDay = day;
    if (k == kPotLaugh) laughDay = day;
    --bag[size_t(potionItem(k))];
    ++charmsUsed;
    return 0;
  }
  // Spells: known (after kSpellLearn brews); power back to full on a new day (overnight).
  bool magicAwake() const { return allKnown || brewed >= kSpellLearn[0]; }
  bool spellKnown(int k) const {
    if (allKnown) return k >= 0 && k < kSpells;
    if (k == kSpellBeasts) return spiritTrust[kSpiritForest] >= 2;
    if (k == kSpellSky) return spiritTrust[kSpiritLake] >= 2;
    if (k == kSpellUnearth) return spiritTrust[kSpiritMountain] >= 2;
    if (k == kSpellTailwind) return spiritTrust[kSpiritWind] >= 2;
    if (k == kSpellDream) return spiritTrust[kSpiritMoon] >= 2;
    if (k >= 0 && k < kSpells && kSpellCasts[k] >= 0) return magicAwake() && casts >= kSpellCasts[k];
    return k >= 0 && k < kSpells && kSpellLearn[k] >= 0 && brewed >= kSpellLearn[k];
  }
  // The spell you've just learned by casting (casts: already counted), else -1
  int spellLearnedNow() const { for (int k = 0; k < kSpells; ++k) if (kSpellCasts[k] > 0 && kSpellCasts[k] == casts) return k; return -1; }
  // The charm spell on villager i: 0 they brighten and warm to you (friendship by their taste for
  // magic), 1 charmed already today. line: how they take it (for the message).
  std::vector<int> spellOn;  // the day each villager last had a charm or prank cast on them (not saved)
  int charmSpell(const VillageCtx &c, int i, std::string &line) {
    if (size_t(i) >= mem.size()) return 1;
    spellOn.resize(mem.size(), -1);
    if (spellOn[size_t(i)] == c.day) { line = "already charmed today"; return 1; }
    spellOn[size_t(i)] = c.day;
    NpcMemory &m = mem[size_t(i)];
    const int mt = magicTaste(c.traitOf(i));
    m.friendship = std::min(100, m.friendship + (mt > 0 ? 4 : mt < 0 ? 1 : 3));
    addLift(i, float(c.day) * 24.f + c.hour, mt < 0 ? 6 : 12, kMoodHappy);
    line = mt > 0 ? "beams at you - they felt that, and loved it" : mt < 0 ? "brightens, then frowns, as if they're not sure why" : "brightens, humming to themselves";
    return 0;
  }
  // The prank spell on villager i: 0 they laugh (friendship up), 1 they shrug it off, 2 they're
  // cross (hurt: kWhyRude), 3 pranked already today. kind: the trick (0-3). line: their reaction.
  int prankSpell(const VillageCtx &c, int i, int kind, std::string &line) {
    if (size_t(i) >= mem.size()) return 3;
    spellOn.resize(mem.size(), -1);
    if (spellOn[size_t(i)] == c.day) { line = "has had enough magic for one day"; return 3; }
    spellOn[size_t(i)] = c.day;
    NpcMemory &m = mem[size_t(i)];
    const int tr = c.traitOf(i) % 10;
    const bool laughs = laughDay == c.day || tr == kTraitJoker || tr == kTraitCheerful || tr == kTraitCurious || tr == kTraitDreamy;
    const bool cross = !laughs && (upset(i) || tr == kTraitGrumpy || tr == kTraitWorrier || tr == kTraitShy);
    static const char *kLaugh[4] = {"chases their hat, laughing", "squeaks along, giggling", "shakes the petals out of their hair, laughing", "fishes out the frog and laughs till they cry"};
    static const char *kCross[4] = {"snatches their hat back, scowling", "stops dead, red-faced", "brushes the petals off, not amused", "drops the frog with a shriek - and glares at you"};
    static const char *kShrug[4] = {"retrieves their hat with a wry smile", "rolls their eyes and squeaks on", "brushes off the petals with a smile", "sets the frog down gently and shakes their head"};
    if (laughs) { m.friendship = std::min(100, m.friendship + 3); addLift(i, float(c.day) * 24.f + c.hour, 10, kMoodHappy); line = kLaugh[kind & 3]; return 0; }
    if (cross) { hurtBy(c, i, 9, kWhyRude); line = kCross[kind & 3]; return 2; }
    line = kShrug[kind & 3];
    return 1;
  }
  // The body swap spell on villager i (main.cpp trades the looks): 0 they're delighted (friendship
  // up), 1 bewildered, 2 cross (hurt: kWhyRude), 3 had enough magic today. line: their reaction.
  int swapSpell(const VillageCtx &c, int i, std::string &line) {
    if (size_t(i) >= mem.size()) return 3;
    spellOn.resize(mem.size(), -1);
    if (spellOn[size_t(i)] == c.day) { line = "has had enough magic for one day"; return 3; }
    spellOn[size_t(i)] = c.day;
    NpcMemory &m = mem[size_t(i)];
    const int tr = c.traitOf(i) % 10, mt = magicTaste(c.traitOf(i));
    ++swapN; swapTook = 1;  // (a new swap: everyone has their say again)
    if (mt > 0 || tr == kTraitJoker || tr == kTraitCurious) {
      m.friendship = std::min(100, m.friendship + 3); addLift(i, float(c.day) * 24.f + c.hour, 10, kMoodHappy);
      line = "looks down at themselves and bursts out laughing"; swapTook = 0; return 0;
    }
    if (mt < 0 || tr == kTraitGrumpy || upset(i)) { hurtBy(c, i, 8, kWhyRude); line = "stares at their new hands in horror - and glares at you"; swapTook = 2; return 2; }
    line = "pats their new face, bewildered"; return 1;
  }
  // The swap's over (main.cpp: at dawn, or undone): the one who wore your face has a word about it, next time you talk.
  void swapEnded(int i) { swapAfter = i; }
  int swapN = 0, swapTook = 1, swapAfter = -1;  // swaps so far; how the last one's villager took it (swapSpell's 0-2); who has the morning-after word (not saved)
  std::vector<int> swapHeard;                   // (each villager: the swap they last had their say about)
  // Which spirit villager i is (-1: a villager); spiritNpc is set by main.cpp as they join.
  int spiritAt(int i) const { for (int k = 0; k < kSpirits; ++k) if (i >= 0 && spiritNpc[k] == i) return k; return -1; }
  bool forestFriend() const { return spiritTrust[kSpiritForest] >= kSpiritMax; }
  bool lakeFriend() const { return spiritTrust[kSpiritLake] >= kSpiritMax; }
  bool mountainFriend() const { return spiritTrust[kSpiritMountain] >= kSpiritMax; }  // (you dig twice as fast)
  bool windFriend() const { return spiritTrust[kSpiritWind] >= kSpiritMax; }          // (you run faster)
  bool moonFriend() const { return spiritTrust[kSpiritMoon] >= kSpiritMax; }          // (dreams of what a villager would love)
  int powerMax() const { return kPowerMax + (spiritTrust[kSpiritHearth] >= 2) + (spiritTrust[kSpiritHearth] >= kSpiritMax) + (gear & kGearMagicHat ? 1 : 0); }
  // What spirit k would take from the bag (the first it likes; -1 in its list: any dish), else -1.
  int spiritGift(int k) const {
    for (int it : kSpiritLikes[k]) {
      if (it >= 0 && size_t(it) < bag.size() && bag[size_t(it)] > 0) return it;
      if (it < 0) for (int r = 0; r < kDishCount; ++r) if (size_t(dishItem(r)) < bag.size() && bag[size_t(dishItem(r))] > 0) return dishItem(r);
    }
    return -1;
  }
  // A visit to spirit k on `night` (nightOf): 0 you've been tonight already, 1 nothing it likes in
  // the bag (still shy at trust 0), 2 a gift given: trust up, and what it says or gives. line: what it says.
  int visitSpirit(int k, int night, std::string &line) {
    if (k < 0 || k >= kSpirits) return 0;
    if (spiritNight[k] == night) { line = spiritTrust[k] > 0 ? "It hums softly, glad of you. Come again tomorrow night." : kSpiritSays[k][0]; return 0; }
    bag.resize(size_t(kItemKinds));
    const int gift = spiritGift(k);
    if (gift >= 0) return spiritTake(k, night, gift, line);
    {
      line = spiritTrust[k] == 0 ? kSpiritSays[k][0] : std::string(k == kSpiritHearth ? "The fire crackles, hopeful. It would like " : k == kSpiritMountain ? "It glowers, then waits. It would like " : "It drifts close, then away. It would like ") + kErrandItems[kSpiritLikes[k][0]][1] + " or " +
                                                         (kSpiritLikes[k][1] >= 0 ? kErrandItems[kSpiritLikes[k][1]][1] : "something you've cooked") + ".";
      return 1;
    }
  }
  // Spirit k takes `gift` from your bag tonight: trust up (or, at full trust, it's simply glad), and what it says.
  int spiritTake(int k, int night, int gift, std::string &line) {
    bag.resize(size_t(kItemKinds));
    --bag[size_t(gift)];
    spiritNight[k] = night;
    if (spiritTrust[k] >= kSpiritMax) { line = std::string("You leave the ") + kErrandItems[gift][1] + ". The light brightens, warm as an old friend."; return 2; }
    const int t = ++spiritTrust[k];
    line = kSpiritSays[k][t];
    auto give = [&](int pot, int n) { bag[size_t(potionItem(pot))] = std::min(bagMax(), bag[size_t(potionItem(pot))] + n); };
    if (t == 3 && k == kSpiritForest) { give(kPotBloom, 1); give(kPotFriend, 1); }
    if (t == 3 && k == kSpiritLake) give(kPotAngler, 2);
    if (t == 3 && k == kSpiritHearth) { give(kPotGlow, 2); give(kPotFriend, 1); }
    if (t == 3 && k == kSpiritMountain) { bag[size_t(kItemOre)] = std::min(bagMax(), bag[size_t(kItemOre)] + 3); bag[size_t(kItemStone)] = std::min(bagMax(), bag[size_t(kItemStone)] + 2); }
    if (t == 3 && k == kSpiritWind) give(kPotFeather, 2);
    if (t == 3 && k == kSpiritMoon) give(kPotMoon, 2);
    if (k == kSpiritHearth && (t == 2 || t == kSpiritMax)) ++power;  // (the new power, tonight)
    if (t == kSpiritMax) {  // its friend at last: it teaches you its own brew
      static const char *kTeach[kSpirits] = {" Then, softly: 'Mushroom, berry, herb - steep them by moonlight, and the wood will give you twice.' You learned the wildwood draught!",
                                             " 'A fish for the lake, two flowers for the sky. Drink, and your strength fills like a spring.' You learned to brew moonwater!",
                                             " 'Firewood, berries, herbs - and a good laugh while it bubbles, that's the secret.' You learned the laughing charm!",
                                             " 'Hm. Don't make a fuss about it.' You dig twice as fast now.", " You run faster now, the wind at your back.",
                                             " Each morning, now, you may wake from a dream of what someone would love."};
      line += kTeach[k];
    }
    return 2;
  }
  void refill(int day) { if (powerDay != day) { powerDay = day; power = powerMax(); } }
  // 0 can cast, 1 not known, 2 not enough power (refills first).
  int canCast(int k, int day) { refill(day); return !spellKnown(k) ? 1 : power < spellCost(k) && !freeMagic ? 2 : 0; }
  void spend(int k) { if (!freeMagic) power = std::max(0, power - spellCost(k)); ++casts; repAdd(kRepMagic, 1.2f, hereG); }
  // Glowing now: from the evening you used it until dawn the next day (hour: 0-24).
  bool glowing(int day, float hour) const { return glowDay >= 0 && (day == glowDay || (day == glowDay + 1 && hour < 6.f)); }
  bool anglerOn(int day) const { return anglerDay == day; }
  bool canCraft(int r) const { return r >= 0 && r < kCraftCount && canMake(kCrafts[r]); }
  int craft(int r) { return r >= 0 && r < kCraftCount ? make(kCrafts[r], kItemCraft + r) : 1; }
  // What a recipe takes, for the menu ("2 VEGETABLES, FIREWOOD").
  static std::string makeText(const Recipe &rc) {
    std::string t;
    for (int k = 0; k < 3; ++k) {
      const int it = rc.in[k];
      if (it < 0) continue;
      if (!t.empty()) t += ", ";
      if (rc.n[k] > 1) t += std::to_string(rc.n[k]) + " ";
      t += kErrandItems[it][1];
    }
    for (char &ch : t) ch = char(std::toupper((unsigned char)ch));
    return t;
  }
  static std::string recipeText(int r) { return makeText(kRecipes[r]); }
  static std::string craftText(int r) { return makeText(kCrafts[r]); }
  // Furniture: how many of kind k you have (placed or carried), the one you're carrying (-1: none).
  int pieceCount(int k) const { int n = 0; for (const HomePiece &p : pieces) n += p.kind == k; return n; }
  int carried() const { for (size_t i = 0; i < pieces.size(); ++i) if (!pieces[i].placed) return int(i); return -1; }
  // How many pieces the house (false) or the yard (true) has, placed or carried.
  int piecesIn(bool yard) const { int n = 0; for (const HomePiece &p : pieces) n += pieceYard(p.kind) == yard; return n; }
  // The yard's placed pieces of kind k (-1: all of them).
  int yardPlaced(int k = -1) const { int n = 0; for (const HomePiece &p : pieces) n += p.placed && pieceYard(p.kind) && (k < 0 || p.kind == k); return n; }
  // Make piece k at the workbench: 0 made (now carried), 1 something's missing, 2 your hands are full,
  // 3 you have as many of those as there's room for (kPieceMax), 4 the house (kPiecesMax) or the yard (kYardMax) is full.
  int makePiece(int k) {  // 0 made (you're carrying it), 1 missing something, 2 carrying one, 3 enough of those, 4 no room, 5 not yet taught
    if (k < 0 || k >= kPieceKinds) return 1;
    if (!inventKnown(k)) return 5;
    if (carried() >= 0) return 2;
    if (pieceCount(k) >= kPieceMax[k]) return 3;
    if (piecesIn(pieceYard(k)) >= (pieceYard(k) ? kYardMax : kPiecesMax)) return 4;
    if (!canMake(kPieceRecipe[k])) return 1;
    bag.resize(size_t(kItemKinds));
    use(kPieceRecipe[k]);
    HomePiece p; p.kind = k;
    pieces.push_back(p);
    return 0;
  }
  bool canMakePiece(int k) const { return k >= 0 && k < kPieceKinds && inventKnown(k) && canMake(kPieceRecipe[k]); }
  // The inventions the tinker has taught you (other pieces: always)
  bool inventKnown(int k) const { return !pieceInvention(k) || creative || allKnown || (pieceMagic(k) ? enchantKnown() : (tinkerTold & (1 << (k - kPieceInvent0))) != 0); }
  bool hasCart() const { for (const HomePiece &p : pieces) if (p.kind == kPieceCart && p.placed) return true; return false; }  // (firewood, stone and ore come two at a time)
  bool shopOpen() const { return shopDay >= 0; }
  // Who's the tinker: a grown villager (22-80) of the first village, the practical first, then the
  // curious, then the wise; among those, one with no other work (often retired); not a spirit; -1 if nobody fits
  // The miller: someone in the first village with no trade who isn't the tinker, a hard-working nature first
  int millerOf(const VillageCtx &c) const {
    if (!millDone()) return -1;
    int best = -1, bestScore = -1;
    for (int i = 0; i < int(c.names.size()); ++i) {
      const float age = ageOf(c, i);
      if (i == tinker || c.groupOf(i) != 0 || c.spiritOf(i) >= 0 || labAt(i) >= 0 || age < 20.f || age > 70.f || passed(i) || job(i) != kJobNone) continue;
      if (size_t(i) < retiredJob.size() && retiredJob[size_t(i)] != kJobNone) continue;  // (they've done their work)
      const int t = c.traitOf(i) % 10;
      const int score = t == kTraitPractical ? 3 : t == kTraitCheerful ? 2 : t == kTraitShy ? 1 : 0;
      if (score > bestScore) { best = i; bestScore = score; }
    }
    return best;
  }
  int tinkerOf(const VillageCtx &c) const {
    int best = -1, bestScore = -1;
    for (int i = 0; i < int(c.names.size()); ++i) {
      const float age = ageOf(c, i);
      if (c.groupOf(i) != 0 || c.spiritOf(i) >= 0 || labAt(i) >= 0 || age < 22.f || age > 80.f || passed(i)) continue;
      const int t = c.traitOf(i) % 10;  // (a tinkering nature first; then someone with time for it: retired, or no trade)
      const int score = 2 * (t == kTraitPractical ? 3 : t == kTraitCurious ? 2 : t == kTraitWise ? 1 : 0) + (job(i) == kJobNone ? 1 : 0);
      if (score > bestScore) { best = i; bestScore = score; }
    }
    return best;
  }
  static std::string pieceText(int k) { return makeText(kPieceRecipe[k]); }

  bool homeOwned() const { return homeDay >= 0; }
  // Put crafted thing r on show from the bag, or take it down into the bag: 0 put up, 1 taken
  // down, -1 none in the bag to put up, -2 no room in the bag.
  int showToggle(int r) {
    if (r < 0 || r >= kCraftCount) return -1;
    bag.resize(size_t(kItemKinds));
    int &b = bag[size_t(kItemCraft + r)];
    if (onShow[r]) { if (b >= bagMax()) return -2; ++b; onShow[r] = 0; return 1; }
    if (b <= 0) return -1;
    --b; onShow[r] = 1;
    return 0;
  }
  int shownCount() const { int n = 0; for (int k = 0; k < kCraftCount; ++k) n += onShow[k] != 0; return n; }
  int friendlyCount() const { int n = 0; for (size_t i = 0; i < mem.size(); ++i) n += friendLevel(mem[i].friendship) >= 1 && !passed(int(i)); return n; }  // (not those passed on)
  // The chest: the k-th kind of thing in it (k from 0), -1: none.
  int chestSlot(int k) const {
    for (int it = 0; it < int(chest.size()); ++it) if (chest[size_t(it)] > 0 && k-- == 0) return it;
    return -1;
  }
  // Put one of bag slot k in the chest / take one of chest slot k out: the item, -1 nothing
  // there, -2 no room (the chest's kChestMax, the bag's bagMax()).
  int putAway(int k) {
    const int it = bagSlot(k);
    if (it < 0) return -1;
    chest.resize(size_t(kItemKinds));
    if (chest[size_t(it)] >= kChestMax) return -2;
    --bag[size_t(it)]; ++chest[size_t(it)];
    return it;
  }
  int takeOut(int k) {
    const int it = chestSlot(k);
    if (it < 0) return -1;
    if (bag[size_t(it)] >= bagMax()) return -2;
    --chest[size_t(it)]; ++bag[size_t(it)];
    return it;
  }
  // Calling on the player today: who (-1: nobody); main.cpp walks them to the porch in the afternoon.
  int visiting(int day) const { return homeOwned() && visitDay == day && !visitDone ? visitor : -1; }

  void resize(int n) { mem.resize(size_t(n)); needs.resize(size_t(n)); jobs.resize(size_t(n), kJobNone); growOld(n); }
  int job(int i) const { return size_t(i) < jobs.size() ? jobs[size_t(i)] : kJobNone; }
  // Is villager i ill (stays by the door, moves slowly)?
  bool ailing(int i) const { return (size_t(i) < needs.size() && needs[size_t(i)].kind == kNeedSick) || (i == sweet && i >= 0 && ailDay >= 0); }
  // You tend villager i (a stethoscope, a head mirror or a plague doctor's mask on: main.cpp's I). The sick are
  // better for it, as for herbs (a favor, their errand done); the well say so. false: nothing to tend
  bool tend(const VillageCtx &c, int i, TalkSpecial &s) {
    if (!(gear & kGearHealer) || size_t(i) >= mem.size() || passed(i)) return false;
    NpcMemory &m = mem[size_t(i)];
    if (!ailing(i)) {
      s = {mood(c, i).kind == kMoodTired ? "Just tired, that's all. A good night's sleep will see to it - but thank you for asking."
                                         : "Me? Fit as a fiddle! But it's kind of you to ask.", "", {}, -1};
      s.writtenOnly = true;
      return true;
    }
    const int tr = c.traitOf(i) % 10;
    s = {tr == kTraitGrumpy ? "Hmph. You listened, you poked, you told me to rest and drink something hot. ...I do feel better. Thank you."
         : tr == kTraitShy ? "Oh - thank you. I didn't like to make a fuss. I feel better already, knowing what it is."
                           : "You know your way round a sickbed! Rest, warm broth, open the window - I feel better already. Thank you!", "", {}, -1};
    s.writtenOnly = true;
    if (errand.kind != kErrNone && errand.giver == i) finish(i);  // their errand, done another way
    else { needs[size_t(i)] = NpcNeed{}; ++favors; ++m.helped; m.friendship = std::min(100, m.friendship + kFriendHelp); lastHelped_ = i; }
    remember(i, kMemHelp, c.day);
    addLift(i, float(c.day) * 24.f + c.hour, 10, kMoodHappy);
    ++tended;
    return true;
  }
  // A visit going on today: villager a spends the day with b.
  bool meeting(int day, int &a, int &b) const {
    if (meetDay != day || meetA < 0 || meetB < 0) return false;
    a = meetA; b = meetB;
    return true;
  }

  // Once a day: needs that have gone on too long fade, and some villagers get a new one.
  void newDay(const VillageCtx &c) {
    if (needDay == c.day) return;
    needDay = c.day;
    if (isEnchanted(kEnchPlanter) && c.day > 0) {  // the enchanted planters: a wildflower from each, every morning
      bag.resize(size_t(kItemKinds));
      bag[size_t(kItemFlowers)] = std::min(bagMax(), bag[size_t(kItemFlowers)] + yardPlaced(kPiecePlanter));
    }
    plotMorning = false;
    if (plotReady() && c.day > plotReadyDay) {  // the new house: the stage everything came for stands this morning
      ++plotStage; plotGot[0] = plotGot[1] = 0; plotReadyDay = -1; plotMorning = true;
      if (plotDone()) plotDay = c.day;
    }
    millMorning = 0;
    if (millReady() && c.day > millReadyDay) {  // the mill: the stage everything came for stands this morning
      ++millStage; millGot[0] = millGot[1] = 0; millReadyDay = -1; millMorning |= 1;
      if (millDone()) millDay = c.day;
    } else if (millDone() && c.day > millDay && homeOwned()) {  // the miller's loaf at your door
      bag.resize(size_t(kItemKinds));
      if (bag[3] < bagMax()) { ++bag[3]; millMorning |= 2; }
    }
    shopMorning = false;
    if (c.shop && !shopOpen() && millDone() && c.day > millDay && tinker >= 0 && !passed(tinker)) { shopDay = c.day; shopMorning = true; }  // the tinker's workshop: up the morning after the mill's done
    lampMorning = false;
    if (lampsReady() && c.day > lampReadyDay) { lampStage = 1; lampDay = c.day; lampReadyDay = -1; lampMorning = true; }  // the path lamps stand
    forgeMorning = false;
    if (forgeReady() && c.day > forgeReadyDay) { forgeStage = 1; forgeDay = c.day; forgeReadyDay = -1; forgeMorning = true; }  // the forge stands
    pumpMorning = false;
    if (pumpReady() && c.day > pumpReadyDay) { pumpStage = 1; pumpDay = c.day; pumpReadyDay = -1; pumpMorning = true; }  // the pump stands
    const int n = int(c.names.size());
    needs.resize(size_t(n)); mem.resize(size_t(n));
    relNewDay(c);
    togetherNewDay(c);  // (before romance: poorly in bed, no surprises at your door)
    romanceNewDay(c);
    lovesNewDay(c);
    answersNewDay(c);  // (word of what you told someone gets round)
    sweetNewDay(c);
    dramaNewDay(c);
    lifeNewDay(c);
    bondNewDay(c);
    repNewDay(c);
    secretsNewDay(c);
    samplesNewDay(c);
    loveNewDay(c);
    kidsNewDay(c);
    clonesNewDay(c);  // (after kidsNewDay: it starts the day's births afresh)
    carryNewDay(c);
    hurtNewDay(c);
    wearNewDay();
    spoilNewDay();
    for (int k = 0; k < int(mem.size()); ++k) {  // friends you stay away from drift apart (sooner or later, as they are)
      NpcMemory &m = mem[size_t(k)];
      if (k == bestFriend || k == housemate) continue;  // (a best friend, a housemate: no drifting apart)
      bool god = false;  // (nor your godchild's parents)
      for (int g : godchildren) god = god || (g >= 0 && size_t(g) < children.size() && parentOf(children[size_t(g)], k));
      if (god) continue;
      if (m.lastTalkDay >= 0 && c.day - m.lastTalkDay > (fadeFast ? std::max(1, kCompanyAway[companyOf(c, k)] - 1) : kCompanyAway[companyOf(c, k)]))
        m.friendship = std::max(0, m.friendship - kFriendFade * (fadeFast ? 2 : 1));  // (challenge: sooner, and twice as fast)
    }
    int sick = 0;
    for (int i = 0; i < n; ++i) {
      NpcNeed &d = needs[size_t(i)];
      const bool busy = givesErrand(i);
      if (d.kind != kNeedNone && !busy && c.day - d.day >= kNeedDays) d = NpcNeed{};
      sick += d.kind == kNeedSick;
    }
    for (int i = 0; i < n; ++i) {
      NpcNeed &d = needs[size_t(i)];
      uint32_t h = talkHash(c.seed * 0x9E3779B1u + uint32_t(c.day) * 7919u + uint32_t(i) * 104729u);
      if (d.kind != kNeedNone || (h & 0xffu) > (askPace == 0 ? 45u : askPace == 2 ? 200u : 120u)) continue;  // about half of them, each day (fewer, or more: the option)
      if (givesErrand(i) || young(c, i) || c.spiritOf(i) >= 0) continue;  // (children, the spirits: no needs to see to)
      int kinds[kNeedKinds + 1], nk = 0;
      const bool fetch = c.poiX.size() == c.pois.size() && !c.pois.empty();
      std::vector<int> nb = c.neighbours(i);  // (friends and neighbours: in their own village; grown)
      nb.erase(std::remove_if(nb.begin(), nb.end(), [&](int j) { return j != i && young(c, j); }), nb.end());
      const int m = int(nb.size());
      if (m > 1) { kinds[nk++] = kNeedGift; kinds[nk++] = kNeedBorrow; kinds[nk++] = kNeedLonely; }
      if (fetch) kinds[nk++] = kNeedLost;
      if (fetch && sick == 0 && !noIllness) kinds[nk++] = kNeedSick;
      if (!c.pois.empty()) kinds[nk++] = kNeedCurious;
      if (c.orbsLeft > 0) kinds[nk++] = kNeedOrbs;
      if (c.forage) { kinds[nk++] = kNeedGather; kinds[nk++] = kNeedGather; }  // (twice as likely: the island is full of it)
      if (c.cooking && c.forage) kinds[nk++] = kNeedMeal;
      if (pick && c.forage) kinds[nk++] = kNeedMend;  // (the tinker's pick: stone and ore to dig)
      if (!nk) continue;
      NpcNeed nd; nd.kind = kinds[(h >> 8) % uint32_t(nk)]; nd.day = c.day;
      if (nd.kind == kNeedGift || nd.kind == kNeedBorrow || nd.kind == kNeedLonely) {
        const int at = int(std::find(nb.begin(), nb.end(), i) - nb.begin());
        nd.other = nb[size_t((uint32_t(at) + 1u + (h >> 12) % uint32_t(m - 1)) % uint32_t(m))];
        const uint32_t h2 = talkHash(h ^ 0x5bd1e995u);
        if (nd.kind == kNeedGift && m < n && (h2 & 3u) == 0u) {  // a present for someone in another village, one in four
          const uint32_t far = (h2 >> 8) % uint32_t(n - m);
          for (int j = 0, k = 0; j < n; ++j) if (c.groupOf(j) != c.groupOf(i) && uint32_t(k++) == far && !young(c, j)) nd.other = j;
        }
        nd.item = nd.kind == kNeedBorrow ? kFoodItems[(h >> 20) % 5u] : nd.kind == kNeedLonely ? 1 : int((h >> 20) % kErrandItemCount);
      }
      if (nd.kind == kNeedGather) {  // what's growing now (herbs always are)
        int wild[4], nw = 0;
        for (int k = kItemHerbs; k <= kItemBerries; ++k) if (inSeasonAhead(k, c.day)) wild[nw++] = k;
        nd.item = wild[(h >> 20) % uint32_t(nw)];
      }
      if (nd.kind == kNeedMend) nd.item = (h >> 20) % 7u < 4u ? kItemOre : kItemStone;  // (4 of the 7 jobs want ore)
      if (nd.kind == kNeedMeal) {  // a dish that can be cooked from what's growing now
        int dish[kDishCount], nd2 = 0;
        for (int k = 0; k < kDishCount; ++k) if (recipeInSeason(kRecipes[k], c.day) && (!recipeFlour(k) || millDone()) && !recipeMeat(k)) dish[nd2++] = dishItem(k);  // (flour: once there's a mill)
        if (!nd2) continue;
        nd.item = dish[(h >> 20) % uint32_t(nd2)];
      }
      sick += nd.kind == kNeedSick;
      d = nd;
    }
    // now and then a friend calls on you at home (not the ill, not those visiting each other)
    if (c.home && homeOwned() && c.day > homeDay && n > 0) {
      const uint32_t h = talkHash(c.seed * 0x85EBCA6Bu + uint32_t(c.day) * 2654435761u);
      if ((h & 0xffu) < 110u) {  // about 2 days in 5
        int cand[64], nc = 0;
        for (int i = 0; i < n && nc < 64; ++i)
          if (level(i) >= 2 && !young(c, i) && c.spiritOf(i) < 0 && needs[size_t(i)].kind != kNeedSick && !(meetDay == c.day && (i == meetA || i == meetB)) && c.groupOf(i) == c.homeGroup) cand[nc++] = i;
        if (nc) { visitor = cand[(h >> 8) % uint32_t(nc)]; visitDay = c.day; visitDone = 0; }
      }
    }
  }
  // After loading: drop an errand or news that names villagers or places this scene doesn't have.
  // A save from an island with fewer grown villagers (`base` of them: more villages since): those after them,
  // the children, move up by d so the save's indices name the same people (main.cpp, at a load).
  int base = 0;  // grown villagers when saved (0: unknown, an older save)
  void shiftFrom(int b, int d) {
    if (d <= 0 || b < 0) return;
    auto f = [&](int &i) { if (i >= b) i += d; };
    if (mem.size() > size_t(b)) mem.insert(mem.begin() + b, size_t(d), NpcMemory{});
    if (needs.size() > size_t(b)) needs.insert(needs.begin() + b, size_t(d), NpcNeed{});
    for (NpcNeed &n : needs) f(n.other);
    for (Sample &sm : samples) f(sm.who);
    for (Scandal &sd : scandals) f(sd.who);
    for (Cloning &cl : cloning) f(cl.who);
    for (CloneMade &cm : clones) f(cm.of);
    for (int &ln : labNpc) if (ln >= 0) f(ln);
    for (auto &pp : partyPairs) { f(pp.first); f(pp.second); }
    for (std::vector<char> *v : {&partyCame, &partyFed, &partyRow}) if (v->size() > size_t(b)) v->insert(v->begin() + b, size_t(d), char(0));
    for (NpcMemory &m : mem) {
      f(m.metFriend);
      for (SharedMem &e : m.shared) if (e.b >= 0) f(e.b);  // (another villager: peace, a match, their wedding)
    }
    if (relN > b) {
      std::vector<int> o(size_t((relN + d) * (relN + d)), 0);
      for (int x = 0; x < relN; ++x) for (int y = 0; y < relN; ++y) { int X = x, Y = y; f(X); f(Y); o[size_t(X * (relN + d) + Y)] = relD[size_t(x * relN + y)]; }
      relD.swap(o); relN += d;
    }
    for (Couple &k : couples) { f(k.a); f(k.b); }
    for (Triangle &t : triangles) { f(t.a); f(t.b); f(t.r); }
    f(youA); f(youB);
    for (NpcMemory &m : mem) if (m.heartBy >= 0) f(m.heartBy);
    for (NpcMemory &m : mem) if (m.opinionOf >= 0) f(m.opinionOf);
    for (int &y : youAnsBy) if (y >= 0) f(y);
    for (Quarrel &q : quarrels) { f(q.a); f(q.b); }
    for (Expecting &e : expecting) { f(e.a); f(e.b); if (e.cloneOf >= 0) f(e.cloneOf); if (e.bearer >= 0) f(e.bearer); }
    for (Child &k : children) { f(k.pa); f(k.pb); f(k.crush); }
    for (HomeMove &m : moves) f(m.i);
    for (Fallout &o : fallouts) f(o.i);
    for (NpcMemory &m : mem) { if (m.jealousOf >= 0) f(m.jealousOf); if (m.jealousBy >= 0) f(m.jealousBy); }
    for (int &i : passings) f(i);
    if (passedDay.size() > size_t(b)) { passedDay.insert(passedDay.begin() + b, size_t(d), -1); passedAge.insert(passedAge.begin() + b, size_t(d), 0); }
    for (Errand *e : {&errand, &news}) { f(e->giver); f(e->target); }
    for (Errand &e : queued) { f(e.giver); f(e.target); }
    f(sweet); f(sweetEndWho); f(sweetLostWho); f(visitor); f(meetA); f(meetB); f(match.a); f(match.b);
    for (Deed &e : deeds) { f(e.who); f(e.who2); }
    for (Secret &e : secrets) { f(e.who); f(e.about); f(e.told); }
    for (Cover &e : covers) { f(e.who); f(e.from); }
    f(sideA); f(sideB); f(peaceFor.a); f(peaceFor.b);
    base = b + d;
  }
  void validate(int nNpc, int nPoi) {
    if (plotFor >= int(newcomers.size())) plotFor = -1;
    mem.resize(size_t(nNpc));
    auto who = [&](int i) { return i >= 0 && i < nNpc; };
    for (NpcMemory &m : mem) { m.hurt = std::clamp(m.hurt, 0, 100); if (m.upsetDay < -1) m.upsetDay = -1; m.upsetWhy = std::clamp(m.upsetWhy, 0, kWhySample); if (m.jealousOf >= nNpc) m.jealousOf = -1; if (m.jealousBy >= nNpc || m.jealousOf < 0) m.jealousBy = -1; }
    moves.erase(std::remove_if(moves.begin(), moves.end(), [&](const HomeMove &m) { return !who(m.i); }), moves.end());
    secrets.erase(std::remove_if(secrets.begin(), secrets.end(), [&](const Secret &e) { return !who(e.who) || (e.about >= 0 && !who(e.about)); }), secrets.end());
    covers.erase(std::remove_if(covers.begin(), covers.end(), [&](const Cover &e) { return !who(e.who) || !who(e.from); }), covers.end());
    samples.erase(std::remove_if(samples.begin(), samples.end(), [&](const Sample &e) { return !who(e.who); }), samples.end());
    scandals.erase(std::remove_if(scandals.begin(), scandals.end(), [&](const Scandal &e) { return !who(e.who); }), scandals.end());
    cloning.erase(std::remove_if(cloning.begin(), cloning.end(), [&](const Cloning &e) { return !who(e.who); }), cloning.end());
    clones.erase(std::remove_if(clones.begin(), clones.end(), [&](const CloneMade &e) { return !who(e.of); }), clones.end());
    if (cloning.size() > 1) cloning.resize(1);
    deeds.erase(std::remove_if(deeds.begin(), deeds.end(), [&](const Deed &e) { return e.who >= nNpc || e.who2 >= nNpc; }), deeds.end());
    if (!who(loveRival) || loveRival == sweet) loveRival = -1;
    sweetLowDays = std::clamp(sweetLowDays, 0, 30);
    for (NpcMemory &m : mem)  // shared memories about someone who isn't there: dropped
      for (size_t k = m.shared.size(); k-- > 0;) {
        const SharedMem &e = m.shared[k];
        if ((e.kind == kMemPeace || e.kind == kMemMatch || e.kind == kMemWedding) && !who(e.b)) m.shared.erase(m.shared.begin() + long(k));
      }
    for (size_t k = couples.size(); k-- > 0;) {  // love: those that can't be (a smaller village, a broken save) are dropped
      const Couple &e = couples[k];
      bool dup = false;
      for (size_t j = 0; j < k; ++j) dup = dup || couples[j].a == e.a || couples[j].b == e.a || couples[j].a == e.b || couples[j].b == e.b;
      if (!who(e.a) || !who(e.b) || e.a == e.b || e.stage < kCourting || e.stage > kMarried || dup) couples.erase(couples.begin() + long(k));
    }
    if (match.stage < 0 || match.stage > 5 || (match.stage > 0 && (!who(match.a) || !who(match.b) || match.a == match.b))) match = Match{};
    if (!who(sweet) || sweetStage < kCourting || sweetStage > kMarried) sweet = -1;
    if (sweet < 0 || sweetStage != kMarried) annivDone = annivForgot = -1;
    if (sweet >= 0) for (size_t k = couples.size(); k-- > 0;) if (couples[k].a == sweet || couples[k].b == sweet) couples.erase(couples.begin() + long(k));
    if (sweet < 0) sweetWed = -1;
    if (!who(sweetEndWho)) sweetEndWho = -1;
    for (size_t k = triangles.size(); k-- > 0;)
      if (!who(triangles[k].a) || !who(triangles[k].b) || !who(triangles[k].r) || triangles[k].r == triangles[k].a || triangles[k].r == triangles[k].b || k >= 2) triangles.erase(triangles.begin() + long(k));
    if (!who(youA) || !who(youB) || youA == youB) youA = youB = -1;
    for (int &y : youAnsBy) if (!who(y)) y = -1;
    for (NpcMemory &m : mem) if (!who(m.opinionOf)) m.opinionOf = -1;
    garden.resize(size_t(kGardenBeds));
    auto ok = [&](const Errand &e) {
      switch (e.kind) {
        case kErrDeliver: return e.giver >= 0 && e.giver < nNpc && e.target >= 0 && e.target < nNpc && e.target != e.giver;
        case kErrVisit: return e.giver >= 0 && e.giver < nNpc && e.poi >= 0 && e.poi < nPoi;
        case kErrOrbs: return e.giver >= 0 && e.giver < nNpc && e.count > 0;
        case kErrFetch: return e.giver >= 0 && e.giver < nNpc && e.poi >= 0 && e.poi < nPoi;
        case kErrBorrow: return e.giver >= 0 && e.giver < nNpc && e.target >= 0 && e.target < nNpc && e.target != e.giver;
        case kErrGather: return e.giver >= 0 && e.giver < nNpc && e.item >= kItemHerbs && e.item < kItemKinds && e.count > 0;
        case kErrMeal: return e.giver >= 0 && e.giver < nNpc && isDish(e.item);
        case kErrBring: return e.giver >= 0 && e.giver < nNpc && e.item >= 0 && e.item < kItemKinds && e.count > 0 && e.story >= 0;
        case kErrAsk: return e.giver >= 0 && e.giver < nNpc && e.target >= 0 && e.target < nNpc && e.target != e.giver && e.story >= 0;
        case kErrStory: return e.giver >= 0 && e.giver < nNpc && e.item >= 0 && e.item < kStoryKinds && e.target < nNpc;
        default: return false;
      }
    };
    auto storyOk = [&](const Errand &e) {  // a story chapter: a real one, of the kind it says
      if (e.story < 0) return e.kind != kErrBring && e.kind != kErrAsk;
      const int k = e.story / 4, ch = e.story % 4;
      if (k == kStoryCrush && (match.a != e.giver || match.stage != ch - 1)) return false;  // (the secret's: only with the match it's part of)
      return e.kind != kErrStory && k < kStoryKinds && ch >= 1 && ch <= kStoryChapters && kStory[k][ch - 1].kind == e.kind;
    };
    needs.resize(size_t(nNpc));
    for (NpcNeed &d : needs)
      if (d.kind < kNeedNone || d.kind >= kNeedKinds || d.other >= nNpc || d.item < 0 || d.item >= kItemKinds ||
          ((d.kind == kNeedGift || d.kind == kNeedBorrow || d.kind == kNeedLonely) && d.other < 0)) d = NpcNeed{};
    if (meetA >= nNpc || meetB >= nNpc) meetA = meetB = meetDay = -1;
    bag.resize(size_t(kItemKinds));
    for (int &k : bag) k = std::min(std::max(k, 0), kBagBig);  // (a bag carried holds more: loaded before main.cpp sets the gear)
    chest.resize(size_t(kItemKinds));
    for (int &k : chest) k = std::min(std::max(k, 0), kChestMax);
    if (visitor >= nNpc || visitor < 0) visitor = visitDay = -1;
    for (NpcMemory &m : mem) { m.friendship = std::min(std::max(m.friendship, 0), 100); m.yardSeen &= kYardSeenBits; m.petSeen &= 3; }
    strayTold &= 3;
    if (lifeGoal < -1 || lifeGoal >= kGoalKinds) lifeGoal = -1;
    projStage = std::min(std::max(projStage, -1), kProjStages);
    if (!projBuilding()) projGot[0] = projGot[1] = 0, projWork = 0.f;
    projWork = std::min(std::max(projWork, 0.f), 0.999f);
    for (int &g : goalSteps) g = std::min(std::max(g, 0), kGoalSteps);
    if (clothes.size() > size_t(kClothesMax)) clothes.resize(size_t(kClothesMax));
    for (Garment &g : clothes) {
      if (g.slot < 0 || g.slot >= kWearSlots) g.slot = kWearTop;
      g.style = std::min(std::max(g.style, g.slot == kWearHat ? 1 : 0), kWearStyles[g.slot] - 1);
      if (g.from >= nNpc) g.from = -1;
      for (float &c : g.rgb) c = std::min(std::max(c, 0.f), 1.f);
    }
    for (int sl = 0; sl < kWearSlots; ++sl)
      if (worn[sl] >= int(clothes.size()) || (worn[sl] >= 0 && clothes[size_t(worn[sl])].slot != sl)) worn[sl] = -1;
    if (errand.kind != kErrNone && (!ok(errand) || errand.kind == kErrStory || !storyOk(errand))) errand = Errand{};
    for (size_t k = queued.size(); k-- > 0;)
      if (queued[k].kind == kErrNone || !ok(queued[k]) || queued[k].kind == kErrStory || !storyOk(queued[k])) queued.erase(queued.begin() + long(k));
    while (errandCount() > kErrandMax) queued.pop_back();
    promote();
    for (NpcMemory &m : mem) m.story = std::min(std::max(m.story, 0), 2 * kStoryChapters);
    if (newsId > 0 && !ok(news)) { news = Errand{}; newsId = 0; for (auto &m : mem) m.heardNews = 0; }
    for (auto &m : mem) {
      if (m.poiTold >= nPoi) m.poiTold = -1;
      if (m.orbTold >= 32) m.orbTold = -1;
      if (m.metFriend >= nNpc) m.metFriend = -1;
    }
    if (relN > nNpc) {  // (fewer villagers than the save had: the first nNpc)
      std::vector<int> o(size_t(nNpc * nNpc), 0);
      for (int a = 0; a < nNpc; ++a) for (int b = 0; b < nNpc; ++b) o[size_t(a * nNpc + b)] = relD[size_t(a * relN + b)];
      relD.swap(o); relN = nNpc;
    }
    for (int &d : relD) d = std::clamp(d, -200, 200);
    quarrels.erase(std::remove_if(quarrels.begin(), quarrels.end(), [&](const Quarrel &q) {
      return q.a < 0 || q.b < 0 || q.a >= nNpc || q.b >= nNpc || q.a == q.b; }), quarrels.end());
  }
  void reset() { std::vector<int> j = jobs; *this = Village{}; jobs = j; }  // (jobs stay)

  // The errand's goal right now, for the compass: a villager (npc >= 0), a place (poi >= 0)
  // or the item to fetch (item: at errand.ix, iz).
  void goal(const VillageCtx &c, int &npc, int &poi, bool &item) const {
    npc = poi = -1; item = false;
    switch (errand.kind) {
      case kErrDeliver: npc = errand.target; break;
      case kErrVisit: if (errand.reached) npc = errand.giver; else poi = errand.poi; break;
      case kErrOrbs: if (c.collected >= errand.start + errand.count) npc = errand.giver; break;
      case kErrFetch: if (errand.reached) npc = errand.giver; else item = true; break;
      case kErrBorrow: npc = errand.reached ? errand.giver : errand.target; break;
      case kErrGather: if (gatherKind() < 0) npc = errand.giver; break;  // (while gathering, main.cpp points to the nearest)
      case kErrMeal: if (hasMeal()) npc = errand.giver; else item = true; break;  // (ix, iz: the fire)
      case kErrBring:  // enough: to the giver; firewood: to the woodcutter; wild things: main.cpp, the nearest
        if (bag[size_t(errand.item)] >= errand.count) npc = errand.giver;
        else if (errand.item == kItemFirewood) npc = storyOther(c, errand.giver, true);
        break;
      case kErrAsk: npc = errand.reached ? errand.giver : errand.target; break;
      default: break;
    }
  }
  // A meal errand, and the dish is in the bag.
  bool hasMeal() const { return errand.kind == kErrMeal && size_t(errand.item) < bag.size() && bag[size_t(errand.item)] > 0; }
  // The fetch item lying in the world (false: none to draw).
  bool itemInWorld(float &x, float &z, int &kind, int k = 0) const {  // (k: 0 the active errand's, 1.. the waiting ones')
    const Errand &e = k == 0 ? errand : size_t(k - 1) < queued.size() ? queued[size_t(k - 1)] : errand;
    if (e.kind != kErrFetch || e.reached || (k > 0 && size_t(k - 1) >= queued.size())) return false;
    x = e.ix; z = e.iz; kind = e.item;
    return true;
  }
  // One line for the HUD ("" without an errand).
  std::string hudLine(const VillageCtx &c) const { return errandLine(c, errand); }
  // The same for any errand (the active one, or one waiting in `queued`).
  std::string errandLine(const VillageCtx &c, const Errand &e) const {
    char b[128];
    const bool meal = e.kind == kErrMeal && size_t(e.item) < bag.size() && bag[size_t(e.item)] > 0;
    const StoryStep *ss = e.story >= 0 ? &kStory[e.story / 4][e.story % 4 - 1] : nullptr;
    switch (e.kind) {
      case kErrDeliver: snprintf(b, sizeof b, "ERRAND: TAKE THE %s TO %s", kErrandItems[e.item][0], c.names[e.target]); break;
      case kErrVisit:
        if (e.reached) snprintf(b, sizeof b, "ERRAND: TELL %s ABOUT %s", c.names[e.giver], c.pois[e.poi].c_str());
        else snprintf(b, sizeof b, "ERRAND: GO TO %s FOR %s", c.pois[e.poi].c_str(), c.names[e.giver]);
        break;
      case kErrOrbs: {
        int left = e.start + e.count - c.collected;
        if (left > 0) snprintf(b, sizeof b, "ERRAND: FIND %d MORE ORB%s FOR %s", left, left == 1 ? "" : "S", c.names[e.giver]);
        else snprintf(b, sizeof b, "ERRAND: SHOW %s YOUR ORBS", c.names[e.giver]);
        break;
      }
      case kErrFetch:
        if (e.reached) snprintf(b, sizeof b, "ERRAND: BRING THE %s %s %s", kErrandItems[e.item][0], e.need == kNeedSick ? "TO" : "BACK TO", c.names[e.giver]);
        else if (e.need == kNeedSick) snprintf(b, sizeof b, "ERRAND: PICK HERBS AT %s FOR %s", c.pois[e.poi].c_str(), c.names[e.giver]);
        else snprintf(b, sizeof b, "ERRAND: FETCH %s'S %s FROM %s", c.names[e.giver], kErrandItems[e.item][0], c.pois[e.poi].c_str());
        break;
      case kErrGather: {
        const int have = size_t(e.item) < bag.size() ? bag[size_t(e.item)] : 0;
        if (e.need == kNeedMend && e.start >= 0 && e.start < kMendJobs) {
          if (have >= e.count) snprintf(b, sizeof b, "ERRAND: BRING THE %s TO %s - MEND THEIR %s", kErrandItems[e.item][1], c.names[e.giver], kMend[e.start].thing);
          else snprintf(b, sizeof b, "ERRAND: MEND %s'S %s - DIG %d %s, HAVE %d", c.names[e.giver], kMend[e.start].thing, e.count, kErrandItems[e.item][1], have);
        } else if (have >= e.count) snprintf(b, sizeof b, "ERRAND: BRING THE %s TO %s", kErrandItems[e.item][1], c.names[e.giver]);
        else snprintf(b, sizeof b, "ERRAND: GATHER %d %s FOR %s - HAVE %d", e.count, kErrandItems[e.item][1], c.names[e.giver], have);
        break;
      }
      case kErrMeal:
        if (meal) snprintf(b, sizeof b, "ERRAND: BRING THE %s TO %s", kErrandItems[e.item][1], c.names[e.giver]);
        else snprintf(b, sizeof b, "ERRAND: COOK %s FOR %s - %s", kErrandItems[e.item][1], c.names[e.giver], recipeText(dishOf(e.item)).c_str());
        break;
      case kErrBorrow:
        if (e.reached) snprintf(b, sizeof b, "ERRAND: BRING THE %s TO %s", kErrandItems[e.item][1], c.names[e.giver]);
        else snprintf(b, sizeof b, "ERRAND: ASK %s FOR %s FOR %s", c.names[e.target], kErrandItems[e.item][1], c.names[e.giver]);
        break;
      case kErrBring: {
        const int have = bag[size_t(e.item)];
        if (have >= e.count) snprintf(b, sizeof b, "ERRAND: BRING THE %s TO %s", kErrandItems[e.item][1], c.names[e.giver]);
        else snprintf(b, sizeof b, "ERRAND: BRING %d %s TO %s - HAVE %d", e.count, kErrandItems[e.item][1], c.names[e.giver], have);
        break;
      }
      case kErrAsk:
        if (!ss) return "";
        if (e.reached) snprintf(b, sizeof b, "ERRAND: BRING THE %s TO %s", ss->thing, c.names[e.giver]);
        else snprintf(b, sizeof b, "ERRAND: ASK %s FOR THE %s", c.names[e.target], ss->thing);
        break;
      default: return "";
    }
    std::string s = b;
    if (e.story >= 0) s = std::string(c.names[e.giver]) + " - " + kStoryTitle[e.story / 4] + ": " + s.substr(8);  // a story: its title instead of ERRAND
    for (char &ch : s) ch = char(std::toupper((unsigned char)ch));
    return s;
  }
  // Called every frame with the player's progress: returns a message when a step is done.
  std::string update(const VillageCtx &c, int poiNear) {
    std::string m = progress(c, poiNear, errand);
    for (Errand &q : queued) { std::string mq = progress(c, poiNear, q); if (m.empty()) m = mq; }  // (waiting ones move on too)
    return m;
  }
  std::string progress(const VillageCtx &c, int poiNear, Errand &errand) {
    if (errand.kind == kErrVisit && !errand.reached && poiNear == errand.poi) {
      errand.reached = 1;
      return "NOW TELL " + std::string(c.names[errand.giver]) + " ABOUT IT";
    }
    if (errand.kind == kErrFetch && !errand.reached) {
      float dx = c.px - errand.ix, dz = c.pz - errand.iz;
      if (dx * dx + dz * dz < kPickupReach * kPickupReach) {
        errand.reached = 1;
        std::string m = "FOUND THE " + std::string(kErrandItems[errand.item][0]) + " - BRING IT TO " + c.names[errand.giver];
        for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
        return m;
      }
    }
    if (errand.kind == kErrGather && !errand.reached && bag[size_t(errand.item)] >= errand.count) {
      errand.reached = 1;  // (said once)
      std::string m = "ENOUGH " + std::string(kErrandItems[errand.item][1]) + " - BRING THEM TO " + c.names[errand.giver];
      for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
      return m;
    }
    if (errand.kind == kErrBring && !errand.reached && bag[size_t(errand.item)] >= errand.count) {
      errand.reached = 1;  // (said once)
      std::string m = "ENOUGH " + std::string(kErrandItems[errand.item][1]) + " - BRING IT TO " + c.names[errand.giver];
      for (char &ch : m) ch = char(std::toupper((unsigned char)ch));
      return m;
    }
    if (errand.kind == kErrOrbs && errand.reached == 0 && c.collected >= errand.start + errand.count) {
      errand.reached = 1;  // (reused as "told the player")
      return "GO AND SHOW " + std::string(c.names[errand.giver]) + " YOUR ORBS";
    }
    return "";
  }

  // The first line of a conversation with villager i: finishing an errand, a memory,
  // or nothing special (the normal greeting). May finish the errand.
  bool greeting(const VillageCtx &c, int i, TalkSpecial &s) {
    bringForward(i);  // (an errand of theirs, or for them, waiting: it's the one in hand now)
    NpcMemory &m = mem[size_t(i)];
    if (m.lastTalkDay != c.day) {  // a talk a day
      m.awayDays = m.lastTalkDay >= 0 ? c.day - m.lastTalkDay : 0;
      m.streak = m.awayDays == 1 ? m.streak + 1 : 1;
      m.lastTalkDay = c.day;
      const int co = companyOf(c, i);
      // (free: day after day is a bit much, the talk gives nothing; close: a talk on the day after, a little more)
      int gain = co == kCompanyFree && m.streak >= kCompanyStreak ? 0 : kFriendTalk + (co == kCompanyClose && m.streak >= 2 && level(i) >= 1 ? 1 : 0);
      const int chem = chemOf(c, i);
      if (gain > 0) gain = impressSlow(c, i) ? 0 : std::max(0, gain + (chem >= 2 ? 1 : chem <= -2 && m.streak % 2 ? -1 : 0));  // (a spark: a bit more; a clash: less)
      if (m.talks >= 4 && !m.chemKnown) m.chemKnown = true;  // (you've a feel for each other by now: the book says)
      if (m.upsetDay < 0) m.friendship = std::min(100, m.friendship + gain);
    } else m.awayDays = 0;
    const bool said = greetingLine(c, i, s);
    if (said && giftItem >= 0 && giftFrom == i) {  // done a favor: something for your trouble
      char w[64];
      snprintf(w, sizeof w, " Here, take this %s for your trouble.", kErrandItems[giftItem][0]);
      s.written += w;
    }
    return said;
  }

 private:
  bool greetingLine(const VillageCtx &c, int i, TalkSpecial &s) {
    NpcMemory &m = mem[size_t(i)];
    const char *me = c.names[i];
    char w[200], t[256];
    if (swapLine(c, i, s)) return true;       // you're wearing someone else's face (the body swap spell)
    if (coldLine(c, i, s)) return true;       // upset with you (or letting it go)
    if (rivalLine(c, i, s)) return true;      // your rival (or your rival in love), or one of theirs fell out with you
    if (storyGreeting(c, i, s)) return true;  // a story moves on
    if (jealousLine(c, i, s)) return true;    // your sweetheart saw you with someone
    if (pregLine(c, i, s)) return true;       // carrying a baby: how she is today (sick, craving, tired), a clone she's carrying for you
    if (loveLine(c, i, s)) return true;       // your sweetheart: I love you, the honeymoon
    if (lovesLine(c, i, s)) return true;      // their heartbreak; sweet on you, as is another
    if (togetherLine(c, i, s)) return true;   // your partner: poorly, better again, your ways together
    if (sweetLine(c, i, s)) return true;      // your sweetheart
    if (c.spiritOf(i) >= 0) return spiritHello(c, i, s);  // a spirit: its own words (no work, no errands, no news of the village)
    if (spiritLoveLine(c, i, s)) return true;  // what they make of you courting (or marrying) a spirit
    if (tinkerLine(c, i, s)) return true;
    if (cloneLine(c, i, s)) return true;       // a clone: the original's first word of it, the grown one's first words, what folk make of it
    if (labLine(c, i, s)) return true;         // the lab's staff: who they are, what the lab does, the samples you bring
    if (scandalLine(c, i, s)) return true;     // word that you took someone's hair for the lab
    if (millerLine(c, i, s)) return true;      // the miller: hello, then (FRIEND) a fourth sack a day      // the tinker: the pick and the music box (FRIENDLY), the telescope (FRIEND)
    if (kidNews(c, i, s)) return true;        // a baby on the way, or born
    if (lossLine(c, i, s)) return true;       // someone has passed on
    if (griefLine(c, i, s)) return true;      // your late partner: a year on; time to live again
    if (oldCoupleLine(c, i, s)) return true;  // an old villager: how they met their partner, and their ways
    if (workLine(c, i, s)) return true;       // retired, or took over someone's work
    if (coupleAnnivLine(c, i, s)) return true;  // their own wedding anniversary
    if (rebuiltLine(c, i, s)) return true;       // you rebuilt your home: they've seen it
    if (lifeLine(c, i, s)) return true;       // their life: your advice, a supper you missed, birthdays
    if (bondLine(c, i, s)) return true;       // your best friend's present
    if (repLine(c, i, s)) return true;        // what's said of you, or a deed of yours they heard of
    if (secretNews(c, i, s)) return true;     // a secret you kept (or that they told), a cover that held (or didn't)
    // an errand that ends with them, or goes on from them
    if (errand.kind == kErrBorrow && errand.target == i && !errand.reached) {  // the neighbor hands it over
      const char *word = kErrandItems[errand.item][1], *for_ = c.names[errand.giver];
      const uint32_t v = talkHash(uint32_t(i) * 13u + uint32_t(errand.item)) % 2u;
      snprintf(w, sizeof w, v ? "Some %s for %s? Of course, here you are. Give them my best!" : "%s needs %s? Here, I've plenty. Off you go!",
               v ? word : for_, v ? for_ : word);
      snprintf(t, sizeof t, "the traveller asks for some %s for %s. Gladly hand them over and send your best wishes to %s.", word, for_, for_);
      s = {w, t, {word, for_}, -1};
      s.writtenOnly = true;
      errand.reached = 1;
      return true;
    }
    if (errand.kind == kErrGather && errand.giver == i && bag[size_t(errand.item)] >= errand.count) {
      bag[size_t(errand.item)] -= errand.count;
      static const char *kThanks[] = {"Herbs for my jar! That'll last me all winter. Thank you!",
                                      "Mushrooms! Enough for a whole pot of soup. Thank you!",
                                      "What lovely flowers! They'll brighten up the whole house. Thank you!",
                                      "Berries! I'll have that pie baked by tonight. Thank you!"};
      const char *word = kErrandItems[errand.item][1];
      if (errand.need == kNeedMend && errand.start >= 0 && errand.start < kMendJobs) {
        snprintf(t, sizeof t, "thank the traveller warmly: with the %s they dug, the two of you mended your %s.", word, kMend[errand.start].thing);
        s = {kMend[errand.start].thanks, t, {"thank"}, -1};
      } else {
        snprintf(t, sizeof t, "thank the traveller warmly: they gathered the %s you asked for.", word);
        s = {kThanks[errand.item - kItemHerbs], t, {word}, -1};
      }
      s.writtenOnly = true;
      finish(i);
      return true;
    }
    if (errand.kind == kErrMeal && errand.giver == i && hasMeal()) {
      --bag[size_t(errand.item)];
      static const char *kThanks[] = {"Mushroom soup! Still warm, too. You've saved my evening. Thank you!",
                                      "A berry pie, for me? It smells like summer. Thank you!",
                                      "Grilled fish with herbs! I couldn't have made it better myself. Thank you!",
                                      "A cup of herb tea. Just what I needed after today. Thank you!",
                                      "A whole pot of stew! That'll keep me going for days. Thank you!",
                                      "Griddle cakes with honey! I haven't had those since I was small. Thank you!",
                                      "A whole pumpkin pie! The house smells of autumn already. Thank you!",
                                      "An apple turnover, still flaky! You'll spoil me. Thank you!",
                                      "Fish pie! Now that's a proper supper. Thank you!",
                                      "Warm flatbread with herbs. Simple and perfect. Thank you!"};
      const char *word = kErrandItems[errand.item][1];
      snprintf(t, sizeof t, "thank the traveller warmly: you were too tired to cook, and they cooked you some %s.", word);
      s = {kThanks[dishOf(errand.item)], t, {word}, -1};
      s.writtenOnly = true;
      finish(i);
      return true;
    }
    if (errand.kind == kErrBorrow && errand.giver == i && errand.reached) {
      const char *word = kErrandItems[errand.item][1], *from = c.names[errand.target];
      snprintf(w, sizeof w, "%s from %s! Just what I needed. Thank you!", word, from);
      w[0] = char(std::toupper((unsigned char)w[0]));
      snprintf(t, sizeof t, "thank the traveller: they asked %s for some %s for you and brought it.", from, word);
      s = {w, t, {word, from}, -1};
      s.writtenOnly = true;
      finish(i);
      return true;
    }
    if (errand.kind == kErrDeliver && errand.target == i && errand.need == kNeedLonely) {  // a letter from a friend
      const char *from = c.names[errand.giver];
      snprintf(w, sizeof w, "A letter from %s? I've been meaning to go and see them. I'll go over today!", from);
      snprintf(t, sizeof t, "the traveller brings you a letter from your friend %s, who misses you. Say you will go and see them today.", from);
      s = {w, t, {"letter", from}, -1};
      s.writtenOnly = true;
      meetA = i; meetB = errand.giver; meetDay = c.day;
      mem[size_t(errand.giver)].metFriend = i;
      finish(i);
      return true;
    }
    if (errand.kind == kErrDeliver && errand.target == i) {
      const char *item = kErrandItems[errand.item][0], *word = kErrandItems[errand.item][1], *from = c.names[errand.giver];
      const uint32_t v = talkHash(uint32_t(i) * 31u + uint32_t(errand.item)) % 3u;
      snprintf(w, sizeof w, v == 0 ? "A %s from %s? For me? Oh, how lovely. Thank you!" : v == 1 ? "Is that a %s? From %s! Thank you, that's kind of you both."
                                                                : "A %s, and %s thought of me! Thank you for bringing it.", item, from);
      snprintf(t, sizeof t, "thank the traveller warmly: they just brought you a %s from %s.", item, from);
      s = {w, t, {word, from, "thank"}, -1};
      s.writtenOnly = true;
      finish(i);
      return true;
    }
    if (errand.giver == i && errand.kind == kErrFetch && errand.reached && errand.need == kNeedSick) {
      const std::string &p = c.pois[errand.poi];
      snprintf(w, sizeof w, "Herbs from %s! I can feel the fever lifting already. Thank you so much.", p.c_str());
      snprintf(t, sizeof t, "you have been ill; thank the traveller warmly for picking you herbs at %s. Say you feel better already.", p.c_str());
      s = {w, t, {"herbs", p}, -1};
      s.writtenOnly = true;
      finish(i);
      return true;
    }
    if (errand.giver == i && errand.kind == kErrFetch && errand.reached) {
      const char *item = kErrandItems[errand.item][0], *word = kErrandItems[errand.item][1];
      const std::string &p = c.pois[errand.poi];
      const uint32_t v = talkHash(uint32_t(i) * 17u + uint32_t(errand.item)) % 2u;
      snprintf(w, sizeof w, v ? "My %s! You found it at %s. Thank you so much!" : "Oh, you brought back my %s from %s! I owe you one.", item, p.c_str());
      snprintf(t, sizeof t, "thank the traveller warmly: they found the %s you left at %s and brought it back to you.", item, p.c_str());
      s = {w, t, {word, p}, -1};
      s.writtenOnly = true;
      finish(i);
      return true;
    }
    if (errand.giver == i && ((errand.kind == kErrVisit && errand.reached) ||
                              (errand.kind == kErrOrbs && c.collected >= errand.start + errand.count))) {
      if (errand.kind == kErrVisit) {
        const std::string &p = c.pois[errand.poi];
        snprintf(w, sizeof w, "You went all the way to %s for me? Thank you! It's like I'd seen it myself.", p.c_str());
        snprintf(t, sizeof t, "thank the traveller: they went to %s for you, as you asked, and came back to tell you about it.", p.c_str());
        s = {w, t, {p, "thank"}, -1};
      } else {
        s = {"Look at those orbs glow! Thank you for bringing them to show me.",
             "thank the traveller for coming back to show you the glowing orbs they found, as you asked.", {"orb", "thank"}, -1};
      }
      s.writtenOnly = true;
      finish(i);
      return true;
    }
    // the harvest feast, now: the first villager you greet takes a dish of yours for the table (once a feast)
    if (c.feast == 3 && feastShared != c.day) {
      int dish = -1;
      for (int k = 0; k < kDishCount && dish < 0; ++k) if (bag[size_t(dishItem(k))] > 0) dish = dishItem(k);
      for (int k = kItemPumpkin; k >= kItemCarrots && dish < 0; --k) if (bag[size_t(k)] > 0) dish = k;  // (or from your garden)
      if (dish >= 0) {  // shared with everyone: a little more friendship all round
        --bag[size_t(dish)]; feastShared = c.day; m.feastDay = c.day; ++life.feasts;
        for (NpcMemory &o : mem) o.friendship = std::min(100, o.friendship + kFriendFeast);
        char w[200];
        snprintf(w, sizeof w, "Is that %s %s? For the table? Everyone will want some. Thank you! Come, sit with us.",
                 strchr("aeiou", kErrandItems[dish][0][0]) ? "an" : "a", kErrandItems[dish][0]);
        s = {w, "", {}, -1}; s.writtenOnly = true;
        return true;
      }
    }
    if (kidLine(c, i, s)) return true;  // a child: their own hello
    if (homeLine(c, i, s)) return true; // newcomers' first hello; word of a move or newcomers
    if (!m.talks) return false;  // first meeting: the normal hello
    if (m.metFriend >= 0 && m.metFriend < int(c.names.size())) {  // the friend came
      const char *f = c.names[m.metFriend];
      m.metFriend = -1;
      snprintf(w, sizeof w, "%s came to see me! That was your doing, wasn't it? Thank you.", f);
      snprintf(t, sizeof t, "greet the traveller: your friend %s came to see you, after the traveller took them your letter. Thank them.", f);
      s = {w, t, {f}, -1};
      return true;
    }
    if (ailing(i) && !(errand.kind == kErrFetch && errand.giver == i)) {  // under the weather
      s = {"Oh, hello... forgive me, I'm feeling poorly today.",
           "greet the traveller weakly: you are ill today and feeling poorly. Keep it short.", {}, -1};
      return true;
    }
    // friendly with enough of them: the village gives you the empty house
    if (c.home && !homeOwned() && friendLevel(m.friendship) >= 1 && friendlyCount() >= kHomeFriends) {
      homeDay = c.day;
      s = {"We've all talked it over: the empty house by the path is yours now. Here's the key. Welcome home!",
           "tell the traveller the village has talked it over: the empty house by the path is theirs now. Give them the key, welcome them home.",
           {"house", "key"}, -1};
      s.writtenOnly = true;
      return true;
    }
    // a friend calling on you at home: a housewarming present
    if (visitor == i && visitDay == c.day && !visitDone && homeOwned() && size_t(i) < c.npcX.size() &&
        std::hypot(c.npcX[size_t(i)] - c.homeX, c.npcZ[size_t(i)] - c.homeZ) < 10.f) {
      visitDone = 1; ++life.guests;
      const int it = kGiftItems[talkHash(uint32_t(c.day) * 197u + uint32_t(i) * 31u + c.seed) % uint32_t(kGiftCount)];
      addToBag(it, i);
      giftItem = -1;  // (the line says it)
      m.friendship = std::min(100, m.friendship + kFriendGift);
      int shelf = -1;  // something you made on the shelf, if any: they notice it
      for (int k = 1; k < kCraftCount; ++k)
        if (onShow[k] && (shelf < 0 || talkHash(uint32_t(c.day) * 7u + uint32_t(k)) % 2u)) shelf = k;
      if (shelf >= 0) {
        snprintf(w, sizeof w, "I brought you a %s! Oh, and is that a %s on your shelf? Did you make it? It's lovely.",
                 kErrandItems[it][0], kErrandItems[kItemCraft + shelf][0]);
        snprintf(t, sizeof t, "you have come to call on the traveller at their new home: give them a %s you brought, and admire the %s they made, on their shelf.",
                 kErrandItems[it][0], kErrandItems[kItemCraft + shelf][0]);
        s = {w, t, {kErrandItems[it][1], kErrandItems[kItemCraft + shelf][1]}, -1};
        s.writtenOnly = true;
        m.friendship = std::min(100, m.friendship + 1);  // (a little closer for being shown it)
        return true;
      }
      snprintf(w, sizeof w, "I was passing and thought I'd see how you're settling in. I brought you a %s!", kErrandItems[it][0]);
      snprintf(t, sizeof t, "you have come to call on the traveller at their new home: say hello and give them a %s you brought.", kErrandItems[it][0]);
      s = {w, t, {kErrandItems[it][1]}, -1};
      s.writtenOnly = true;
      return true;
    }
    // the harvest feast, now: glad you came (once a day each)
    if (c.feast == 3 && m.feastDay != c.day) {
      m.feastDay = c.day;
      static const char *kNow[] = {"Happy harvest! Help yourself, there's more bread than we'll ever eat.",
                                   "You came! The whole village at one table. This is the best day of the autumn.",
                                   "Try the pie, it's the last of the berries. Winter's coming, but today we eat!"};
      s = {kNow[talkHash(uint32_t(c.day) * 23u + uint32_t(i) * 101u + c.seed) % 3u],
           "it's the harvest feast: the village is eating together at long tables by the fire on the green, the last day of autumn. Greet the traveller warmly and offer them food.",
           {"harvest"}, -1};
      m.friendship = std::min(100, m.friendship + kFriendTalk);
      return true;
    }
    // midwinter night, now: a little present from each (once a night each)
    if (c.midwinter == 3 && m.winterDay != c.day) {
      m.winterDay = c.day;
      const int it = kGiftItems[talkHash(uint32_t(c.day) * 389u + uint32_t(i) * 53u + c.seed) % uint32_t(kGiftCount)];
      bag.resize(size_t(kItemKinds));
      const bool room = bag[size_t(it)] < bagMax();
      if (room) ++bag[size_t(it)];
      static const char *kNow[] = {"Happy midwinter! From here the days get longer. This is for you: a %s.",
                                   "There you are! Come and stand by the fire. I brought you something, a %s. Happy midwinter!",
                                   "The longest night, and the whole village out in the snow. Here, a %s for you. Happy midwinter!"};
      char w[200], t[300];
      snprintf(w, sizeof w, kNow[talkHash(uint32_t(c.day) * 29u + uint32_t(i) * 7u + c.seed) % 3u], kErrandItems[it][0]);
      snprintf(t, sizeof t, "it's midwinter night: the village is gathered round the fire on the green in the snow, under lanterns. Wish the traveller a happy midwinter and give them a %s as a little present.", kErrandItems[it][0]);
      s = {w, t, {kErrandItems[it][1]}, -1};
      if (!room) { s.written = "Happy midwinter! I'd give you something, but your bag looks full already."; s.task = "it's midwinter night by the fire on the green. Wish the traveller a happy midwinter."; s.must = {"midwinter"}; }
      m.friendship = std::min(100, m.friendship + kFriendTalk);
      return true;
    }
    // lantern night, now: glad you came (once a day each)
    if (c.festival == 3 && m.festDay != c.day) {
      m.festDay = c.day;
      static const char *kNow[] = {"You came! Isn't it lovely? Lantern night is my favorite night of the year.",
                                   "There you are! Stay till ten, when we let the lanterns go. Make a wish on yours.",
                                   "The whole village is out tonight. My mother said the lanterns carry our thanks up to the stars."};
      s = {kNow[talkHash(uint32_t(c.day) * 17u + uint32_t(i) * 101u + c.seed) % 3u],
           "it's lantern night: the village has gathered round the fire on the green, paper lanterns glowing overhead; at ten they let them rise into the sky. Greet the traveller warmly, glad they came.",
           {"lantern"}, -1};
      m.friendship = std::min(100, m.friendship + kFriendTalk);  // (glad you came: a little more than a day's talk)
      return true;
    }
    // at work: some of what they made, for a friend (once a day), or a word about the work
    if (size_t(i) < c.atWork.size() && c.atWork[size_t(i)]) {
      const int jb = job(i), sn = seasonOf(c.day), it = jobProduct(jb, sn);
      const uint32_t hw = talkHash(uint32_t(c.day) * 389u + uint32_t(i) * 53u + uint32_t(m.talks));
      if (jb == kJobFisher && !rod && friendLevel(m.friendship) >= 1) {  // the fisher's old rod, for a friend who keeps coming by
        rod = true;
        m.friendship = std::min(100, m.friendship + kFriendTalk);
        s = {"You're always watching me fish. Here, have my old rod, I've a new one. Face the water and cast, and when the float dips, pull!",
             "you are fishing; give the traveller your old fishing rod, since they keep stopping to watch. Tell them: face the water, cast, and pull when the float dips.",
             {"rod"}, -1};
        s.writtenOnly = true;  // (how to fish: said as written)
        return true;
      }
      if (jb == kJobWoodcutter && !axe && friendLevel(m.friendship) >= 1) {  // the woodcutter's old axe, once you're friendly
        axe = true;
        m.friendship = std::min(100, m.friendship + kFriendTalk);
        s = {"You've swung mine often enough. Here, take my old axe, I've a new one. There's deadwood all over the island, fallen branches and old stumps. Split it and it's yours.",
             "you are chopping wood; give the traveller your old axe, since they keep coming by. Tell them there's deadwood all over the island to split for firewood.",
             {"axe"}, -1};
        s.writtenOnly = true;
        return true;
      }
      if (jb == kJobWoodcutter && axe && woodChopped > 0 && (hw & 2u)) {  // they've seen you at it
        char w[200];
        snprintf(w, sizeof w, woodChopped >= 10 ? "%d bundles with my old axe? You'll have the whole island tidied!"
                                                : "%d bundles split already? Keep your back straight and let the axe do the work.", woodChopped);
        s = {w, "you are chopping wood; you gave the traveller your old axe and they've split " + std::to_string(woodChopped) + " bundles of firewood with it. Praise them kindly.", {"axe"}, woodChopped};
        return true;
      }
      if (jb == kJobFisher && rod && fishCaught > 0 && (hw & 2u)) {  // they've seen you at it
        char w[200];
        if (bigFish > 0) snprintf(w, sizeof w, "I hear you landed a big one! %d fish so far? You'll put me out of work.", fishCaught);
        else snprintf(w, sizeof w, "%d fish on my old rod already? It never caught that many for me!", fishCaught);
        s = {w, "you are fishing; you gave the traveller your old rod and they've caught " + std::to_string(fishCaught) + " fish with it. Tease them kindly about it.", {"fish"}, fishCaught};
        return true;
      }
      if (it >= 0 && friendLevel(m.friendship) >= 1 && m.workGiftDay != c.day) {
        static const char *kGive[] = {"", "Good catch this morning! Here, take a fish home with you.",
                                      "Look at these! Take a basket of vegetables, I've more than I can eat.",
                                      "Here, a bundle of firewood for you. Keeps the chill out at night.", ""};
        static const char *kGiveTask[] = {"", "you are fishing; give the traveller a fresh fish from your catch, as a friend.",
                                          "you are working in your field; give the traveller a basket of your vegetables, as a friend.",
                                          "you are chopping wood; give the traveller a bundle of firewood, as a friend.", ""};
        const char *give = kGive[jb], *task = kGiveTask[jb];
        if (jb == kJobFisher && sn == kWinter) {
          give = "Pulled this fish up through the ice at dawn. Here, take it home and get warm.";
          task = "you are fishing through a hole in the ice; give the traveller a fish you caught, as a friend.";
        } else if (jb == kJobFarmer && sn == kAutumn) {  // the harvest: two
          give = "The harvest's in and it's a good one! Take two baskets of vegetables, go on.";
          task = "you are bringing in the harvest; give the traveller two baskets of your vegetables, as a friend.";
          addToBag(it, i);
        } else if (jb == kJobFarmer && sn == kWinter) {
          give = "Nothing grows in the frost, so I split logs for the fire. Here, a bundle of firewood for you.";
          task = "it's winter and nothing grows, so you are splitting logs at the village woodpile; give the traveller a bundle of firewood, as a friend.";
        }
        m.workGiftDay = c.day;
        addToBag(it, i);
        giftItem = -1;  // (the line says it)
        s = {give, task, {kErrandItems[it][1]}, -1};
        s.writtenOnly = true;
        return true;
      }
      if (jb != kJobNone && (hw & 1u)) {
        static const char *kWork[][3] = {
            {"", "", ""},
            {"Shh, you'll scare the fish! ...Only joking. Nothing's biting anyway.", "The fish are slow this morning. Patience is the whole trick.",
             "Hello! Best spot on the lake, this. Don't tell anyone."},
            {"Hello! These rows won't hoe themselves.", "The soil's good this year. Should be a fine harvest.", "Mind the seedlings, they've only just come up!"},
            {"Stand back a bit, chips fly! Hello there.", "Hard work, but a warm house all winter is worth it.", "Hello! This one's a tough old tree."},
            {"Hello! I keep the green tidy for everyone.", "Somebody has to sweep up all these leaves.", "Morning! The lamps need trimming later, too."}};
        static const char *kWorkTask[] = {"", "you are fishing at the lake; greet the traveller and chat about the fishing.",
                                          "you are hoeing your field; greet the traveller and chat about your crops.",
                                          "you are chopping wood; greet the traveller and chat about the work.",
                                          "you are sweeping the village green; greet the traveller and chat about keeping it tidy."};
        // the season's own lines, half the time (the farmer and keeper: always, once their work has changed)
        static const char *kSeasonWork[4][kJobKinds][3] = {
            {{"", "", ""},  // spring
             {"The ice is gone and the fish are hungry. Good time to be out early.", "Spring mornings on the lake, there's nothing like it.", "Hello! The water's still cold, but they're biting."},
             {"Hello! Mind where you step, I've just sown that row.", "A handful at a time, nice and even. That's the trick with seed.", "Sowing's done by the end of the week, if the rain holds off."},
             {"Hello! Sap's rising. The wood's wet this time of year.", "Spring's for clearing the fallen ones from the winter storms.", "Stand back a bit, chips fly! Hello there."},
             {"Hello! The green's waking up. Look at all the flowers!", "Spring cleaning, for the whole village.", "Morning! Just sweeping up the last of winter."}},
            {{"", "", ""},  // summer
             {"Shh, you'll scare the fish! ...Only joking. Nothing's biting anyway.", "The fish are slow this morning. Patience is the whole trick.", "Hello! Best spot on the lake, this. Don't tell anyone."},
             {"Hello! These rows won't hoe themselves.", "The soil's good this year. Should be a fine harvest.", "Mind the seedlings, they've only just come up!"},
             {"Stand back a bit, chips fly! Hello there.", "Hot work in the sun, but a warm house all winter is worth it.", "Hello! This one's a tough old tree."},
             {"Hello! I keep the green tidy for everyone.", "Lovely day for it. The grass is growing faster than I can keep up.", "Morning! The lamps need trimming later, too."}},
            {{"", "", ""},  // autumn
             {"The fish are fattening up for winter. So am I!", "Cold mornings now, but the fishing's good.", "Hello! Not many more weeks before the ice comes."},
             {"Hello! The harvest's in and it's a good one.", "Busy, busy! Everything has to be in before the frost.", "Look at this basket! Best year in a long while."},
             {"Every log now is a warm evening in winter.", "Hello! Stocking up, before the snow comes.", "The pile by the fire needs to be twice this. Back to it!"},
             {"Hello! Leaves, leaves, leaves. I sweep and the trees drop more.", "I pile them up, the wind takes them back. Every year!", "Morning! Mind the leaf piles, the children love jumping in them."}},
            {{"", "", ""},  // winter
             {"Hello! Cut the hole myself this morning. The ice is thick enough to stand on.", "Fishing through the ice is a slow business, but it's peaceful.", "Brr! The fish don't mind the cold, but my fingers do."},
             {"Nothing grows in the frost, so I split logs for the fire. Hello!", "Hello! The field's asleep under the snow till spring.", "The woodcutter can't keep up in this cold, so I help."},
             {"Hello! The fire eats the logs faster than I can cut them in this cold.", "Cold hands, warm house. That's the deal.", "Stand back a bit, chips fly! Hello there."},
             {"Hello! Somebody has to dig the paths out.", "Snow, snow and more snow. Mind the heaps!", "Morning! I'll have the green clear by noon, you'll see."}}};
        static const char *kSeasonTask[4] = {"it is spring", "it is summer", "it is autumn", "it is winter"};
        const bool own = jb == kJobFarmer || jb == kJobKeeper || (hw & 8u);
        if (own) {
          char t[300];
          snprintf(t, sizeof t, "%s and you are %s; greet the traveller and chat about the work.", kSeasonTask[sn], jobDoing(jb, sn));
          s = {kSeasonWork[sn][jb][(hw >> 1) % 3u], t, {}, -1};
        } else s = {kWork[jb][(hw >> 1) % 3u], kWorkTask[jb], {}, -1};
        return true;
      }
    }
    // at home at their table (you've looked in at the door): a welcome, half the time
    if (size_t(i) < c.atHome.size() && c.atHome[size_t(i)]) {
      const uint32_t hh = talkHash(uint32_t(c.day) * 577u + uint32_t(i) * 41u + uint32_t(m.talks));
      if (hh & 1u) {
        static const char *kEvening[] = {"Oh, hello! Come in, come in. I've just put the kettle on.",
                                         "Evening! We're just sitting down to supper. Stay a moment.",
                                         "You're out late! Mind the step. It's cosy in here, isn't it?"};
        static const char *kMorning[] = {"Morning! You're up early. Have a bite of bread before you go.",
                                         "Good morning! Just a quick breakfast, then off to work.",
                                         "Oh, hello! The kettle's still warm, if you'd like a cup."};
        const bool morning = c.atHome[size_t(i)] == 2;
        s = {(morning ? kMorning : kEvening)[(hh >> 1) % 3u],
             morning ? "you are at home having breakfast at your table early in the morning, and the traveller has looked in at your door; welcome them warmly."
                     : "you are at home of an evening, sitting at your table, and the traveller has looked in at your door; welcome them in warmly.",
             {}, -1};
        return true;
      }
    }
    // remembering last time
    if (m.orbTold >= 0) {
      const bool found = !(c.alive >> m.orbTold & 1u);
      m.orbTold = -1;
      if (found) s = {"Hello again! You found the orb I told you about. Well done!",
                      "greet the traveller again and say well done: they found the glowing orb you told them about last time.", {"orb"}, -1};
      else s = {"Hello again! Any luck with that orb I told you about?",
                "greet the traveller again and ask whether they found the glowing orb you told them about last time.", {"orb"}, -1};
      return true;
    }
    if (m.poiTold >= 0 && (c.discovered >> m.poiTold & 1u)) {
      const std::string &p = c.pois[m.poiTold];
      m.poiTold = -1;
      snprintf(w, sizeof w, "Hello again! So you made it to %s. Worth the walk?", p.c_str());
      snprintf(t, sizeof t, "greet the traveller again; they went to %s since you suggested it. Ask if it was worth it.", p.c_str());
      s = {w, t, {p}, -1};
      return true;
    }
    if (missedLine(c, i, s)) return true;  // a friend you've not seen in days (before their present: that keeps)
    if (companyLine(c, i, s)) return true;  // how they like your company: every day, or with some room
    if (interestLine(c, i, s)) return true;  // what you said you love is their work: lend a hand
    if (partyLine(c, i, s)) return true;  // your party: how it went, sorry I missed it, or where was my invitation
    if (spiritLine(c, i, s)) return true;  // the old stories of the forest spirit (to those with the magic), or having met it
    if (m.friendship >= 80 && (m.presentDay < 0 || c.day - m.presentDay >= 3)) {  // a close friend: a present
      int from = -1;
      const int ik = interestKnown(c, i, from), ig = ik >= 0 ? kInterestGift[ik] : -1;
      const bool forIt = ig >= 0 && (talkHash(uint32_t(c.day) * 71u + uint32_t(i)) & 1u);  // (half the time: something for what you love)
      const int dk = dislikeKnown(c, i), dg = dk >= 0 ? kInterestGift[dk] : -1;  // (never what you said you can't abide)
      int it = forIt ? ig : kGiftItems[talkHash(uint32_t(c.day) * 131u + uint32_t(i) * 17u + c.seed) % uint32_t(kGiftCount)];
      for (int q = 1; it == dg && q < kGiftCount; ++q) it = kGiftItems[(talkHash(uint32_t(c.day) * 131u + uint32_t(i) * 17u + c.seed) + uint32_t(q)) % uint32_t(kGiftCount)];
      m.presentDay = c.day;
      addToBag(it, i);
      giftItem = -1;  // (the line says it)
      if (forIt && from == -2) snprintf(w, sizeof w, "You're always %s, so I saved this %s for you. Don't argue!", kInterestSeenAt[ik], kErrandItems[it][0]);
      else if (forIt && from == i) snprintf(w, sizeof w, "You said you love %s, so I saved this %s for you. Don't argue!", kInterestWord[ik], kErrandItems[it][0]);
      else if (forIt) snprintf(w, sizeof w, "%s says you love %s - so I saved this %s for you. Don't argue!", c.names[size_t(from)], kInterestWord[ik], kErrandItems[it][0]);
      else snprintf(w, sizeof w, "I saved this %s for you. Don't argue, that's what friends are for!", kErrandItems[it][0]);
      snprintf(t, sizeof t, "you are close friends with the traveller; give them a %s you saved for them, warmly.", kErrandItems[it][0]);
      s = {w, t, {kErrandItems[it][1]}, -1};
      s.writtenOnly = true;
      return true;
    }
    if (reactLine(c, i, s)) return true;   // what you carry, horns or wings, soaked, up late; your heartbreak
    if (outfitLine(c, i, s)) return true;  // your clothes: something they made you, or noticing what's new
    if (goalLine(c, i, s)) return true;    // a life goal you've finished: the talk of the village
    if (projLine(c, i, s)) return true;    // the village project: brought up, or a stage done
    if (yardLine(c, i, s)) return true;    // something new in your yard
    if (petLine(c, i, s)) return true;     // your pet, met; or word of a stray
    if (memoryLine(c, i, s)) return true;  // something you did together (every third day at most)
    if (aboutYouLine(c, i, s)) return true;  // what you told them (or someone) about yourself
    if (jokeLine(c, i, s)) return true;    // your inside joke
    const uint32_t hv = talkHash(uint32_t(m.talks) + 7u * uint32_t(i));
    if (friendLevel(m.friendship) >= 2 && (hv & 1u)) {
      if (friendLevel(m.friendship) == 3) s = {kCloseHello[c.traitOf(i) % 10], "greet the traveller, one of your closest friends, with real warmth.", {}, -1};
      else s = {"Ah, a friendly face! Good to see you again.", "greet the traveller, a friend of yours, warmly.", {}, -1};
      return true;
    }
    if (m.helped && (hv & 2u)) {
      s = {"Hello again! I haven't forgotten your help, you know.",
           "greet the traveller again and say you still remember the favor they did for you.", {}, -1};
      return true;
    }
    (void)me;
    return false;
  }

 public:
  // Lending a worker a hand (talk choice 6 while they're at work, any friendship): r is their
  // answer. True: they take you up on it (main.cpp: kLendTime of work beside them, then lendDone).
  bool lendOffer(const VillageCtx &c, int i, std::string &r) const {
    if (size_t(i) >= mem.size() || job(i) == kJobNone) { r = "Thank you, but I'm managing fine."; return false; }
    if (mem[size_t(i)].lentDay == c.day) { r = "You've done your share today! Come back tomorrow, if you like."; return false; }
    const int sn = seasonOf(c.day);
    switch (job(i)) {
      case kJobFisher:
        r = sn == kWinter ? "Here, take my spare line and fish the hole with me. Shout if it bites!"
                          : "Grab my spare rod and stand there. Watch the float, and don't splash!";
        break;
      case kJobFarmer:
        r = sn == kSpring ? "Take a handful from the seed bag and scatter it along the row. Thinly, now!"
          : sn == kAutumn ? "Grab a basket! Cut them low and stack them gently."
          : sn == kWinter ? "Take the other axe and split a few logs with me. Keeps us both warm!"
                          : "There's a spare hoe. Take the next row, and mind the seedlings!";
        break;
      case kJobWoodcutter: r = "Grab the other axe and help me with this one. Swing from the hip!"; break;
      default:
        r = sn == kAutumn ? "Take a broom and help me heap these leaves up."
          : sn == kWinter ? "Grab a shovel. The paths first, then round the fire."
                          : "There's a spare broom. You take that side of the green!";
    }
    return true;
  }
  // The work's done: they're friendlier, and give you some of it to take home (its item, or -1:
  // the keeper of the green has nothing to give, or your bag is full). r: what they say.
  int lendDone(const VillageCtx &c, int i, std::string &r) { const int it = lendDoneWork(c, i, r); r += lessonDone(c, i); return it; }  // (your teacher: a lesson too)
  int lendDoneWork(const VillageCtx &c, int i, std::string &r) {
    if (size_t(i) >= mem.size()) return -1;
    NpcMemory &m = mem[size_t(i)];
    m.lentDay = c.day;
    m.friendship = std::min(100, m.friendship + kFriendLent);
    remember(i, kMemLend, c.day, job(i));
    const int it = jobProduct(job(i), seasonOf(c.day));
    if (it < 0) { r = "Many hands make light work! Thank you. The green's never looked so tidy."; return -1; }
    bag.resize(size_t(kItemKinds));
    if (bag[size_t(it)] >= bagMax()) { r = "Thank you, that was a real help! I'd give you some, but your bag's full."; return -1; }
    addToBag(it, i);
    giftItem = -1;  // (the line says it)
    r = it == kItemFish ? "Thanks for the help! Here, one of today's catch is yours."
      : it == kItemVegetables ? "Good work! Take a basket of vegetables home with you."
                              : "Good work! That's a bundle of firewood for you. You earned it.";
    if (job(i) == kJobWoodcutter && !axe) {  // the first hand you lend the woodcutter: the axe is yours
      axe = true;
      r = "You've a good swing! Keep that axe, I've a spare. There's deadwood all over the island, fallen branches by the trees. Split it and it's yours. And take this bundle too.";
    }
    return it;
  }
  // The player gives villager i one `item` from the bag: their reaction (false: not in the bag).
  bool give(const VillageCtx &c, int i, int item, TalkSpecial &s) {
    if (!giveOne(c, i, item, s)) return false;
    if (const int k = expectOf(c, i); k >= 0 && expecting[size_t(k)].crave == item && expecting[size_t(k)].craveDay >= c.day - 1) {  // what she's been craving
      Expecting &e = expecting[size_t(k)];
      e.care += 3; e.crave = -1;
      mem[size_t(i)].friendship = std::min(100, mem[size_t(i)].friendship + 4);
      addLift(i, float(c.day) * 24.f + c.hour, 20, kMoodHappy);
      static const char *kYum[3] = {"Oh! Oh, that's exactly it. How did you know? Don't watch me eat it - no, stay. Mmm.",
                                    "You remembered! The baby's kicking - I think that's a thank you. It's certainly mine.",
                                    "That's what I've been dreaming of all day. You're an angel. A slightly blurry angel; I'm so tired."};
      s.written = kYum[uint32_t(c.day + i) % 3u];
      s.task = "you are carrying a baby and the traveller brings you exactly the food you've been craving; thank them, delighted.";
      s.must.clear(); s.number = -1; s.writtenOnly = true;
      return true;
    }
    if (i == sweet && ailDay >= 0 && careFor(c)) {  // (your poorly partner: a gift is looking after them)
      s.written = careThanks(c, item);
      s.task = "you are poorly and the traveller, your partner, brings you something; thank them tenderly."; s.must.clear(); s.number = -1; s.writtenOnly = true;
    }
    if (!upset(i)) if (const int y = annivHonour(c, i)) {  // (on your anniversary)
      s.written = std::string(y <= 1 ? "A present, today of all days! " : "A present - you remembered! ") + annivThanks(y);
      if (s.written.size() > 170) s.written = annivThanks(y);
      s.task = "the traveller, your partner, gives you a present on your wedding anniversary; thank them lovingly.";
      s.must = {"anniversary"}; s.number = -1; s.writtenOnly = true;
    }
    return true;
  }
  bool giveOne(const VillageCtx &c, int i, int item, TalkSpecial &s) {
    if (item < 0 || item >= kItemKinds || bag[size_t(item)] <= 0 || size_t(i) >= mem.size()) return false;
    if (const int k = spiritAt(i); k >= 0) {  // a spirit, given what it loves, once a night: its trust grows (what it teaches, gives)
      const bool liked = item == kSpiritLikes[k][0] || item == kSpiritLikes[k][1] || (kSpiritLikes[k][1] < 0 && isDish(item));
      const int night = nightOf(c.day, c.hour);
      if (liked && spiritNight[k] != night) {
        std::string line;
        spiritTake(k, night, item, line);
        NpcMemory &m = mem[size_t(i)];
        m.friendship = std::min(100, m.friendship + kFriendLiked); m.giftDay = c.day;
        remember(i, kMemGift, c.day, item);
        s = {line, "", {}, -1}; s.writtenOnly = true;
        giftItem = giftFrom = -1;
        return true;
      }
    }
    bringForward(i);
    --bag[size_t(item)];
    if (isDish(item)) ++life.dishGifts;
    NpcMemory &m = mem[size_t(i)];
    const char *what = kErrandItems[item][0], *word = kErrandItems[item][1];
    char w[200], t[256];
    NpcNeed &d = needs[size_t(i)];
    if ((d.kind == kNeedBorrow && d.item == item) || (d.kind == kNeedSick && item == kItemHerbs) || (d.kind == kNeedMeal && d.item == item)) {  // just what they needed
      const bool sick = d.kind == kNeedSick, meal = d.kind == kNeedMeal;
      snprintf(w, sizeof w, sick ? "Herbs! You had some with you? I'll brew them right away. Thank you!"
                            : meal ? "You cooked me a %s? Oh, that's just what I needed tonight. Thank you!" : "You had %s with you? Just what I needed. Thank you!", meal ? what : word);
      snprintf(t, sizeof t, sick ? "you are ill; the traveller gives you herbs they had with them. Thank them warmly."
                            : meal ? "you were too tired to cook; the traveller gives you some %s they cooked. Thank them warmly."
                                   : "the traveller gives you some %s, just what you had run out of. Thank them warmly.", word);
      s = {w, t, {word}, -1};
      s.writtenOnly = true;
      if (errand.kind != kErrNone && errand.giver == i) finish(i);  // their errand, done another way
      else { d = NpcNeed{}; ++favors; ++m.helped; m.friendship = std::min(100, m.friendship + kFriendHelp); lastHelped_ = i; }
      remember(i, kMemHelp, c.day);
      giftItem = giftFrom = -1;  // no reward for a gift
      m.giftDay = c.day;
      return true;
    }
    if (item == potionItem(kPotMend)) {  // heartmend: whatever stood between you melts away (and if nothing did, a warm glow)
      const bool was = m.upsetDay >= 0 || m.hurt > 0;
      const int mt = magicTaste(c.traitOf(i));
      snprintf(w, sizeof w, "%s", !was ? "It tastes of honey and rain. I feel... lighter, somehow. Thank you."
                                  : mt < 0 ? "I don't hold with brews... oh. Oh, I can't even remember why I was cross. Come here, you."
                                           : "Oh... it's like a knot coming undone. I'm not cross any more. I'm glad you're here.");
      snprintf(t, sizeof t, "%s", was ? "you were upset with the traveller; they give you heartmend, a brew, and the hurt melts away. Make up warmly."
                                      : "the traveller gives you heartmend, a gentle brew; you feel lighter. Thank them.");
      if (m.upsetDay >= 0) remember(i, kMemMadeUp, c.day);
      m.upsetDay = -1; m.hurt = 0; m.amends = 0;
      m.friendship = std::min(100, m.friendship + (was ? 6 : kFriendGift));
      addLift(i, float(c.day) * 24.f + c.hour, 15, kMoodHappy);
      s = {w, t, {"heartmend"}, -1}; s.writtenOnly = true;
      m.giftDay = c.day;
      return true;
    }
    if (item == potionItem(kPotTruth) && m.upsetDay < 0) {  // truth tea: they tell you all their tastes, things and doings alike
      const int lv = loveAct(c, i), hv = hateAct(c, i);
      snprintf(w, sizeof w, "Truth tea? Plainly, then: I love a %s; never give me a %s. I love %s, and I can't abide %s.",
               kErrandItems[likes(c, i)][0], kErrandItems[dislikes(c, i)][0], kLoveWords[lv], kHateWords[hv]);
      snprintf(t, sizeof t, "the traveller gives you truth tea; tell them frankly your favorite thing, the thing you dislike, what you love to do and what you can't abide.");
      m.likeKnown = 1; m.tasteKnown |= 3;
      m.friendship = std::min(100, m.friendship + kFriendGift);
      s = {w, t, {"tea"}, -1}; s.writtenOnly = true;
      m.giftDay = c.day;
      return true;
    }
    if (item == potionItem(kPotLove) && m.upsetDay < 0) {  // a love potion: sweet on you today (if their heart is free to be)
      const int mt = magicTaste(c.traitOf(i)), how = loveHow(c, i);
      static const char *kSaid[5] = {
          "It tastes of roses... oh. Oh my. Have you always had such lovely eyes?",
          "Oh! It's ever so sweet. I feel all fluttery - but my heart's spoken for, you know. What was in that?",
          "Oh, that's warm right through. I'm fond of you, I truly am - as the very best of friends.",
          "Roses and berries... You know I'm yours already, you goose. But I'll take it.",
          "It tastes like a summer fair! Can I have another?"};
      snprintf(w, sizeof w, "%s", how == 0 && mt < 0 ? "Did you put something in this? It's... oh. Never mind. Have you always been this handsome? Or pretty. Both."
                                  : kSaid[how]);
      snprintf(t, sizeof t, "%s", how == 0 ? "the traveller gives you a love potion they brewed; you feel giddy and sweet on them for the day. Flirt a little, blushing."
                                  : how == 1 ? "the traveller gives you a love potion, but your heart belongs to someone else; you feel fluttery and laugh it off kindly."
                                  : how == 2 ? "the traveller gives you a love potion; you aren't the romantic kind, so it just makes you feel warmly fond of them as a friend."
                                  : how == 3 ? "you are the traveller's sweetheart; they give you a love potion. Tease them fondly that you're already theirs."
                                             : "the traveller gives you a sweet rosy drink; you are young and it just tastes lovely. Be delighted by the taste.");
      loveDay.resize(mem.size(), -1);
      if (how == 0) loveDay[size_t(i)] = c.day;
      m.friendship = std::min(100, m.friendship + (how == 0 || how == 3 ? 6 : how == 2 ? 4 : 2));
      addLift(i, float(c.day) * 24.f + c.hour, how == 0 || how == 3 ? 15 : 8, kMoodHappy);
      s = {w, t, {}, -1}; s.writtenOnly = true;
      m.giftDay = c.day;
      return true;
    }
    if (m.upsetDay >= 0) {  // upset with you: a gift they'd like is a start (they forgive sooner: sorry)
      const bool nice = isDish(item) || isCraft(item) || isGrown(item) || item == likes(c, i) || item == potionItem(kPotFriend);
      if (item == dislikes(c, i)) { snprintf(w, sizeof w, "A %s? Is that meant to make it better?", what); hurtBy(c, i, 10, kWhyGift); }
      else if (nice) { snprintf(w, sizeof w, "A %s... Well. That's a start, I suppose. Thank you.", what); m.amends = 1; }
      else snprintf(w, sizeof w, "A %s. Thank you. I'm still a bit hurt, though.", what);
      snprintf(t, sizeof t, "you are upset with the traveller, who gives you a %s; accept it coolly.", what);
      s = {w, t, {word}, -1};
      s.writtenOnly = true;
      m.giftDay = c.day;
      return true;
    }
    int df;
    if (m.giftDay == c.day) {
      df = 1;
      snprintf(w, sizeof w, "Another gift? A %s! You're too kind, really.", what);
      snprintf(t, sizeof t, "the traveller gives you a %s, their second gift today. Thank them, a little embarrassed.", what);
    } else if (isDish(item)) {  // home cooking: everyone likes that
      df = kFriendDish;
      snprintf(w, sizeof w, "A %s, and you cooked it yourself? It smells wonderful. Thank you!", what);
      snprintf(t, sizeof t, "the traveller gives you some %s they cooked themselves. Be delighted.", word);
    } else if (isGrown(item)) {  // home-grown
      df = kFriendGrown;
      snprintf(w, sizeof w, "From your own garden? Look at that %s! Thank you, I'll cook something good with it.", word);
      snprintf(t, sizeof t, "the traveller gives you a %s they grew in their own garden. Be pleased and thank them.", what);
    } else if (item == potionItem(kPotFriend)) {  // a friendship brew: warms anyone (the wary drink it too, warily)
      const int mt = magicTaste(c.traitOf(i));
      df = kFriendBrew; addLift(i, float(c.day) * 24.f + c.hour, 12, kMoodHappy);
      snprintf(w, sizeof w, "%s", mt > 0 ? "A friendship brew? You made this? It's like drinking a summer evening. Oh, I do like you."
                                 : mt < 0 ? "A brew? I don't hold with that sort of thing... oh. Oh, that's lovely, actually. Thank you."
                                          : "It tastes of berries and something I can't name. I feel all warm. Thank you, friend.");
      snprintf(t, sizeof t, "the traveller gives you a friendship brew they made, a little hedge magic; %s Thank them warmly.",
               mt > 0 ? "you love magic and are enchanted." : mt < 0 ? "you are wary of magic but it warms you anyway." : "you feel warm and fond of them.");
    } else if (isPotion(item)) {  // a charm given away: by their nature
      const int mt = magicTaste(c.traitOf(i));
      df = mt > 0 ? kFriendLiked : mt < 0 ? 0 : kFriendGift;
      snprintf(w, sizeof w, mt > 0 ? "A %s? Real hedge magic! I've always wanted one. Thank you!"
                            : mt < 0 ? "A %s. Hm. I'm not one for charms and such, but... thank you, I suppose."
                                     : "A %s? How pretty. I'll keep it somewhere safe. Thank you.", what);
      snprintf(t, sizeof t, "the traveller gives you a %s, a little hedge magic they made; %s", what,
               mt > 0 ? "you love magic: be thrilled." : mt < 0 ? "you are wary of magic: thank them stiffly." : "thank them, charmed.");
    } else if (item == kItemPearl) {  // from the lake bed: a treasure to anyone
      df = kFriendCraft;
      snprintf(w, sizeof w, "%s", i == sweet ? "A pearl? From the lake, for me? Oh... I'll keep it forever. I mean it."
                                             : "A pearl! From the lake? I've never held one before. It's beautiful - thank you!");
      snprintf(t, sizeof t, "the traveller gives you a pearl they dived for in the lake. Be amazed and thank them warmly.");
    } else if (isCraft(item)) {  // made by hand: everyone likes that too
      df = kFriendCraft;
      snprintf(w, sizeof w, "A %s? Did you make this yourself? I'll treasure it. Thank you!", what);
      snprintf(t, sizeof t, "the traveller gives you a %s they made themselves. Be touched and thank them.", what);
    } else if (item == likes(c, i)) {
      df = kFriendLiked; m.likeKnown = 1;
      snprintf(w, sizeof w, "A %s! Oh, my favorite. How did you know?", what);
      snprintf(t, sizeof t, "the traveller gives you a %s, your favorite thing. Be delighted.", what);
    } else if (item == dislikes(c, i)) {
      df = kFriendDisliked; hurtBy(c, i, 14, kWhyGift);
      snprintf(w, sizeof w, "Oh... a %s. That's... thoughtful of you.", what);
      snprintf(t, sizeof t, "the traveller gives you a %s, which you do not like at all. Thank them politely but without warmth.", what);
    } else if (luckDay == c.day) {  // the four-leaf tonic: whatever you give is just the thing
      df = kFriendLiked;
      snprintf(w, sizeof w, "A %s! You know, that's exactly what I wanted today. How lucky!", what);
      snprintf(t, sizeof t, "the traveller gives you a %s, and somehow it's just what you wanted today. Be delighted.", what);
    } else {
      df = kFriendGift;
      snprintf(w, sizeof w, "A %s for me? Thank you, that's very kind.", what);
      snprintf(t, sizeof t, "the traveller gives you a %s as a gift. Thank them.", what);
    }
    if (birthdayToday(c, i) && df > 0 && m.giftDay != c.day) {  // a present on their birthday: it means more
      df += std::max(2, df / 2);
      const size_t L = strlen(w);
      snprintf(w + L, sizeof w - L, " On my birthday, too!");
    }
    s = {w, t, {word}, -1};
    s.writtenOnly = true;
    if (m.giftDay != c.day && (isDish(item) || isCraft(item) || isPotion(item) || item == kItemPearl || item == likes(c, i))) remember(i, kMemGift, c.day, item);  // (one to treasure)
    m.friendship = std::min(100, std::max(0, m.friendship + df));
    m.giftDay = c.day;
    return true;
  }

  // ---- the market (isMarketDay) -----------------------------------------------------------
  // What's left at villager i's stall today: good k (stallGood). Fresh stock each market day.
  int stallLeft(int day, int i, int k) {
    if (stockDay != day) { stockDay = day; stock.assign(mem.size() * 2, kStallStock); }
    return size_t(2 * i + k) < stock.size() ? stock[size_t(2 * i + k)] : 0;
  }
  // You swap one `item` from the bag for villager i's good k: 0 swapped (got: how many, 2 for
  // something they like, a dish, something grown or made; 1 else), 1 not in the bag, 2 it's what
  // they sell, 3 they don't want it, 4 sold out, 5 no room in the bag. r: what they say.
  int swap(const VillageCtx &c, int i, int k, int item, int &got, std::string &r) {
    got = 0;
    const int good = stallGood(job(i), seasonOf(c.day), k);
    char w[220];
    if (good < 0 || size_t(i) >= mem.size()) return 1;
    const char *gw = kErrandItems[good][1], *what = item >= 0 && item < kItemKinds ? kErrandItems[item][0] : "";
    if (item < 0 || item >= kItemKinds || bag[size_t(item)] <= 0) return 1;
    if (stallLeft(c.day, i, k) <= 0) { snprintf(w, sizeof w, "Sorry, that's the last of the %s gone. Come early next time!", gw); r = w; return 4; }
    if (item == good || item == stallGood(job(i), seasonOf(c.day), 1 - k)) { snprintf(w, sizeof w, "I've plenty of %s here! Bring me something else.", kErrandItems[item][1]); r = w; return 2; }
    if (item == dislikes(c, i)) { snprintf(w, sizeof w, "A %s? Oh, I've no use for one of those, sorry.", what); r = w; return 3; }
    const bool liked = item == likes(c, i) || isDish(item) || isGrown(item) || isCraft(item);
    got = std::min(liked ? 2 : 1, bagMax() - bag[size_t(good)]);
    if (got <= 0) { r = "Your bag's too full for any more of those!"; return 5; }
    --bag[size_t(item)]; bag[size_t(good)] += got; stock[size_t(2 * i + k)] -= 1;
    NpcMemory &m = mem[size_t(i)];
    if (m.tradeDay != c.day) { m.tradeDay = c.day; m.friendship = std::min(100, m.friendship + kFriendTalk); }
    if (item == likes(c, i)) { m.likeKnown = 1; snprintf(w, sizeof w, "A %s! My favorite. Here, take two %s for it - fair's fair.", what, gw); }
    else if (liked) snprintf(w, sizeof w, "Ooh, a %s - that's worth two of mine. There you are!", what);
    else snprintf(w, sizeof w, "A %s for some %s? Done. Pleasure doing business!", what, gw);
    r = w;
    return 0;
  }
  int stockDay = -1; std::vector<int> stock;  // what's left at each stall (2 per villager), today's (not saved)

  // ---- stories (kStory) -----------------------------------------------------------------
  // Villager i's story (kStory*), -1: none (anyone without a job under kRetireAge).
  int storyKind(const VillageCtx &c, int i) const {
    switch (job(i)) {
      case kJobFisher: return kStoryBoat;
      case kJobFarmer: return kStoryScarecrow;
      case kJobKeeper: return kStoryBench;
      case kJobWoodcutter: return kStorySignpost;
      case kJobNone: return size_t(i) < c.ages.size() && c.ages[size_t(i)] >= kRetireAge ? kStoryFriends : -1;
      default: return -1;
    }
  }
  bool storyDone(int i) const { return size_t(i) < mem.size() && mem[size_t(i)].story >= kStoryChapters; }
  bool storyDone2(int i) const { return size_t(i) < mem.size() && mem[size_t(i)].story >= 2 * kStoryChapters; }  // (their second too)
  // The story villager i is on (or has finished): their first, then their second (-1: none).
  int storyNow(const VillageCtx &c, int i) const {
    const int k = storyKind(c, i);
    return k < 0 ? -1 : storyDone(i) ? k + kStoryFirsts : k;
  }
  // Who villager i sends you to: the woodcutter if wanted (and there is one), else someone else.
  int storyOther(const VillageCtx &c, int i, bool woodcutter) const {
    const int n = int(c.names.size());
    if (woodcutter) {  // (their own village's, else the other's)
      for (int j = 0; j < n; ++j) if (j != i && job(j) == kJobWoodcutter && c.groupOf(j) == c.groupOf(i)) return j;
      for (int j = 0; j < n; ++j) if (j != i && job(j) == kJobWoodcutter) return j;
    }
    const std::vector<int> nb = c.neighbours(i);
    const int m = int(nb.size()), at = int(std::find(nb.begin(), nb.end(), i) - nb.begin());
    if (m < 2) return -1;
    const int j = int(talkHash(c.seed * 61u + uint32_t(i) * 433u) % uint32_t(m - 1));
    return nb[size_t(j >= at ? j + 1 : j)];
  }
  // Can chapter ch (1..3) of villager i's story be done in this village? 1: yes, 0: never (no
  // woodcutter for firewood, no fire to cook on, no places), 2: not this season (it waits).
  int storyStepOk(const VillageCtx &c, int i, int k, int ch) const {
    if (k < 0 || ch < 1 || ch > kStoryChapters) return 0;
    const StoryStep &st = kStory[k][ch - 1];
    switch (st.kind) {
      case kErrBring:
        if (st.item == kItemFirewood) { for (int j = 0; j < int(c.names.size()); ++j) if (j != i && job(j) == kJobWoodcutter) return 1; return 0; }
        if (st.item < kItemHerbs || st.item > kItemBerries) return 1;
        return !c.forage ? 0 : inSeasonAhead(st.item, c.day) ? 1 : 2;
      case kErrMeal:
        if (!c.cooking) return 0;
        return !isDish(st.item) || recipeInSeason(kRecipes[dishOf(st.item)], c.day) ? 1 : 2;
      case kErrVisit: return c.pois.empty() ? 0 : 1;
      default: return storyOther(c, i, st.woodcutter) >= 0 ? 1 : 0;
    }
  }
  // The next chapter of villager i's story, as their errand (false: none today). Chapters the
  // village can't do are passed over (if none is left, the story is simply done); one that
  // needs what doesn't grow this season waits for it.
  bool storyOffer(const VillageCtx &c, int i, TalkSpecial &s) {
    NpcMemory &m = mem[size_t(i)];
    const int k = storyNow(c, i), second = k >= kStoryFirsts, base = second ? kStoryChapters : 0;
    if (k < 0 || young(c, i) || m.story >= 2 * kStoryChapters || friendLevel(m.friendship) < 1 + second || !errandRoom() || givesErrand(i) || lastHelped_ == i ||
        (m.story > 0 && m.storyDay + (m.story == kStoryChapters ? kStoryRest : 0) >= c.day))
      return false;
    int ch = m.story - base + 1, ok = 0;
    while (ch <= kStoryChapters && (ok = storyStepOk(c, i, k, ch)) == 0) ++ch;
    if (ok == 2) return false;
    if (ch > kStoryChapters) { m.story = base + kStoryChapters; m.storyDay = c.day; return false; }
    m.story = base + ch - 1;
    const StoryStep &st = kStory[k][ch - 1];
    Errand e;
    e.kind = st.kind; e.giver = i; e.story = k * 4 + ch; e.item = st.item; e.count = st.count;
    if (st.kind == kErrAsk || st.kind == kErrDeliver) e.target = storyOther(c, i, st.woodcutter);
    if (st.kind == kErrVisit) e.poi = int(talkHash(c.seed * 97u + uint32_t(i) * 7u) % uint32_t(c.pois.size()));
    if (st.kind == kErrMeal) { e.ix = c.fireX; e.iz = c.fireZ; }
    shelve();
    errand = e;
    s = storyLine(c, st.offer);
    ++m.errands;
    return true;
  }
  // One of the story's lines for the current errand, with its names, place and number filled in.
  TalkSpecial storyLine(const VillageCtx &c, const char *text) const {
    const Errand &e = errand;
    const std::string p = e.story / 4 == kStoryCrush ? std::string(kErrandItems[e.item][1])
                          : e.poi >= 0 && size_t(e.poi) < c.pois.size() ? c.pois[size_t(e.poi)] : "";
    TalkSpecial s{storyText(text, c.names[size_t(e.giver)], e.target >= 0 ? c.names[size_t(e.target)] : "", p), "", {}, -1};
    if (s.written.find(p) != std::string::npos && !p.empty()) s.must.push_back(p);  // (a place called North Cape is no direction)
    if (e.count > 0) s.number = e.count;
    s.writtenOnly = true;
    return s;
  }
  const StoryStep &storyStep() const { return kStory[errand.story / 4][errand.story % 4 - 1]; }
  // A story chapter done (who: the villager it ends with). The last one: more friendship, a
  // present, and news for the village; for old friends, the friend comes to see them today.
  void finishStory(const VillageCtx &c, int who) {
    if (errand.story / 4 == kStoryCrush) { finishCrush(c, who); return; }
    const int g = errand.giver, k = errand.story / 4, ch = errand.story % 4;
    NpcMemory &m = mem[size_t(g)];
    m.story = (k >= kStoryFirsts ? kStoryChapters : 0) + ch; m.storyDay = c.day;
    ++favors; ++m.helped;
    remember(g, kMemHelp, c.day);
    m.friendship = std::min(100, m.friendship + kFriendHelp + (ch == kStoryChapters ? kFriendStory : 0));
    if (ch == kStoryChapters) {
      if (k == kStoryFriends && errand.target >= 0) {
        meetA = errand.target; meetB = g; meetDay = c.day;
        mem[size_t(g)].metFriend = errand.target;
        mem[size_t(errand.target)].friendship = std::min(100, mem[size_t(errand.target)].friendship + kFriendHelped);
      } else {
        addToBag(kGiftItems[talkHash(c.seed * 13u + uint32_t(g) * 71u) % uint32_t(kGiftCount)], g);
      }
      news = Errand{}; news.kind = kErrStory; news.giver = g; news.target = errand.target; news.item = k; ++newsId;
      m.heardNews = mem[size_t(who)].heardNews = newsId;
      if (errand.target >= 0) mem[size_t(errand.target)].heardNews = newsId;
    }
    lastHelped_ = who;
    errand = Errand{};
    promote();
  }
  // The first line with villager i, if it moves their story on (false: not this time).
  bool storyGreeting(const VillageCtx &c, int i, TalkSpecial &s) {
    const Errand &e = errand;
    if (e.story < 0) return false;
    const StoryStep &st = storyStep();
    switch (e.kind) {
      case kErrAsk:
        if (e.target == i && !e.reached) { s = storyLine(c, st.reply); errand.reached = 1; return true; }
        if (e.giver == i && e.reached) break;
        return false;
      case kErrDeliver:  // the letter: it ends with them
        if (e.target != i) return false;
        s = storyLine(c, st.reply);
        finishStory(c, i);
        return true;
      case kErrBring:
        if (e.giver != i || bag[size_t(e.item)] < e.count) return false;
        bag[size_t(e.item)] -= e.count;
        break;
      case kErrMeal:
        if (e.giver != i || !hasMeal()) return false;
        --bag[size_t(e.item)];
        break;
      case kErrVisit:
        if (e.giver != i || !e.reached) return false;
        break;
      default: return false;
    }
    s = storyLine(c, st.thanks);
    s.number = -1;
    finishStory(c, i);
    return true;
  }

  // The reminder of the errand villager i gave you (false: they didn't give it).
  bool reminder(const VillageCtx &c, int i, TalkSpecial &s) const {
    if (errand.kind == kErrNone || errand.giver != i) return false;
    if (errand.story >= 0) { s = storyLine(c, storyStep().reminder); return true; }
    char w[200], t[256];
    switch (errand.kind) {
      case kErrDeliver: {
        const char *item = kErrandItems[errand.item][0], *to = c.names[errand.target];
        snprintf(w, sizeof w, "Don't forget my %s for %s!", item, to);
        snprintf(t, sizeof t, "remind the traveller to take your %s to %s.", item, to);
        s = {w, t, {kErrandItems[errand.item][1], to}, -1};
        break;
      }
      case kErrGather: {
        const char *word = kErrandItems[errand.item][1];
        snprintf(w, sizeof w, "Any luck with the %s? I need %d %s.", word, errand.count, itemPlural(errand.item));
        snprintf(t, sizeof t, "remind the traveller you need %d %s.", errand.count, itemPlural(errand.item));
        s = {w, t, {word}, errand.count};
        break;
      }
      case kErrMeal: {
        const char *word = kErrandItems[errand.item][1];
        snprintf(w, sizeof w, "Any luck with that %s? It takes %s, cooked on the village fire.", kErrandItems[errand.item][0], kRecipes[dishOf(errand.item)].words);
        snprintf(t, sizeof t, "remind the traveller of the %s you asked them to cook for you on the village fire.", word);
        s = {w, t, {word}, -1};
        s.writtenOnly = true;
        break;
      }
      case kErrBorrow: {
        const char *word = kErrandItems[errand.item][1], *to = c.names[errand.target];
        snprintf(w, sizeof w, "Did %s have any %s to spare?", to, word);
        snprintf(t, sizeof t, "ask the traveller whether %s had any %s to spare for you.", to, word);
        s = {w, t, {word, to}, -1};
        break;
      }
      case kErrFetch: {
        const char *item = kErrandItems[errand.item][0];
        const std::string &p = c.pois[errand.poi];
        if (errand.need == kNeedSick) {
          snprintf(w, sizeof w, "The herbs grow out by %s... I'd be so grateful.", p.c_str());
          snprintf(t, sizeof t, "you are ill; weakly remind the traveller of the herbs that grow at %s.", p.c_str());
          s = {w, t, {"herbs", p}, -1};
          break;
        }
        snprintf(w, sizeof w, "Any luck finding my %s? I'm sure I left it at %s.", item, p.c_str());
        snprintf(t, sizeof t, "ask the traveller if they have found the %s you left at %s.", item, p.c_str());
        s = {w, t, {kErrandItems[errand.item][1], p}, -1};
        break;
      }
      case kErrVisit: {
        const std::string &p = c.pois[errand.poi];
        snprintf(w, sizeof w, "Have you been to %s yet? I'm dying to hear.", p.c_str());
        snprintf(t, sizeof t, "ask the traveller if they have been to %s yet, as you asked.", p.c_str());
        s = {w, t, {p}, -1};
        break;
      }
      default: {
        int left = std::max(errand.start + errand.count - c.collected, 1);
        snprintf(w, sizeof w, "%d more orb%s, then come and show me!", left, left == 1 ? "" : "s");
        snprintf(t, sizeof t, "remind the traveller to find %d more glowing orb%s and come back to show you.", left, left == 1 ? "" : "s");
        s = {w, t, {"orb"}, left};
      }
    }
    s.writtenOnly = true;
    return true;
  }

  // The player asks "What did you need?": the reminder from whoever gave the errand; anyone
  // else says who asked for what. With no errand, their need if they have one (a new errand).
  bool askNeed(const VillageCtx &c, int i, TalkSpecial &s) {
    char w[240];
    bringForward(i);
    if (givesErrand(i) && reminder(c, i, s)) return true;
    if (!errandRoom() && lastHelped_ != i && size_t(i) < needs.size() && needs[size_t(i)].kind != kNeedNone) {
      s = {"I could use a hand, but you've enough on your plate already. Come back when you've done a few!", "", {}, -1};
    } else if (storyOffer(c, i, s) || crushOffer(c, i, s)) {
      return true;
    } else if (errandRoom() && lastHelped_ != i && size_t(i) < needs.size() && needs[size_t(i)].kind != kNeedNone && offer(c, i, s)) {
      ++mem[size_t(i)].errands;
      return true;
    } else if (errand.kind != kErrNone) {  // nothing of theirs: the one in hand
      std::vector<std::string> must{c.names[errand.giver]};
      int num = -1;
      snprintf(w, sizeof w, "Me? Nothing. But didn't %s ask you to %s?", c.names[errand.giver], errandPhrase(c, &must, &num).c_str());
      s = {w, "", must, num};
    } else if (lastHelped_ == i) {
      s = {"You've done more than enough for me today. Thank you!", "", {}, -1};
    } else {
      s = {"Me? Nothing at all, but it's kind of you to ask.", "", {}, -1};
    }
    s.writtenOnly = true;
    return true;
  }
  // The player asks "What do you like?": a friend tells (their favorite and the one thing not
  // to give them); before that they keep it to themselves.
  void askLike(const VillageCtx &c, int i, TalkSpecial &s) {
    char w[240];
    if (level(i) >= 1 && mem[size_t(i)].likeKnown && !upset(i)) {  // asked again: what they like to do
      const int lv = loveAct(c, i), hv = hateAct(c, i);
      snprintf(w, sizeof w, "Besides that? I love %s. But I can't abide %s.", kLoveWords[lv], kHateWords[hv]);
      mem[size_t(i)].tasteKnown |= 3;
    } else if (level(i) >= 1) {
      snprintf(w, sizeof w, "Nothing makes my day like a %s. Just please, never a %s!", kErrandItems[likes(c, i)][0], kErrandItems[dislikes(c, i)][0]);
      mem[size_t(i)].likeKnown = 1;
    } else {
      snprintf(w, sizeof w, "Ha! Ask me again once we know each other a little better.");
    }
    s = {w, "", {}, -1};
    s.writtenOnly = true;
  }
  // The errand in words, as someone other than the giver puts it ("them": the giver).
  // must, num (optional): the place named and the number said, for npcCheck.
  std::string errandPhrase(const VillageCtx &c, std::vector<std::string> *must = nullptr, int *num = nullptr) const {
    char b[200];
    const Errand &e = errand;
    const bool atPoi = e.kind == kErrVisit || (e.kind == kErrFetch && !e.reached);  // (the phrase names the place)
    if (must && atPoi) must->push_back(c.pois[e.poi]);
    const char *item = kErrandItems[e.item][0], *word = kErrandItems[e.item][1];
    switch (e.kind) {
      case kErrDeliver: snprintf(b, sizeof b, "take their %s to %s", item, c.names[e.target]); break;
      case kErrVisit:
        if (e.reached) snprintf(b, sizeof b, "tell them all about %s", c.pois[e.poi].c_str());
        else snprintf(b, sizeof b, "go to %s for them", c.pois[e.poi].c_str());
        break;
      case kErrOrbs: {
        int left = e.start + e.count - c.collected;
        if (left > 0) snprintf(b, sizeof b, "find %d more glowing orb%s and show them", left, left == 1 ? "" : "s");
        if (num && left > 0) *num = left;
        else snprintf(b, sizeof b, "show them the orbs you found");
        break;
      }
      case kErrFetch:
        if (e.need == kNeedSick) snprintf(b, sizeof b, e.reached ? "bring them the herbs" : "pick herbs for them at %s", c.pois[e.poi].c_str());
        else if (e.reached) snprintf(b, sizeof b, "bring them back their %s", item);
        else snprintf(b, sizeof b, "find the %s they left at %s", item, c.pois[e.poi].c_str());
        break;
      case kErrGather: {
        const int have = size_t(e.item) < bag.size() ? bag[size_t(e.item)] : 0;
        if (have >= e.count) snprintf(b, sizeof b, "bring them the %s", word);
        else { snprintf(b, sizeof b, e.need == kNeedMend ? "dig %d %s for them" : "gather %d %s for them", e.count, itemPlural(e.item)); if (num) *num = e.count; }
        break;
      }
      case kErrMeal:
        if (hasMeal()) snprintf(b, sizeof b, "bring them the %s", item);
        else snprintf(b, sizeof b, "cook them a %s on the village fire", item);
        break;
      case kErrBorrow:
        if (e.reached) snprintf(b, sizeof b, "bring them the %s", word);
        else snprintf(b, sizeof b, "ask %s for some %s for them", c.names[e.target], word);
        break;
      case kErrBring:
        if (bag[size_t(e.item)] >= e.count) snprintf(b, sizeof b, "bring them the %s", word);
        else {
          const char *pl = e.item >= kItemHerbs && e.item <= kItemBerries ? kItemPlural[e.item - kItemHerbs] : e.item == kItemFirewood ? "bundles of firewood" : word;
          snprintf(b, sizeof b, "bring them %d %s", e.count, pl);
          if (num) *num = e.count;
        }
        break;
      case kErrAsk:
        if (e.reached) snprintf(b, sizeof b, "bring them the %s", storyStep().thing);
        else if (e.story / 4 == kStoryCrush) snprintf(b, sizeof b, "find out what %s likes", c.names[e.target]);
        else snprintf(b, sizeof b, "ask %s for the %s", c.names[e.target], storyStep().thing);
        break;
      default: return "";
    }
    return b;
  }

  // The second line: a reminder of the errand they gave, gossip, or a new errand.
  // remind = false: no reminder (the player can ask for one: askNeed).
  bool secondLine(const VillageCtx &c, int i, TalkSpecial &s, bool remind = true) {
    NpcMemory &m = mem[size_t(i)];
    char w[200], t[256];
    if (const int k = c.spiritOf(i); k >= 0) {  // a spirit: what it knows (not the village's news), a new thing each time
      static const char *kLore[kSpirits][6] = {
          {"The oldest oak on this hill was an acorn when the first boat came over the water.", "Foxes dream of chickens. Deer dream of running. Owls don't dream - they're too busy listening.",
           "When the bluebells come, the whole wood holds its breath. Come see them with me.", "Mushrooms are the wood talking to itself under the ground. It gossips terribly.",
           "Villagers carve their names in my birches. I don't mind. It tickles.", "I sang the first nightingale its song. It's been showing off ever since."},
          {"There's a pike in the deep middle as old as the village. She and I don't talk.", "Rain is only the lake visiting the sky. It always comes home.",
           "The fishers think I don't see them tip their hats. I see. I'm fond of them for it.", "In winter I sleep under the ice, and dream of summer swimmers.",
           "Fog is me, reaching up to see the stars better.", "Drop a flower on the water and I'll know what you wished. Don't tell anyone."},
          {"Your kettle thinks it's the most important thing in the house. Don't tell it about me.", "Ashes are just fire having a rest.",
           "Knock knock. Who's there? Embers. Embers who? Em-bers-t into flames! Hee.", "The mice in your wall are very polite. They say good night.",
           "Pine logs crackle, oak logs sing. Birch logs gossip.", "If you whistle in the chimney, the wind whistles back. Try it!"},
          {"I was here before the ice. The ice went. I'm still here. Remember that.", "Goats are the only ones with sense enough to climb me properly.",
           "Under the village there's a seam of copper, deep. Leave it be. It's sleeping.", "Snow on my shoulders in winter. I don't feel the cold. I feel the weight.",
           "The tinker's pick rings true. Tell them I said so. No - don't. They'll get ideas.", "Every boulder in your fields rolled off me once. You're welcome."},
          {"I've been to the sea and back twice since you last came. It's very wet there.", "Kites! The children should make kites. I'd carry them so high.",
           "The windmill folk in the far villages talk to me all day. I never answer. It's funnier.", "Smell that? Rain, three valleys over. It'll be here by morning.",
           "I blew a hat off the miller once. He's still looking for it. It's in a tree by the lake.", "Don't tell the lake spirit, but I ruffle the water just to annoy it."},
          {"In the day I sleep under the meadow, where it's cool and dark.", "The moths come to me because I look like a lamp. I let them stay.",
           "Some nights she's only a thin line. Those nights I'm hard to see too.", "I know every dream in the village. I never tell. ...Some are very silly.",
           "Owls are the only ones who talk to me. They don't say much.", "When there's no moon at all, I sit very still and wait. She always comes back."}};
      const uint32_t h = talkHash(uint32_t(m.talks) * 2654435761u + uint32_t(c.day) * 31u + uint32_t(i));
      s = {kLore[k][h % 6u], "", {}, -1};
      s.writtenOnly = true;
      return true;
    }
    if (remind && reminder(c, i, s)) return true;
    if (upset(i)) {  // no news for you just now
      s = {c.traitOf(i) % 10 == kTraitShy ? "I... I'd rather not talk just now." : "I'd rather not talk just now, if it's all the same to you.",
           "you are upset with the traveller; say you'd rather not talk just now.", {}, -1};
      s.writtenOnly = true;
      return true;
    }
    if (matchLine(c, i, s) || weddingLine(c, i, s) || sweetGossip(c, i, s) || kidGossip(c, i, s) || elderLine(c, i, s) || falloutLine(c, i, s)) return true;
    if (newsId > m.heardNews && news.giver != i && news.target != i) {  // gossip
      m.heardNews = newsId;
      const char *g = c.names[news.giver];
      if (news.kind == kErrStory) {  // a story finished
        static const char *kDone[] = {"Have you seen {G}'s boat out on the lake? I hear you helped build her!",
                                      "{G}'s scarecrow has a straw hat and a buttonhole now. Your doing, I hear!",
                                      "I sat on {G}'s new bench by the fire last night. Lovely work, the pair of you.",
                                      "{G} and {T} are friends again after all these years! I hear you carried the letter.",
                                      "Have you seen {G}'s signpost by the path? I followed it all the way out to the cape!",
                                      "{G} has a jetty for the boat now. I hear you found the rope for it!",
                                      "{G}'s keeping bees by the crops! Hear them humming? They say you found the swarm.",
                                      "Have you drawn water from {G}'s new well on the green? Sweet as anything!",
                                      "There's a bird table by {G}'s door now. A robin was on it this morning!",
                                      "Have you seen the bear {G} carved? Gave me a fright at dusk!"};
        s = {storyText(kDone[news.item % kStoryKinds], g, news.target >= 0 ? c.names[size_t(news.target)] : "", ""), "", {g}, -1};
        s.writtenOnly = true;
        return true;
      }
      if (news.kind == kErrDeliver && news.need == kNeedLonely) {
        const char *f = c.names[news.target];
        snprintf(w, sizeof w, "I saw %s and %s together, catching up. That was your doing, I hear.", f, g);
        snprintf(t, sizeof t, "tell the traveller (speak to them as you) that you saw %s visiting %s, and heard it was thanks to the traveller's letter.", f, g);
        s = {w, t, {f, g}, -1};
      } else if (news.kind == kErrGather && news.need == kNeedMend && news.start >= 0 && news.start < kMendJobs) {
        const char *thing = kMend[news.start].thing;
        snprintf(w, sizeof w, "%s says you mended their %s. Handy as the tinker, they say!", g, thing);
        snprintf(t, sizeof t, "tell the traveller (speak to them as you) that you heard from %s that the traveller mended their %s.", g, thing);
        s = {w, t, {g, thing}, -1};
      } else if (news.kind == kErrGather) {
        const char *word = kErrandItems[news.item][1];
        snprintf(w, sizeof w, "%s says you gathered %s for them. Nobody knows the woods like you!", g, word);
        snprintf(t, sizeof t, "tell the traveller (speak to them as you) that you heard from %s that they gathered %s for %s.", g, word, g);
        s = {w, t, {g, word}, -1};
      } else if (news.kind == kErrMeal) {
        const char *word = kErrandItems[news.item][1];
        snprintf(w, sizeof w, "%s says you cooked them a %s. Is there anything you can't do?", g, kErrandItems[news.item][0]);
        snprintf(t, sizeof t, "tell the traveller (speak to them as you) that you heard from %s that they cooked %s for %s.", g, word, g);
        s = {w, t, {g, word}, -1};
      } else if (news.kind == kErrBorrow) {
        const char *word = kErrandItems[news.item][1], *nb = c.names[news.target];
        snprintf(w, sizeof w, "%s says you went and asked %s for %s for them. Good neighbors, the lot of you.", g, nb, word);
        snprintf(t, sizeof t, "tell the traveller (speak to them as you) that you heard from %s that they fetched %s from %s for %s.", g, word, nb, g);
        s = {w, t, {g, nb, word}, -1};
      } else if (news.kind == kErrFetch && news.need == kNeedSick) {
        snprintf(w, sizeof w, "I hear you picked herbs for %s when they were ill. That was good of you.", g);
        snprintf(t, sizeof t, "tell the traveller (speak to them as you) that you heard they picked herbs for %s, who was ill.", g);
        s = {w, t, {g, "herbs"}, -1};
      } else if (news.kind == kErrDeliver) {
        snprintf(w, sizeof w, "%s says you brought %s a %s. That was kind of you.", g, c.names[news.target], kErrandItems[news.item][0]);
        snprintf(t, sizeof t, "tell the traveller (speak to them as you) that you heard from %s that they brought %s a %s, and that it was kind of them.",
                 g, c.names[news.target], kErrandItems[news.item][0]);
        s = {w, t, {g, c.names[news.target], kErrandItems[news.item][1]}, -1};
      } else if (news.kind == kErrFetch) {
        const char *item = kErrandItems[news.item][0];
        const std::string &p = c.pois[news.poi];
        snprintf(w, sizeof w, "%s says you found the %s they left at %s. Good eyes!", g, item, p.c_str());
        snprintf(t, sizeof t, "tell the traveller (speak to them as you) that you heard from %s that they found the %s %s had left at %s.",
                 g, item, g, p.c_str());
        s = {w, t, {g, kErrandItems[news.item][1], p}, -1};
      } else if (news.kind == kErrVisit) {
        snprintf(w, sizeof w, "I hear you went all the way to %s for %s!", c.pois[news.poi].c_str(), g);
        snprintf(t, sizeof t, "tell the traveller (speak to them as you) that you heard they went all the way to %s for %s.", c.pois[news.poi].c_str(), g);
        s = {w, t, {c.pois[news.poi], g}, -1};
      } else {
        snprintf(w, sizeof w, "%s told me you showed them the orbs you found!", g);
        snprintf(t, sizeof t, "tell the traveller (speak to them as you) that %s told you they came back to show %s the glowing orbs they found.", g, g);
        s = {w, t, {g, "orb"}, -1};
      }
      return true;
    }
    if (storyOffer(c, i, s)) return true;  // the next chapter of their story
    if (crushOffer(c, i, s)) return true;  // ... or a secret
    if (errandRoom() && !givesErrand(i) && lastHelped_ != i && size_t(i) < needs.size() && needs[size_t(i)].kind != kNeedNone) {  // a new errand
      if (offer(c, i, s)) { ++m.errands; return true; }
    }
    // someone else in the village needs a hand
    const int n = int(needs.size());
    for (int k = 0; k < n; ++k) {
      const int j = int((uint32_t(i) + 1u + uint32_t(k)) % uint32_t(n));
      NpcNeed &d = needs[size_t(j)];
      if (j == i || d.kind == kNeedNone || d.hinted || givesErrand(j)) continue;
      const char *who = c.names[j];
      switch (d.kind) {
        case kNeedSick:
          snprintf(w, sizeof w, "Have you seen %s? Poor thing's been poorly, keeping close to home.", who);
          snprintf(t, sizeof t, "tell the traveller that %s is ill and keeping close to home. Sound worried.", who);
          break;
        case kNeedLonely:
          snprintf(w, sizeof w, "%s seems a bit lonely lately. Maybe stop by and say hello.", who);
          snprintf(t, sizeof t, "tell the traveller that %s seems lonely lately and could use a visit.", who);
          break;
        case kNeedBorrow:
          snprintf(w, sizeof w, "%s was asking around for %s earlier.", who, kErrandItems[d.item][1]);
          snprintf(t, sizeof t, "tell the traveller that %s was asking around for %s earlier.", who, kErrandItems[d.item][1]);
          break;
        case kNeedGather:
          snprintf(w, sizeof w, "%s was hoping someone would gather some %s.", who, kErrandItems[d.item][1]);
          snprintf(t, sizeof t, "tell the traveller that %s was hoping someone would gather some %s.", who, kErrandItems[d.item][1]);
          break;
        case kNeedMend: {
          const char *thing = kMend[mendThing(j, d.day, d.item)].thing;
          snprintf(w, sizeof w, "%s's %s wants mending. They were wondering who's handy with stone and iron.", who, thing);
          snprintf(t, sizeof t, "tell the traveller that %s's %s needs mending, and %s was wondering who is handy with stone and iron.", who, thing, who);
          break;
        }
        case kNeedMeal:
          snprintf(w, sizeof w, "%s looked worn out today. I doubt they'll have the energy to cook.", who);
          snprintf(t, sizeof t, "tell the traveller that %s looked worn out today and probably has no energy to cook.", who);
          break;
        case kNeedLost:
          snprintf(w, sizeof w, "%s has been looking all over for something they lost.", who);
          snprintf(t, sizeof t, "tell the traveller that %s has lost something and has been looking all over for it.", who);
          break;
        default:
          snprintf(w, sizeof w, "%s was asking after you earlier. Something on their mind, I think.", who);
          snprintf(t, sizeof t, "tell the traveller that %s was asking after them earlier and seems to have something on their mind.", who);
      }
      s = {w, t, {who}, -1};
      d.hinted = 1;
      return true;
    }
    if ((talkHash(c.seed * 3u + uint32_t(c.day) * 57u + uint32_t(i) * 11u) & 1u) && memoryLine(c, i, s)) return true;  // something you did together
    if ((talkHash(c.seed + uint32_t(c.day) * 31u + uint32_t(i) * 7u) & 1u) && familyLine(c, i, s)) return true;  // their family, a little at a time
    if (relGossip(c, i, s)) return true;  // ... or who's fallen out, or made up
    // ... or what someone likes
    if (talkHash(uint32_t(m.talks) * 3u + uint32_t(i)) % 3u == 0u)
      for (int k = 0; k < n; ++k) {
        const int j = int((uint32_t(i) + 1u + uint32_t(k)) % uint32_t(n));
        if (j == i || mem[size_t(j)].likeKnown) continue;
        const int it = likes(c, j);
        const char *who = c.names[j];
        snprintf(w, sizeof w, "%s would do anything for a %s, you know.", who, kErrandItems[it][0]);
        snprintf(t, sizeof t, "tell the traveller, as a friendly tip, that %s loves a good %s.", who, kErrandItems[it][0]);
        s = {w, t, {who, kErrandItems[it][1]}, -1};
        mem[size_t(j)].likeKnown = 1;
        return true;
      }
    // the harvest feast soon: tomorrow, or today (once a day each)
    if ((c.feast == 1 || c.feast == 2) && m.feastDay != c.day) {
      m.feastDay = c.day;
      if (c.feast == 1) s = {"Tomorrow's the harvest feast! Noon on the green, and everyone brings something. Cook a dish if you can!",
                             "tell the traveller that tomorrow is the harvest feast: noon on the green, everyone brings something to eat. Invite them, and suggest they cook a dish.", {"feast", "tomorrow"}, -1};
      else s = {"It's the harvest feast today! We set the tables at noon, on the green by the fire. Bring a dish if you've cooked one.",
                "tell the traveller that today is the harvest feast, from noon at the tables on the green by the fire. Invite them, and say a dish to share is welcome.", {"feast"}, -1};
      return true;
    }
    // midwinter night soon: tomorrow, or tonight (once a day each)
    if ((c.midwinter == 1 || c.midwinter == 2) && m.winterDay != c.day) {
      m.winterDay = c.day;
      if (c.midwinter == 1) s = {"Tomorrow's midwinter night! The longest night of the year. We all meet at the fire on the green from five. Wrap up warm!",
                                 "tell the traveller that tomorrow is midwinter night, the longest night: the village meets at the fire on the green from five. Invite them.", {"midwinter", "tomorrow"}, -1};
      else s = {"It's midwinter night tonight! Come to the fire on the green from five. Everyone brings a little something.",
                "tell the traveller that tonight is midwinter night, round the fire on the green from five, and people bring little presents. Invite them.", {"midwinter", "tonight"}, -1};
      return true;
    }
    // lantern night soon: tomorrow, or tonight (once a day each)
    if ((c.festival == 1 || c.festival == 2) && m.festDay != c.day) {
      m.festDay = c.day;
      if (c.festival == 1) s = {"Tomorrow's lantern night! We all gather round the fire on the green after dark. You'll come, won't you?",
                                "tell the traveller that tomorrow is lantern night: the village gathers round the fire on the green after dark. Invite them.", {"lantern", "tomorrow"}, -1};
      else s = {"Lantern night is tonight! Come to the green after half past seven. At ten we let the lanterns go.",
                "tell the traveller that tonight is lantern night on the green, from half past seven, and the lanterns are let go at ten. Invite them.", {"lantern", "tonight"}, -1};
      return true;
    }
    // your door's wreath: noticed now and then (at most once a day each)
    if (homeOwned() && onShow[0] && talkHash(uint32_t(c.day) * 613u + uint32_t(i) * 97u + c.seed) % 3u == 0u && m.wreathDay != c.day) {
      m.wreathDay = c.day;
      static const char *kWreath[] = {"I walked past your house this morning. That wreath on your door is lovely! Did you make it yourself?",
                                      "Your door looks so cheerful with that wreath on it. It brightens the whole path.",
                                      "I saw the flower wreath on your door. My grandmother used to make those every spring."};
      s = {kWreath[talkHash(uint32_t(i) * 31u + c.seed) % 3u],
           "tell the traveller you walked past their house and admired the flower wreath on their door; ask if they made it.", {"wreath"}, -1};
      return true;
    }
    // the empty house: a word about it now and then, until it's yours
    if (c.home && !homeOwned() && talkHash(uint32_t(m.talks) * 5u + uint32_t(i) * 11u) % 3u == 0u) {
      const int f = friendlyCount();
      if (f == 0) s = {"See that empty house by the path? Nobody's lived there for years. Shame, really.",
                       "mention to the traveller that the house by the path has stood empty for years. A shame.", {"house"}, -1};
      else s = {"That empty house by the path wants someone in it. Make a few more friends here and who knows?",
                "hint to the traveller that if they made a few more friends in the village, the empty house by the path could be theirs.", {"house"}, -1};
      return true;
    }
    return false;
  }

  // Fetch (public for tests): one of the three places nearest the giver, and a clear spot 5-17 m from it.
  static bool placeItem(const VillageCtx &c, int i, uint32_t h, Errand &e) {
    const int np = int(c.pois.size());
    const float gx = size_t(i) < c.npcX.size() ? c.npcX[size_t(i)] : 0.f, gz = size_t(i) < c.npcZ.size() ? c.npcZ[size_t(i)] : 0.f;
    std::vector<int> order(static_cast<size_t>(np));
    for (int k = 0; k < np; ++k) order[size_t(k)] = k;
    auto d2 = [&](int k) { float dx = c.poiX[size_t(k)] - gx, dz = c.poiZ[size_t(k)] - gz; return dx * dx + dz * dz; };
    std::sort(order.begin(), order.end(), [&](int a, int b) { return d2(a) < d2(b); });
    const int near = std::min(np, 3), first = int((h >> 4) % uint32_t(near));
    for (int k = 0; k < near; ++k) {
      const int poi = order[size_t((first + k) % near)];
      for (int a = 0; a < 32; ++a) {  // a spiral of candidate spots around it
        float ang = 6.2832f * float((h >> 8) % 360u) / 360.f + 2.39996f * float(a), r = 5.f + 0.4f * float(a);
        float x = c.poiX[size_t(poi)] + r * std::cos(ang), z = c.poiZ[size_t(poi)] + r * std::sin(ang);
        if (!c.clearSpot || c.clearSpot(x, z)) { e.poi = poi; e.ix = x; e.iz = z; e.item = int((h >> 20) % kErrandItemCount); return true; }
      }
    }
    return false;
  }

  // ---- moods and doing things together ---------------------------------------------------------
  // The lift from what's happened, worn off by now (hours since the game began)
  int liftNow(int i, float now) const {
    if (size_t(i) >= mem.size()) return 0;
    const NpcMemory &m = mem[size_t(i)];
    const float f = 1.f - (now - m.liftAt) / kMoodFade;
    return f <= 0.f ? 0 : int(std::lround(float(m.lift) * std::fmin(f, 1.f)));
  }
  void addLift(int i, float now, int amount, int kind) {
    if (size_t(i) >= mem.size() || amount == 0) return;
    NpcMemory &m = mem[size_t(i)];
    m.lift = std::clamp(liftNow(i, now) + amount, -40, 40);
    m.liftKind = m.lift >= 0 ? kMoodHappy : kind;
    m.liftAt = now;
  }
  // How villager i feels right now.
  Mood mood(const VillageCtx &c, int i) const {
    static const int kTraitMood[10] = {8, -4, 0, 2, 3, 0, 4, 6, 2, -6};  // (by nature: a cheerful soul starts higher)
    Mood md;
    const int tr = c.traitOf(i) % 10;
    const float now = float(c.day) * 24.f + c.hour;
    const int lift = liftNow(i, now);
    const bool festive = c.festival >= 2 || c.feast >= 2 || c.midwinter >= 2 || c.market;
    int s = kTraitMood[tr] + lift;
    std::string why;
    if (ailing(i)) {
      md.kind = kMoodUnwell; md.score = s - 30;
      md.why = lift >= 10 ? "I'm still poorly, but you've cheered me up." : "I've been feeling poorly. A bit of soup would help.";
      return md;
    }
    if (const int ck = yourChildK(i); ck >= 0 && lift < 10) {  // your teen: heartbroken, or a moody day
      if (heartbroken(c, ck)) { md.kind = kMoodSad; md.score = s - 20; md.why = "I don't want to talk about it."; return md; }
      if (teenMoody(c, ck)) { md.kind = kMoodCross; md.score = s - 10; md.why = "Nothing's wrong. I'm FINE. Can you not?"; return md; }
    }
    const int need = size_t(i) < needs.size() ? needs[size_t(i)].kind : kNeedNone;
    if (need == kNeedLonely) { s -= 10; why = "I've been missing a friend of mine."; }
    else if (need != kNeedNone) { s -= 5; why = "I've got something on my mind. Maybe you could help?"; }
    std::string qwhy;  // at odds with someone
    {
      int qd = 0;
      const int qw = quarrelWith(i, &qd);
      if (qw >= 0 && size_t(qw) < c.names.size()) {
        qwhy = std::string("I had words with ") + c.names[size_t(qw)] + ". I'd rather not talk about it.";
        if (c.day - qd <= 1) { s -= 6; if (why.empty()) why = qwhy; }
      }
    }
    if (c.rain) { s -= tr == kTraitDreamy ? 0 : 4; if (why.empty()) why = "This weather gets into my bones."; }
    else s += 2;
    if (festive) {
      s += 10;
      why = c.festival >= 2 ? "It's lantern night! I love it." : c.feast >= 2 ? "The harvest feast! Everyone together." :
            c.midwinter >= 2 ? "Midwinter night - the bonfire, the singing." : "Market day! Always lively.";
    }
    md.score = s;
    const bool late = (c.hour >= 21.5f || c.hour < 6.5f) && c.spiritOf(i) < 0;  // (a spirit: the night is its day)
    const NpcMemory *m = size_t(i) < mem.size() ? &mem[size_t(i)] : nullptr;
    if (m && std::abs(lift) >= 8 && m->liftKind != kMoodContent) {  // what just happened, first
      md.kind = lift >= 25 ? kMoodElated : m->liftKind;
      md.why = lift > 0 ? "You've put me in a good mood, you know." : m->liftKind == kMoodCross && !qwhy.empty() ? qwhy
             : m->liftKind == kMoodCross ? "I'm still a bit put out, if I'm honest." : "I'm feeling a bit low.";
      return md;
    }
    if (late) { md.kind = kMoodTired; md.why = "It's been a long day. I'm about ready for bed."; return md; }
    if (size_t(i) < dreamDay.size() && dreamDay[size_t(i)] == c.day && c.hour < 14.f) {  // sweet dreams (the spell, last night)
      md.kind = s >= 16 ? kMoodElated : kMoodHappy; md.score = s + 12;
      md.why = "I had the loveliest dream last night. I can't stop smiling.";
      return md;
    }
    if (s >= 16) md.kind = festive ? kMoodElated : kMoodHappy;
    else if (s >= 6) md.kind = kMoodHappy;
    else if (s <= -12 || (s <= -6 && tr == kTraitWorrier)) md.kind = tr == kTraitGrumpy ? kMoodCross : kMoodSad;
    else md.kind = kMoodContent;
    md.why = !why.empty() ? why : md.kind == kMoodHappy ? "Oh, I'm well! It's a good day." : md.kind == kMoodCross ? "Everything's getting on my nerves today."
           : md.kind == kMoodSad ? "Just one of those days." : "Fine, thank you. Same as ever.";
    return md;
  }
  // Can you do this with them now? 0 yes, 1 not friends enough, 2 nothing to cheer up, 3 no quarrel
  // to make peace over, 4 not the time (singing: of an evening; catch and picnics: by day, dry),
  // 5 nothing in the bag to share at a picnic
  int socialCan(const VillageCtx &c, int i, int act) const {
    const int lv = level(i);
    const bool now = c.festival >= 3 || c.feast >= 3 || c.midwinter >= 3;
    if (act == kSocRomance) return romanceCan(c, i) ? 1 : 0;
    if (act == kSocPart) return sweet == i ? 0 : 1;
    if (upset(i)) return 6;  // (upset with you: SAY SORRY first)
    if (socSample(act)) return sampleCan(c, i);
    if (socClone(act)) return cloneCan(c, i);
    if (socCarry(act)) return carryCan(c, i, act);
    if (act == kSocLabCare) return labCareCan(c, i);
    if (act == kSocSpill) return spillPick(i) < 0 ? 31 : 0;
    if (act == kSocCallFavour) return owed(i) <= 0 ? 32 : 0;
    if (act == kSocReminisce) return reminisceCan(c, i) ? 0 : 34;
    if (act == kSocTend) return i == sweet && ailDay >= 0 ? 0 : 35;
    if (act == kSocPicnic && c.spiritOf(i) >= 0) {  // (a spirit's own thing: once a night)
      const NpcMemory *m = size_t(i) < mem.size() ? &mem[size_t(i)] : nullptr;
      return m && m->socialDay == c.day && m->socialTimes[kSocPicnic] > 0 ? 7 : 0;
    }
    if (act == kSocFamily) return familyCan(c, i) ? 1 : 0;
    if (act == kSocPeace) return quarrelWith(i) < 0 ? 3 : lv < 1 ? 1 : 0;
    if (act == kSocFlirt) return ageOf(c, i) < 18.f ? 8 : sweet == i ? 0 : lv < 1 ? 1 : 0;  // (never with the young)
    if ((act == kSocSecret || act == kSocDeep) && lv < 2) return 1;
    if (act == kSocDate) return ageOf(c, i) < 18.f ? 8 : c.spiritOf(i) >= 0 ? 7 : lv < 2 ? 1 : 0;
    if (socIntimate(act)) return intimateCan(c, i, act);
    if (socDrama(act)) return dramaCan(c, i, act);
    if (socBond(act)) return bondCan(c, i, act);
    if (socLove(act)) return loveCan(c, i, act);
    if (socGroup(act)) return groupCan(c, i, act);
    if (socParent(act)) return parentCan(c, i, act);
    if ((act == kSocGame || act == kSocSpar || act == kSocPrank) && lv < 1) return 1;
    if (act == kSocSpar && ageOf(c, i) < 14.f) return 8;
    if (act == kSocStories && c.hour < 17.f && c.hour >= 5.f && !now) return 4;
    if (act == kSocCook && !c.byFire) return 13;
    if (act == kSocCook && cookTogetherRecipe() < 0) return 5;
    if (act == kSocGarden && !c.byGarden) return 14;
    if (act == kSocGarden && gardenThirsty(c.day) == 0) return 15;
    if (act == kSocPrank && prankTarget(c, i) < 0) return 16;
    if (act == kSocHug && lv < 2) return 1;
    if ((act == kSocTease || act == kSocDance || act == kSocCatch || act == kSocSing || act == kSocPicnic) && lv < 1) return 1;
    if (act == kSocCheer) { const int k = mood(c, i).kind; if (k != kMoodSad && k != kMoodCross && k != kMoodUnwell && k != kMoodTired) return 2; }
    if (act == kSocSing && c.hour < 17.f && !now) return 4;
    if ((act == kSocCatch || act == kSocPicnic) && (c.rain || c.hour < 7.f || c.hour >= 19.5f)) return 4;
    if (act == kSocPicnic && picnicFood() < 0) return 5;
    return 0;
  }
  // Do something with villager i: how it goes, their reaction, the friendship and mood it brings.
  // invited: they asked you (propose): it nearly always goes well, and a picnic is their food.
  struct AskResult { std::string line, toast; bool good = false; };
  // ---- group moments (relationships round 2, stage 4) ----
  // Whom you'd introduce to villager i: the nearest you know about you who isn't close to them (-1: nobody)
  int introWho(const VillageCtx &c, int i) const {
    for (int o : c.nearYou)
      if (o != i && o >= 0 && size_t(o) < mem.size() && !passed(o) && c.spiritOf(o) < 0 && rel(c, i, o) < kRelFriend) return o;
    return -1;
  }
  // Friends about who'd join a picnic with you and villager i (up to three; free to come now)
  std::vector<int> picnicFriends(const VillageCtx &c, int i) const {
    std::vector<int> v;
    for (size_t k = 0; k < c.nearYou.size() && v.size() < 3; ++k) {
      const int o = c.nearYou[k];
      if (o == i || o < 0 || size_t(o) >= mem.size() || passed(o) || c.spiritOf(o) >= 0 || level(o) < 1 || upset(o) || (k < c.nearFree.size() && !c.nearFree[k])) continue;
      v.push_back(o);
    }
    return v;
  }
  int groupCan(const VillageCtx &c, int i, int act) const {
    const int lv = level(i);
    if (act == kSocIntroduce) {
      const int o = introWho(c, i);
      if (o < 0) {  // (why nobody: all about are close to them already, or there's no one)
        for (int x : c.nearYou) if (x != i && c.spiritOf(x) < 0) return atOdds(i, x) ? 33 : 31;
        return 30;
      }
      if (atOdds(i, o)) return 33;
      return introDay == c.day ? 32 : 0;
    }
    if (act == kSocGroupPicnic) return lv < 1 ? 1 : picnicFriends(c, i).empty() ? 34 : picnicFood() < 0 ? 35 : 0;
    if (act == kSocSpeech) return !c.gathering ? 36 : speechDay == c.day ? 37 : 0;
    return 1;
  }
  int groupAct(const VillageCtx &c, int i, int act, SocialResult &r) {
    NpcMemory &m = mem[size_t(i)];
    const float now = float(c.day) * 24.f + c.hour;
    const int tr = c.traitOf(i) % 10;
    char w[260], t[200];
    if (const int why = groupCan(c, i, act)) {
      r.res = 2; r.npcExpr = kExprNeutral; r.npcGest = kGestShrug;
      r.line = why == 30 ? "Introduce me? To whom? There's nobody about." : why == 31 ? "Oh, we know each other well already!" : why == 33 ? "Not to them. Not yet - we've had words."
             : why == 32 ? "One introduction a day is plenty, I think!" : why == 34 ? "A picnic, all of us? There's nobody else about to ask."
             : why == 35 ? "A picnic with what? We'd need something to eat!" : why == 36 ? "A speech? Here? Save it for when everyone's together."
             : why == 37 ? "You've said your piece today - and very nicely too." : "Maybe when we know each other a little better.";
      return 2;
    }
    const uint32_t h = talkHash(c.seed * 0x7A3D1F2Bu + uint32_t(c.day) * 53u + uint32_t(i) * 19u + uint32_t(act));
    if (act == kSocIntroduce) {
      const int o = introWho(c, i);
      introDay = c.day;
      const int to = c.traitOf(o) % 10;
      int gain = int(h % 23u);  // (luck, mostly: then their natures)
      if (to == tr) gain += 7;
      if (tr == kTraitWarm || to == kTraitWarm || tr == kTraitCheerful || to == kTraitCheerful) gain += 4;
      if ((tr == kTraitJoker && to == kTraitGrumpy) || (to == kTraitJoker && tr == kTraitGrumpy)) gain -= 10;
      if (tr == kTraitGrumpy || to == kTraitGrumpy) gain -= 3;
      const bool was = rel(c, i, o) >= kRelFriend;
      relAdd(c, i, o, gain);
      const bool now2 = rel(c, i, o) >= kRelFriend;
      r.group = {o};
      const char *on = c.names[size_t(o)];
      if (now2 && !was) {
        addGossip(kGossipFriends, i, o, c.day);
        snprintf(w, sizeof w, "%s! We've never really talked. ...Oh, you like that too? Well! We'll have to do this again.", on);
        snprintf(t, sizeof t, "YOU INTRODUCED %s TO %s - THEY GET ON FAMOUSLY", c.names[size_t(i)], on);
        m.friendship = std::min(100, m.friendship + 2);
        if (size_t(o) < mem.size()) mem[size_t(o)].friendship = std::min(100, mem[size_t(o)].friendship + 2);
        r.npcExpr = kExprLaugh; r.npcGest = kGestLaugh; r.res = 0;
      } else if (gain >= 8) {
        snprintf(w, sizeof w, "Nice to meet you properly, %s. ...We should talk more.", on);
        snprintf(t, sizeof t, "YOU INTRODUCED %s TO %s - A GOOD START", c.names[size_t(i)], on);
        m.friendship = std::min(100, m.friendship + 1);
        r.npcExpr = kExprHappy; r.npcGest = kGestNod; r.res = 0;
      } else {
        snprintf(w, sizeof w, "%s. Yes. ...Hello. ...Well, I'd best be getting on.", on);
        snprintf(t, sizeof t, "YOU INTRODUCED %s TO %s - THEY DON'T TAKE TO EACH OTHER", c.names[size_t(i)], on);
        r.npcExpr = kExprNeutral; r.npcGest = kGestShrug; r.res = 1;
      }
      r.line = w; r.toast = t;
      return r.res;
    }
    if (act == kSocGroupPicnic) {
      const std::vector<int> who = picnicFriends(c, i);
      std::vector<int> all = who; all.push_back(i);
      r.food = picnicFood();
      if (r.food >= 0) --bag[size_t(r.food)];
      if (all.size() >= 3) if (const int f2 = picnicFood(); f2 >= 0) --bag[size_t(f2)];  // (more of you: more to eat)
      for (int a : all) {
        if (size_t(a) >= mem.size()) continue;
        mem[size_t(a)].friendship = std::min(100, mem[size_t(a)].friendship + 3);
        addLift(a, now, 18, kMoodHappy);
        remember(a, kMemPicnic, c.day, r.food);
        for (int b : all) if (b > a) relAdd(c, a, b, 4);
      }
      r.group = who;
      std::string names;
      for (size_t k = 0; k < all.size(); ++k) names += std::string(k == 0 ? "" : k + 1 == all.size() ? " AND " : ", ") + c.names[size_t(all[k])];
      r.toast = "A PICNIC WITH " + names;
      snprintf(w, sizeof w, who.size() == 1 ? "A picnic with %s too? Lovely - the more the merrier!" : "All of us? Oh, what fun! %s, come and sit down - there's room for everyone.",
               c.names[size_t(who[0])]);
      r.line = w; r.npcExpr = kExprLaugh; r.npcGest = kGestNone; r.res = 0;
      return 0;
    }
    // a few words to everyone at a gathering: how each takes it, by nature (once a day)
    const int k = std::clamp(groupPick, 0, kSpeechKinds - 1);
    speechDay = c.day;
    std::vector<int> all = c.nearYou;
    if (std::find(all.begin(), all.end(), i) == all.end()) all.push_back(i);
    int loved = 0;
    for (int a : all) {
      if (size_t(a) >= mem.size() || passed(a) || c.spiritOf(a) >= 0) continue;
      const int lk = kSpeechLike[k][c.traitOf(a) % 10];
      mem[size_t(a)].friendship = std::clamp(mem[size_t(a)].friendship + lk, 0, 100);
      if (lk >= 1) { r.group.push_back(a); ++loved; addLift(a, now, 6 * lk, kMoodHappy); }
      else r.cool.push_back(a);
    }
    static const char *kSaid[kSpeechKinds][2] = {
        {"Hear, hear! To all of us!", "...Hm. Yes. To the village, I suppose."},
        {"Ha! Oh, that's priceless - tell it again!", "...Was that the end? Right. Very good."},
        {"Oh, that was lovely. Thank you for saying it.", "Thanks? For what? ...Well. You're welcome, I suppose."},
        {"Oh, that was beautiful! Sing another!", "...Let's not make a habit of that, eh?"}};
    const bool liked = kSpeechLike[k][tr] >= 1;
    r.line = kSaid[k][liked ? 0 : 1];
    r.npcExpr = liked ? (k == kSpeechStory ? kExprLaugh : kExprHappy) : kExprNeutral;
    r.npcGest = liked ? (k == kSpeechToast ? kGestCheer : k == kSpeechStory ? kGestLaugh : k == kSpeechSong ? kGestClap : kGestClap) : kGestShrug;
    r.playerGest = k == kSpeechToast ? kGestCheer : k == kSpeechStory ? kGestTell : k == kSpeechSong ? kGestSing : kGestBow;
    static const char *kWhat[kSpeechKinds] = {"YOU RAISE A TOAST TO THE VILLAGE", "YOU TELL A FUNNY STORY", "YOU THANK EVERYONE", "YOU SING FOR EVERYONE"};
    snprintf(t, sizeof t, "%s - %d %s", kWhat[k], loved, loved == 1 ? "LOVED IT" : "LOVED IT");
    r.toast = t; r.count = loved; r.res = liked ? 0 : 1;
    return r.res;
  }
  // Two villagers chatting (i the one you spoke to, j the other): you join them (false: not now). line: what's said
  bool joinStart(const VillageCtx &c, int i, int j, std::string &line) {
    if (size_t(i) >= mem.size() || size_t(j) >= mem.size() || i == j || !mem[size_t(i)].talks || c.spiritOf(i) >= 0 || c.spiritOf(j) >= 0) return false;
    if (joinedOn == c.day && ((joinI == i && joinJ == j) || (joinI == j && joinJ == i))) return false;  // (that pair: once a day)
    joinI = i; joinJ = j;
    joinTopic = int(talkHash(c.seed * 0x19F8A6B3u + uint32_t(c.day) * 41u + uint32_t(i) * 7u + uint32_t(j)) % uint32_t(kJoinTopics));
    char w[300];
    const char *jn = c.names[size_t(j)];
    snprintf(w, sizeof w, "Oh, just in time! %s and I were talking about %s. I say %s - %s says %s. Settle it for us?",
             jn, kJoinTopic[joinTopic][0], kJoinTopic[joinTopic][1], jn, kJoinTopic[joinTopic][2]);
    line = w;
    return true;
  }
  std::vector<std::string> joinOpts(const VillageCtx &c) const {
    std::string j = size_t(joinJ) < c.names.size() ? c.names[size_t(joinJ)] : "THEM";
    for (char &ch : j) ch = char(std::toupper((unsigned char)ch));
    return {"I'M WITH YOU", "I'M WITH " + j, "YOU'VE BOTH GOT A POINT", "TELL A JOKE INSTEAD"};
  }
  AskResult joinAnswer(const VillageCtx &c, int k) {
    AskResult r;
    const int i = joinI, j = joinJ;
    if (size_t(i) >= mem.size() || size_t(j) >= mem.size()) return r;
    joinedOn = c.day;
    const int ti = c.traitOf(i) % 10, tj = c.traitOf(j) % 10;
    const char *in = c.names[size_t(i)], *jn = c.names[size_t(j)];
    const float now = float(c.day) * 24.f + c.hour;
    char w[260];
    auto add = [&](int a, int d) { mem[size_t(a)].friendship = std::clamp(mem[size_t(a)].friendship + d, 0, 100); };
    const bool takeIt = [](int tr) { return tr == kTraitJoker || tr == kTraitCheerful || tr == kTraitWise; }(k == 0 ? tj : ti);
    if (k == 0 || k == 1) {
      const int win = k == 0 ? i : j, lose = k == 0 ? j : i;
      add(win, 3); add(lose, takeIt ? 0 : -1); addLift(win, now, 8, kMoodHappy);
      if (k == 0) snprintf(w, sizeof w, "Ha! See, %s? Told you so!%s", jn, takeIt ? " ...And look, even you're laughing." : "");
      else snprintf(w, sizeof w, takeIt ? "Ha - fair enough, %s, you win this one." : "Hmph. Traitor. ...Don't look so pleased, %s.", jn);
      r.good = true;
    } else if (k == 2) {
      const int gi = ti == kTraitWarm || ti == kTraitWise ? 2 : ti == kTraitJoker || ti == kTraitCurious ? 0 : 1;
      const int gj = tj == kTraitWarm || tj == kTraitWise ? 2 : tj == kTraitJoker || tj == kTraitCurious ? 0 : 1;
      add(i, gi); add(j, gj); relAdd(c, i, j, 2);
      snprintf(w, sizeof w, "%s", gi + gj >= 3 ? "Ha - always the peacemaker. ...You're right, though. We both are." : "Oh, come on, you have to pick one! ...Fine. Fine.");
      r.good = gi + gj >= 2;
    } else {
      const bool lands = ti == kTraitJoker || tj == kTraitJoker || (talkHash(uint32_t(c.day) * 3u + uint32_t(i + j)) % 3u) != 0u;
      if (lands) { add(i, 2); add(j, 2); addLift(i, now, 10, kMoodHappy); addLift(j, now, 10, kMoodHappy); }
      snprintf(w, sizeof w, "%s", lands ? "Ha! Oh, that's dreadful. Ha ha! What were we even arguing about?" : "...Right. Anyway. As I was saying...");
      r.good = lands;
    }
    r.line = w;
    if (k <= 1) snprintf(w, sizeof w, "YOU JOINED %s AND %s - AND SIDED WITH %s", in, jn, k == 0 ? in : jn);
    else snprintf(w, sizeof w, "YOU JOINED %s AND %s", in, jn);
    r.toast = w;
    return r;
  }
  // ---- family life (stage 1: being a parent) ----
  int holdKid = -1;  // your baby in your arms (children's index; not saved)
  std::vector<std::string> famNews;  // your children's milestones this morning (kidsNewDay; main.cpp says them)
  bool yours(const Child &k) const { return k.pa == kYou || k.pb == kYou; }
  int yourChildK(int npc) const { const int k = childOf(npc); return k >= 0 && yours(children[size_t(k)]) ? k : -1; }
  // Your baby (under one, in arms) that your partner i carries, -1 none
  int yourBabyWith(const VillageCtx &c, int i) const {
    for (size_t k = 0; k < children.size(); ++k) {
      const Child &ch = children[k];
      if (yours(ch) && ch.npc < 0 && (ch.pa == i || ch.pb == i) && kidAge(c, int(k)) >= 0.f && kidAge(c, int(k)) < 1.f) return int(k);
    }
    return -1;
  }
  // Mischief your child got up to today (kKidMischief index; -1: good as gold), 3 to 15, not once told off for it
  int mischief(const VillageCtx &c, int k) const {
    if (k < 0 || size_t(k) >= children.size()) return -1;
    const Child &ch = children[size_t(k)];
    const float age = kidAge(c, k);
    if (age < 3.f || age >= 16.f || ch.toldDay == c.day) return -1;
    if (k == scrapeKid && scrapeDay == c.day) return 8;  // (the window: told off for it, fair)
    const uint32_t h = talkHash(ch.seed * 0x51ED27u + uint32_t(c.day) * 7919u);
    const int tr = ch.npc >= 0 ? c.traitOf(ch.npc) % 10 : -1;
    if (h % (tr == kTraitJoker || tr == kTraitCurious ? 3u : 5u) != 0u) return -1;
    return int((h >> 8) % uint32_t(kKidMischiefs - 1));  // (not the window: that's a neighbour's to bring you)
  }
  static constexpr int kKidMischiefs = 9;
  static inline const char *kKidMischief[kKidMischiefs][2] = {
      {"drew on the wall with charcoal", "I didn't draw on the wall. ...It was a picture of you, though. Do you like it?"},
      {"let the goat into the garden", "The goat wanted to see the garden! I only opened the gate a tiny bit."},
      {"ate all the honey", "I don't know where the honey went. *licks fingers*"},
      {"hid your boots", "Your boots? No idea. Have you looked... under the woodpile? Just a guess."},
      {"broke the blue jug", "The blue jug was already broken. Mostly. Before I touched it."},
      {"tracked mud right through the house", "There's mud in the house? Weird. *hides muddy feet*"},
      {"chased the hens round the yard", "The hens wanted to race me! They lost."},
      {"climbed up on the roof", "You can see the whole lake from the roof! ...Not that I'd know."},
      {"kicked a ball through the window", "The window jumped in front of the ball. Honestly."}};
  // ---- family events (stage 3) ----
  std::vector<Adopting> adopting;   // children coming to you (saved)
  int lostKid = -1, lostDay = -1;   // your child lost in the woods today (children's index; not saved)
  int scrapeKid = -1, scrapeBy = -1, scrapeDay = -1, scrapeAsked = -1;  // your child broke a neighbour's window: who, whose, today; you answered
  int famMealDay = -1;
  uint32_t chemSeed = 0;            // your chemistry with each villager (chemOf): drawn at a new game (saved: chemseed; 0 in older saves)
  bool noIntro = false;             // (tests: PVC_NOINTRO, strangers say hello as before - no first-meeting choice)
  int forceChem = -9;               // (tests: PVC_CHEM, everyone's chemistry with you, -2..2)
  int forceScrape = 0;              // (tests: PVC_SCRAPE, 1 lost in the woods, 2 a broken window, for your first child the next morning)
  int yourKidsHome(const VillageCtx &c) const {  // your children (walking, not moved out)
    int n = 0;
    for (size_t k = 0; k < children.size(); ++k) n += yours(children[k]) && (children[k].npc < 0 || !movedOut(children[k].npc)) && kidAge(c, int(k)) < 30.f;
    return n;
  }
  // The family about for a meal with villager i (your partner or child): your partner and children within 15 m
  std::vector<int> familyNear(const VillageCtx &c, int i) const {
    std::vector<int> v;
    for (int o : c.nearYou) {
      if (o == i) continue;
      const bool kid = yourChildK(o) >= 0 && !movedOut(o), part = o == sweet && sweetStage == kMarried;
      if (kid || part) v.push_back(o);
    }
    return v;
  }
  // ---- secrets, favours and taking sides (relationships round 3, stage 3) ----
  std::vector<Secret> secrets;  // secrets confided in you (saved)
  std::vector<Cover> covers;    // when you covered for someone (saved)
  int sideA = -1, sideB = -1, sideDay = -1; bool sideAsked = false;  // a falling-out today: a comes to you about b (not saved)
  struct PeaceFor { int a = -1, b = -1, day = -1; } peaceFor;            // you said you'd talk b round (to make peace with a)
  int secretOf(int i) const { for (size_t k = 0; k < secrets.size(); ++k) if (secrets[k].who == i) return int(k); return -1; }
  // What villager i would confide (kSec, and whom it's about), false: nothing
  bool secretFor(const VillageCtx &c, int i, int &kind, int &about) const {
    const uint32_t h = talkHash(c.seed * 0x4A7C15F1u + uint32_t(i) * 0x9E3779B1u + 3u);
    kind = int(h % uint32_t(kSecKinds)); about = -1;
    if (kind <= kSecCooking) {  // about a neighbour: one they get on with (the flowers: someone they like a lot), not family
      int best = -1, br = -1000;
      for (int j : c.neighbours(i)) {
        if (j == i || young(c, j) || passed(j) || (c.fam && size_t(j) < c.fam->family.size() && size_t(i) < c.fam->family.size() && c.fam->family[size_t(j)] == c.fam->family[size_t(i)] && c.fam->family[size_t(i)] >= 0)) continue;
        const int r = rel(c, i, j) + int(talkHash(h + uint32_t(j)) % 20u);
        if (r > br) { br = r; best = j; }
      }
      if (best < 0) kind = kSecLeave + int(h >> 8) % 3; else about = best;
    }
    return true;
  }
  std::string secretText(const VillageCtx &c, int i, int kind, int about) const {
    (void)i;
    const char *x = about >= 0 && size_t(about) < c.names.size() ? c.names[size_t(about)] : "someone";
    char w[260];
    switch (kind) {
      case kSecBlame: snprintf(w, sizeof w, "Can you keep a secret? I broke %s's best jug, and I let them think it was the wind. I feel awful about it.", x); break;
      case kSecAdmire: snprintf(w, sizeof w, "Promise you won't tell? It's me who's been leaving flowers at %s's door. Every morning.", x); break;
      case kSecCooking: snprintf(w, sizeof w, "Between you and me... I can't stand %s's cooking. I've been feeding it to the goats for years.", x); break;
      case kSecLeave: snprintf(w, sizeof w, "I've been saving up. One day I want to sail away and see what's past the island. Nobody knows - not even my family."); break;
      case kSecDark: snprintf(w, sizeof w, "This is silly, but... I'm frightened of the dark. I sleep with a candle lit every night. Don't laugh."); break;
      default: snprintf(w, sizeof w, "I write songs. Hundreds of them. I've never sung a single one to anyone."); break;
    }
    return w;
  }
  std::vector<std::string> secretOpts(const VillageCtx &c, int i) const {
    int kind = 0, about = -1; secretFor(c, i, kind, about);
    return {"YOUR SECRET'S SAFE WITH ME", about >= 0 ? "YOU SHOULD TELL THEM" : "YOU SHOULD TELL SOMEONE", "WHY ARE YOU TELLING ME?"};
  }
  AskResult secretAnswer(const VillageCtx &c, int i, int k) {
    AskResult r;
    if (size_t(i) >= mem.size()) return r;
    NpcMemory &m = mem[size_t(i)];
    int kind = 0, about = -1; secretFor(c, i, kind, about);
    m.secretDay = c.day;
    const int tr = c.traitOf(i) % 10;
    if (k == 0) {
      secrets.push_back({i, kind, about, c.day, 0});
      m.friendship = std::min(100, m.friendship + 3);
      r.line = tr == kTraitShy || tr == kTraitWorrier ? "Thank you. I feel lighter already. I knew I could trust you." : "Thank you. I knew I could trust you.";
      r.good = true; r.toast = std::string(c.names[size_t(i)]) + " TOLD YOU A SECRET";
    } else if (k == 1) {
      Secret sc{i, kind, about, c.day, about >= 0 ? 4 : 5, about >= 0 ? -1 : 1, c.day + 2};
      secrets.push_back(sc);
      m.friendship = std::min(100, m.friendship + 2);
      r.line = about >= 0 ? "Tell them? ...You're right. I'll do it. In a day or two, when I've found the words." : "Maybe you're right. Maybe it's time I stopped hiding it.";
      r.good = true;
    } else {
      m.friendship = std::max(0, m.friendship - 3);
      r.line = tr == kTraitGrumpy ? "Hmph. Forget I said anything." : "Oh. ...Forget I said anything.";
      r.good = false;
    }
    return r;
  }
  // A secret you could let slip to villager i: one about them first, else the newest; not their own, -1 none
  int spillPick(int i) const {
    int best = -1;
    for (int k = int(secrets.size()) - 1; k >= 0; --k) {
      const Secret &sc = secrets[size_t(k)];
      if (sc.who == i || passed(sc.who) || (sc.state != 0 && sc.state != 3)) continue;
      if (sc.about == i) return k;
      if (best < 0) best = k;
    }
    return best;
  }
  std::string secretShort(const VillageCtx &c, const Secret &sc) const {
    const std::string x = sc.about >= 0 && size_t(sc.about) < c.names.size() ? c.names[size_t(sc.about)] : "someone";
    switch (sc.kind) {
      case kSecBlame: return "broke " + x + "'s jug and blamed the wind";
      case kSecAdmire: return "leaves flowers at " + x + "'s door";
      case kSecCooking: return "can't stand " + x + "'s cooking";
      case kSecLeave: return "dreams of sailing away";
      case kSecDark: return "is afraid of the dark";
      default: return "writes songs in secret";
    }
  }
  int owed(int i) const { return size_t(i) < mem.size() ? std::clamp(mem[size_t(i)].helped - mem[size_t(i)].calledIn, 0, 3) : 0; }
  int secretAct(const VillageCtx &c, int i, int act, SocialResult &r) {
    NpcMemory &m = mem[size_t(i)];
    const int tr = c.traitOf(i) % 10;
    const float now = float(c.day) * 24.f + c.hour;
    char w[260];
    if (act == kSocCallFavour) {
      if (owed(i) <= 0) { r.res = 2; r.line = "A favour? Ha - I don't owe you anything that I know of!"; r.npcExpr = kExprSurprised; r.npcGest = kGestShrug; return 2; }
      int it = stallGood(job(i), seasonOf(c.day), 0);
      if (it < 0 || size_t(it) >= bag.size()) it = kItemHerbs;
      const int n = std::min(3, bagMax() - bag[size_t(it)]);
      if (n <= 0) { r.res = 2; r.line = "I'd gladly - but your bag's full! Come back when you've room."; r.npcExpr = kExprLaugh; r.npcGest = kGestShrug; return 2; }
      bag[size_t(it)] += n; ++m.calledIn;
      snprintf(w, sizeof w, "After all you've done for me? Of course. Here - %s.", n == 1 ? (std::string("a ") + kErrandItems[it][0]).c_str() : (std::to_string(n) + " " + kErrandItems[it][1]).c_str());
      r.line = w; r.toast = std::string(c.names[size_t(i)]) + " REPAID A FAVOUR: " + std::to_string(n) + " " + kErrandItems[it][1];
      for (char &q : r.toast) q = char(std::toupper((unsigned char)q));
      r.npcExpr = kExprHappy; r.npcGest = kGestNod; r.res = 0;
      return 0;
    }
    // let a secret slip
    const int k = spillPick(i);
    if (k < 0) { r.res = 2; r.line = "A secret? You've nothing to tell me, have you?"; r.npcExpr = kExprSurprised; r.npcGest = kGestShrug; return 2; }
    Secret &sc = secrets[size_t(k)];
    sc.state = 1; sc.told = i; sc.toldDay = c.day;
    repAdd(kRepGossip, 4.f, c.groupOf(i));
    const char *o = c.names[size_t(sc.who)];
    if (sc.about == i) {  // about them
      if (sc.kind == kSecBlame) { snprintf(w, sizeof w, "It was %s?! And they let me blame the wind! Just wait till I see them.", o); relAdd(c, i, sc.who, -20); r.npcExpr = kExprCross; r.npcGest = kGestNone; }
      else if (sc.kind == kSecAdmire) { snprintf(w, sizeof w, "The flowers... are from %s? Oh! Oh my. I don't know what to say.", o); relAdd(c, i, sc.who, 18); r.npcExpr = kExprShy; r.npcGest = kGestNone; addLift(i, now, 20, kMoodElated); }
      else { snprintf(w, sizeof w, "My cooking... to the goats? Well! I never. And I gave %s my best stew.", o); relAdd(c, i, sc.who, -12); r.npcExpr = kExprCross; r.npcGest = kGestShrug; }
      r.line = w; r.res = 0;
      return 0;
    }
    const std::string what = secretShort(c, sc);
    const bool likes = tr == kTraitCurious || tr == kTraitJoker || tr == kTraitCheerful;
    if (likes) {
      m.friendship = std::min(100, m.friendship + 3);
      snprintf(w, sizeof w, "%s %s? No! Oh, I'll never look at them the same way. Tell me more!", o, what.c_str());
      r.npcExpr = kExprLaugh; r.npcGest = kGestLaugh; r.res = 0;
    } else {
      m.friendship = std::max(0, m.friendship - 2);
      snprintf(w, sizeof w, "%s %s? ...You shouldn't be telling me this. They trusted you.", o, what.c_str());
      r.npcExpr = kExprSad; r.npcGest = kGestShrug; r.res = 1;
    }
    r.line = w;
    return r.res;
  }
  // What villager i would ask of you: kind 0 borrow (2 of item, which you have), 1 cover for them with x; false: nothing
  bool favourFor(const VillageCtx &c, int i, int &kind, int &item, int &x) const {
    const uint32_t h = talkHash(c.seed * 0x7A3B9C1Du + uint32_t(c.day) * 6151u + uint32_t(i) * 0x9E3779B1u);
    static const int kLend[] = {kItemFirewood, kItemFish, kItemFlour, kItemBerries, kItemHerbs, kItemMushrooms, 0, 2, kItemVegetables};
    item = -1; x = -1;
    for (int t = 0; t < 9 && item < 0; ++t) { const int it = kLend[(h + uint32_t(t)) % 9u]; if (size_t(it) < bag.size() && bag[size_t(it)] >= 2) item = it; }
    int st = -1;
    const int p = partnerOf(c, i, &st);
    if (p >= 0 && !young(c, p) && p != sweet) x = p;
    else for (int j : c.neighbours(i)) if (j != i && !young(c, j) && rel(c, i, j) >= kRelClose) { x = j; break; }
    if (item >= 0 && (x < 0 || (h >> 9) % 2u)) { kind = 0; return true; }
    if (x >= 0) { kind = 1; return true; }
    return false;
  }
  std::string favourText(const VillageCtx &c, int kind, int item, int x) const {
    char w[260];
    if (kind == 0) snprintf(w, sizeof w, "Could you do me a favour? I'm short of %s - could you spare me two? I'll make it up to you.", kErrandItems[item][1]);
    else snprintf(w, sizeof w, "Could you do me a favour? If %s asks, I was with you last night. All right? Please - it's important.", c.names[size_t(x)]);
    return w;
  }
  std::vector<std::string> favourOpts(const VillageCtx &c, int i) const {
    int kind = 0, item = -1, x = -1; favourFor(c, i, kind, item, x);
    return kind == 0 ? std::vector<std::string>{"HERE YOU GO", "SORRY, I CAN'T SPARE THEM"} : std::vector<std::string>{"ALL RIGHT, I'LL COVER FOR YOU", "I WON'T LIE FOR YOU"};
  }
  AskResult favourAnswer(const VillageCtx &c, int i, int k) {
    AskResult r;
    if (size_t(i) >= mem.size()) return r;
    NpcMemory &m = mem[size_t(i)];
    int kind = 0, item = -1, x = -1;
    const bool any = favourFor(c, i, kind, item, x);
    m.favourDay = c.day;
    if (!any) { r.line = "Oh - never mind. It's sorted."; return r; }
    const char *me = c.names[size_t(i)];
    if (kind == 0) {
      if (k == 0 && size_t(item) < bag.size() && bag[size_t(item)] >= 2) {
        bag[size_t(item)] -= 2; m.friendship = std::min(100, m.friendship + 4); ++m.helped;
        r.line = "You're a lifesaver! I owe you one - don't let me forget it."; r.good = true;
        r.toast = std::string("YOU LENT ") + me + " 2 " + kErrandItems[item][1];
      } else if (k == 0) r.line = "Oh - you've not got them after all? Never mind.";
      else { m.friendship = std::max(0, m.friendship - 2); r.line = "Oh. All right. Never mind, then."; }
    } else {
      if (k == 0) {
        covers.push_back({i, x, c.day, 0});
        m.friendship = std::min(100, m.friendship + 3);
        r.line = std::string("Thank you! You're a true friend. If ") + c.names[size_t(x)] + " asks - you know nothing else."; r.good = true;
        r.toast = std::string("YOU'LL COVER FOR ") + me + " WITH " + c.names[size_t(x)];
      } else {
        m.friendship = std::max(0, m.friendship - 4); repAdd(kRepTrust, 2.f, c.groupOf(i));
        r.line = c.traitOf(i) % 10 == kTraitGrumpy ? "Fine. Some friend." : "Fine. I thought you were my friend.";
      }
    }
    for (char &q : r.toast) q = char(std::toupper((unsigned char)q));
    return r;
  }
  // A falling-out today: the one who came to you about it
  std::string sideLine(const VillageCtx &c, int i) const {
    if (i != sideA || sideAsked || c.day - sideDay > 1 || sideB < 0 || size_t(sideB) >= c.names.size() || quarrelWith(i) != sideB) return "";
    char w[220];
    snprintf(w, sizeof w, c.traitOf(i) % 10 == kTraitShy || c.traitOf(i) % 10 == kTraitWorrier ? "Did you hear what %s said to me? I can't stop thinking about it. ...You're on my side, aren't you?"
                                                                                                 : "Did you hear what %s said to me? The cheek of it! You're on my side, aren't you?", c.names[size_t(sideB)]);
    return w;
  }
  static std::vector<std::string> sideOpts() { return {"YOU'RE RIGHT - THEY WERE OUT OF LINE", "THERE ARE TWO SIDES TO EVERY STORY", "LET ME TALK TO THEM"}; }
  AskResult sideAnswer(const VillageCtx &c, int i, int k) {
    AskResult r;
    sideAsked = true;
    const int b = sideB;
    if (size_t(i) >= mem.size() || b < 0) return r;
    NpcMemory &m = mem[size_t(i)];
    const int tr = c.traitOf(i) % 10;
    const char *bn = c.names[size_t(b)];
    if (k == 0) {
      m.friendship = std::min(100, m.friendship + 5);
      if (size_t(b) < mem.size() && mem[size_t(b)].talks) { mem[size_t(b)].friendship = std::max(0, mem[size_t(b)].friendship - 6); hurtBy(c, b, 12, kWhyRude); }
      relAdd(c, i, b, -6);
      for (Quarrel &q : quarrels) if ((q.a == i && q.b == b) || (q.a == b && q.b == i)) q.day = c.day;  // (it'll take longer to blow over)
      r.line = "I knew you'd see it my way! Thank you."; r.good = true;
      r.toast = std::string("YOU TOOK ") + c.names[size_t(i)] + "'S SIDE - " + bn + " WON'T LIKE IT";
    } else if (k == 1) {
      const bool fair = tr == kTraitWise || tr == kTraitWarm || tr == kTraitPractical;
      m.friendship = std::clamp(m.friendship + (fair ? 2 : -2), 0, 100);
      r.line = fair ? "...You're right. There usually are. I'll sleep on it." : "Hmph. Some friend you are."; r.good = fair;
    } else {
      peaceFor = {i, b, c.day};
      m.friendship = std::min(100, m.friendship + 2);
      r.line = "Would you? ...Thank you. I don't even remember how it started now."; r.good = true;
      r.toast = std::string("TALK TO ") + bn + " AND MAKE PEACE";
    }
    for (char &q : r.toast) q = char(std::toupper((unsigned char)q));
    return r;
  }
  // Each morning: a slip found out (the owner's upset with you), a secret kept a week (they're grateful), a confession made,
  // a cover story found out or not
  void secretsNewDay(const VillageCtx &c) {
    for (Secret &sc : secrets) {
      if (sc.who < 0 || size_t(sc.who) >= mem.size() || passed(sc.who)) continue;
      NpcMemory &m = mem[size_t(sc.who)];
      const uint32_t h = talkHash(c.seed * 0x2B5F1A3Bu + uint32_t(c.day) * 31u + uint32_t(sc.who) * 7919u + uint32_t(sc.kind));
      if (sc.state == 1 && c.day > sc.toldDay && (c.groupOf(sc.told) == c.groupOf(sc.who) || h % 2u == 0u || c.day - sc.toldDay >= 3)) {
        sc.state = 2;
        m.friendship = std::max(0, m.friendship - 12);
        hurtBy(c, sc.who, 100, kWhySecret);
        repAdd(kRepGossip, 6.f, c.groupOf(sc.who));
      } else if (sc.state == 0 && c.day - sc.day >= 7) {
        sc.state = 3; sc.news = true;
        m.friendship = std::min(100, m.friendship + 4);
        repAdd(kRepTrust, 6.f, c.groupOf(sc.who));
      } else if (sc.state == 4 && c.day >= sc.toldDay) {
        const bool well = sc.kind == kSecAdmire ? h % 10u < 6u : h % 10u < 7u;
        sc.state = 5; sc.told = well ? 1 : 0; sc.news = true;
        if (sc.about >= 0) relAdd(c, sc.who, sc.about, sc.kind == kSecAdmire ? (well ? 22 : -4) : well ? 6 : -10);
      }
    }
    for (Cover &cv : covers) {
      if (cv.state != 0 || c.day <= cv.day || cv.who < 0 || size_t(cv.who) >= mem.size()) continue;
      const uint32_t h = talkHash(c.seed * 0x1D8E4E27u + uint32_t(cv.day) * 131u + uint32_t(cv.who) * 7u);
      cv.news = true;
      if (h % 100u < 35u) {
        cv.state = 1;
        relAdd(c, cv.who, cv.from, -12);
        if (size_t(cv.from) < mem.size() && mem[size_t(cv.from)].talks) mem[size_t(cv.from)].friendship = std::max(0, mem[size_t(cv.from)].friendship - 8);
        repAdd(kRepTrouble, 3.f, c.groupOf(cv.who));
      } else { cv.state = 2; mem[size_t(cv.who)].friendship = std::min(100, mem[size_t(cv.who)].friendship + 3); ++mem[size_t(cv.who)].helped; }
    }
    if (covers.size() > 8) covers.erase(covers.begin());
  }
  bool secretNews(const VillageCtx &c, int i, TalkSpecial &s) {
    char w[260], t[300];
    for (Secret &sc : secrets) {
      if (sc.who != i || !sc.news) continue;
      sc.news = false;
      const char *x = sc.about >= 0 && size_t(sc.about) < c.names.size() ? c.names[size_t(sc.about)] : "them";
      if (sc.state == 3) snprintf(w, sizeof w, "You never told anyone. What I told you, I mean. ...Thank you. I won't forget it.");
      else if (sc.about < 0) snprintf(w, sizeof w, "I did what you said - I told my family. They were so kind about it. Thank you for the push.");
      else if (sc.kind == kSecAdmire) snprintf(w, sizeof w, sc.told ? "I told %s - about the flowers. And... they'd hoped it was me! Can you believe it?" : "I told %s about the flowers. They were... polite. Oh well. At least I know.", x);
      else if (sc.kind == kSecBlame) snprintf(w, sizeof w, sc.told ? "I owned up to %s about the jug. They laughed! Said they never liked it anyway." : "I owned up to %s about the jug. They weren't pleased. But it's off my chest.", x);
      else snprintf(w, sizeof w, sc.told ? "I told %s the truth about their cooking. Turns out they hate it too! We had a good laugh." : "I told %s about their cooking. ...They've not spoken to me since.", x);
      snprintf(t, sizeof t, "tell the traveller how things went with the secret you told them: %s", w);
      s = {w, t, {}, -1}; s.writtenOnly = true;
      return true;
    }
    for (Cover &cv : covers) {
      if (cv.who != i || !cv.news) continue;
      cv.news = false;
      const char *x = size_t(cv.from) < c.names.size() ? c.names[size_t(cv.from)] : "them";
      if (cv.state == 1) snprintf(w, sizeof w, "%s found out. About that night. ...It's not your fault. I shouldn't have asked you.", x);
      else snprintf(w, sizeof w, "Thanks for covering for me with %s. I owe you one - really.", x);
      snprintf(t, sizeof t, "tell the traveller how it went after they covered for you: %s", w);
      s = {w, t, {}, -1}; s.writtenOnly = true;
      return true;
    }
    return false;
  }
  // ---- reputation ----
  std::vector<std::array<float, kRepKinds>> rep;  // per village (0-100 each): what's said of you there
  std::vector<Deed> deeds;                         // notable deeds, oldest first (the last 12)
  int hereG = 0;                                   // the village you were last about (the people you dealt with)
  int forceRep = -1;                               // (tests: PVC_REP=k, famous for kRep k everywhere)
  static int repLevelOf(float v) { return v >= 70.f ? 3 : v >= 35.f ? 2 : v >= 12.f ? 1 : 0; }
  int repLevel(int g, int k) const {
    if (forceRep >= 0) return forceRep == k ? 3 : 0;
    return g >= 0 && size_t(g) < rep.size() ? repLevelOf(rep[size_t(g)][size_t(k)]) : 0;
  }
  void repAdd(int k, float amt, int g) {
    if (g < 0 || k < 0 || k >= kRepKinds) return;
    if (size_t(g) >= rep.size()) rep.resize(size_t(g) + 1, std::array<float, kRepKinds>{});
    float &v = rep[size_t(g)][size_t(k)];
    v = std::clamp(v + amt * (1.f - v / 120.f), 0.f, 100.f);  // (harder to add to a name already made)
  }
  int hereGroup(const VillageCtx &c) const { return !c.nearYou.empty() ? c.groupOf(c.nearYou[0]) : c.homeGroup; }
  void deed(const VillageCtx &c, int kind, int who, int who2, int g) {
    (void)c;
    deeds.push_back({kind, c.day, g, who, who2});
    if (deeds.size() > 12) deeds.erase(deeds.begin());
  }
  // The most recent deed villager i would have heard of (their village: from the day; elsewhere: the next day), within 14 days
  int deedKnown(const VillageCtx &c, int i) const {
    for (int k = int(deeds.size()) - 1; k >= 0; --k) {
      const Deed &d = deeds[size_t(k)];
      if (c.day - d.day > 14) break;
      if (d.who == i || d.who2 == i) continue;  // (not news to them: they were there)
      if (d.kind == kDeedParty && size_t(i) < mem.size() && mem[size_t(i)].partyWhen == d.day && mem[size_t(i)].partyHow >= 0) continue;  // (a guest)
      if (d.group == c.groupOf(i) || c.day > d.day) return k;
    }
    return -1;
  }
  std::string deedSay(const VillageCtx &c, int k, bool stranger, int i) const {
    const Deed &d = deeds[size_t(k)];
    const char *a = d.who >= 0 && size_t(d.who) < c.names.size() ? c.names[size_t(d.who)] : "someone", *b = d.who2 >= 0 && size_t(d.who2) < c.names.size() ? c.names[size_t(d.who2)] : "someone";
    const int tr = c.traitOf(i) % 10;
    char w[220];
    switch (d.kind) {
      case kDeedChild: snprintf(w, sizeof w, stranger ? "Wait - you're the one who found little %s in the woods! Everyone's talking about it." : "I heard you found %s in the woods. What a fright - well done you.", a); break;
      case kDeedWolves: snprintf(w, sizeof w, stranger ? "You're the one who drove off the wolves! I'll sleep easier for it." : "Word is you drove the wolves off. Brave thing to do."); break;
      case kDeedPeace: snprintf(w, sizeof w, stranger ? "Aren't you the one who got %s and %s talking again? Good on you." : "%s and %s are speaking again, and they say it's your doing. Nicely done.", a, b); break;
      case kDeedHeart: snprintf(w, sizeof w, stranger ? (tr == kTraitJoker || tr == kTraitCurious ? "So you're the one who broke %s's heart! Everyone's talking." : "So you're the one who broke %s's heart... Hm.") : "I heard about you and %s. Poor thing's in pieces.", a); break;
      case kDeedPrank: snprintf(w, sizeof w, stranger ? (tr == kTraitJoker ? "You're the prankster who got %s! Ha! Legendary." : "Aren't you the one who played that trick on %s? I'll be keeping an eye on you.") : (tr == kTraitJoker ? "That trick you played on %s - I haven't laughed so hard in years!" : "That trick on %s wasn't very kind, you know."), a); break;
      case kDeedWed: snprintf(w, sizeof w, stranger ? "Oh - you married %s! Congratulations to you both." : "Married to %s now! How's married life treating you?", a); break;
      case kDeedParty: snprintf(w, sizeof w, "%s", stranger ? "You're the one who threw that party! Everyone who went is still talking about it."
                                                           : tr == kTraitJoker ? "I hear your party was the night of the year. Next time, my invitation had better not get lost!"
                                                                               : "I heard about your party - the best night in years, they say."); break;
      default: w[0] = 0;
    }
    return w;
  }
  std::string deedTitle(const VillageCtx &c, int k) const {
    const Deed &d = deeds[size_t(k)];
    const std::string a = d.who >= 0 && size_t(d.who) < c.names.size() ? c.names[size_t(d.who)] : "someone", b = d.who2 >= 0 && size_t(d.who2) < c.names.size() ? c.names[size_t(d.who2)] : "someone";
    switch (d.kind) {
      case kDeedChild: return "Found " + a + " lost in the woods";
      case kDeedWolves: return "Drove off the wolves";
      case kDeedPeace: return "Got " + a + " and " + b + " talking again";
      case kDeedHeart: return "Broke " + a + "'s heart";
      case kDeedPrank: return "Played a trick on " + a;
      case kDeedWed: return "Married " + a;
      case kDeedParty: return "Threw a party to remember";
      default: return "";
    }
  }
  // The strongest thing said of you in village g (kRep, its level >= lvMin), -1 none
  int repTop(int g, int lvMin = 2) const {
    int best = -1; float bv = 0.f;
    for (int k = 0; k < kRepKinds; ++k)
      if (repLevel(g, k) >= lvMin) { const float v = forceRep == k ? 100.f : rep[size_t(g)][size_t(k)]; if (v > bv) { bv = v; best = k; } }
    return best;
  }
  std::string repWord(int k, int lv, bool woman) const {
    std::string w = kRepWord[std::clamp(k, 0, kRepKinds - 1)][std::clamp(lv, 1, 3) - 1];
    if (k == kRepMagic && !woman) { const size_t p = w.find("witch"); if (p != std::string::npos) w.replace(p, 5, "wizard"); }
    return w;
  }
  // What it does to a first meeting: their nature takes your name one way or the other (-1..1)
  int repIntro(const VillageCtx &c, int i) const {
    const int g = c.groupOf(i), tr = c.traitOf(i) % 10;
    int s = 0;
    if (repLevel(g, kRepKind) >= 2 && (tr == kTraitWarm || tr == kTraitWorrier || tr == kTraitShy || tr == kTraitWise)) ++s;
    if (repLevel(g, kRepTrouble) >= 2) s += tr == kTraitJoker ? 1 : tr == kTraitWorrier || tr == kTraitWise || tr == kTraitPractical ? -1 : 0;
    if (repLevel(g, kRepMagic) >= 2) s += magicTaste(tr) > 0 ? 1 : magicTaste(tr) < 0 ? -1 : 0;
    if (repLevel(g, kRepBrave) >= 2 && (tr == kTraitWorrier || tr == kTraitShy)) ++s;
    if (repLevel(g, kRepWork) >= 2 && tr == kTraitPractical) ++s;
    if (repLevel(g, kRepHeart) >= 2 && heartOf(c, i) == kHeartSlow) --s;
    if (repLevel(g, kRepTrust) >= 2 && (tr == kTraitWorrier || tr == kTraitShy || tr == kTraitWise)) ++s;
    if (repLevel(g, kRepGossip) >= 2) s += tr == kTraitCurious || tr == kTraitJoker ? 1 : tr == kTraitWise || tr == kTraitWarm ? -1 : 0;
    return std::clamp(s, -1, 1);
  }
  // How it sits with them in talk and love: social acts (-0.1..0.1) and readiness to walk out with you (friendship points)
  float repSocialP(const VillageCtx &c, int i) const {
    const int g = c.groupOf(i), tr = c.traitOf(i) % 10;
    float p = 0.f;
    if (repLevel(g, kRepKind) >= 2) p += 0.05f;
    if (repLevel(g, kRepTrouble) >= 2) p += tr == kTraitJoker ? 0.05f : -0.05f;
    return p;
  }
  int repRomance(const VillageCtx &c, int i) const {
    const int g = c.groupOf(i), hk = heartOf(c, i);
    int f = -6 * std::max(0, repLevel(g, kRepHeart) - 1);  // (a heartbreaker: wary)
    if (repLevel(g, kRepCharm) >= 2) f += hk == kHeartBold ? 4 : hk == kHeartSlow ? -4 : 0;
    return f;
  }
  // What you did with someone, in their village's talk (social, after)
  void repSocial(const VillageCtx &c, int i, int act, int res, bool wasSweet, const SocialResult &r) {
    if (res == 2 || c.spiritOf(i) >= 0) return;
    const int g = c.groupOf(i);
    switch (act) {
      case kSocHug: case kSocCompliment: case kSocCheer: case kSocPicnic: case kSocCook: case kSocGarden: case kSocStories:
        if (res == 0) repAdd(kRepKind, 1.5f, g);
        break;
      case kSocPeace:
        if (res == 0) { repAdd(kRepKind, 4.f, g); if (r.other >= 0) deed(c, kDeedPeace, i, r.other, g); }
        if (res == 0 && peaceFor.b == i && r.other == peaceFor.a) {  // (as you promised: the one who came to you is grateful)
          if (size_t(peaceFor.a) < mem.size()) mem[size_t(peaceFor.a)].friendship = std::min(100, mem[size_t(peaceFor.a)].friendship + 5);
          peaceFor = PeaceFor{};
        }
        break;
      case kSocFlirt: if (res == 0 && !wasSweet) repAdd(kRepCharm, 3.f, g); break;
      case kSocPrank: repAdd(kRepTrouble, 3.f, g); deed(c, kDeedPrank, i, -1, g); break;
      case kSocTease: if (res == 1) repAdd(kRepTrouble, 1.f, g); break;
      case kSocArgue: repAdd(kRepTrouble, 3.f, g); break;
      case kSocShove: repAdd(kRepTrouble, 5.f, g); break;
      case kSocPart: if (wasSweet && sweet != i) { repAdd(kRepHeart, 14.f, g); deed(c, kDeedHeart, i, -1, g); } break;
      default: break;
    }
  }
  // Each morning: talk fades (trouble and heartbreak soonest), and word spreads between the villages
  void repNewDay(const VillageCtx &c) {
    int ng = 1;
    for (int g : c.group) ng = std::max(ng, g + 1);
    if (rep.size() < size_t(ng)) rep.resize(size_t(ng), std::array<float, kRepKinds>{});
    for (auto &r : rep)
      for (int k = 0; k < kRepKinds; ++k) r[size_t(k)] *= repBad(k) ? 0.97f : 0.99f;
    for (int k = 0; k < kRepKinds; ++k) {
      float top = 0.f;
      for (const auto &r : rep) top = std::max(top, r[size_t(k)]);
      for (auto &r : rep) { const float to = 0.6f * top; if (r[size_t(k)] < to) r[size_t(k)] += 0.25f * (to - r[size_t(k)]); }
    }
  }
  // A villager you know tells you what's said of you (once per kind and level), or of a deed they heard of (once each)
  bool repLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (size_t(i) >= mem.size() || c.spiritOf(i) >= 0 || young(c, i)) return false;
    NpcMemory &m = mem[size_t(i)];
    if (!m.talks || m.metDay == c.day) return false;
    char t[300];
    if (const int dk = deedKnown(c, i); dk >= 0 && deeds[size_t(dk)].day > m.deedHeard) {
      m.deedHeard = deeds[size_t(dk)].day;
      const std::string w = deedSay(c, dk, false, i);
      snprintf(t, sizeof t, "you heard what the traveller did lately and mention it, in your own way: %s", w.c_str());
      s = {w, t, {}, -1}; s.writtenOnly = true;
      return true;
    }
    const int g = c.groupOf(i), k = repTop(g);
    if (k < 0) return false;
    const int lv = repLevel(g, k), bit = 1 << (k * 2 + (lv - 2));
    if (m.repHeard & bit) return false;
    m.repHeard |= bit;
    const std::string vn = size_t(g) < c.villages.size() && !c.villages[size_t(g)].empty() ? c.villages[size_t(g)] : std::string("the village");
    const std::string w = "You know what they say about you in " + vn + "? That you're " + repWord(k, lv, c.youWoman) + ". " +
                          (repBad(k) ? (c.traitOf(i) % 10 == kTraitJoker ? "Ha! I like it." : "Just so you know.") : "And they're not wrong.");
    snprintf(t, sizeof t, "tell the traveller what people in %s say about them: that they're %s.", vn.c_str(), repWord(k, lv, c.youWoman).c_str());
    s = {w, t, {}, -1}; s.writtenOnly = true;
    return true;
  }
  // Chemistry: some people just click and some clash, whatever you do. Yours with villager i (-2 like oil and water, -1 cool,
  // 0 nothing either way, 1 warm, 2 a spark), drawn per game; your own children never clash with you. It nudges how things you
  // do together land, the friendship from a talk, and how ready they are to walk out with you. Between villagers (pairChem),
  // from the same draw as how they first got on (relBase): it speeds up or slows down how they warm to each other.
  int chemOf(const VillageCtx &c, int i) const {
    if (forceChem >= -2) return forceChem;
    const uint32_t h = talkHash(c.seed * 0x51ED27u + chemSeed * 0x2545F491u + uint32_t(i) * 0x9E3779B1u + 77u) % 100u;
    const int v = h < 8u ? -2 : h < 25u ? -1 : h < 75u ? 0 : h < 92u ? 1 : 2;
    return yourChildK(i) >= 0 ? std::max(v, 0) : v;
  }
  static int pairChem(const VillageCtx &c, int i, int j) {
    if (i == j || c.spiritOf(i) >= 0 || c.spiritOf(j) >= 0) return 0;
    const int a = std::min(i, j), b = std::max(i, j);
    const uint32_t r = talkHash(c.seed * 0x27D4EB2Du + uint32_t(a) * 7919u + uint32_t(b) * 104729u) % 61u;  // (relBase's draw)
    return r < 6u ? -2 : r < 15u ? -1 : r > 55u ? 2 : r > 46u ? 1 : 0;
  }
  static const char *chemName(int v) {
    static const char *k[5] = {"Like oil and water - you rub each other up the wrong way", "A little cool - you don't quite click",
                               "Easy enough - no spark, no clash", "Warm - you get on easily", "A spark - you just click"};
    return k[std::clamp(v, -2, 2) + 2];
  }
  // First impressions: meeting an adult for the first time, they say hello and you choose how to answer (kAskIntro)
  bool wearsFav(const VillageCtx &c, int i) const {
    const int fd = favDye(c, i);
    for (int sl = 0; sl < kWearSlots; ++sl)
      if (worn[sl] >= 0 && size_t(worn[sl]) < clothes.size() && dyeOf(clothes[size_t(worn[sl])].rgb) == fd) return true;
    return false;
  }
  bool introCan(const VillageCtx &c, int i) const {
    if (noIntro || size_t(i) >= mem.size()) return false;
    const NpcMemory &m = mem[size_t(i)];  // (a true stranger: never talked, no friendship, not your sweetheart)
    return m.talks == 0 && m.friendship < 5 && m.lastTalkDay < 0 && sweet != i && bestFriend != i && c.spiritOf(i) < 0 && !young(c, i) &&
           yourChildK(i) < 0 && newcomerOf(i) < 0 && c.swapped < 0 && !passed(i);
  }
  std::string introLine(const VillageCtx &c, int i) const {
    const int tr = c.traitOf(i) % 10, ch = chemOf(c, i);
    const bool armed = c.youCarry == kUseBow || c.youCarry == kUseMelee;
    std::string s = std::string("Oh! I don't think we've met. I'm ") + c.names[size_t(i)] + ".";
    if (armed) s += tr == kTraitWorrier ? " Is that a " + c.youCarryName + "? You're not going to point it at anyone, are you?" : " That's quite a thing to carry about - a " + c.youCarryName + "!";
    else if (c.youOdd) {
      const char *what = c.youOdd & 2 ? "wings" : c.youOdd & 1 ? "horns" : c.youOdd & 4 ? "a tail" : "a mask";
      s += tr == kTraitCurious || tr == kTraitDreamy || tr == kTraitJoker ? std::string(" Are those ") + (c.youOdd & 2 ? "wings? Real ones? How wonderful!" : c.youOdd & 1 ? "horns? Real ones? How wonderful!" : c.youOdd & 4 ? "- is that a tail? How wonderful!" : "- a mask! How mysterious!")
         : tr == kTraitWorrier ? std::string(" Is that... ") + what + "? Oh my." : std::string(" That's... quite a look. ") + (c.youOdd & 2 ? "Wings." : c.youOdd & 1 ? "Horns." : c.youOdd & 4 ? "A tail." : "A mask.");
    }
    else if (c.youWet) s += " You're dripping wet! Been in the lake?";
    else if (wearsFav(c, i)) s += std::string(" Ooh, that ") + kDyes[favDye(c, i)].name + " - my favorite color!";
    else if (ch >= 2) s += " ...Have we met before? I feel like I know you already.";
    else if (const int dk = deedKnown(c, i); dk >= 0) s += " " + deedSay(c, dk, true, i);
    else if (const int rk = repTop(c.groupOf(i)); rk >= 0) s += " I've heard about you - they say you're " + repWord(rk, repLevel(c.groupOf(i), rk), c.youWoman) + ".";
    return s;
  }
  static std::vector<std::string> introOpts() { return {"A WARM HELLO", "A JOKE TO BREAK THE ICE", "POLITE AND PROPER", "JUST A NOD"}; }
  // How opener k lands (-2..2): their nature, what they see of you, your chemistry, a little luck
  int introScore(const VillageCtx &c, int i, int k, int *why = nullptr) const {
    static const int kTake[10][4] = {{2, 1, 0, -1}, {-1, -2, 1, 2}, {0, -1, 2, 1}, {1, 1, 0, -1}, {2, 0, 0, -1},
                                     {0, -1, 2, 1}, {2, 0, 1, -1}, {1, 2, -1, -1}, {0, 0, 2, 1}, {1, -2, 1, 0}};  // (warm, joke, polite, nod) by kTrait
    const int tr = c.traitOf(i) % 10, ch = chemOf(c, i);
    k = std::clamp(k, 0, 3);
    int s = kTake[tr][k], w = k + 1;
    const bool armed = c.youCarry == kUseBow || c.youCarry == kUseMelee;
    if (wearsFav(c, i)) { ++s; w |= 8; }
    if (c.youOdd) { const int d = tr == kTraitCurious || tr == kTraitDreamy || tr == kTraitJoker ? 1 : tr == kTraitWorrier || tr == kTraitPractical ? -1 : 0; s += d; if (d) w |= 16; }
    if (c.youWet) { const int d = tr == kTraitJoker || tr == kTraitCheerful ? 1 : tr == kTraitPractical || tr == kTraitWise ? -1 : 0; s += d; if (d) w |= 32; }
    if (armed && (tr == kTraitWorrier || tr == kTraitShy || tr == kTraitWarm)) { --s; w |= 64; }
    if (ch >= 2) { ++s; w |= 128; } else if (ch <= -2) --s;
    if (const int ri = repIntro(c, i)) { s += ri; w |= ri > 0 ? 256 : 512; }  // (what they've heard of you)
    const uint32_t h = talkHash(c.seed * 0x1B873593u + uint32_t(i) * 2654435761u + uint32_t(k) * 97u) % 6u;
    s += h == 0u ? 1 : h == 1u ? -1 : 0;
    if (why) *why = w;
    return std::clamp(s, -2, 2);
  }
  AskResult introAnswer(const VillageCtx &c, int i, int k) {
    AskResult r;
    if (size_t(i) >= mem.size()) return r;
    NpcMemory &m = mem[size_t(i)];
    int why = 0;
    const int v = introScore(c, i, k, &why);
    k = std::clamp(k, 0, 3);
    m.impress = v; m.impressWhy = why; m.metDay = c.day; m.talks = std::max(m.talks, 1); m.lastTalkDay = c.day;
    if (why & 128) m.chemKnown = true;  // (felt at once)
    static const int kStart[5] = {0, 0, 3, 6, 10};
    m.friendship = std::clamp(m.friendship + kStart[v + 2], 0, 100);
    static const char *kGood[4] = {"Oh, what a lovely hello! Welcome, welcome.", "Ha! Oh, that's a good one. You'll fit right in here.",
                                   "Such good manners. That's rare these days - a pleasure.", "A person of few words. I like that."};
    static const char *kMeh[4] = {"Hello to you too.", "Heh. ...Yes. Very good.", "Likewise, I'm sure.", "Mm. Hello."};
    static const char *kBad[4] = {"Steady on - we've only just met.", "Is that meant to be funny? ...Hm.",
                                  "So formal! Do you always talk like a letter from the bank?", "Not much of a talker, are you?"};
    r.line = v >= 1 ? kGood[k] : v == 0 ? kMeh[k] : kBad[k];
    if (v == 2) r.line += " I like you already.";
    if (v == -2) r.line += " Well. I'd best be getting on.";
    const char *me = c.names[size_t(i)];
    r.toast = v == 2 ? std::string(me) + " TOOK TO YOU AT ONCE" : v == 1 ? std::string("A GOOD FIRST IMPRESSION ON ") + me
            : v == -1 ? std::string("NOT THE BEST START WITH ") + me : v == -2 ? std::string("A BAD FIRST IMPRESSION ON ") + me + " - GIVE IT TIME" : std::string();
    r.good = v >= 0;
    if (v != 0) addLift(i, float(c.day) * 24.f + c.hour, v > 0 ? 12 : -10, v > 0 ? kMoodHappy : kMoodSad);
    return r;
  }
  // A bad start takes a while to get over: no friendship from a talk for two days a step (impressSlow)
  bool impressSlow(const VillageCtx &c, int i) const {
    if (size_t(i) >= mem.size()) return false;
    const NpcMemory &m = mem[size_t(i)];
    return m.impress < 0 && m.metDay >= 0 && c.day - m.metDay < -2 * m.impress;
  }
  // What the book says of how you met ("" none)
  std::string impressNote(int i) const {
    if (size_t(i) >= mem.size() || mem[size_t(i)].metDay < 0) return "";
    const NpcMemory &m = mem[size_t(i)];
    static const char *kOpen[4] = {"your warm hello", "your joke", "your good manners", "your quiet nod"};
    const int k = std::clamp((m.impressWhy & 7) - 1, 0, 3);
    std::string s = m.impress >= 2 ? "Took to you at once" : m.impress == 1 ? "Liked you from the start" : m.impress == 0 ? "Nothing special either way" : m.impress == -1 ? "Not the best start" : "A bad start";
    std::string because = std::string(m.impress >= 0 ? " - " : " - not keen on ") + kOpen[k];
    if (m.impress > 0 && (m.impressWhy & 8)) because += ", and you wore their favorite color";
    if (m.impress < 0 && (m.impressWhy & 64)) because += ", and that weapon";
    if (m.impress < 0 && (m.impressWhy & 16)) because += ", and your unusual looks";
    return s + because;
  }
  bool scrapePending(int day) const { return scrapeBy >= 0 && scrapeDay == day && scrapeAsked != day; }
  bool familyFolk(int i) const { return (i == sweet && sweetStage == kMarried) || (yourChildK(i) >= 0 && !movedOut(i)); }
  std::string scrapeLine(const VillageCtx &c, int i) const {  // the neighbour's complaint (kAskScrape), "" none
    if (i != scrapeBy || scrapeDay != c.day || scrapeAsked == c.day || scrapeKid < 0 || size_t(scrapeKid) >= children.size()) return "";
    const Child &ch = children[size_t(scrapeKid)];
    return ch.name + " kicked a ball straight through my window this morning! Glass all over the floor. What are you going to do about it?";
  }
  std::vector<std::string> scrapeOpts() const { return {"I'M SO SORRY - I'LL MAKE IT RIGHT", "ARE YOU SURE IT WAS THEM?", "THEY'LL COME AND SAY SORRY THEMSELVES"}; }
  AskResult scrapeAnswer(const VillageCtx &c, int i, int k) {
    AskResult r;
    scrapeAsked = c.day;
    if (scrapeKid < 0 || size_t(scrapeKid) >= children.size()) return r;
    Child &ch = children[size_t(scrapeKid)];
    auto add = [&](int a, int d) { if (a >= 0 && size_t(a) < mem.size()) mem[size_t(a)].friendship = std::clamp(mem[size_t(a)].friendship + d, 0, 100); };
    if (k == 0) {
      add(i, 3);
      if (bag[kItemFirewood] >= 2) { bag[kItemFirewood] -= 2; r.toast = "YOU GAVE THEM 2 FIREWOOD FOR A NEW PANE"; }
      r.line = "Well... thank you. That's decent of you. Kids will be kids, I suppose."; r.good = true;
      ch.toldDay = -1;  // (telling them off today is fair)
    } else if (k == 1) {
      add(i, -4); add(ch.npc, 2);
      r.line = "Sure? I saw them with my own eyes! ...Fine. Fine. Keep your little angel."; r.good = false;
      r.toast = std::string(ch.name) + " IS GRATEFUL YOU STOOD UP FOR THEM";
    } else {
      add(i, 2); add(ch.npc, -1); if (ch.npc >= 0) relAdd(c, i, ch.npc, 12);
      r.line = "...They will? Well. All right. I'll put the kettle on."; r.good = true;
      r.toast = ch.name + " WENT AND SAID SORRY - AND THEY'RE GETTING ON NOW";
    }
    return r;
  }
  // Your teen (13-17) has moody days: about one in three; and a heartbroken one is low for a few days
  bool teenMoody(const VillageCtx &c, int k) const {
    if (k < 0 || size_t(k) >= children.size() || !yours(children[size_t(k)])) return false;
    const float age = kidAge(c, k);
    if (age < 13.f || age >= 18.f) return false;
    return talkHash(children[size_t(k)].seed * 0x7F4A7C15u + uint32_t(c.day) * 104729u) % 3u == 0u;
  }
  bool heartbroken(const VillageCtx &c, int k) const {
    return k >= 0 && size_t(k) < children.size() && children[size_t(k)].crushState == kCrushBroken && c.day - children[size_t(k)].crushDay <= 3;
  }
  // What your child wants to be (13 and up, a skill of 3 or more): kKidSkill, -1 not yet sure
  int calling(const VillageCtx &c, int k) const {
    if (k < 0 || size_t(k) >= children.size() || kidAge(c, k) < 13.f) return -1;
    int best = -1;
    for (int q = 0; q < kKidSkills; ++q) if (children[size_t(k)].skill[q] >= 3 && (best < 0 || children[size_t(k)].skill[q] > children[size_t(k)].skill[best])) best = q;
    return best;
  }
  static const char *callingName(int q, int woman) {
    static const char *kCall[kKidSkills] = {"a fisher", "a cook", "a farmer", ""};
    return q == kKidMagic ? (woman ? "a witch" : "a wizard") : q >= 0 && q < kKidSkills ? kCall[q] : "";
  }
  // The trade a skill you taught fits (a fisher, a farmer): a child of yours with 5 or more takes it on first
  static int skillJob(int q) { return q == kKidFish ? kJobFisher : q == kKidGarden ? kJobFarmer : kJobNone; }
  bool taughtFor(int npc, int jb) const {
    const int k = yourChildK(npc);
    if (k < 0) return false;
    for (int q = 0; q < kKidSkills; ++q) if (skillJob(q) == jb && jb != kJobNone && children[size_t(k)].skill[q] >= 5) return true;
    return false;
  }
  bool movedOut(int npc) const { for (const HomeMove &h : moves) if (h.i == npc) return true; return false; }
  int forceCrush = -1;  // (tests: PVC_CRUSH, whom your teen falls for)
  int crushAsk(const VillageCtx &c, int i, std::string &line) const {  // your teen asks your advice about a crush (kAskCrush), -1 not
    const int k = yourChildK(i);
    if (k < 0) return -1;
    const Child &ch = children[size_t(k)];
    if (ch.crushState != kCrushOn || ch.crush < 0 || size_t(ch.crush) >= c.names.size() || ch.crushAsked == c.day) return -1;
    char w[260];
    snprintf(w, sizeof w, "Can I ask you something? Don't laugh. There's this... person. %s. I think about them all the time. What do I do?", c.names[size_t(ch.crush)]);
    line = w;
    return kAskCrush;
  }
  std::vector<std::string> crushOpts() const { return {"TELL THEM HOW YOU FEEL", "WRITE THEM A NOTE", "WAIT AND SEE", "YOU'RE TOO YOUNG FOR THAT"}; }
  AskResult crushAnswer(const VillageCtx &c, int i, int k) {
    AskResult r;
    const int ck = yourChildK(i);
    if (ck < 0) return r;
    Child &ch = children[size_t(ck)];
    ch.crushAsked = c.day;
    const int tr = c.traitOf(i) % 10;
    const char *cn = size_t(ch.crush) < c.names.size() ? c.names[size_t(ch.crush)] : "them";
    const uint32_t h = talkHash(ch.seed * 0x1D8E4E27u + uint32_t(c.day) * 31u + uint32_t(k));
    int odds = k == 0 ? 45 : 55;  // (out of 100: they're sweet on them too)
    if (k == 0 && (tr == kTraitCheerful || tr == kTraitJoker)) odds += 20;
    if (k == 0 && (tr == kTraitShy || tr == kTraitWorrier)) odds -= 15;
    if (k == 1 && (tr == kTraitShy || tr == kTraitDreamy)) odds += 15;
    odds += std::clamp(rel(c, i, ch.crush) / 3, -15, 20);
    char w[260];
    if (k <= 1) {
      ch.crushState = int(h % 100u) < odds ? kCrushYes : kCrushNo; ch.crushDay = c.day;
      snprintf(w, sizeof w, k == 0 ? "Okay. Okay! I'm going to tell %s. Today. ...Tomorrow. Soon!" : "A note. Yes! I can write it down properly. ...Help me spell it?", cn);
      r.line = w; r.good = true;
      r.toast = std::string("YOUR ") + (ch.woman ? "DAUGHTER" : "SON") + (k == 0 ? " WILL TELL " : " WILL WRITE TO ") + cn;
      if (size_t(i) < mem.size()) mem[size_t(i)].friendship = std::min(100, mem[size_t(i)].friendship + 3);
    } else if (k == 2) {
      if (h % 2u) { ch.crushState = kCrushOver; ch.crushDay = c.day; r.line = "Wait and see... yeah. Maybe it'll pass. It probably will. ...Ugh."; }
      else r.line = "Wait and see. Fine. But if they look at me again I'm going to explode.";
      r.good = true;
      if (size_t(i) < mem.size()) mem[size_t(i)].friendship = std::min(100, mem[size_t(i)].friendship + 1);
    } else {
      ch.crushState = kCrushOver; ch.crushDay = c.day;
      r.line = "Too young?! You don't understand ANYTHING. *storms off*";
      r.good = false;
      if (size_t(i) < mem.size()) mem[size_t(i)].friendship = std::max(0, mem[size_t(i)].friendship - 4);
    }
    return r;
  }
  int parentCan(const VillageCtx &c, int i, int act) const {
    if (act == kSocFamMeal) {
      if (!familyFolk(i)) return 18;
      if (famMealDay == c.day) return 22;
      if (c.hour < 7.f || c.hour >= 21.f) return 4;
      if (familyNear(c, i).empty()) return 23;
      return picnicFood() < 0 ? 5 : 0;
    }
    if (act == kSocAdopt) {
      if (i != sweet || sweetStage != kMarried) return 24;
      if (!homeOwned()) return 25;
      if (!adopting.empty()) return 26;
      return yourKidsHome(c) >= kKidsMax ? 27 : 0;
    }
    if (act == kSocJoinGame) return c.kidGame != kKidGameNone && std::find(c.kidGameKids.begin(), c.kidGameKids.end(), i) != c.kidGameKids.end() ? 0 : 21;
    if (act == kSocHold) return holdKid >= 0 && size_t(holdKid) < children.size() && (children[size_t(holdKid)].pa == i || children[size_t(holdKid)].pb == i) ? 0
                                : yourBabyWith(c, i) >= 0 ? 0 : 17;
    const int k = yourChildK(i);
    if (k < 0) return 18;
    const float age = kidAge(c, k);
    if (act == kSocPlay && (c.hour >= 21.f || c.hour < 6.f)) return 4;
    if (act == kSocTeach) return age < 4.f ? 19 : children[size_t(k)].taughtDay == c.day ? 20 : 0;
    return 0;
  }
  int parentAct(const VillageCtx &c, int i, int act, SocialResult &r) {
    NpcMemory &m = mem[size_t(i)];
    const float now = float(c.day) * 24.f + c.hour;
    char w[260], t[200];
    if (const int why = parentCan(c, i, act)) {
      r.res = 2; r.npcExpr = kExprNeutral; r.npcGest = kGestShrug;
      r.line = why == 17 ? "Hold who? The little one's not with me." : why == 18 ? "Hm?" : why == 4 ? "*yawns* It's bedtime... can we play tomorrow?"
             : why == 19 ? "Teach me? I'm only little! When I'm bigger." : why == 20 ? "My head's full! No more lessons today." : why == 21 ? "We're not playing anything." : why == 22 ? "We've eaten together today already - I'm still full!"
             : why == 23 ? "A family meal? Everyone's off somewhere - let's do it when they're about." : why == 5 ? "With what? There's nothing to eat!"
             : why == 24 ? "Adopt? That's something for a married couple to talk about." : why == 25 ? "We'd need a home of our own first."
             : why == 26 ? "One's already on the way to us! Let's settle them in first." : why == 27 ? "Our house is full to the rafters already!" : "Not now.";
      return 2;
    }
    if (act == kSocFamMeal) {  // supper (evening) or a picnic (by day) with your partner and children about
      const std::vector<int> fam = familyNear(c, i);
      std::vector<int> all = fam; all.push_back(i);
      r.food = picnicFood();
      if (r.food >= 0) --bag[size_t(r.food)];
      if (all.size() >= 3) if (const int f2 = picnicFood(); f2 >= 0) --bag[size_t(f2)];
      famMealDay = c.day;
      int bday = -1;
      for (int a : all) {
        if (size_t(a) >= mem.size()) continue;
        mem[size_t(a)].friendship = std::min(100, mem[size_t(a)].friendship + 4);
        addLift(a, now, 20, kMoodHappy);
        remember(a, kMemPicnic, c.day, r.food);
        for (int b : all) if (b > a) relAdd(c, a, b, 3);
        if (yourChildK(a) >= 0 && birthdayToday(c, a)) bday = a;
      }
      r.group = fam;
      const bool eve = c.hour >= 17.f;
      std::string names;
      std::vector<int> with;
      for (int a : all) if (a != bday) with.push_back(a);  // (the birthday child is named on their own)
      for (size_t k = 0; k < with.size(); ++k) names += std::string(k == 0 ? "" : k + 1 == with.size() ? " AND " : ", ") + c.names[size_t(with[k])];
      r.toast = (bday >= 0 ? std::string("A BIRTHDAY ") + (eve ? "SUPPER" : "PICNIC") + " FOR " + c.names[size_t(bday)] + " - WITH " : std::string(eve ? "SUPPER WITH THE FAMILY - " : "A FAMILY PICNIC - ")) + names;
      if (bday >= 0) { snprintf(w, sizeof w, "A cake! For me?! %s, look - it's got candles!", c.names[size_t(fam.empty() ? i : fam[0])]); r.line = bday == i ? w : "Happy birthday! Make a wish - and no peeking at your presents!"; }
      else r.line = eve ? "Everyone to the table! ...Well, the blanket. Who's hungry?" : "A family picnic! I'll race you all to the blanket!";
      r.npcExpr = kExprLaugh; r.npcGest = kGestNone; r.res = 0;
      return 0;
    }
    if (act == kSocAdopt) {  // a child who needs a home comes over the water in three days
      const int tr = c.traitOf(i) % 10;
      const uint32_t ah = talkHash(c.seed * 0x2F6B1C3Du + uint32_t(c.day) * 59u);
      if ((tr == kTraitWorrier || tr == kTraitPractical) && ah % 10u < 3u) {
        r.res = 1; r.line = "Adopt... I want to, I do. Are we ready, though? Let me sleep on it - ask me again soon."; r.npcExpr = kExprShy; r.npcGest = kGestShrug;
        return 1;
      }
      Adopting a; a.a = i; a.due = c.day + 3; a.age = 4 + int(ah >> 8) % 6;
      adopting.push_back(a);
      snprintf(w, sizeof w, "Yes. Oh, yes. There's a little one over the water who needs a home - %d years old, they said. Ours, in three days!", a.age);
      r.line = w;
      r.toast = "IN THREE DAYS A CHILD COMES OVER THE WATER TO YOU";
      r.npcExpr = kExprLaugh; r.npcGest = kGestHug; r.playerGest = kGestHug; r.res = 0;
      addLift(i, now, 30, kMoodElated);
      return 0;
    }
    if (act == kSocJoinGame) {  // the children's game: you're in it; every child in it warms to you
      for (int k : c.kidGameKids)
        if (size_t(k) < mem.size()) { NpcMemory &q = mem[size_t(k)]; q.talks = std::max(q.talks, 1); q.friendship = std::min(100, q.friendship + (q.friendship < 30 ? 6 : 3)); addLift(k, now, 12, kMoodHappy); }
      const bool tag = c.kidGame == kKidGameTag;
      r.line = tag ? "You want to play? Yes! You're IT! Run, everyone, run!" : "You can seek! Count to twenty - no peeking!";
      snprintf(t, sizeof t, tag ? "YOU JOINED THEIR GAME OF TAG (%d CHILDREN) - YOU'RE IT!" : "YOU JOINED THEIR HIDE AND SEEK (%d CHILDREN) - YOU'RE SEEKING", int(c.kidGameKids.size()));
      r.toast = t; r.npcExpr = kExprLaugh; r.npcGest = kGestCheer; r.playerGest = kGestLaugh; r.res = 0;
      return 0;
    }
    if (act == kSocHold) {
      const int k = holdKid >= 0 ? holdKid : yourBabyWith(c, i);
      Child &ch = children[size_t(k)];
      if (holdKid >= 0) {
        holdKid = -1;
        r.line = "There, back to me. Did you see? They were smiling at you the whole time.";
        snprintf(t, sizeof t, "YOU HANDED %s BACK", ch.name.c_str());
        r.npcExpr = kExprHappy; r.npcGest = kGestNone;
      } else {
        holdKid = k;
        if (ch.holdDay != c.day) { ch.holdDay = c.day; ch.care = std::min(60, ch.care + 3); }
        snprintf(w, sizeof w, "Here - mind the head. ...Look at that, %s knows you already.", ch.name.c_str());
        r.line = w;
        snprintf(t, sizeof t, "YOU'RE HOLDING %s - TALK TO %s AGAIN TO HAND THEM BACK", ch.name.c_str(), c.names[size_t(i)]);
        r.npcExpr = kExprLaugh; r.npcGest = kGestNone;
        addLift(i, now, 10, kMoodHappy);
      }
      r.toast = t; r.res = 0;
      return 0;
    }
    const int k = yourChildK(i);
    Child &ch = children[size_t(k)];
    const float age = kidAge(c, k);
    const int tr = c.traitOf(i) % 10;
    const uint32_t h = talkHash(ch.seed * 0x3A8F05C5u + uint32_t(c.day) * 131u + uint32_t(act) * 17u + uint32_t(m.socialN));
    const char *nm = ch.name.c_str();
    auto gain = [&](int d) { m.friendship = std::clamp(m.friendship + d, 0, 100); };
    r.res = 0;
    const bool teen = age >= 13.f, sulky = teenMoody(c, k);
    if (teen && (act == kSocPlay || act == kSocRead || act == kSocPraise) && sulky) {  // a moody day: leave them be
      r.line = act == kSocPlay ? "Play? I'm not a little kid anymore." : act == kSocRead ? "A story? Seriously? I'm not five." : "Whatever.";
      gain(-1); r.npcExpr = kExprCross; r.npcGest = kGestNone; r.res = 1;
      return 1;
    }
    if (act == kSocPlay) {
      const bool again = ch.playDay == c.day;
      ch.playDay = c.day;
      gain(again ? 1 : 3); addLift(i, now, again ? 6 : 14, kMoodHappy);
      static const char *kTot[] = {"Again! Again! *squeals*", "Peekaboo! Hee hee hee!", "Tickle! No - me tickle YOU!"};
      static const char *kKid[] = {"Throw it higher! Higher than the house!", "Ha! Missed! My turn, my turn!", "You're better at this than {P}. Don't tell!"};
      static const char *kBig[] = {"Ha - not bad. For a grown-up.", "Fine, one more. ...Okay, two more.", "You're actually not terrible at this. Don't tell anyone I said that."};
      std::string l = age < 5.f ? kTot[h % 3u] : age < 13.f ? kKid[h % 3u] : kBig[h % 3u];
      if (const size_t at = l.find("{P}"); at != std::string::npos) { const int o = ch.pa == kYou ? ch.pb : ch.pa; l.replace(at, 3, o >= 0 && size_t(o) < c.names.size() ? c.names[size_t(o)] : "everyone"); }
      r.line = l;
      snprintf(t, sizeof t, age < 5.f ? "YOU PLAYED WITH %s" : "A GAME OF CATCH WITH %s", nm);
      r.toast = t; r.npcExpr = kExprLaugh; r.npcGest = age < 5.f ? kGestCheer : kGestNone; r.playerGest = kGestLaugh;
      return 0;
    }
    if (act == kSocRead) {
      static const char *kBook[] = {"the fox who stole the moon", "the boat that sailed up a waterfall", "the giant who was afraid of mice", "the girl who could talk to the wind",
                                    "the lake spirit's lost crown", "the brave little hedgehog", "the baker who baked a dragon a birthday cake", "the island that floated away"};
      const char *b = kBook[h % 8u];
      const bool bed = c.hour >= 18.f;
      gain(tr == kTraitCurious || tr == kTraitDreamy ? 4 : 3); addLift(i, now, 12, kMoodHappy);
      if (teen) snprintf(w, sizeof w, "I'm a bit old for stories. ...Fine. The one about %s. For old times' sake.", b);
      else if (bed) snprintf(w, sizeof w, "The story about %s! ...Read it again? Just once more... *yawns*", b);
      else snprintf(w, sizeof w, age < 6.f ? "The one about %s! Do the voices!" : "The one about %s? I know how it ends. ...Read it anyway.", b);
      r.line = w;
      snprintf(t, sizeof t, "YOU READ %s THE STORY OF %s", nm, b);
      r.toast = t; r.npcExpr = kExprHappy; r.npcGest = kGestNone; r.playerGest = kGestTell;
      return 0;
    }
    if (act == kSocTeach) {
      const int sk = std::clamp(groupPick, 0, kKidSkills - 1);
      if (sk == kKidMagic && !magicAwake()) {
        r.res = 2; r.line = "Magic? You don't even know any magic! ...Do you?"; r.npcExpr = kExprNeutral; r.npcGest = kGestShrug;
        return 2;
      }
      ch.taughtDay = c.day;
      static const int kLikes[kKidSkills][2] = {{kTraitPractical, kTraitWise}, {kTraitWarm, kTraitCheerful}, {kTraitShy, kTraitPractical}, {kTraitDreamy, kTraitCurious}};
      int d = 1;
      if (tr == kLikes[sk][0] || tr == kLikes[sk][1]) d = 2;
      if (tr == kTraitJoker && h % 3u == 0u) d = 0;
      const int was = ch.skill[sk];
      ch.skill[sk] = std::min(kKidSkillMax, was + d);
      gain(2);
      static const char *kSay[kKidSkills][4] = {
          {"The worm goes on the hook? Ew. ...Okay. Ew!", "I felt a bite! I did! ...It got away.", "Look - a perch! I caught it all by myself!", "I'll show YOU a trick for once: cast past the reeds."},
          {"Can I stir? Can I crack the egg? Oops.", "I didn't burn it this time! Well, only the edge.", "Taste this. Go on. ...It's good, isn't it?", "You put too much salt. Let me do it."},
          {"Is this a weed or a flower? ...It's a weed. I pulled the flower.", "My bean came up! It's tiny. I love it.", "I watered the whole bed without drowning anything.", "Your carrots are crowded. They need room, you know."},
          {"I made it fizz! A little bit! Did you see?", "The candle flickered! That was me!", "Look - a spark! A real one, on my fingers!", "I think I'm better at this than you. Sorry."}};
      const int band = ch.skill[sk] <= 1 ? 0 : ch.skill[sk] <= 4 ? 1 : ch.skill[sk] <= 7 ? 2 : 3;
      r.line = d == 0 ? "I can't sit still! Can we do it tomorrow? *wanders off to chase a butterfly*" : kSay[sk][band];
      std::string sn = kKidSkillName[sk];
      snprintf(t, sizeof t, d == 0 ? "%s WOULDN'T SIT STILL FOR %s" : "YOU TAUGHT %s %s - %d/10", d == 0 ? nm : nm, sn.c_str(), ch.skill[sk]);
      if (d == 0) snprintf(t, sizeof t, "%s WOULDN'T SIT STILL FOR A LESSON", nm);
      r.toast = t; r.res = d == 0 ? 1 : 0;
      r.npcExpr = d == 0 ? kExprNeutral : kExprHappy; r.npcGest = d == 0 ? kGestShrug : kGestNod; r.playerGest = kGestTell;
      if (d > 0) addLift(i, now, 8, kMoodHappy);
      return r.res;
    }
    const int mis = mischief(c, k);
    if (act == kSocPraise) {
      if (ch.praiseDay != c.day) { ch.praiseDay = c.day; ch.praiseN = 0; }
      ++ch.praiseN;
      if (mis >= 0) { gain(1); r.line = "Hee hee. Thank you! *says nothing at all about today*"; r.npcExpr = kExprLaugh; r.npcGest = kGestNone; }
      else if (ch.praiseN > 2) { r.line = "You always say that."; r.npcExpr = kExprNeutral; r.npcGest = kGestShrug; }
      else if (tr == kTraitShy) { gain(3); r.line = "...Really? *goes pink and hides a smile*"; r.npcExpr = kExprShy; r.npcGest = kGestNone; addLift(i, now, 10, kMoodHappy); }
      else { gain(3); r.line = age < 6.f ? "I'm the best! *spins round and round*" : "Thanks. ...You really think so?"; r.npcExpr = kExprHappy; r.npcGest = age < 6.f ? kGestCheer : kGestNone; addLift(i, now, 10, kMoodHappy); }
      return 0;
    }
    // telling off: fair when they've been up to something (sorry, and won't again today); out of the blue, it stings
    if (mis >= 0) {
      ch.toldDay = c.day; gain(-1);
      snprintf(w, sizeof w, tr == kTraitGrumpy ? "Fine. FINE. I'm sorry I %s. *stomps*" : "...Sorry. I'm sorry I %s. I won't do it again.", kKidMischief[mis][0]);
      r.line = w;
      snprintf(t, sizeof t, "%s SAYS SORRY FOR WHAT THEY DID", nm);
      r.toast = t; r.npcExpr = kExprSad; r.npcGest = kGestNone; r.res = 0;
      return 0;
    }
    gain(tr == kTraitShy || tr == kTraitWorrier ? -7 : -5);
    r.line = age < 6.f ? "But I didn't DO anything! *bursts into tears*" : "What? I didn't do anything! That's not fair!";
    r.npcExpr = age < 6.f ? kExprSad : kExprCross; r.npcGest = kGestNone; r.res = 1;
    return 1;
  }
  // Your children's milestones, told the morning they happen (kidsNewDay)
  void familyNews(const VillageCtx &c) {
    famNews.clear();
    for (size_t k = 0; k < children.size(); ++k) {
      Child &ch = children[k];
      if (!yours(ch)) continue;
      const float age = kidAge(c, int(k));
      const int o = ch.pa == kYou ? ch.pb : ch.pa;
      const char *on = o >= 0 && size_t(o) < c.names.size() ? c.names[size_t(o)] : "";
      std::string n;
      if (!(ch.firsts & kFirstWord) && age >= 0.55f && age < 1.5f) {
        ch.firsts |= kFirstWord;
        n = ch.care >= 9 ? ch.name + " SAID THEIR FIRST WORD: \"" + (c.youWoman ? "MAMA" : "PAPA") + "!\"" : ch.name + " SAID THEIR FIRST WORD: \"" + on + "!\"";
      } else if (!(ch.firsts & kFirstSteps) && age >= 1.f && age < 2.f) {
        ch.firsts |= kFirstSteps;
        n = ch.name + " TOOK THEIR FIRST STEPS - OUT AND ABOUT NOW";
      } else if (!(ch.firsts & kFirstNature) && age >= 3.f && ch.npc >= 0) {
        ch.firsts |= kFirstNature;
        const int tr = c.traitOf(ch.npc) % 10;
        static const char *kNat[10] = {"CHEERFUL AND CHATTY", "GRUMPY BUT KIND", "SHY AND GENTLE", "CURIOUS ABOUT EVERYTHING", "A DREAMER", "PRACTICAL", "WARM AND CARING", "A LITTLE JOKER", "WISE BEYOND THEIR YEARS", "A WORRIER"};
        n = ch.name + " IS " + kNat[tr] + (o >= 0 && size_t(o) < c.traits.size() && c.traitOf(o) % 10 == tr ? std::string(" - JUST LIKE ") + on : std::string(" - ALL THEIR OWN"));
      }
      if (n.empty() && ch.npc >= 0 && c.day > ch.born && (c.day - ch.born) % kSeasonDays == 0 && age < 18.5f && age >= 1.f) {
        n = ch.name + " TURNS " + std::to_string(int(age + 0.01f)) + " TODAY - A PRESENT WOULD MEAN THE WORLD";
      }
      if (n.empty()) n = scrapeNews(c, int(k));
      if (n.empty()) n = growingNews(c, int(k));
      if (!n.empty()) { for (char &q : n) q = char(std::toupper((unsigned char)q)); famNews.push_back(n); }
    }
  }
  // Scrapes (stage 3), each morning now and then for a child of yours 5 to 15: lost in the woods, or a broken window
  std::string scrapeNews(const VillageCtx &c, int k) {
    Child &ch = children[size_t(k)];
    const float age = kidAge(c, k);
    if (ch.npc < 0 || age < 5.f || age >= 16.f || lostDay == c.day || scrapeDay == c.day) return "";
    const uint32_t h = talkHash(ch.seed * 0x632BE5ABu + uint32_t(c.day) * 6151u);
    int kind = forceScrape ? forceScrape : h % 12u == 0u ? (age < 12.f && (h >> 8) % 2u ? 1 : 2) : 0;
    forceScrape = 0;
    if (kind == 1) { lostKid = k; lostDay = c.day; return ch.name + " DIDN'T COME HOME - THEY WANDERED INTO THE WOODS. FIND THEM BEFORE DARK!"; }
    if (kind == 2) {
      int by = -1;
      std::vector<int> who;  // (not the lab's staff: no window of their own; left out of the count too, so the pick is as it was)
      for (int j = 0; j < int(c.names.size()); ++j) if (labAt(j) < 0) who.push_back(j);
      for (int j = 0; j < int(who.size()) && by < 0; ++j) {
        const int jj = who[(uint32_t(j) + (h >> 4)) % uint32_t(who.size())];
        if (jj == ch.npc || passed(jj) || young(c, jj) || c.spiritOf(jj) >= 0 || c.groupOf(jj) != c.groupOf(ch.npc) || familyFolk(jj) || size_t(jj) >= mem.size() || !mem[size_t(jj)].talks) continue;
        by = jj;
      }
      if (by >= 0) { scrapeKid = k; scrapeBy = by; scrapeDay = c.day; }
    }
    return "";
  }
  // Growing up (stage 2), each morning: a teen's first crush (falling for someone, how telling them went, getting over
  // it), what they want to be, and grown children at home helping with what you taught them. The news, "" none.
  std::string growingNews(const VillageCtx &c, int k) {
    Child &ch = children[size_t(k)];
    const float age = kidAge(c, k);
    const int i = ch.npc;
    if (i < 0) return "";
    const char *cn = ch.crush >= 0 && size_t(ch.crush) < c.names.size() ? c.names[size_t(ch.crush)] : "";
    const uint32_t h = talkHash(ch.seed * 0x45D9F3Bu + uint32_t(c.day) * 7907u);
    if (ch.crushState == kCrushYes || ch.crushState == kCrushNo) {  // how it went (decided when they asked you)
      const bool yes = ch.crushState == kCrushYes;
      ch.crushState = yes ? kCrushTogether : kCrushBroken; ch.crushDay = c.day;
      if (yes) { relAdd(c, i, ch.crush, 60); addGossip(kGossipFriends, i, ch.crush, c.day); addLift(i, float(c.day) * 24.f + c.hour, 30, kMoodElated); }
      return yes ? ch.name + " AND " + cn + " ARE SWEETHEARTS - YOUNG LOVE!" : ch.name + "'S HEART IS BROKEN OVER " + cn + " - BE KIND TO THEM";
    }
    if (ch.crushState == kCrushBroken && c.day - ch.crushDay > 3) { ch.crushState = kCrushOver; return ch.name + " IS GETTING OVER " + cn; }
    if (ch.crushState == kCrushNone && age >= 14.f && age < 18.f && (forceCrush >= 0 || h % 6u == 0u)) {  // falling for someone: their age, their village, not family
      int pick = -1;
      if (forceCrush >= 0) pick = forceCrush;
      else {
        std::vector<int> can;
        for (int pass = 0; pass < 2 && can.empty(); ++pass)  // (their own village first; else anyone their age)
          for (int j = 0; j < int(c.names.size()); ++j) {
            if (j == i || passed(j) || c.spiritOf(j) >= 0 || (pass == 0 && c.groupOf(j) != c.groupOf(i)) || ageOf(c, j) < 13.f || ageOf(c, j) > 20.f) continue;
            if (c.fam && i < c.fam->n && j < c.fam->n && c.fam->kin(i, j) != kKinNone) continue;
            can.push_back(j);
          }
        if (!can.empty()) pick = can[size_t((h >> 8) % uint32_t(can.size()))];
      }
      if (pick >= 0) { ch.crush = pick; ch.crushState = kCrushOn; ch.crushDay = c.day; }
      return "";  // (a secret: they'll come to you about it)
    }
    if (!(ch.firsts & kFirstCalling) && age >= 16.f) {
      if (const int q = calling(c, k); q >= 0) {
        ch.firsts |= kFirstCalling;
        return ch.name + " WANTS TO BE " + callingName(q, ch.woman) + (skillJob(q) != kJobNone && ch.skill[q] >= 5 ? " - AND WILL BE FIRST IN LINE" : "");
      }
    }
    if (age >= 16.f && !movedOut(i) && (c.day - ch.born) % 2 == 0) {  // at home, helping with what you taught them (every other day)
      int best = -1;
      for (int q = 0; q < kKidSkills; ++q) if (ch.skill[q] >= 5 && (best < 0 || ch.skill[q] > ch.skill[best])) best = q;
      if (best == kKidFish && bag[kItemFish] < bagMax()) { ++bag[kItemFish]; return ch.name + " CAUGHT YOU A FISH THIS MORNING"; }
      if (best == kKidCook) {
        const int it = dishItem(int(h % uint32_t(kDishBase)));
        if (size_t(it) < bag.size() && bag[size_t(it)] < bagMax()) { ++bag[size_t(it)]; return ch.name + " COOKED YOU " + std::string("A ") + kErrandItems[it][0]; }
      }
      if (best == kKidGarden) {
        int watered = 0;
        for (GardenBed &g : garden) if (g.crop >= 0 && !g.ripe() && g.watered != c.day) { g.watered = c.day; ++watered; }
        if (watered) return ch.name + " WATERED YOUR GARDEN";
      }
      if (best == kKidMagic && bag[kItemHerbs] < bagMax()) { bag[kItemHerbs] = std::min(bagMax(), bag[kItemHerbs] + 2); return ch.name + " GATHERED YOU HERBS FOR BREWING"; }
    }
    return "";
  }
  // A compliment or a tease on a topic: what they say (proud: what they're proud of, prideOf), and a little more
  // friendship either way when it's what they care about
  void topicLine(const VillageCtx &c, int i, int act, int topic, bool proud, bool good, SocialResult &r) {
    NpcMemory &m = mem[size_t(i)];
    const int mt = magicTaste(c.traitOf(i) % 10);
    if (act == kSocCompliment && good) {
      static const char *kProud[kTopics] = {"You think so? ...I did take a bit of care this morning. Thank you!", "You liked it? Oh, cooking's my one real joy. I'll make you something special.",
                                            "That means a lot. I do try to do it properly, whatever anyone says.", "Do you really think so? I've always felt... something. Out on the hills at night."};
      static const char *kPlain[kTopics] = {"Oh! Thank you - I wasn't sure about this today.", "My cooking? Ha - you must have caught me on a good day.",
                                            "My work? Oh, it's only work. But thank you.", "Ha! Me, magic? Well - I do have a knack for finding four-leaf clovers."};
      r.line = proud ? kProud[topic] : kPlain[topic];
      if (proud) { m.friendship = std::min(100, m.friendship + 2); r.friendDelta += 2; r.npcExpr = kExprLaugh; m.tasteKnown |= 256; }  // (now you know what they're proud of)
    } else if (act == kSocCompliment) {
      static const char *kBad[kTopics] = {"My looks? Hm. What are you after?", "Have you ever even tasted my cooking? Then don't flatter.",
                                          "You don't know the first thing about my work.", "Magic? Don't be silly."};
      r.line = topic == kTopicMagic && mt < 0 ? "Magic? I'll thank you not to say such things about me." : kBad[topic];
    } else if (good) {
      static const char *kTease[kTopics] = {"Oi! Ha - says you, with that hair!", "Ha! My cooking's not that bad! ...Is it?", "Ha! Lazy, am I? I'll show you lazy.", "Ha! Shall I turn you into a toad, then?"};
      r.line = kTease[topic];
    } else if (proud) {
      static const char *kSting[kTopics] = {"That's... not funny. I thought I looked nice today.", "I worked hard on that. Thanks a lot.",
                                            "My work's the one thing I'm good at. Leave it alone.", "Mock all you like. Some of us feel things you don't."};
      r.line = kSting[topic];
      m.friendship = std::max(0, m.friendship - 2); r.friendDelta -= 2; r.npcExpr = kExprSad;
    }
  }
  int social(const VillageCtx &c, int i, int act, SocialResult &r, bool invited = false) {
    hereG = c.groupOf(i);
    const bool wasSweet = sweet == i;
    const int res = socialRun(c, i, act, r, invited);
    repSocial(c, i, std::clamp(act, 0, kSocKinds - 1), res, wasSweet, r);
    return res;
  }
  int socialRun(const VillageCtx &c, int i, int act, SocialResult &r, bool invited) {
    r = SocialResult{};
    if (act == kSocSing || act == kSocDance || act == kSocCatch) doneInterest(act == kSocSing ? kIntMusic : act == kSocDance ? kIntDancing : kIntGames);
    if (size_t(i) >= mem.size()) mem.resize(size_t(i) + 1);
    NpcMemory &m = mem[size_t(i)];
    if (m.socialDay != c.day) { m.socialDay = c.day; m.socialN = 0; m.socialGain = 0; for (int &t : m.socialTimes) t = 0; }
    act = std::clamp(act, 0, kSocKinds - 1);
    const int picked = socTopic;  // (a compliment or tease: on what, kTopic; a speech: which, kSpeech)
    socTopic = -1;
    const int count = std::clamp(socCount, 1, kCloneMax);  // (a clone: how many)
    socCount = 1;
    const int topic = act == kSocCompliment || act == kSocTease ? picked : -1;
    const int tr = c.traitOf(i) % 10, lv = level(i);
    const Mood md = mood(c, i);
    const float now = float(c.day) * 24.f + c.hour;
    const uint32_t h = talkHash(c.seed * 0x2C1B3C6Du + uint32_t(c.day) * 7919u + uint32_t(i) * 104729u + uint32_t(act) * 613u + uint32_t(m.socialN) * 31u);
    auto one = [&](std::initializer_list<const char *> l) { return std::string(*(l.begin() + (h >> 20) % l.size())); };
    r.npcMood = md.kind;
    if (act == kSocRomance) {
      const bool ex = i == sweetEndWho && sweet < 0;
      const int res = romanceAct(c, i, r, invited);
      if (ex && res == 0 && sweet == i) {  // back together with your ex
        r.line = invited ? "You'll give us another go? Oh - I'll do better this time. I promise." : "Try again? ...Yes. I've missed you more than I let on.";
        r.toast = std::string("BACK TOGETHER WITH ") + c.names[size_t(i)];
        sweetEndWho = -1;
      }
      return res;
    }
    if (act == kSocPart) return romancePart(c, i, r);
    if (act == kSocFamily) return familyAct(c, i, r, invited);
    if (socIntimate(act)) return intimateAct(c, i, act, r, invited);
    if (socDrama(act)) return dramaAct(c, i, act, r, invited);
    if (socLove(act)) { const int f0 = m.friendship, res = loveAct(c, i, act, r); r.friendDelta = m.friendship - f0; r.npcMood = mood(c, i).kind; return res; }
    if (socBond(act)) { const int f0 = m.friendship, res = bondAct(c, i, act, r); r.friendDelta = m.friendship - f0; r.npcMood = mood(c, i).kind; return res; }
    if (socSample(act)) { const int f0 = m.friendship, res = sampleAct(c, i, act, r); r.friendDelta = m.friendship - f0; r.npcMood = mood(c, i).kind; return res; }
    if (socClone(act)) return act == kSocCloneCarry ? cloneCarryAct(c, i, picked, r, count) : cloneAct(c, i, act, picked, r, count);
    if (act == kSocLabCare) return labCareAct(c, i, r);
    if (socCarry(act)) { const int f0 = m.friendship, res = carryAct(c, i, act, r); r.friendDelta = m.friendship - f0; r.npcMood = mood(c, i).kind; return res; }
    if (socSecret(act)) { const int f0 = m.friendship, res = secretAct(c, i, act, r); r.friendDelta = m.friendship - f0; r.npcMood = mood(c, i).kind; return res; }
    if (socAge(act)) { const int f0 = m.friendship, res = ageAct(c, i, act, r); r.friendDelta = m.friendship - f0; r.npcMood = mood(c, i).kind; return res; }
    if (socParent(act)) { groupPick = picked; const int f0 = m.friendship, res = parentAct(c, i, act, r); r.friendDelta = m.friendship - f0; r.npcMood = mood(c, i).kind; return res; }
    if (socGroup(act)) { groupPick = picked; const int f0 = m.friendship, res = groupAct(c, i, act, r); r.friendDelta = m.friendship - f0; r.npcMood = mood(c, i).kind; return res; }
    if (const int can = invited ? 0 : socialCan(c, i, act)) {  // not now: no harm done
      r.res = 2; r.npcExpr = kExprSurprised; r.npcGest = kGestShrug;
      if (can == 6) { r.line = c.traitOf(i) % 10 == kTraitGrumpy ? "Now? After what you did? I don't think so." : "Not now. I'm still upset with you."; r.npcExpr = kExprCross; r.npcGest = kGestNone; }
      else if (can == 7) { static const char *kAgain[kSpirits] = {"Again? The stars have moved on. Come back tomorrow night.", "The lake has said all it will tonight. Tomorrow.", "I'm all out of stories! Tomorrow night - I'll think up worse ones.",
                                                                  "Once a night is plenty. The valley isn't going anywhere.", "The wind's moved on for tonight! Come back when it blows.", "She's set for tonight. Come again... if you'd like."};
                           r.line = kAgain[std::clamp(c.spiritOf(i), 0, kSpirits - 1)]; r.npcExpr = kExprHappy; }
      else if (can == 3) r.line = "Make peace? With whom? I've no quarrel with anyone.";
      else if (can == 8) { r.line = "Ha! Off with you - I'm far too young for that sort of talk."; r.npcExpr = kExprShy; }
      else if (act == kSocFlirt) { r.line = "Oh! Er... we've barely met."; r.npcExpr = kExprShy; }
      else if (act == kSocSecret) r.line = "A secret? I'd want to know you a good deal better first.";
      else if (act == kSocDeep) r.line = "That's a lot to get into with someone I hardly know.";
      else if (can == 4) r.line = act == kSocSing ? "Sing? Now? Ask me of an evening, by the fire." : c.rain ? "In this weather? Another day!" : "At this hour? Ha - another time.";
      else if (can == 5) { r.line = act == kSocCook ? "Cook what, though? Bring a fish, some vegetables - something to start with." : "A picnic with nothing to eat? Bring something and I'm yours."; r.npcExpr = kExprHappy; }
      else if (can == 13) r.line = "Cook? Here? We'd want a fire first. Or a stove.";
      else if (can == 14) r.line = "Your garden? It's nowhere near here!";
      else if (can == 15) { r.line = "Your beds have all had their water today. Nothing for it but to wait!"; r.npcExpr = kExprHappy; }
      else if (can == 16) r.line = "A prank? On whom? There's nobody about worth the trouble.";
      else if (act == kSocStories && can == 4) r.line = "Stories are for the evening, by a fire. Ask me then.";
      else if (act == kSocSpar) r.line = can == 8 ? "Spar? With you? My mum would have a fit." : "Spar? I hardly know you!";
      else if (act == kSocHug) r.line = lv < 1 ? "Oh! We hardly know each other yet." : "Ha - let's not get ahead of ourselves. A handshake will do for now.";
      else if (act == kSocCheer) { r.line = "Cheer me up? I'm in good spirits already!"; r.npcExpr = kExprHappy; }
      else if (act == kSocPeace) r.line = "That's between me and them. I don't know you well enough to talk about it.";
      else r.line = act == kSocDance ? "Dance? With me? Maybe when I know you better." : act == kSocTease ? "I don't know you well enough to take that kindly."
                  : "Maybe when I know you a little better.";
      return r.res;
    }
    if (act == kSocPicnic && c.spiritOf(i) >= 0) {  // a spirit's own thing: it always goes well
      const int k = c.spiritOf(i);
      const int df = std::min(5, std::max(0, kSocialFriendMax - m.socialGain));
      m.socialGain += df; m.friendship = std::clamp(m.friendship + df, 0, 100);
      ++m.socialTimes[act]; ++m.socialN;
      addLift(i, now, 22, kMoodHappy);
      remember(i, kMemSpirit, c.day, k);
      r.res = 0; r.friendDelta = df; r.line = kSpiritActSays[k][0];
      r.npcExpr = kExprHappy; r.npcGest = kGestNod; r.playerExpr = kExprHappy;
      r.npcMood = mood(c, i).kind;
      return r.res;
    }
    // the odds: the act, then friendship, their nature, their mood, and how much you've done today
    static const float kBase[kSocKinds] = {0.85f, 0.55f, 0.75f, 0.75f, 0.55f, 0.65f, 1.f, 0.5f, 0.85f, 0.75f, 0.6f, 0.8f, 0.5f, 0.f, 0.f, 0.f,
                                           0.5f, 0.75f, 0.6f, 0.7f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f,
                                           0.7f, 0.75f, 0.8f, 0.85f, 0.6f, 0.5f};
    int taken = -1;  // flirting with someone spoken for (married, engaged or courting: not you)
    if (act == kSocFlirt && sweet != i) taken = partnerOf(c, i);
    float p = kBase[act] + 0.07f * lv;
    auto tb = [&](int t, float v) { if (tr == t) p += v; };
    switch (act) {
      case kSocChat: tb(kTraitCheerful, 0.1f); tb(kTraitCurious, 0.1f); tb(kTraitPractical, -0.15f); break;
      case kSocJoke: tb(kTraitJoker, 0.35f); tb(kTraitCheerful, 0.2f); tb(kTraitGrumpy, -0.2f); tb(kTraitPractical, -0.15f); tb(kTraitWorrier, -0.1f); break;
      case kSocCompliment: tb(kTraitShy, 0.1f); tb(kTraitWarm, 0.1f); tb(kTraitGrumpy, -0.1f); break;
      case kSocHug: tb(kTraitWarm, 0.25f); tb(kTraitCheerful, 0.1f); tb(kTraitShy, -0.25f); tb(kTraitPractical, -0.15f); tb(kTraitGrumpy, -0.2f); break;
      case kSocDance: tb(kTraitCheerful, 0.25f); tb(kTraitJoker, 0.15f); tb(kTraitDreamy, 0.1f); tb(kTraitShy, -0.25f); tb(kTraitWise, -0.2f); tb(kTraitPractical, -0.2f);
        if (c.festival >= 3 || c.feast >= 3 || c.midwinter >= 3) p += 0.3f;
        break;
      case kSocCheer: tb(kTraitWarm, 0.1f); tb(kTraitGrumpy, -0.1f); break;
      case kSocTease: tb(kTraitJoker, 0.35f); tb(kTraitCheerful, 0.1f); tb(kTraitWorrier, -0.3f); tb(kTraitShy, -0.3f); tb(kTraitGrumpy, -0.1f); break;
      case kSocHighFive: tb(kTraitCheerful, 0.1f); tb(kTraitJoker, 0.1f); tb(kTraitShy, -0.15f); tb(kTraitWise, -0.1f); tb(kTraitGrumpy, -0.2f); break;
      case kSocCatch: tb(kTraitCheerful, 0.15f); tb(kTraitCurious, 0.1f); tb(kTraitPractical, -0.1f); tb(kTraitWise, -0.15f); break;
      case kSocSing: tb(kTraitDreamy, 0.2f); tb(kTraitWarm, 0.1f); tb(kTraitCheerful, 0.1f); tb(kTraitShy, -0.25f); tb(kTraitGrumpy, -0.2f);
        if (c.festival >= 3 || c.feast >= 3 || c.midwinter >= 3) p += 0.25f;
        break;
      case kSocPicnic: tb(kTraitWarm, 0.1f); tb(kTraitDreamy, 0.05f); break;
      case kSocPeace: tb(kTraitWarm, 0.2f); tb(kTraitWise, 0.2f); tb(kTraitGrumpy, -0.2f); tb(kTraitWorrier, 0.1f); break;
      case kSocFlirt: {  // by their nature and their heart; your sweetheart loves it; someone spoken for doesn't
        tb(kTraitCheerful, 0.15f); tb(kTraitJoker, 0.15f); tb(kTraitDreamy, 0.1f); tb(kTraitWise, -0.15f); tb(kTraitGrumpy, -0.25f); tb(kTraitPractical, -0.1f);
        const int hk = heartOf(c, i);
        p += hk == kHeartBold ? 0.2f : hk == kHeartFriends ? -0.3f : hk == kHeartSlow ? -0.1f : 0.f;
        if (sweet == i) p += 0.4f;
        else if (taken >= 0 || !canCourtYou(c, i)) p -= 0.45f;
        if (sweet >= 0 && sweet != i) p -= 0.15f;  // (they know you're spoken for)
        break;
      }
      case kSocSecret: tb(kTraitWarm, 0.15f); tb(kTraitWise, 0.1f); tb(kTraitCurious, 0.1f); tb(kTraitShy, 0.05f); tb(kTraitJoker, -0.1f); break;
      case kSocGossip: tb(kTraitCurious, 0.3f); tb(kTraitJoker, 0.15f); tb(kTraitCheerful, 0.05f); tb(kTraitWarm, -0.3f); tb(kTraitWise, -0.35f); tb(kTraitPractical, -0.1f); break;
      case kSocGame: tb(kTraitPractical, 0.2f); tb(kTraitWise, 0.2f); tb(kTraitCurious, 0.1f); tb(kTraitDreamy, -0.2f); tb(kTraitJoker, -0.05f); break;
      case kSocStories: tb(kTraitDreamy, 0.25f); tb(kTraitWise, 0.2f); tb(kTraitWarm, 0.15f); tb(kTraitPractical, -0.15f); tb(kTraitGrumpy, -0.1f); break;
      case kSocCook: tb(kTraitWarm, 0.2f); tb(kTraitPractical, 0.15f); tb(kTraitCheerful, 0.1f); tb(kTraitGrumpy, -0.15f); break;
      case kSocGarden: tb(kTraitPractical, 0.2f); tb(kTraitWarm, 0.1f); tb(kTraitDreamy, 0.05f); tb(kTraitJoker, -0.1f); break;
      case kSocSpar: tb(kTraitCheerful, 0.1f); tb(kTraitPractical, 0.1f); tb(kTraitShy, -0.25f); tb(kTraitWorrier, -0.3f); tb(kTraitWise, -0.15f);
        p += heartOf(c, i) == kHeartBold ? 0.15f : 0.f;
        break;
      case kSocPrank: tb(kTraitJoker, 0.4f); tb(kTraitCheerful, 0.15f); tb(kTraitCurious, 0.1f); tb(kTraitWarm, -0.25f); tb(kTraitWise, -0.3f); tb(kTraitWorrier, -0.3f); break;
      case kSocDeep: tb(kTraitDreamy, 0.25f); tb(kTraitWise, 0.25f); tb(kTraitWarm, 0.1f); tb(kTraitJoker, -0.2f); tb(kTraitPractical, -0.15f);
        if (c.hour >= 18.f || c.hour < 1.f) p += 0.15f;  // (talk like that comes easier of an evening)
        break;
    }
    const bool proud = topic >= 0 && topic == prideOf(c, i);
    if (topic >= 0 && act == kSocCompliment) p += (proud ? 0.25f : 0.f) + (topic == kTopicMagic ? 0.15f * float(magicTaste(tr)) : 0.f);
    if (topic >= 0 && act == kSocTease && proud) p += tr == kTraitJoker ? 0.1f : -0.25f;  // (teased on what they're proud of)
    const int love = loveAct(c, i), hate = hateAct(c, i);  // (their own tastes)
    if (act == love) p += 0.25f;
    if (act == hate && !invited) p -= 0.4f;
    if (invited) p += 0.6f;  // (their idea)
    if (i == sweet && honeymoon(c.day)) p += 0.4f;  // (the honeymoon: everything's lovely)
    if (act != kSocAsk && act != kSocCheer && act != kSocPeace && !invited) {
      if (md.kind == kMoodCross) p -= 0.3f;
      if (md.kind == kMoodHappy || md.kind == kMoodElated) p += 0.1f;
      if (md.kind == kMoodUnwell) p -= act == kSocDance ? 0.6f : 0.15f;
      if (md.kind == kMoodTired) p -= act == kSocDance ? 0.3f : 0.1f;
    }
    if (act != kSocAsk) p -= 0.3f * float(m.socialTimes[act]) + 0.1f * float(std::max(0, m.socialN - 3));  // (the same again: less funny)
    const int chem = chemOf(c, i);
    if (act == kSocPeace && peaceFor.b == i && quarrelWith(i) == peaceFor.a && c.day - peaceFor.day <= 2) p += 0.35f;  // (you said you'd talk to them)
    p += (act == kSocFlirt ? 0.1f : 0.06f) * float(chem) - (impressSlow(c, i) ? 0.1f : 0.f) + repSocialP(c, i);  // (chemistry; a bad start still in the air; your name)
    const bool anniv = i == sweet && annivYears(c.day) && annivDone != c.day && act != hate && act != kSocTease && act != kSocPeace && !upset(i);  // (they asked for it)
    const bool laugh = laughDay == c.day && (act == kSocJoke || act == kSocTease);  // (the laughing charm: it lands)
    const bool good = socAlwaysGood || anniv || laugh || float(h & 0xffffu) / 65536.f < p;
    static const int kGood[kSocKinds] = {1, 3, 3, 4, 4, 5, 2, 3, 2, 4, 4, 5, 5, 0, 0, 0, 3, 5, 2, 6, 0, 0, 0, 0, 0, 0, 0, 0, 3, 4, 4, 3, 3, 3};
    static const int kBad[kSocKinds] = {0, -1, -1, -3, -1, -1, 0, -4, 0, -1, -1, 0, -1, 0, 0, 0, -2, -1, -2, -1, 0, 0, 0, 0, 0, 0, 0, 0, -1, 0, -1, 0, -2, -4};
    static const int kLift[kSocKinds] = {6, 14, 12, 16, 20, 25, 4, 10, 12, 18, 18, 22, 20, 0, 0, 0, 18, 16, 10, 14, 0, 0, 0, 0, 0, 0, 0, 0, 16, 18, 18, 12, 16, 14};
    static const int kSting[kSocKinds] = {0, -4, 0, -10, -4, 0, 0, -14, -2, -3, -4, 0, -6, 0, 0, 0, -8, -3, -4, -2, 0, 0, 0, 0, 0, 0, 0, 0, -2, 0, -2, 0, -6, -10};
    int df = good ? kGood[act] + (act == love) + (chem >= 2 && kGood[act] > 0) : kBad[act] - 2 * (act == hate && !invited) - (chem <= -2 && kBad[act] < 0);
    if (act == kSocAsk && m.socialTimes[act] > 0) df = 0;  // (asking twice: no more than once)
    if (df > 0) df = std::min(df, std::max(0, kSocialFriendMax - m.socialGain));
    m.socialGain += std::max(df, 0);
    m.friendship = std::clamp(m.friendship + df, 0, 100);
    r.friendDelta = df; r.res = good ? 0 : 1;
    ++m.socialTimes[act]; ++m.socialN;
    const int other = act == kSocPeace ? quarrelWith(i) : -1;
    if (good && act == kSocPeace && other >= 0) {  // made up, thanks to you: the other's grateful too
      makeUp(c, i, other, true);
      r.other = other; ++life.peace;
      if (size_t(other) < mem.size()) mem[size_t(other)].friendship = std::min(100, mem[size_t(other)].friendship + 3);
    }
    if (good && act == kSocPicnic && !invited && (r.food = picnicFood()) >= 0) --bag[size_t(r.food)];
    if (good && act == kSocFlirt) { m.spark = std::min(kSparkMax, sparkOf(c, i) + kSparkGain); m.sparkDay = c.day; }
    if (act == kSocGame) r.won = good ? int((h >> 10) % 3u) : 0;  // (a bad game: they won, and gloated - or you did, and they sulk: either way)
    if (act == kSocSpar) r.won = int((h >> 10) & 1u);
    if (good && act == kSocCook) { const int rc = cookTogetherRecipe(); if (rc >= 0) { --bag[size_t(kRecipes[rc].in[0])]; ++bag[size_t(dishItem(rc))]; r.food = dishItem(rc); } }
    if (good && act == kSocGarden) for (GardenBed &g : garden) if (g.crop >= 0 && !g.ripe() && g.watered != c.day) { g.watered = c.day; ++r.count; }
    if (act == kSocPrank) {
      r.target = prankTarget(c, i);
      if (r.target >= 0 && size_t(r.target) < mem.size()) {
        if (good) relAdd(c, i, r.target, -2);
        if ((h >> 14) % 3u == 0u) mem[size_t(r.target)].friendship = std::max(0, mem[size_t(r.target)].friendship - 3);  // (they found out who)
      }
    }
    // gossip and secrets: about whom (someone of theirs, grown and here: the one they like best, or least)
    int fond = -1, odds = -1, fondR = kRelFriend - 1, oddsR = 0;
    if (act == kSocGossip || act == kSocSecret)
      for (int j = 0; j < int(c.names.size()); ++j) {
        if (j == i || passed(j) || young(c, j) || c.groupOf(j) != c.groupOf(i) || c.spiritOf(j) >= 0) continue;
        if (c.fam && i < c.fam->n && j < c.fam->n && c.fam->kin(i, j) != kKinNone) continue;  // (not their own family)
        const int rl = rel(c, i, j);
        if (rl > fondR) { fondR = rl; fond = j; }
        if (rl < oddsR || (atOdds(i, j) && odds < 0)) { oddsR = rl; odds = j; }
      }
    if (good && act == kSocGossip && odds >= 0 && size_t(odds) < mem.size() && (h >> 12) % 5u == 0u)  // (word gets round: they hear you listened)
      mem[size_t(odds)].friendship = std::max(0, mem[size_t(odds)].friendship - 2);
    if (good) addLift(i, now, kLift[act] + (act == love ? 10 : 0), kMoodHappy);
    if (!invited) {  // what they didn't like hurts (falling out: hurtBy); what they can't abide most of all
      const int hurt = !good ? (act == hate ? 30 : act == kSocTease ? 18 : -kSting[act]) : act == hate ? 8 : 0;
      if (hurt) hurtBy(c, i, hurt, act);
    }
    if (good) {  // worth remembering: a hug or cheering up when they were low, a joke, a dance, catch, a song, a picnic, making peace
      static const int kMemOf[kSocKinds] = {-1, kMemJoke, -1, kMemHug, kMemDance, kMemCheer, -1, -1, -1, kMemCatch, kMemSong, kMemPicnic, kMemPeace, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, kMemGame, kMemStories, kMemCooked, -1, kMemGame, -1};
      const bool low = md.kind == kMoodSad || md.kind == kMoodCross || md.kind == kMoodTired || md.kind == kMoodUnwell;
      if (kMemOf[act] >= 0 && (act != kSocHug || low) && (act != kSocPeace || other >= 0))
        remember(i, kMemOf[act], c.day, act == kSocPicnic ? r.food : -1, act == kSocPeace ? other : -1);
    }
    else if (kSting[act]) addLift(i, now, kSting[act], act == kSocHug || act == kSocTease ? kMoodCross : kMoodSad);
    r.npcMood = mood(c, i).kind;
    // how they react, and what they say
    const bool shy = tr == kTraitShy;
    r.playerExpr = kExprHappy;
    if (good) switch (act) {
      case kSocChat:
        r.npcExpr = kExprHappy; r.npcGest = kGestNod;
        r.line = tr == kTraitCurious ? one({"And then what happened? Tell me everything!", "Oh, I hadn't heard that! You always know the most interesting things."})
               : tr == kTraitDreamy ? one({"Do you ever look at the clouds and see faces? No? Just me, then.", "I could talk like this all afternoon."})
               : one({"It's nice just to talk, isn't it?", "Ha! You do have a way of telling it.", "I'm glad you stopped by. It's been a quiet day."});
        break;
      case kSocJoke:
        r.npcExpr = kExprLaugh; r.npcGest = kGestLaugh; r.playerGest = kGestShrug;
        if (invited) {  // their joke: they laugh at it, and so do you
          r.playerExpr = kExprLaugh; r.playerGest = kGestLaugh;
          r.line = one({"Why did the scarecrow win a prize? He was outstanding in his field! Hahaha!",
                        "What do you call a sleeping bull? A bulldozer! Ha!",
                        "Why don't eggs tell jokes? They'd crack each other up! Hahaha!",
                        "What did the big flower say to the little one? Hi, bud! Ha ha!"});
          break;
        }
        r.line = tr == kTraitJoker ? one({"Ha! Oh, that's a good one. I'm stealing it.", "Hahaha! Right, my turn next time - I've got a better one."})
               : one({"Ha! Oh, that's terrible. I love it.", "Hahaha! Stop, stop - my sides!", "Ha! Where do you get these?"});
        break;
      case kSocCompliment:
        r.npcExpr = shy || lv < 1 ? kExprShy : kExprHappy; r.npcGest = tr == kTraitWise ? kGestBow : kGestNone;
        r.line = shy ? one({"Oh... thank you. Nobody's said that in a while.", "Oh! You're too kind. Really."})
               : tr == kTraitGrumpy ? "Hmph. Well. That's... kind of you to say." : one({"Why, thank you! You've made my day.", "Aren't you sweet. Thank you!"});
        break;
      case kSocHug:
        r.npcExpr = kExprHappy; r.npcGest = kGestHug; r.playerGest = kGestHug;
        r.line = tr == kTraitWarm ? "Oh, come here, you. It's good to have you around." : one({"Aw. Thank you - I needed that.", "Ha, a hug! You're a good friend."});
        break;
      case kSocDance:
        r.npcExpr = kExprLaugh; r.npcGest = kGestDance; r.playerGest = kGestDance;
        r.line = one({"Ha! Why not? Who needs music!", "Oh, go on then! Don't step on my toes.", "Ha ha! Look at us!"});
        break;
      case kSocCheer:
        r.npcExpr = kExprHappy; r.npcGest = kGestNod; r.playerGest = kGestPat;
        r.line = md.kind == kMoodUnwell ? "You're kind. I feel a little better already." : md.kind == kMoodTired ? "Ha. All right, all right - I'm awake now."
               : one({"...You're right. Thank you. I feel better.", "Thank you. It helps, just having someone ask."});
        break;
      case kSocAsk:
        r.npcExpr = md.kind == kMoodHappy || md.kind == kMoodElated ? kExprHappy : md.kind == kMoodSad || md.kind == kMoodUnwell ? kExprSad
                  : md.kind == kMoodCross ? kExprCross : md.kind == kMoodTired ? kExprTired : kExprNeutral;
        r.npcGest = md.kind == kMoodContent ? kGestShrug : kGestNone; r.playerExpr = kExprNeutral;
        r.line = md.why;
        break;
      case kSocTease:
        r.npcExpr = kExprLaugh; r.npcGest = kGestLaugh; r.playerGest = kGestLaugh;
        r.line = tr == kTraitJoker ? "Oh, you want to play that game? You'll regret it!" : one({"Ha! You cheeky thing.", "Oi! Ha - all right, fair enough."});
        break;
      case kSocHighFive:
        r.npcExpr = kExprLaugh; r.npcGest = kGestHighFive; r.playerGest = kGestHighFive;
        r.line = one({"Yes! Ha ha!", "Up top! Ha!", "That's the spirit!"});
        break;
      case kSocCatch:
        r.npcExpr = kExprHappy; r.npcGest = kGestCatch; r.playerGest = kGestCatch;
        r.line = invited ? "Ready? Here it comes - catch!" : one({"Go on then! Throw it here - ha, nice catch!", "Ha! Right, don't drop it!"});
        break;
      case kSocSing:
        r.npcExpr = kExprHappy; r.npcGest = kGestSing; r.playerGest = kGestSing;
        r.line = tr == kTraitDreamy ? "Oh, I love this one. \"Down by the water the lanterns glow...\""
               : one({"\"...and home we go, and home we go, by the light of the evening fire!\"", "Ha! You've a fine voice! From the top: \"Over the hill and down to the shore...\""});
        break;
      case kSocPicnic: {
        r.npcExpr = kExprHappy; r.npcGest = kGestEat; r.playerGest = kGestEat;
        char w[160];
        if (invited) snprintf(w, sizeof w, "Here, try this - I made it this morning. Isn't it a lovely spot?");
        else if (r.food >= 0) snprintf(w, sizeof w, "Mm! That %s is lovely. We should do this more often.", kErrandItems[r.food][1]);
        else snprintf(w, sizeof w, "Mm! This is lovely. We should do this more often.");
        r.line = w;
        break;
      }
      case kSocPeace:
        r.npcExpr = kExprShy; r.npcGest = kGestNod; r.playerGest = kGestPat;
        r.line = std::string("...You're right. It was a silly thing. I'll go and make it up with ") + (size_t(other) < c.names.size() ? c.names[size_t(other)] : "them") + ".";
        break;
      case kSocFlirt:
        r.npcExpr = shy || tr == kTraitWorrier ? kExprShy : kExprHappy; r.npcGest = shy ? kGestNone : kGestLaugh; r.playerExpr = kExprHappy;
        r.line = sweet == i ? one({"Oh, stop it. ...No, don't stop.", "You always know what to say to me.", "Keep looking at me like that and I'll forget what I was doing."})
               : shy ? one({"Oh! I... um. That's... thank you.", "*goes pink* You can't just say things like that!"})
               : tr == kTraitJoker ? one({"Smooth! Did you practise that one in the mirror?", "Ha! Careful, I might start believing you."})
               : tr == kTraitDreamy ? one({"You say the loveliest things. Say another.", "Is it warm out, or is it you?"})
               : heartOf(c, i) == kHeartBold ? one({"Well now. I was hoping you'd notice.", "Is that so? Then why don't you sit with me a while?"})
               : one({"Oh, you charmer. Go on with you.", "Ha! Well, I won't say I mind.", "Flattery will get you... somewhere, maybe."});
        break;
      case kSocSecret: {
        r.npcExpr = kExprHappy; r.npcGest = kGestNod; r.playerGest = kGestThink;
        char w[220];
        if (fond >= 0 && (h >> 9) % 3u == 0u && canCourtYou(c, i) && partnerOf(c, fond) < 0)
          snprintf(w, sizeof w, "Since we're sharing... I've a soft spot for %s. Not a word, mind. Not one!", c.names[size_t(fond)]);
        else if (odds >= 0 && (h >> 9) % 3u == 1u)
          snprintf(w, sizeof w, "Then here's mine: I've never been able to warm to %s. Don't ask me why. Just between us.", c.names[size_t(odds)]);
        else {
          const std::string mine = tr == kTraitDreamy ? std::string("I'll tell you one back: some nights I go down to the shore and talk to the stars. Out loud.")
                                 : tr == kTraitWorrier ? std::string("Mine's silly. I'm afraid of the dark. Still. At my age.")
                                 : tr == kTraitGrumpy ? std::string("...Fine. I sing when nobody's about. Badly. Tell anyone and you're done for.")
                                 : tr == kTraitPractical ? std::string("I'll trust you with one: I can't swim. Never learned. There.")
                                 : one({"That stays with me, I promise. And here's one of mine: I once ate a whole pie meant for a wedding.",
                                        "Your secret's safe. Mine? I keep every letter I've ever had, in a box under the bed."});
          snprintf(w, sizeof w, "%s", mine.c_str());
        }
        r.line = w;
        break;
      }
      case kSocGossip: {
        r.npcExpr = kExprLaugh; r.npcGest = kGestLaugh; r.playerExpr = kExprLaugh;
        static const char *kGossipOpen[3] = {"Have you heard? ", "Don't tell anyone, but ", "Well! Between you and me, "};
        static const char *kGossipNews[4] = {" shouted at a goose at the market. A goose!", " has been sulking for three days over a lost hat.",
                                             " thinks nobody saw them nap at work. Everybody saw.", " tried to bake bread and set the table on fire."};
        char w[220];
        if (odds >= 0) snprintf(w, sizeof w, "%s", (std::string(kGossipOpen[(h >> 5) % 3u]) + c.names[size_t(odds)] + kGossipNews[(h >> 7) % 4u]).c_str());
        else if (fond >= 0) snprintf(w, sizeof w, "Oh, the only news is good news: %s has been in the best of moods. Somebody's sweet on somebody, I'd wager!", c.names[size_t(fond)]);
        else snprintf(w, sizeof w, "Ooh, I wish I had something juicy. It's been so quiet round here!");
        r.line = w;
        break;
      }
      case kSocGame: {
        static const char *kW[3] = {"Well played! ...You'll give me a rematch, won't you?", "Ha! Checkmate - or whatever it's called in this one. Again?", "A draw! We're too evenly matched, you and I."};
        r.npcExpr = r.won == 1 ? kExprSurprised : kExprHappy; r.npcGest = kGestThink; r.playerGest = kGestThink;
        r.line = tr == kTraitJoker && r.won != 1 ? "I won! Fair and square. ...Mostly square." : kW[std::clamp(r.won == 1 ? 0 : r.won == 0 ? 1 : 2, 0, 2)];
        break;
      }
      case kSocStories:
        r.npcExpr = kExprHappy; r.npcGest = kGestTell; r.playerGest = kGestNod;
        r.line = tr == kTraitDreamy ? "There's a tale my gran told, of a lantern that walks the shore on moonless nights, looking for the one who lit it..."
               : tr == kTraitWise ? "Let me tell you about the winter the lake froze clear to the crags, and what the old ferryman found under the ice."
               : tr == kTraitJoker ? "So a goat, a priest and a fishmonger walk into a mill... no, wait, this one's true, I swear!"
               : tr == kTraitGrumpy ? "Fine. One story. About the year the roof blew off and nobody helped. ...Well. One person helped."
               : one({"Did I ever tell you how my parents met? It was raining, and there was only one umbrella...", "Settle in. This one's about the first winter after the bridge went down."});
        break;
      case kSocCook:
        r.npcExpr = kExprHappy; r.npcGest = kGestStir; r.playerGest = kGestStir;
        r.line = tr == kTraitPractical ? "Not too much salt. No - less than that. There. Perfect." : tr == kTraitWarm ? "My mother's way. A pinch of this, and plenty of love."
               : one({"Mm, smell that! You chop, I'll stir.", "Two cooks, one pot - it'll be twice as good. Or half. Let's find out!"});
        break;
      case kSocGarden:
        r.npcExpr = kExprHappy; r.npcGest = kGestNod; r.playerGest = kGestNod;
        r.line = tr == kTraitPractical ? "Water at the roots, not the leaves. There - they'll thank you for it." : one({"Look at them coming on! You've a good hand for this.", "There. Watered and happy. Like me."});
        break;
      case kSocSpar:
        r.npcExpr = kExprLaugh; r.npcGest = kGestSpar; r.playerGest = kGestSpar;
        r.line = r.won == 1 ? one({"Oof! All right, you got me. Again tomorrow?", "Ha! You're quicker than you look."}) : one({"Gotcha! Keep your guard up next time.", "Too slow! Ha - good bout, though."});
        break;
      case kSocPrank:
        r.npcExpr = kExprLaugh; r.npcGest = kGestLaugh; r.playerGest = kGestLaugh;
        if (r.target >= 0 && size_t(r.target) < c.names.size()) {
          char w[200]; snprintf(w, sizeof w, tr == kTraitJoker ? "A frog in %s's boots! Oh, I can't breathe - did you see their face?" : "Ha! %s will never guess it was us. ...Will they?", c.names[size_t(r.target)]);
          r.line = w;
        } else r.line = "Ha! That was wicked. Brilliant, but wicked.";
        break;
      case kSocDeep:
        r.npcExpr = kExprHappy; r.npcGest = kGestThink; r.playerGest = kGestNod;
        r.line = tr == kTraitDreamy ? "I want to see the sea beyond the sea. Just once. Do you think about where you'd go, if you could go anywhere?"
               : tr == kTraitWise ? "The older I get, the less I need. Good people, a warm hearth. The rest is weather."
               : tr == kTraitWorrier ? "Sometimes I worry I'll look back and wish I'd been braver. Do you ever feel that?"
               : tr == kTraitWarm ? "What matters most? The people. It's always been the people. You're one of mine now, you know."
               : tr == kTraitCurious ? "I want to know how everything works - the tides, the stars, people. Especially people."
               : tr == kTraitGrumpy ? "...Since you ask. I miss how things were. But this - talking like this - this isn't so bad."
               : tr == kTraitShy ? "I've never said this aloud... I'd like to be braver. Talking with you helps, a little."
               : tr == kTraitPractical ? "A roof that doesn't leak and a full larder. And maybe, one day, someone to share it with."
               : tr == kTraitJoker ? "Honestly? I joke so I don't have to think about the big things. ...Thanks for asking, though."
               : "To be happy, I think. Not grand. Just happy, day after day. Thank you for asking me that.";
        break;
    } else switch (act) {
      case kSocChat:
        r.npcExpr = md.kind == kMoodTired ? kExprTired : kExprNeutral; r.npcGest = kGestShrug; r.playerExpr = kExprNeutral;
        r.line = tr == kTraitPractical ? "Mm. Well. I should get on." : one({"Mm-hm. Yes. Sorry, my mind's elsewhere.", "Hm? Oh - yes. Quite."});
        break;
      case kSocJoke:
        r.npcExpr = tr == kTraitGrumpy ? kExprCross : kExprNeutral; r.npcGest = kGestShrug; r.playerExpr = kExprShy; r.playerGest = kGestShrug;
        r.line = m.socialTimes[act] > 1 ? "You told me that one already." : tr == kTraitGrumpy ? "...Was that meant to be funny?" : one({"...I don't get it.", "Heh. Hm. Yes, very good."});
        break;
      case kSocCompliment:
        r.npcExpr = kExprSurprised; r.npcGest = kGestShrug; r.playerExpr = kExprShy;
        r.line = m.socialTimes[act] > 1 ? "You've said. What are you after?" : "Oh. Er, thanks, I suppose.";
        break;
      case kSocHug:
        r.npcExpr = kExprSurprised; r.npcGest = kGestNone; r.playerExpr = kExprShy;
        r.line = md.kind == kMoodCross ? "Not now. Please." : "Oh - ah - that's quite enough, thank you.";
        break;
      case kSocDance:
        r.npcExpr = shy ? kExprShy : md.kind == kMoodTired ? kExprTired : kExprNeutral; r.npcGest = kGestShrug; r.playerGest = kGestDance;
        r.line = md.kind == kMoodUnwell ? "Dance? I can barely stand up today." : shy ? "Oh, no, no. Not with everyone watching." : "You go ahead. I'll watch.";
        break;
      case kSocCheer:
        r.npcExpr = kExprSad; r.npcGest = kGestNone; r.playerExpr = kExprNeutral; r.playerGest = kGestPat;
        r.line = "Thank you for trying. I just need a little time.";
        break;
      case kSocHighFive:
        r.npcExpr = kExprNeutral; r.npcGest = kGestShrug; r.playerExpr = kExprShy; r.playerGest = kGestHighFive;
        r.line = tr == kTraitGrumpy ? "Put your hand down, you'll do yourself an injury." : "Er... I'm not really a high-five sort of person.";
        break;
      case kSocCatch:
        r.npcExpr = kExprNeutral; r.npcGest = kGestShrug; r.playerExpr = kExprNeutral;
        r.line = tr == kTraitWise ? "Ah, my arm's not what it was. Another time." : "Catch? Not today, I don't think.";
        break;
      case kSocSing:
        r.npcExpr = shy ? kExprShy : kExprNeutral; r.npcGest = kGestShrug; r.playerExpr = kExprShy; r.playerGest = kGestSing;
        r.line = shy ? "Oh, no, I couldn't. You sing - I'll listen." : "I can't carry a tune in a bucket. You go on.";
        break;
      case kSocPicnic:
        r.npcExpr = kExprNeutral; r.npcGest = kGestShrug; r.playerExpr = kExprNeutral;
        r.line = "Oh, I've only just eaten. Thank you, though.";
        break;
      case kSocPeace:
        r.npcExpr = kExprCross; r.npcGest = kGestNone; r.playerExpr = kExprNeutral;
        r.line = std::string("I don't want to talk about ") + (size_t(other) < c.names.size() ? c.names[size_t(other)] : "it") + ". Not yet.";
        break;
      case kSocTease:
        r.npcExpr = kExprCross; r.npcGest = kGestNone; r.playerExpr = kExprShy;
        r.line = tr == kTraitWorrier ? "Do you really think so? Oh dear..." : one({"That's not very nice.", "Oh, very funny. Hmph."});
        if (tr == kTraitWorrier) r.npcExpr = kExprSad;
        break;
      case kSocFlirt:
        r.npcExpr = taken >= 0 ? kExprCross : kExprSurprised; r.npcGest = kGestShrug; r.playerExpr = kExprShy;
        r.line = taken >= 0 ? std::string("I'm spoken for, you know. ") + (size_t(taken) < c.names.size() ? c.names[size_t(taken)] : "My partner") + " wouldn't like that one bit."
               : sweet >= 0 && sweet != i ? std::string("Aren't you walking out with ") + (size_t(sweet) < c.names.size() ? c.names[size_t(sweet)] : "someone") + "? Behave."
               : heartOf(c, i) == kHeartFriends ? "Ha - no, no. I like you, but not like that."
               : tr == kTraitGrumpy ? "Was that supposed to work on me?" : one({"...Was that a line? Oh dear.", "Um. Let's pretend you didn't say that.", "That was a bit much, don't you think?"});
        break;
      case kSocSecret:
        r.npcExpr = tr == kTraitJoker || tr == kTraitCurious ? kExprLaugh : kExprNeutral; r.npcGest = kGestShrug; r.playerExpr = kExprShy;
        r.line = tr == kTraitJoker || tr == kTraitCurious ? "Ooh! Wait till I tell... I mean - my lips are sealed. Probably." : "Oh. Er, I'm not sure that's something I needed to know.";
        break;
      case kSocGossip:
        r.npcExpr = tr == kTraitWarm || tr == kTraitWise ? kExprCross : kExprNeutral; r.npcGest = kGestNone; r.playerExpr = kExprShy;
        r.line = tr == kTraitWarm || tr == kTraitWise ? "I don't talk about people behind their backs. I'd thank you not to either." : "I'd rather not, if it's all the same to you.";
        break;
      case kSocGame:
        r.npcExpr = kExprNeutral; r.npcGest = kGestShrug; r.playerExpr = kExprNeutral;
        r.line = tr == kTraitDreamy ? "I lost track of whose turn it was. And of the board. Sorry." : tr == kTraitGrumpy ? "You cheated. Don't look at me like that - you did." : "Hm. Not really my sort of thing, I think.";
        break;
      case kSocStories:
        r.npcExpr = kExprNeutral; r.npcGest = kGestShrug; r.playerExpr = kExprNeutral;
        r.line = tr == kTraitPractical ? "Stories? I've work in the morning." : "I can't think of a single one tonight. Another time.";
        break;
      case kSocCook:
        r.npcExpr = kExprSad; r.npcGest = kGestShrug; r.playerExpr = kExprSad;
        r.line = "Oh no - it's caught on the bottom! ...Well. We'll call it rustic.";
        break;
      case kSocGarden:
        r.npcExpr = kExprNeutral; r.npcGest = kGestShrug; r.playerExpr = kExprNeutral;
        r.line = "Gardening? Not today, I'm afraid. My back.";
        break;
      case kSocSpar:
        r.npcExpr = tr == kTraitShy || tr == kTraitWorrier ? kExprSad : kExprCross; r.npcGest = kGestNone; r.playerExpr = kExprShy;
        r.line = tr == kTraitShy || tr == kTraitWorrier ? "Ow! I - I don't like this. Let's stop." : "Ow! Not so hard - it's meant to be friendly!";
        break;
      case kSocPrank:
        r.npcExpr = kExprCross; r.npcGest = kGestNone; r.playerExpr = kExprShy;
        r.line = tr == kTraitWarm || tr == kTraitWise ? "That's unkind. I'll have no part in it - and nor should you." : "Hm. That's not funny, it's just mean.";
        break;
      case kSocDeep:
        r.npcExpr = kExprNeutral; r.npcGest = kGestShrug; r.playerExpr = kExprNeutral;
        r.line = tr == kTraitJoker ? "Whoa, heavy! Let's keep it light, eh?" : one({"I'd rather not get into all that today.", "Hm. Another time, maybe. I'm not in the mood for big questions."});
        break;
    }
    if (topic >= 0) topicLine(c, i, act, topic, proud, good, r);
    if (good && (act == kSocJoke || act == kSocTease || act == kSocPrank) && r.toast.empty()) r.toast = jokeGrows(c, i);  // (an inside joke)
    if (!invited && act == hate && kHateWords[act][0]) {  // what they can't abide: they say so
      if (!good) { r.line = std::string("I can't abide ") + kHateWords[act] + ", you know. Please don't."; r.npcExpr = kExprCross; r.npcGest = kGestNone; }
      else if (!(m.tasteKnown & 2) && act != kSocAsk) r.line = std::string("...I'll let it pass this once. I'm not one for ") + kHateWords[act] + ", truth be told.";
      if (!good || act != kSocAsk) m.tasteKnown |= 2;  // (how they are: the answer matters more)
    } else if (good && act == love && !(m.tasteKnown & 1) && kLoveWords[act][0]) {
      if (act == kSocAsk) r.line += " ...Thank you for asking. Not many do.";  // (their answer, then how much it meant)
      else r.line = std::string("Oh, I do love ") + kLoveWords[act] + "! You know me too well.";
      m.tasteKnown |= 1;
    }
    if (upset(i)) { r.npcExpr = kExprCross; r.npcMood = kMoodCross; }  // (that did it: upset with you)
    else if (r.res == 0 && act != kSocChat && act != kSocAsk)
      if (const int y = annivHonour(c, i)) { r.line = annivThanks(y); r.npcExpr = kExprLaugh; r.friendDelta += 8; }
    return r.res;
  }

  // ---- love and families (family.hpp: who's related, worked out from the island) ----
  // Couples who get together in play (those married from the start are Families::partner):
  // courting, engaged (the wedding on wedDay), married (the younger moves into the other's house:
  // main.cpp). Two single villagers who get on very well now and then start courting on their own;
  // a secret confided in you (kStoryCrush, `match`) can bring two together. A new game starts with
  // one couple already courting a while, so there's a wedding in the first week or so.
  struct Couple { int a = -1, b = -1, stage = kCourting, day = 0, wedDay = -1; };
  std::vector<Couple> couples;
  int romanceDay = -99;       // the last day two got together on their own (it's rare)
  bool romanceBegun = false;  // the first couple's been chosen (a new game)
  // the matchmaker: who's sweet on whom, the chapter they're on (1-3: kStory[kStoryCrush]; 4 the date
  // set for dateDay's evening; 5 over), the day the last one was done, and the answer (1 yes, 0 no)
  struct Match { int a = -1, b = -1, stage = 0, day = -1, dateDay = -1, result = -1; };
  Match match;
  int weddingSeen = -1;       // the last wedding day you were at (life.weddings counts it once)

  float ageOf(const VillageCtx &c, int i) const { return size_t(i) < c.ages.size() ? c.ages[size_t(i)] : 40.f; }
  // i's partner (-1: none) and how far along (kCourting, kEngaged, kMarried)
  int partnerOf(const VillageCtx &c, int i, int *stage = nullptr) const {
    for (const Couple &k : couples)
      if (k.a == i || k.b == i) { if (stage) *stage = k.stage; return k.a == i ? k.b : k.a; }
    if (c.fam && i >= 0 && i < c.fam->n && c.fam->partner[size_t(i)] >= 0 && !passed(c.fam->partner[size_t(i)])) { if (stage) *stage = kMarried; return c.fam->partner[size_t(i)]; }  // (widowed: free)
    return -1;
  }
  // Could a and b court? Both grown and single, not too far apart in age, not kin.
  bool canCourt(const VillageCtx &c, int a, int b) const {
    const int n = int(c.names.size());
    if (a == b || a < 0 || b < 0 || a >= n || b >= n || a == sweet || b == sweet) return false;  // (yours is taken)
    if (romanceOpt == 2) return false;  // (no new couples: the option)
    if (c.spiritOf(a) >= 0 || c.spiritOf(b) >= 0) return false;  // (the spirits keep to themselves: only you)
    if (c.groupOf(a) != c.groupOf(b) || ageOf(c, a) < 20.f || ageOf(c, b) < 20.f || std::fabs(ageOf(c, a) - ageOf(c, b)) > 15.f) return false;
    if (partnerOf(c, a) >= 0 || partnerOf(c, b) >= 0) return false;
    if (heartOf(c, a) == kHeartFriends || heartOf(c, b) == kHeartFriends) return false;  // (not the courting kind)
    if (c.fam)  // (a partner working in the city: still married)
      for (int k : {a, b})
        if (k < c.fam->n)
          for (const Absent &g : c.fam->gone[size_t(k)]) if (g.kin == kKinPartner && g.where == kGoneAway) return false;
    return !(c.fam && c.fam->blood(a, b));
  }
  void startCourting(const VillageCtx &c, int a, int b, int day) {
    couples.push_back(Couple{std::min(a, b), std::max(a, b), kCourting, day, -1});
    relAdd(c, a, b, 10);
    addGossip(kGossipCourting, a, b, c.day);
  }
  // The wedding: 0 none soon, 1 tomorrow, 2 today (later), 3 now (kWedFrom to kWedTo); who: the couple's index
  int weddingPhase(const VillageCtx &c, int *who = nullptr) const {
    for (size_t k = 0; k < couples.size(); ++k) {
      const Couple &e = couples[k];
      if (e.stage != kEngaged) continue;
      if (who) *who = int(k);
      if (e.wedDay == c.day + 1) return 1;
      if (e.wedDay == c.day) return c.hour < kWedFrom ? 2 : c.hour < kWedTo ? 3 : 0;
    }
    return 0;
  }
  // Engaged couples whose wedding is over are married (main.cpp: then one moves house). True if any.
  bool weddingsDone(const VillageCtx &c) {
    bool any = false;
    for (Couple &e : couples)
      if (e.stage == kEngaged && (c.day > e.wedDay || (c.day == e.wedDay && c.hour >= kWedTo))) { e.stage = kMarried; e.day = e.wedDay; any = true; }
    return any;
  }
  // The one of a couple who moves into the other's house: the younger
  int mover(const VillageCtx &c, const Couple &e) const { return ageOf(c, e.a) < ageOf(c, e.b) ? e.a : e.b; }
  static int wedDayFrom(int day) {  // (not on a feast, lantern night, midwinter or market day)
    int d = day + kEngagedDays;
    while (isFeastDay(d) || isFestivalDay(d) || isMidwinter(d) || isMarketDay(d)) ++d;
    return d;
  }
  // Once a day: courting couples who get on well get engaged; one who've fallen out badly part; now
  // and then two single villagers who get on very well start courting.
  void romanceNewDay(const VillageCtx &c) {
    const int n = int(c.names.size());
    if (!romanceBegun && n > 1) {
      romanceBegun = true;
      int ba = -1, bb = -1, br = kRelFriend - 1;
      for (int a = 0; a < n; ++a)
        for (int b = a + 1; b < n; ++b)
          if (c.groupOf(a) == c.groupOf(b) && canCourt(c, a, b) && rel(c, a, b) > br) { br = rel(c, a, b); ba = a; bb = b; }
      if (ba >= 0) { couples.push_back(Couple{ba, bb, kCourting, c.day - kCourtDays, -1}); relAdd(c, ba, bb, std::max(0, kRelClose - br)); }
    }
    weddingsDone(c);
    for (Couple &e : couples) {
      const int r = rel(c, e.a, e.b);
      const uint32_t h = talkHash(c.seed * 0x632BE5ABu + uint32_t(c.day) * 389u + uint32_t(e.a) * 7919u + uint32_t(e.b));
      const bool slow = heartOf(c, e.a) == kHeartSlow || heartOf(c, e.b) == kHeartSlow;  // (slow hearts: twice as long, half as likely)
      if (e.stage == kCourting && c.day - e.day >= kCourtDays * (slow ? 2 : 1) && r >= kRelClose - 10 && !atOdds(e.a, e.b) && (h & 0xffu) < (slow ? 60u : 120u)) {
        e.stage = kEngaged; e.day = c.day; e.wedDay = wedDayFrom(c.day);
        if (e.wedDay == sweetWed) e.wedDay = wedDayFrom(e.wedDay);  // (not on yours)
        addGossip(kGossipEngaged, e.a, e.b, c.day);
      }
    }
    for (size_t k = couples.size(); k-- > 0;) {
      const Couple &e = couples[k];
      if (e.stage == kCourting && atOdds(e.a, e.b) && rel(c, e.a, e.b) < 15) {
        addGossip(kGossipParted, e.a, e.b, c.day);
        heartbreak(c, e.a, -1); heartbreak(c, e.b, -1);
        couples.erase(couples.begin() + long(k));
      }
    }
    if (match.stage == 4 && c.day > match.dateDay) dateAsk(c, false);  // (the evening passed: it went on without you)
    if (c.day - romanceDay >= 6) {
      int ba = -1, bb = -1, br = kRelClose - 1;
      for (int a = 0; a < n; ++a)
        for (int b = a + 1; b < n; ++b) {
          if (match.stage > 0 && match.stage < 5 && (a == match.a || b == match.a || a == match.b || b == match.b)) continue;
          if (canCourt(c, a, b) && rel(c, a, b) > br && !atOdds(a, b)) { br = rel(c, a, b); ba = a; bb = b; }
        }
      const uint32_t h = talkHash(c.seed * 0x1B873593u + uint32_t(c.day) * 7919u);
      if (ba >= 0 && (h & 0xffu) < 80u) { startCourting(c, ba, bb, c.day); romanceDay = c.day; }
    }
  }
  // ---- your own sweetheart (every step your choice: you ask, or they ask and you say yes or no) ----
  // sweet: the villager you're with (-1: nobody); sweetStage kCourting, kEngaged, kMarried; since sweetDay;
  // the wedding day sweetWed. sweetEnd/sweetEndWho: the day it ended and with whom (they tell you once);
  // sweetMissed: you missed your own wedding (they tell you, once).
  int sweet = -1, sweetStage = kCourting, sweetDay = 0, sweetWed = -1;
  int sweetEnd = -1, sweetEndWho = -1, sweetEndBy = 0, sweetMissed = 0;  // sweetEndBy: 0 they ended it, 1 you did, 2 they left you for your rival in love, 3 they left the marriage
  // anniversaries (married: each year to the day): annivDone the last one you marked (did something together, or a
  // present), annivForgot one that went by unmarked that they've yet to speak of (-1: none)
  int annivDone = -1, annivForgot = -1;
  // Years married on `day` if it's your wedding anniversary (0: not)
  int annivYears(int day) const {
    if (sweet < 0 || sweetStage != kMarried || day <= sweetDay || (day - sweetDay) % kYearDays) return 0;
    return (day - sweetDay) / kYearDays;
  }
  int marriedYears(int day) const { return sweet >= 0 && sweetStage == kMarried && day > sweetDay ? (day - sweetDay) / kYearDays : 0; }
  // You marked your anniversary with villager i (something together, or a present): the years (0: not theirs, or done)
  int annivHonour(const VillageCtx &c, int i) {
    const int y = i == sweet ? annivYears(c.day) : 0;
    if (!y || annivDone == c.day || size_t(i) >= mem.size()) return 0;
    annivDone = c.day;
    remember(i, kMemAnniv, c.day, y);
    mem[size_t(i)].friendship = std::min(100, mem[size_t(i)].friendship + 8);
    addLift(i, float(c.day) * 24.f + c.hour, 25, kMoodHappy);
    return y;
  }
  static std::string annivThanks(int y) {
    if (y <= 1) return "A whole year married, and I'd marry you all over again. Happy anniversary, love.";
    const char *w = dayWord(y);
    return std::string(1, char(std::toupper(w[0]))) + (w + 1) + " years married, and I'd marry you all over again. Happy anniversary, love.";
  }
  // Could villager i be your sweetheart? Grown, single (a partner in the city counts), of your village.
  bool canCourtYou(const VillageCtx &c, int i) const {
    if (romanceOpt != 0) return false;  // (romance off for you: the option)
    if (i < 0 || size_t(i) >= c.names.size() || ageOf(c, i) < 20.f || partnerOf(c, i) >= 0) return false;
    if (c.groupOf(i) != (c.home ? c.homeGroup : 0)) return false;
    if (match.stage >= 1 && match.stage <= 4 && (match.a == i || match.b == i)) return false;  // (sweet on someone already)
    if (c.fam && i < c.fam->n)
      for (const Absent &g : c.fam->gone[size_t(i)]) if (g.kin == kKinPartner && g.where == kGoneAway) return false;
    return true;
  }
  // What the romance act is called with villager i now
  // What DO SOMETHING... calls act with villager i (a spirit has its own in kSocPicnic's place)
  const char *socName(const VillageCtx &c, int i, int act) const {
    if (act == kSocRomance) return romanceName(i);
    if (act == kSocPicnic && c.spiritOf(i) >= 0) return kSpiritAct[c.spiritOf(i)];
    if (act == kSocCatch && (gear & kGearRacket)) return "PLAY TENNIS";  // (a racket in your hand: catch becomes tennis)
    if (act == kSocDate && !dateRomantic(c, i)) return "GO ON AN OUTING";
    if (act == kSocMoveIn && housemate == i) return "ASK THEM TO MOVE OUT";
    if (act == kSocBestAsk && bestFriend == i) return "YOUR BEST FRIEND";
    if (act == kSocHold && holdKid >= 0) return "HAND THE BABY BACK";
    return kSocName[std::clamp(act, 0, kSocKinds - 1)];
  }
  const char *romanceName(int i) const {
    return sweet != i ? "ASK THEM OUT" : sweetStage == kCourting ? "PROPOSE" : "A KISS ON THE CHEEK";
  }
  static constexpr int kSweetAsk = 80, kSweetPropose = 90, kSweetDays = 4, kSweetLeave = 55;
  // 0 yes; else why not: 1 not close enough yet, 6 you're with someone, 7 they can't (taken, too young,
  // another village), 8 they said no lately, 9 no home of your own (to propose), 10 too soon (to propose)
  // A love potion given to villager i: how they take it. 0 sweet on you today (smitten), 1 their heart's
  // spoken for (or yours is: your sweetheart is someone else), 2 not the courting kind, 3 your
  // sweetheart already, 4 under 20 (just a sweet drink).
  std::vector<int> loveDay;  // the day each villager drank a love potion you gave them (not saved: it's for the day)
  static constexpr int kLoveLift = 15;  // (how much readier to walk out with you a love potion makes them, today)
  int loveHow(const VillageCtx &c, int i) const {
    if (ageOf(c, i) < 20.f) return 4;  // (the young: courting is for the grown)
    if (sweet == i) return 3;
    if (sweet >= 0 || !canCourtYou(c, i)) return 1;
    if (heartOf(c, i) == kHeartFriends) return 2;
    return 0;
  }
  bool smitten(const VillageCtx &c, int i) const { return size_t(i) < loveDay.size() && loveDay[size_t(i)] == c.day; }
  // Dates and outings. Romantic (a date) with your sweetheart, or one who could court you and is the courting kind;
  // else an outing with a friend.
  bool dateRomantic(const VillageCtx &c, int i) const { return sweet == i || (canCourtYou(c, i) && heartOf(c, i) != kHeartFriends); }
  static bool dateHour(int p, float hour) { return kOutFrom[p] < kOutTo[p] ? hour >= kOutFrom[p] && hour < kOutTo[p] : hour >= kOutFrom[p] || hour < kOutTo[p]; }
  // Can you ask villager i out to place p now? 0 yes; 1 not a FRIEND yet; 2 not the hour; 3 no home of your own (dinner);
  // 4 nothing cooked in your bag (dinner); 5 you've been out together today; 6 upset with you; 7 unwell; 8 too young
  int dateCan(const VillageCtx &c, int i, int p) const {
    if (size_t(i) >= mem.size() || p < 0 || p >= kDatePlaces) return 1;
    if (ageOf(c, i) < 18.f) return 8;
    if (upset(i)) return 6;
    if (level(i) < 2) return 1;
    if (ailing(i)) return 7;
    if (mem[size_t(i)].dateDay == c.day) return 5;
    if (!dateHour(p, c.hour)) return 2;
    if (p == kDateDinner && !c.home) return 3;
    if (p == kDateDinner) { bool dish = false; for (int r = 0; r < kDishCount && !dish; ++r) dish = size_t(dishItem(r)) < bag.size() && bag[size_t(dishItem(r))] > 0; if (!dish) return 4; }
    return 0;
  }
  static const char *dateWhyNot(int why) {
    static const char *k[] = {"", "NOT CLOSE ENOUGH YET", "NOT THE HOUR FOR IT", "YOU NEED A HOME OF YOUR OWN", "COOK A DISH FIRST", "YOU'VE BEEN OUT TODAY", "THEY'RE UPSET WITH YOU", "THEY'RE UNWELL", "TOO YOUNG"};
    return k[std::clamp(why, 0, 8)];
  }
  // Their answer (dateCan 0 first): true yes. A cross mood says no; one spoken for turns a date into an outing.
  bool dateAsk(const VillageCtx &c, int i, int p, std::string &line) {
    const int tr = c.traitOf(i) % 10;
    const bool rom = dateRomantic(c, i), taken = sweet != i && partnerOf(c, i) >= 0;
    if (mood(c, i).kind == kMoodCross) { line = "Not tonight. I'm in no mood for company, I'm sorry."; return false; }
    mem[size_t(i)].dateDay = c.day;
    static const char *kWhere[kDatePlaces] = {"the lake", "the hill", "your place", "the fire"};
    char w[200];
    if (taken) snprintf(w, sizeof w, "As friends, mind - I'm spoken for. But %s sounds lovely. Lead the way!", kWhere[p]);
    else if (rom && tr == kTraitShy) snprintf(w, sizeof w, "A... a date? With me? I mean - yes. Yes! %s, then.", p == kDateDinner ? "Your place" : p == kDateDance ? "The fire" : p == kDateStars ? "The hill" : "The lake");
    else if (rom && sweet == i) snprintf(w, sizeof w, "%s with you? I was hoping you'd ask. Let's go.", p == kDateWalk ? "A walk by the lake" : p == kDateStars ? "Stars" : p == kDateDinner ? "Dinner" : "Dancing");
    else if (rom) snprintf(w, sizeof w, "Is this what I think it is? Then yes - %s it is.", kWhere[p]);
    else snprintf(w, sizeof w, "What a good idea! %s it is - lead on.", p == kDateWalk ? "The lake" : p == kDateStars ? "The hill" : p == kDateDinner ? "Your place" : "The fire");
    line = w;
    return true;
  }
  // Moment k (0-2) at place p: choice o (0-2). Returns how it went (-3..5: 2 and up good, under 0 badly); their line.
  int dateMoment(const VillageCtx &c, int i, int p, int k, int o, std::string &line) const {
    p = std::clamp(p, 0, kDatePlaces - 1); k = std::clamp(k, 0, 2); o = std::clamp(o, 0, 2);
    const int st = kDateMoments[p][k].style[o], tr = c.traitOf(i) % 10, hk = heartOf(c, i), md = mood(c, i).kind;
    const bool rom = dateRomantic(c, i), taken = sweet != i && partnerOf(c, i) >= 0;
    int s = kStyleTaste[tr][st] + 1;
    if (st == kStyleBold) s += hk == kHeartBold ? 1 : hk == kHeartSlow ? -1 : 0;
    if (st == kStyleQuiet && hk == kHeartSlow) s += 1;
    if (st == kStyleSweet) s += taken ? -3 : !rom ? -1 : sweet == i ? 1 : 0;
    if (md == kMoodSad && (st == kStyleSweet || st == kStyleQuiet)) s += 1;
    if (md == kMoodSad && st == kStyleFunny) s -= 1;
    if (md == kMoodHappy || md == kMoodElated) s += st == kStyleFunny || st == kStyleBold ? 1 : 0;
    const uint32_t h = talkHash(c.seed * 0x9E3779B1u + uint32_t(c.day) * 31u + uint32_t(i) * 977u + uint32_t(p * 9 + k * 3 + o) * 131u);
    s += int(h % 3u) - 1;  // (a little luck)
    s = std::clamp(s, -3, 5);
    static const char *kGood[kStyles][2] = {{"*smiles, and doesn't let go* I was hoping you would.", "That's... really sweet of you. Thank you."},
                                            {"Ha! You're ridiculous. I love it.", "*laughing* Stop, stop - I can't breathe!"},
                                            {"I've never thought of it like that. Tell me more.", "You see things so clearly. I like that about you."},
                                            {"Ha! Go on then - I'm not scared if you're not.", "You're full of surprises tonight."},
                                            {"*leans in a little* This is nice. Just this.", "Mm. No need to say anything at all."}};
    static const char *kOk[kStyles][2] = {{"Oh - that's kind.", "*a small smile*"}, {"Heh. Good one.", "*chuckles*"}, {"Hm. Maybe so.", "That's a thought."},
                                          {"Well... all right.", "If you like."}, {"*nods*", "It's peaceful, isn't it."}};
    static const char *kBad[kStyles][2] = {{"Oh... um. Let's not.", "That's a bit much, don't you think?"}, {"...Right. Was that a joke?", "Hm. Not really the moment for that."},
                                           {"That's rather heavy for tonight.", "Let's keep it light, eh?"}, {"No! Are you mad? Not a chance.", "I'd rather not, thank you."},
                                           {"...Is something wrong? You've gone very quiet.", "It's getting a bit awkward, isn't it?"}};
    line = s >= 2 ? kGood[st][h >> 9 & 1u] : s >= 0 ? kOk[st][h >> 9 & 1u] : kBad[st][h >> 9 & 1u];
    return s;
  }
  // The end of it: score (the moments' sum) -> 0 wonderful, 1 nice, 2 awkward; friendship, spark (a date), a memory.
  int dateEnd(const VillageCtx &c, int i, int p, int score, std::string &line) {
    if (size_t(i) >= mem.size()) mem.resize(size_t(i) + 1);
    NpcMemory &m = mem[size_t(i)];
    const bool rom = dateRomantic(c, i);
    const int res = score >= 7 ? 0 : score >= 2 ? 1 : 2;
    const float now = float(c.day) * 24.f + c.hour;
    static const int kFriend[3] = {8, 4, -1}, kSpark[3] = {12, 6, 0};
    m.friendship = std::clamp(m.friendship + kFriend[res], 0, 100);
    if (rom && kSpark[res] && sweet != i) { m.spark = std::min(kSparkMax, sparkOf(c, i) + kSpark[res]); m.sparkDay = c.day; }
    if (res < 2) { addLift(i, now, res == 0 ? 30 : 15, kMoodHappy); remember(i, kMemDate, c.day, p); }
    else addLift(i, now, -6, kMoodSad);
    static const char *kRom[3] = {"Tonight was wonderful. Truly. I don't want it to end.", "That was lovely. Thank you for asking me.", "Well... thank you. I'd better be getting home."};
    static const char *kOut[3] = {"What a night! We have to do that again.", "That was fun. Thanks for thinking of me.", "Hm. Well. Goodnight, then."};
    line = rom ? kRom[res] : kOut[res];
    if (res == 0 && rom && sweet == i && sweetStage == kMarried) line = "Even after all this time, you still sweep me off my feet.";
    return res;
  }
  // Cooking together: the first recipe whose first ingredient you have (they bring the rest); -1 none
  int cookTogetherRecipe() const {
    for (int r = 0; r < kDishCount; ++r) { const int it = kRecipes[r].in[0]; if (it >= 0 && size_t(it) < bag.size() && bag[size_t(it)] > 0) return r; }
    return -1;
  }
  // garden beds growing that haven't had water today
  int gardenThirsty(int day) const { int n = 0; for (const GardenBed &g : garden) n += g.crop >= 0 && !g.ripe() && g.watered != day; return n; }
  // a prank: on someone of their village, grown, who knows you, not their family nor the one they like best (-1: nobody)
  int prankTarget(const VillageCtx &c, int i) const {
    int best = -1, br = 1000;
    for (int j = 0; j < int(c.names.size()) && j < int(mem.size()); ++j) {
      if (j == i || passed(j) || young(c, j) || c.spiritOf(j) >= 0 || c.groupOf(j) != c.groupOf(i) || !mem[size_t(j)].talks || j == sweet) continue;
      if (c.fam && i < c.fam->n && j < c.fam->n && c.fam->kin(i, j) != kKinNone) continue;
      const int r = rel(c, i, j) + int(talkHash(uint32_t(c.day) * 31u + uint32_t(j)) % 20u);  // (someone they're not too close to; a little luck)
      if (r < br) { br = r; best = j; }
    }
    return best;
  }
  // Romance with your sweetheart (kSocHands..kSocNight). 0 yes; 9 not your sweetheart; 6 upset; 4 not the hour
  // (hands: 7 am to 11 pm; the night: from 8 pm to 2 am); 5 cross; 3 no home of your own (the night);
  // 10 not yet (the night while courting: slow hearts wait till they're wed, the rest till you're close and a few days in)
  int intimateCan(const VillageCtx &c, int i, int act) const {
    if (sweet != i || size_t(i) >= mem.size()) return 9;
    if (upset(i)) return 6;
    if (mood(c, i).kind == kMoodCross) return 5;
    if (act == kSocHands && (c.hour < 7.f || c.hour >= 23.f)) return 4;
    if (act == kSocNight) {
      if (c.hour < 20.f && c.hour >= 2.f) return 4;
      if (!c.home) return 3;
      if (sweetStage == kCourting && (heartOf(c, i) == kHeartSlow || mem[size_t(i)].friendship < 90 || c.day - sweetDay < 3)) return 10;
      if (sweetStage == kEngaged && heartOf(c, i) == kHeartSlow) return 10;
    }
    return 0;
  }
  // How it goes (your sweetheart nearly always takes it gladly); their words by heart and nature.
  int intimateAct(const VillageCtx &c, int i, int act, SocialResult &r, bool invited) {
    NpcMemory &m = mem[size_t(i)];
    const int tr = c.traitOf(i) % 10, hk = heartOf(c, i);
    const float now = float(c.day) * 24.f + c.hour;
    const uint32_t h = talkHash(c.seed * 0x6A09E667u + uint32_t(c.day) * 4513u + uint32_t(i) * 271u + uint32_t(act) * 97u + uint32_t(m.socialN) * 17u);
    auto one = [&](std::initializer_list<const char *> l) { return std::string(*(l.begin() + (h >> 18) % l.size())); };
    const int can = invited ? 0 : intimateCan(c, i, act);
    r.npcMood = mood(c, i).kind;
    if (can) {
      r.res = 2; r.npcExpr = kExprSurprised; r.npcGest = kGestShrug;
      if (can == 6) { r.line = "Not now. I'm still upset with you."; r.npcExpr = kExprCross; r.npcGest = kGestNone; }
      else if (can == 5) { r.line = "Not now - I'm in a foul mood. Give me a little while."; r.npcExpr = kExprCross; r.npcGest = kGestNone; }
      else if (can == 4) r.line = act == kSocNight ? "Ha! It's broad daylight. Ask me again tonight." : "At this hour? Let's get some sleep first.";
      else if (can == 3) r.line = "And where would we go? Not my mother's spare room, that's certain. A home of your own first.";
      else if (can == 10) { r.line = hk == kHeartSlow ? "I'd... rather wait until we're wed. Is that all right? It matters to me." : "Not yet. Let's not rush - I want us to be sure.";
                            r.npcExpr = kExprShy; r.npcGest = kGestNod; }
      else r.line = "Oh! Er... I don't think so.";
      return r.res;
    }
    const bool first = m.socialTimes[act] == 0;
    ++m.socialTimes[act]; ++m.socialN;
    const int df = first ? std::min(2, std::max(0, kSocialFriendMax - m.socialGain)) : 0;
    m.socialGain += df; m.friendship = std::clamp(m.friendship + df, 0, 100);
    r.res = 0; r.friendDelta = df; r.npcExpr = tr == kTraitShy || hk == kHeartSlow ? kExprShy : kExprHappy; r.playerExpr = kExprHappy;
    const bool wed = sweetStage == kMarried;
    switch (act) {
      case kSocHands:
        r.line = tr == kTraitShy ? "*laces their fingers through yours, cheeks pink* ...Like this?"
               : hk == kHeartBold ? "I thought you'd never ask. Come on - let them all look!"
               : wed ? one({"After all this time, your hand still fits mine just right.", "*squeezes your hand* Where shall we go?"})
                     : one({"*takes your hand and smiles* Lead the way.", "Mm. I like this. Let's walk a while."});
        r.npcGest = kGestNod; addLift(i, now, 14, kMoodHappy);
        break;
      case kSocKiss: {
        const bool firstEver = !memoryOf(i, kMemKiss);
        r.line = firstEver ? (tr == kTraitShy || hk == kHeartSlow ? "*a soft, nervous kiss* ...Oh. Oh my. I've wanted to do that for so long."
                                                                   : "*kisses you back* ...Well. I've been waiting for that.")
               : hk == kHeartBold ? one({"*pulls you in for another* Mm. Again.", "You know I'll never say no to that."})
               : wed ? one({"*kisses you* Hello, you.", "Still makes my heart race. Every time."}) : one({"*kisses you, smiling* Hi.", "*a quick kiss, then another* There."});
        r.npcGest = kGestKiss; r.playerGest = kGestKiss; addLift(i, now, firstEver ? 30 : 16, kMoodHappy);
        if (firstEver) remember(i, kMemKiss, c.day);
        break;
      }
      case kSocCuddle:
        r.line = hk == kHeartBold ? "Come here, you. Closer than that." : tr == kTraitShy ? "*leans into you, quietly* ...This is nice."
               : one({"*settles against you* I could stay like this all day.", "Mm. You're warm. Don't move."});
        r.npcGest = kGestNone; r.playerGest = kGestCuddle;  // (they lean in; your arm round them) addLift(i, now, 20, kMoodHappy);
        break;
      case kSocSlow:
        r.line = tr == kTraitJoker ? "No music? I'll hum. Badly. Mind my feet!" : hk == kHeartBold ? "Finally. Hold me closer than that."
               : one({"*rests their head on your shoulder* Just us.", "There's no music. ...I don't think we need any."});
        r.npcGest = kGestSlow; r.playerGest = kGestSlow; addLift(i, now, 20, kMoodHappy);
        break;
      default:  // kSocNight
        r.line = tr == kTraitShy || hk == kHeartSlow ? "*takes your hand, blushing deeply* ...Yes. Let's go home."
               : hk == kHeartBold ? "I was hoping you'd say that. Race you to the door."
               : wed ? one({"Home, then. *smiles* Just the two of us.", "Mm, bed. I'm right behind you."}) : one({"*smiles softly* Yes. Let's go home.", "I'd like that. Very much."});
        r.npcGest = kGestNod; r.npcExpr = kExprShy; addLift(i, now, 28, kMoodHappy);
    }
    r.npcMood = mood(c, i).kind;
    return r.res;
  }
  // What your sweetheart comes over to do with you (propose): a hug, a kiss, holding hands, a cuddle, a slow
  // dance, the night; bold hearts more often the closer things, slow ones mostly hugs and hands. -1: nothing now.
  int sweetPropose(const VillageCtx &c, int i, bool fireNear, std::string &line) const {
    if (sweet != i) return -1;
    const int hk = heartOf(c, i), tr = c.traitOf(i) % 10;
    const uint32_t h = talkHash(c.seed + uint32_t(c.day) * 53u + uint32_t(c.hour) * 7u + uint32_t(i));
    int opt[8], no = 0;
    opt[no++] = kSocHug;
    if (!intimateCan(c, i, kSocHands)) opt[no++] = kSocHands;
    if (hk != kHeartSlow || sweetStage != kCourting) opt[no++] = kSocKiss;
    opt[no++] = kSocCuddle;
    if (c.hour >= 18.f || fireNear) opt[no++] = kSocSlow;
    if (hk == kHeartBold) { opt[no++] = kSocKiss; if (!intimateCan(c, i, kSocNight) && c.hour >= 21.f) opt[no++] = kSocNight; }
    else if (!intimateCan(c, i, kSocNight) && c.hour >= 21.5f && (h >> 6 & 3u) == 0u) opt[no++] = kSocNight;
    const int act = opt[(h >> 9) % uint32_t(no)];
    const bool shy = tr == kTraitShy || hk == kHeartSlow;
    switch (act) {
      case kSocHands: line = shy ? "Would you... hold my hand? Just for a bit?" : "Walk with me? Hand in hand, like proper sweethearts."; break;
      case kSocKiss: line = shy ? "Um. Could I... could I kiss you?" : "Come here. I've been wanting to kiss you all day."; break;
      case kSocCuddle: line = shy ? "Could we sit together a while? Close, I mean." : "Sit with me? I want to be close to you."; break;
      case kSocSlow: line = fireNear ? "Hear that tune? Dance with me - slowly." : "Dance with me? Slowly. No music needed."; break;
      case kSocNight: line = shy ? "It's late... shall we go home? Together?" : "It's getting late. Take me home?"; break;
      default: line = "There you are! Come here - I've missed you.";
    }
    return act;
  }
  // ---- drama (off with noDrama): arguments and shoves, rivals, grudges that spread, a rival in love, a partner who leaves
  static bool gentle(const VillageCtx &c, int i) { const int t = c.traitOf(i) % 10; return t == kTraitWarm || t == kTraitWise || t == kTraitShy; }
  static bool fiery(const VillageCtx &c, int i) { const int t = c.traitOf(i) % 10; return t == kTraitGrumpy || heartOf(c, i) == kHeartBold; }
  // 0 yes; 1 you don't know them; 8 a child; 7 a spirit; 11 no cause to shove them (not upset with you, not your rival,
  // no words today); 12 drama is off for this game
  int dramaCan(const VillageCtx &c, int i, int act) const {
    if (noDrama) return 12;
    if (size_t(i) >= mem.size() || !mem[size_t(i)].talks) return 1;
    if (ageOf(c, i) < 16.f) return 8;
    if (c.spiritOf(i) >= 0) return 7;
    const NpcMemory &m = mem[size_t(i)];
    if (act == kSocShove && !upset(i) && !m.rival && m.argueDay != c.day) return 11;
    return 0;
  }
  // i becomes your rival (not the gentle, unless it's gone far); their own hear of it
  void makeRival(const VillageCtx &c, int i, int kind = 1) {
    NpcMemory &m = mem[size_t(i)];
    if (m.rival) { if (kind == 2) m.rival = 2; return; }
    m.rival = kind; m.rivalDay = c.day;
    grudge(c, i, 5);
  }
  // One of i's family or close friends (rel kRelClose) thinks less of you for falling out with i (the gentle less so)
  void grudge(const VillageCtx &c, int i, int amount) {
    for (int j = 0; j < int(mem.size()) && j < int(c.names.size()); ++j) {
      if (j == i || !mem[size_t(j)].talks || c.spiritOf(j) >= 0) continue;
      const bool kin = c.fam && i < c.fam->n && j < c.fam->n && c.fam->kin(i, j) != kKinNone;
      if (!kin && rel(c, i, j) < kRelClose) continue;
      NpcMemory &o = mem[size_t(j)];
      o.friendship = std::max(0, o.friendship - (gentle(c, j) ? (amount + 1) / 2 : amount));
      o.grudgeOf = i; o.grudgeDay = c.day;
    }
  }
  // ARGUE, SHOVE: how it goes (it never goes "well": friendship lost, both cross); invited: they picked the fight
  int dramaAct(const VillageCtx &c, int i, int act, SocialResult &r, bool invited) {
    const int can = invited ? 0 : dramaCan(c, i, act);
    r.npcMood = mood(c, i).kind;
    if (can) {
      r.res = 2; r.npcExpr = kExprSurprised; r.npcGest = kGestShrug;
      r.line = can == 12 ? "Hm? What's got into you?" : can == 1 ? "Do I know you?" : can == 8 ? "Leave me alone! I'm telling!"
             : can == 7 ? "*the spirit only looks at you, puzzled*" : "Whoa - what was that for? I've done nothing to you.";
      return r.res;
    }
    NpcMemory &m = mem[size_t(i)];
    const int tr = c.traitOf(i) % 10;
    const float now = float(c.day) * 24.f + c.hour;
    const uint32_t h = talkHash(c.seed * 0x3243F6A9u + uint32_t(c.day) * 6151u + uint32_t(i) * 409u + uint32_t(act) * 31u + uint32_t(m.argues) * 7u);
    auto one = [&](std::initializer_list<const char *> l) { return std::string(*(l.begin() + (h >> 16) % l.size())); };
    m.argues = m.argueDay >= 0 && c.day - m.argueDay <= 3 ? m.argues + 1 : 1;
    m.argueDay = c.day;
    r.res = 1; r.playerExpr = kExprCross;
    if (act == kSocArgue) {
      const int loss = invited ? 4 : 8;
      m.friendship = std::max(0, m.friendship - loss); r.friendDelta = -loss;
      addLift(i, now, -14, kMoodCross);
      r.playerGest = kGestArgue;
      if (gentle(c, i) && !invited) {  // they won't rise to it
        r.npcExpr = kExprSad; r.npcGest = kGestNone;
        r.line = tr == kTraitShy ? "I... I don't want to fight with you. Please." : tr == kTraitWise ? "Shouting won't mend it. Come back when you're calmer."
                                 : "Why are you being like this? I thought we were friends.";
      } else {
        r.npcExpr = kExprCross; r.npcGest = kGestArgue;
        r.line = invited ? one({"And another thing - you think you can just stroll about like you own the place?", "You've some nerve, I'll say that for you. Some nerve.",
                                "Don't you walk away from me! I'm not finished."})
               : tr == kTraitGrumpy ? one({"Oh, you want a row? You've come to the right door!", "Hah! Say that again, I dare you."})
               : tr == kTraitJoker ? "Ooh, touchy! Did somebody wake up on the wrong side of the haystack?"
               : one({"How dare you speak to me like that!", "Me? It's you who's always - oh, never mind. You're impossible!", "Fine! If that's how you feel!"});
        if (m.rival || m.friendship < 10) {  // it boils over: they shove you
          if (fiery(c, i) && (h & 3u) != 0u) { r.npcGest = kGestShove; r.line += " *shoves you*"; r.shoved = true; }
        }
      }
      if (m.friendship < 20 && (!gentle(c, i) || m.argues >= 3) && !m.rival) { makeRival(c, i); r.rivalNow = true; }
    } else {  // a shove
      const int loss = 15;
      m.friendship = std::max(0, m.friendship - loss); r.friendDelta = -loss;
      r.playerGest = kGestShove;
      hurtBy(c, i, 100, kWhyRude);  // (a shove: upset with you, whoever they are)
      addLift(i, now, -20, kMoodCross);
      if (fiery(c, i)) { r.npcExpr = kExprCross; r.npcGest = kGestShove; r.shoved = true; r.line = one({"*shoves you right back* Try that again!", "*stumbles, then shoves you hard* Keep your hands to yourself!"}); }
      else { r.npcExpr = kExprSurprised; r.npcGest = kGestNone; r.line = gentle(c, i) ? "*stumbles back* ...Why would you do that?" : "*stumbles* You - you brute! Wait till everyone hears about this."; }
      grudge(c, i, 4);
      if (!m.rival && !gentle(c, i)) { makeRival(c, i); r.rivalNow = true; }
    }
    r.npcMood = mood(c, i).kind;
    return r.res;
  }
  // A rival comes over to pick a fight now and then (propose): ARGUE, theirs. -1: not today.
  int rivalPicks(const VillageCtx &c, int i, std::string &line) const {
    if (noDrama || size_t(i) >= mem.size() || !mem[size_t(i)].rival || gentle(c, i)) return -1;
    const uint32_t h = talkHash(c.seed * 0x13198A2Eu + uint32_t(c.day) * 97u + uint32_t(c.hour) * 13u + uint32_t(i));
    if ((h & 3u) != 0u || mem[size_t(i)].argueDay == c.day) return -1;
    line = mem[size_t(i)].rival == 2 && sweet >= 0 && size_t(sweet) < c.names.size()
               ? std::string("You! Stay away from ") + c.names[size_t(sweet)] + ". You don't deserve them - and you know it."
               : (fiery(c, i) ? "You! Yes, you. I've a bone to pick with you." : "Oh, it's you. We need to have words.");
    return kSocArgue;
  }
  // What a rival (or one of a rival's own) says first today
  bool rivalLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (noDrama || size_t(i) >= mem.size()) return false;
    NpcMemory &m = mem[size_t(i)];
    if (m.rival && m.rivalSaid != c.day) {
      m.rivalSaid = c.day;
      if (m.rival == 2 && sweet >= 0 && size_t(sweet) < c.names.size()) {
        char w[200]; snprintf(w, sizeof w, "Oh. You. I suppose you're off to see %s again. Don't get comfortable.", c.names[size_t(sweet)]);
        s = {w, std::string("you're courting ") + c.names[size_t(sweet)] + " too, against the traveller: be cold and a little bitter.", {}, -1};
      } else s = {fiery(c, i) ? "What do you want? Make it quick." : "...Oh. It's you.", "the traveller is your rival: you don't get on. Be curt and cold.", {}, -1};
      return true;
    }
    if (m.grudgeOf >= 0 && m.grudgeSaid != m.grudgeDay && c.day - m.grudgeDay <= 3 && size_t(m.grudgeOf) < c.names.size()) {
      m.grudgeSaid = m.grudgeDay;
      const char *o = c.names[size_t(m.grudgeOf)];
      const bool kin = c.fam && i < c.fam->n && m.grudgeOf < c.fam->n && c.fam->kin(i, m.grudgeOf) != kKinNone;
      char w[200]; snprintf(w, sizeof w, kin ? "I've heard what went on between you and %s. That's my family you're talking about." : "%s told me what you did. I thought better of you, I must say.", o);
      s = {w, std::string("you heard the traveller fell out badly with ") + o + ", who's close to you; you think less of them for it.", {}, -1};
      return true;
    }
    if (m.rival == 0 && loveRival >= 0 && i == sweet && size_t(loveRival) < c.names.size() && c.day > loveRivalDay && ((c.day - loveRivalDay) % 3) == 1 && m.rivalSaid != c.day) {
      m.rivalSaid = c.day;  // your sweetheart lets slip who else is calling
      char w[200]; snprintf(w, sizeof w, "%s brought me flowers again yesterday. ...I didn't know what to say. You'd tell me if I should say no, wouldn't you?", c.names[size_t(loveRival)]);
      s = {w, std::string(c.names[size_t(loveRival)]) + " has been courting you too; tell the traveller, unsure, hoping they'll show they care.", {}, -1};
      return true;
    }
    return false;
  }
  // Once a day: rivals made up with fade; a rival in love may turn up; your sweetheart may leave you for them; a partner unhappy too long leaves
  void dramaNewDay(const VillageCtx &c) {
    for (int i = 0; i < int(mem.size()); ++i) {
      NpcMemory &m = mem[size_t(i)];
      if (m.rival == 1 && (m.friendship >= 40 || noDrama)) {
        m.rival = 0; m.rivalDay = -1;
        if (!noDrama && i < int(c.names.size())) dramaNews.push_back(std::string("YOU AND ") + c.names[size_t(i)] + " HAVE BURIED THE HATCHET");
      }
    }
    if (noDrama) { if (loveRival >= 0 && size_t(loveRival) < mem.size()) mem[size_t(loveRival)].rival = 0; loveRival = -1; sweetLowDays = 0; return; }
    if (loveRival >= 0 && (sweet < 0 || sweetStage != kCourting || size_t(loveRival) >= mem.size() || partnerOf(c, loveRival) >= 0)) {  // won (or it's over): the rival backs off
      if (size_t(loveRival) < mem.size()) {
        NpcMemory &y = mem[size_t(loveRival)];
        y.rival = gentle(c, loveRival) ? 0 : 1;
        if (sweet >= 0 && sweetStage != kCourting && loveRival < int(c.names.size())) dramaNews.push_back(caps(std::string(c.names[size_t(loveRival)]) + " HAS GIVEN UP ON WINNING " + c.names[size_t(sweet)]));
      }
      loveRival = -1;
    }
    if (sweet >= 0 && size_t(sweet) < mem.size()) {
      NpcMemory &sm = mem[size_t(sweet)];
      const uint32_t h = talkHash(c.seed * 0xA4093822u + uint32_t(c.day) * 389u + uint32_t(sweet) * 17u);
      if (sweetStage == kCourting && loveRival < 0 && (h & 0xffu) < 30u) {  // someone else sets their cap at your sweetheart
        int best = -1, br = kRelFriend - 1;
        for (int y = 0; y < int(c.names.size()) && y < int(mem.size()); ++y) {
          if (y == sweet || c.spiritOf(y) >= 0 || ageOf(c, y) < 20.f || partnerOf(c, y) >= 0 || heartOf(c, y) == kHeartFriends || passed(y)) continue;
          if (c.groupOf(y) != c.groupOf(sweet)) continue;
          const int r = rel(c, y, sweet);
          if (r > br) { br = r; best = y; }
        }
        if (best >= 0) { loveRival = best; loveRivalDay = c.day; makeRival(c, best, 2); }
      } else if (sweetStage == kCourting && loveRival >= 0 && c.day - loveRivalDay >= 2) {  // neglected, they may choose the other
        const bool neglected = sm.friendship < 70 || (sm.lastTalkDay >= 0 && c.day - sm.lastTalkDay >= 3);
        if (neglected && (h >> 8 & 3u) == 0u) {
          const int y = loveRival, x = sweet;
          sweetEnd = c.day; sweetEndWho = x; sweetEndBy = 2; sm.askNoDay = c.day; sm.sweetGone = 1;
          sweet = -1; sweetWed = -1;
          couples.push_back(Couple{std::min(x, y), std::max(x, y), kCourting, c.day, -1});
          mem[size_t(y)].rival = gentle(c, y) ? 0 : 1;
          loveRival = -1;
          if (x < int(c.names.size()) && y < int(c.names.size())) dramaNews.push_back(caps(std::string(c.names[size_t(x)]) + " HAS LEFT YOU FOR " + c.names[size_t(y)]));
          return;
        }
      }
      if (sweetStage == kMarried) {  // unhappy too long: they leave
        const bool low = sm.friendship < 40 || upset(sweet);
        sweetLowDays = low ? sweetLowDays + 1 : 0;
        const int patience = (heartOf(c, sweet) == kHeartBold ? 3 : 5) + (gentle(c, sweet) ? 2 : 0);
        if (sweetLowDays >= patience) {
          const int x = sweet;
          sweetEnd = c.day; sweetEndWho = x; sweetEndBy = 3; sm.askNoDay = c.day; sm.sweetGone = 1;
          sweet = -1; sweetWed = -1; sweetLowDays = 0;
          sm.friendship = std::max(0, sm.friendship - 10);
          if (x < int(c.names.size())) dramaNews.push_back(caps(std::string(c.names[size_t(x)]) + " HAS LEFT YOU AND GONE BACK TO THEIR OWN HOUSE"));
        }
      } else sweetLowDays = 0;
    } else sweetLowDays = 0;
  }
  static std::string caps(std::string m) { for (char &ch : m) ch = char(std::toupper((unsigned char)ch)); return m; }
  // the spark from flirting with villager i, now (it fades kSparkFade a day)
  int sparkOf(const VillageCtx &c, int i) const {
    if (size_t(i) >= mem.size() || mem[size_t(i)].sparkDay < 0) return 0;
    const NpcMemory &m = mem[size_t(i)];
    return std::max(0, m.spark - kSparkFade * std::max(0, c.day - m.sparkDay));
  }
  int romanceCan(const VillageCtx &c, int i) const {
    if (size_t(i) >= mem.size()) return 1;
    const NpcMemory &m = mem[size_t(i)];
    if (sweet == i) {
      if (sweetStage != kCourting) return 0;
      if (c.day - sweetDay < sweetDaysFor(c, i)) return 10;
      if (m.friendship < kSweetPropose) return 1;
      return c.home ? 0 : 9;
    }
    if (sweet >= 0) return 6;
    if (mourning(c)) return 13;  // (your partner passed on: too soon)
    if (!canCourtYou(c, i)) return 7;
    if (heartOf(c, i) == kHeartFriends) return 11;  // (not the courting kind)
    if (m.askNoDay >= 0 && c.day - m.askNoDay < 3) return 8;
    const int f = m.friendship + (smitten(c, i) ? kLoveLift : 0) + sparkOf(c, i) + 4 * chemOf(c, i) + repRomance(c, i);  // (... your chemistry, your name)  // (a love potion today, flirting lately: they're readier)
    if (heartOf(c, i) == kHeartSlow && f >= kSweetAsk && f < kSweetAsk + 8) return 12;  // (slow to warm: not yet)
    return f < kSweetAsk ? 1 : 0;
  }
  // The romance act with villager i (social's kSocRomance). invited: they asked you and you said yes.
  int romanceAct(const VillageCtx &c, int i, SocialResult &r, bool invited) {
    NpcMemory &m = mem[size_t(i)];
    const int tr = c.traitOf(i) % 10;
    const Mood md = mood(c, i);
    const float now = float(c.day) * 24.f + c.hour;
    const uint32_t h = talkHash(c.seed * 0x51A7E5u + uint32_t(c.day) * 7919u + uint32_t(i) * 613u + uint32_t(m.socialN) * 31u);
    auto one = [&](std::initializer_list<const char *> l) { return std::string(*(l.begin() + (h >> 20) % l.size())); };
    const int can = invited ? 0 : romanceCan(c, i);
    if (can) {
      r.res = 2; r.npcExpr = kExprSurprised; r.npcGest = kGestShrug;
      r.line = can == 6 ? "Aren't you forgetting someone? Ha - go on with you."
             : can == 7 ? (partnerOf(c, i) >= 0 || (c.fam && i < c.fam->n && !c.fam->gone[size_t(i)].empty() && ageOf(c, i) >= 20.f) ? "Oh! I'm flattered. But my heart's spoken for."
                                                                                                                                   : "Oh! You're sweet. But no - not me.")
             : can == 8 ? "We talked about this. Friends - and good ones."
             : can == 9 ? "Marry? Oh... but where would we live? A home of our own first."
             : can == 10 ? (heartOf(c, i) == kHeartSlow ? "Marry? Oh... not yet. I'm slow to these things. Give me a little longer?" : "Ha! Slow down. We've only just begun walking out together.")
             : can == 11 ? "I'm fond of you, truly - but not like that. Not with anyone. You're my friend, and I'd not trade that."
             : can == 12 ? "You're dear to me. But I'm slow to these things - give it a little more time?"
             : can == 13 ? (std::string("Oh, my dear... it's too soon. For you, I mean. You're still grieving for ") + (sweetLostWho >= 0 && size_t(sweetLostWho) < c.names.size() ? c.names[size_t(sweetLostWho)] : "them") + ". Give it time.")
             : sweet == i ? "Not yet... ask me again a little while on. I want to be sure."
                          : "Ask me out? Oh - we hardly know each other well enough for that.";
      if (can == 1 || can == 10 || can == 12) r.npcExpr = kExprShy;
      if (can == 11 || can == 12 || (can == 10 && heartOf(c, i) == kHeartSlow)) mem[size_t(i)].tasteKnown |= 4;  // (now you know how their heart goes)
      if (can == 11) { r.npcExpr = kExprHappy; r.npcGest = kGestPat; }
      return r.res;
    }
    ++m.socialN;
    if (sweet == i && sweetStage != kCourting) {  // a kiss on the cheek: always welcome
      r.res = 0; r.npcExpr = kExprShy; r.npcGest = kGestHug; r.playerGest = kGestHug; r.playerExpr = kExprHappy;
      r.friendDelta = m.socialTimes[kSocRomance]++ ? 0 : 2;
      m.friendship = std::min(100, m.friendship + r.friendDelta);
      addLift(i, now, 14, kMoodHappy);
      r.line = one({"Oh, you. Ha!", "And what was that for? ...Not that I mind.", "Mm. Again tomorrow, perhaps."});
      return 0;
    }
    float p;
    if (sweet == i) p = 0.75f + 0.02f * float(m.friendship - kSweetPropose);  // proposing
    else p = 0.4f + 0.025f * float(m.friendship - kSweetAsk);                 // asking out
    if (tr == kTraitWarm || tr == kTraitCheerful || tr == kTraitDreamy) p += 0.12f;
    if (tr == kTraitGrumpy || tr == kTraitPractical) p -= 0.08f;
    if (md.kind == kMoodHappy || md.kind == kMoodElated) p += 0.1f;
    if (md.kind == kMoodSad || md.kind == kMoodTired) p -= 0.15f;
    if (md.kind == kMoodCross || md.kind == kMoodUnwell) p -= 0.35f;
    const bool yes = invited || float(h & 0xffffu) / 65536.f < std::clamp(p, 0.05f, 0.92f);
    r.res = yes ? 0 : 1;
    if (!yes) {
      m.askNoDay = c.day;
      r.npcExpr = kExprShy; r.npcGest = kGestShrug; r.playerExpr = kExprSad;
      addLift(i, now, -4, kMoodSad);
      r.line = sweet == i ? "Oh, my dear... not yet. Ask me again another day?"
                          : tr == kTraitShy ? "Oh... I... you're very dear to me. But as a friend. I'm sorry."
                          : one({"Oh! I'm flattered, truly. But you're a dear friend to me, and that's all.", "That's kind of you. But no - I'd rather we stayed friends. Is that all right?"});
      return 1;
    }
    r.npcExpr = tr == kTraitShy ? kExprShy : kExprLaugh; r.npcGest = kGestHug; r.playerGest = kGestHug; r.playerExpr = kExprHappy;
    addLift(i, now, 35, kMoodElated);
    if (sweet == i && c.spiritOf(i) >= 0) {  // a spirit: no wedding on the green (it can't leave its place) - wed here and now, by night
      sweetStage = kEngaged; sweetMarry(c);
      static const char *kWed[kSpirits] = {"Yes. Then let the wood be our witness - the owls, the old oaks, the stars between them. There: we're wed. Spirit-fashion.",
                                           "Yes. Take my hand - the lake will remember this as long as there's water in it. There. We're wed, you and I.",
                                           "Yes! Yes yes yes! Hold my hands - over the hearthstone, that's how my kind do it. There! We're wed. I'm going to crackle all night.",
                                           "...Yes. Put your hand on the stone, here, by mine. The mountain will hold this as long as it stands. There. We're wed.",
                                           "Yes! Hold on to me - tight! Up we go - there, now the whole sky heard it! We're wed! Wed wed wed!",
                                           "Yes. Oh - yes. Stand with me in her light... she sees us. There. We're wed, you and I. I'm not alone anymore."};
      r.line = kWed[c.spiritOf(i)];
    } else if (sweet == i) {  // engaged: the wedding on the green, a few days on
      sweetStage = kEngaged; sweetDay = c.day; sweetWed = wedDayFrom(c.day);
      for (const Couple &k : couples) if (k.stage == kEngaged && k.wedDay == sweetWed) sweetWed = wedDayFrom(sweetWed);
      r.line = invited ? "You said yes! Oh - I've been carrying that question about for days!" : "Yes! Yes, of course! Oh, wait till everyone hears!";
    } else {
      sweet = i; sweetStage = kCourting; sweetDay = c.day; sweetWed = -1;
      remember(i, kMemSweet, c.day);
      const int hk = heartOf(c, i);
      if (hk != kHeartSteady) m.tasteKnown |= 4;
      r.line = invited ? "Really? Oh, I hoped you'd say that!"
             : hk == kHeartBold ? "Ha! Yes! Another day and I'd have asked you myself!"
             : hk == kHeartSlow ? "Yes. I've been sure for a while now - I just needed to be certain."
             : tr == kTraitShy ? "Oh! Yes. I mean - yes. I'd like that very much." : "Yes! I was beginning to wonder if you'd ever ask!";
    }
    r.friendDelta = 5;
    m.friendship = std::min(100, m.friendship + 5);
    for (NpcMemory &o : mem) o.sweetSeen = 0;
    return 0;
  }
  // You end it, kindly
  int romancePart(const VillageCtx &c, int i, SocialResult &r) {
    r = SocialResult{};
    if (sweet != i || size_t(i) >= mem.size()) { r.res = 2; r.line = "End what? Ha - you are a puzzle."; r.npcExpr = kExprSurprised; return 2; }
    NpcMemory &m = mem[size_t(i)];
    const bool wed = sweetStage == kMarried;
    sweet = -1; sweetWed = -1; sweetEnd = c.day; sweetEndWho = i; sweetEndBy = 1;
    m.askNoDay = c.day; m.sweetGone = 1;
    m.friendship = std::max(0, m.friendship - (wed ? 25 : 15));
    addLift(i, float(c.day) * 24.f + c.hour, -40, kMoodSad);
    r.res = 1; r.friendDelta = -(wed ? 25 : 15); r.npcExpr = kExprSad; r.npcGest = kGestNone; r.playerExpr = kExprSad;
    r.line = wed ? "...I see. I'll go back to my own house tonight. I hope we can still be kind to each other."
                 : "Oh. ...I felt it too, I suppose. Friends, then? I'd like that, in time.";
    return 1;
  }
  // They come to you with it (propose): ask you out, or ask you to marry them (-1: not today)
  int romanceInvite(const VillageCtx &c, int i, std::string &line) const {
    if (size_t(i) >= mem.size()) return -1;
    const NpcMemory &m = mem[size_t(i)];
    const uint32_t h = talkHash(c.seed * 0x7F4A7C15u + uint32_t(c.day) * 101u + uint32_t(i) * 37u);
    if (sweet == i) {
      if (sweetStage != kCourting || c.day - sweetDay < sweetDaysFor(c, i) + 2 || m.friendship < kSweetPropose || !c.home || (h & 3u)) return -1;
      if (m.askNoDay >= 0 && c.day - m.askNoDay < 4) return -1;
      line = "I've been meaning to ask you something... will you marry me?";
      return kSocRomance;
    }
    const int hk = heartOf(c, i);
    if (hk == kHeartFriends) return -1;  // (not the courting kind)
    if (i == sweetEndWho && sweet < 0 && sweetEndBy != 1 && c.day - sweetEnd >= kSeasonDays && m.youNoDay < sweetEnd && m.friendship >= 60 && canCourtYou(c, i) && !(h % 6u)) {
      line = "I've been thinking about us. A lot. ...I was wrong to let it end. Could we try again?";  // (your ex: once a parting)
      return kSocRomance;
    }
    if (sweet >= 0 || !canCourtYou(c, i) || m.friendship < (hk == kHeartBold ? kSweetAsk : hk == kHeartSlow ? kSweetAsk + 15 : kSweetAsk + 5) || (h & 7u)) return -1;
    if (m.romanceNo) {  // asked before: only the bold, very fond of you, after a while
      if (!romanceBold(c, i) || m.romanceNo >= kBoldTries || m.friendship < kSweetBold || c.day - m.youNoDay < kBoldWait * m.romanceNo) return -1;
      line = m.romanceNo == 1 ? "Ha - I know, I know, you said no once. But I had to ask again. Would you walk out with me?"
                              : "Last time, I promise! Would you walk out with me? If not, I'll stop asking - and still be your friend.";
      return kSocRomance;
    }
    line = c.traitOf(i) % 10 == kTraitShy ? "I... there's something I keep meaning to say. Would you walk out with me? Only if you'd like to."
                                          : "Can I ask you something? Would you walk out with me? Be my sweetheart?";
    return kSocRomance;
  }
  // A bold heart: a cheerful or joking villager, one in four of those (most islands have one at most). Told no,
  // they may ask you out again once they're very fond of you (kSweetBold), after kBoldWait days, then 2x that;
  // after kBoldTries noes they give up. Everyone else asks once.
  static constexpr int kSweetBold = 95, kBoldWait = 10, kBoldTries = 3;
  static bool romanceBold(const VillageCtx &c, int i) {
    const int tr = c.traitOf(i) % 10;
    return (tr == kTraitCheerful || tr == kTraitJoker) && talkHash(c.seed * 0x2C1B3C6Du + uint32_t(i) * 0x9E37u) % 4u == 0;
  }
  // How villager i's heart goes: the bold (romanceBold); some would rather stay friends (one in five of the
  // dreamy, wise, practical and curious, one in twelve of the rest); the shy, worriers, wise and practical are
  // mostly slow to warm (others now and then); the rest steady
  static int heartOf(const VillageCtx &c, int i) {
    if (const int sk = c.spiritOf(i); sk >= 0) {  // (Ember and Skye: bold; Sylva and Lune: slow to warm)
      static const int kSpiritHeart[kSpirits] = {kHeartSlow, kHeartSteady, kHeartBold, kHeartSteady, kHeartBold, kHeartSlow};
      return kSpiritHeart[sk];
    }
    if (romanceBold(c, i)) return kHeartBold;
    const int tr = c.traitOf(i) % 10;
    const uint32_t h = talkHash(c.seed * 0x85EBCA6Bu + uint32_t(i) * 0xC2B2AE35u + 7u);
    const bool reserved = tr == kTraitDreamy || tr == kTraitWise || tr == kTraitPractical || tr == kTraitCurious;
    if (h % (reserved ? 5u : 12u) == 0u) return kHeartFriends;
    const bool cautious = tr == kTraitShy || tr == kTraitWorrier || tr == kTraitWise || tr == kTraitPractical;
    if ((h >> 8) % 10u < (cautious ? 6u : 1u)) return kHeartSlow;
    return kHeartSteady;
  }
  // How much of your company villager i wants: close (mostly the cheerful, soft-hearted and worriers: 45% of
  // them, 10% of others), free (mostly the grumpy, curious, dreamy and practical: 35% of them, 10% of others),
  // the rest easy
  static int companyOf(const VillageCtx &c, int i) {
    const int tr = c.traitOf(i) % 10;
    const uint32_t h = talkHash(c.seed * 0x27D4EB2Fu + uint32_t(i) * 0x165667B1u + 11u) % 20u;
    const bool warm = tr == kTraitWarm || tr == kTraitCheerful || tr == kTraitWorrier;
    const bool cool = tr == kTraitGrumpy || tr == kTraitCurious || tr == kTraitDreamy || tr == kTraitPractical;
    if (h < (warm ? 9u : 2u)) return kCompanyClose;
    if (h >= (cool ? 13u : 18u)) return kCompanyFree;
    return kCompanyEasy;
  }
  // How far along your sweetheart must be (days courting) before a proposal: slow hearts twice as long, the bold sooner
  int sweetDaysFor(const VillageCtx &c, int i) const { const int h = heartOf(c, i); return h == kHeartSlow ? 2 * kSweetDays : h == kHeartBold ? kSweetDays - 1 : kSweetDays; }
  // What you typed to villager i, by its tone (dialogue.hpp chatTone): kind words warm a friendship a little
  // (within the day's kSocialFriendMax, shared with doing things together); rude ones hurt (hurtBy, kWhyRude);
  // flirting pleases your sweetheart, flusters a friend, takes a stranger aback (as their heart goes: the bold
  // flirt back, those who'd rather stay friends shrug it off, the slow are flustered even as friends). Returns the friendship change;
  // r: their face and gesture. (Help, sorry and goodbye go to the talk menu's own choices: main.cpp.)
  int chatTone(const VillageCtx &c, int i, int tone, SocialResult &r) {
    r = SocialResult{};
    if (size_t(i) >= mem.size()) mem.resize(size_t(i) + 1);
    NpcMemory &m = mem[size_t(i)];
    if (m.socialDay != c.day) { m.socialDay = c.day; m.socialN = 0; m.socialGain = 0; for (int &t : m.socialTimes) t = 0; }
    const int tr = c.traitOf(i) % 10, lv = level(i);
    const float now = float(c.day) * 24.f + c.hour;
    int df = 0;
    r.npcExpr = kExprNeutral; r.npcGest = kGestNone;
    if (tone == kToneKind) {
      if (upset(i)) { m.hurt = std::max(0, m.hurt - 4); r.npcExpr = kExprSad; }  // (still hurt: it softens them, no more)
      else {
        df = std::min(1, std::max(0, kSocialFriendMax - m.socialGain));
        addLift(i, now, 6, kMoodHappy);
        r.npcExpr = tr == kTraitShy || lv < 1 ? kExprShy : kExprHappy; r.npcGest = tr == kTraitWise ? kGestBow : kGestNod;
      }
    } else if (tone == kToneRude) {
      df = -2;
      hurtBy(c, i, 15, kWhyRude);
      const bool soft = tr == kTraitShy || tr == kTraitWorrier || tr == kTraitDreamy;
      addLift(i, now, -10, soft ? kMoodSad : kMoodCross);
      r.npcExpr = soft ? kExprSad : kExprCross;
    } else if (tone == kToneFlirt) {
      if (i == sweet && !upset(i)) {
        df = std::min(1, std::max(0, kSocialFriendMax - m.socialGain));
        addLift(i, now, 10, kMoodHappy);
        r.npcExpr = kExprShy; r.npcGest = kGestNone;
      } else if (upset(i)) r.npcExpr = kExprSurprised;
      else {  // as their heart goes: the bold flirt back, those who'd rather stay friends turn it aside, the slow are flustered
        const int hk = heartOf(c, i);
        if (hk == kHeartFriends) { r.npcExpr = kExprNeutral; r.npcGest = kGestShrug; m.tasteKnown |= 4; }
        else if (hk == kHeartBold && lv >= 1) {
          df = std::min(1, std::max(0, kSocialFriendMax - m.socialGain));
          addLift(i, now, 8, kMoodHappy);
          r.npcExpr = kExprHappy; r.npcGest = kGestLaugh; m.tasteKnown |= 4;
        } else if (hk == kHeartSlow) { r.npcExpr = lv >= 2 ? kExprShy : kExprSurprised; if (lv >= 2) addLift(i, now, 2, kMoodHappy); }
        else if (lv >= 2) { addLift(i, now, 4, kMoodHappy); r.npcExpr = kExprShy; }
        else r.npcExpr = kExprSurprised;
      }
    }
    m.socialGain += std::max(df, 0);
    m.friendship = std::clamp(m.friendship + df, 0, 100);
    r.friendDelta = df; r.npcMood = mood(c, i).kind;
    return df;
  }
  // What you typed that they'll remember: a kind, rude or flirting line, or something you told them about
  // yourself (no question, three words or more). The latest kToldKeep; the same words again just move the day.
  static constexpr int kToldKeep = 3;
  void noteSaid(const VillageCtx &c, int i, int tone, const std::string &said) {
    if (tone == kToneRude) repAdd(kRepTrouble, 1.5f, c.groupOf(i));  // (rude words get about)
    if (size_t(i) >= mem.size() || said.empty()) return;
    int words = 0;
    for (size_t k = 0; k < said.size(); ++k) if (said[k] != ' ' && (k == 0 || said[k - 1] == ' ')) ++words;
    const bool worth = tone == kToneKind || tone == kToneRude || tone == kToneFlirt || (tone == kToneNone && words >= 3 && said.find('?') == std::string::npos);
    if (!worth) return;
    std::vector<ChatNote> &v = mem[size_t(i)].told;
    for (auto it = v.begin(); it != v.end(); ++it)
      if (strcasecmp(it->text.c_str(), said.c_str()) == 0) { v.erase(it); break; }
    v.push_back({c.day, tone, 0, said.substr(0, 120)});
    if (v.size() > size_t(kToldKeep)) v.erase(v.begin());
  }
  static const char *toldWhen(int days) { return days <= 0 ? "earlier today" : days == 1 ? "yesterday" : days < 7 ? "the other day" : "a while ago"; }
  // For the model: what you've told them before (skip: words already in this conversation)
  std::string toldSummary(const VillageCtx &c, int i, const std::vector<std::string> &skip) const {
    if (size_t(i) >= mem.size()) return "";
    std::string o;
    for (const ChatNote &n : mem[size_t(i)].told) {
      if (std::any_of(skip.begin(), skip.end(), [&](const std::string &s) { return strcasecmp(s.c_str(), n.text.c_str()) == 0; })) continue;
      static const char *kHow[kTones] = {"", "kindly", "rudely", "flirting", "", "", ""};
      o += (o.empty() ? "" : "; ") + std::string(toldWhen(c.day - n.day)) + (kHow[n.tone][0] ? std::string(", ") + kHow[n.tone] : std::string()) + ": \"" + n.text + "\"";
    }
    return o;
  }
  // The day after (or later): they bring up what you said, once, at the hello or (hello: false) just after
  // it (not while upset: coldLine)
  bool toldLine(const VillageCtx &c, int i, TalkSpecial &s, bool hello = true) {
    if (size_t(i) >= mem.size() || upset(i)) return false;
    NpcMemory &m = mem[size_t(i)];
    ChatNote *n = nullptr;
    for (ChatNote &e : m.told) if (e.day < c.day && !e.recalled && c.day - e.day <= 10) n = &e;  // (the latest)
    if (!n || (talkHash(c.seed * 0x9E3779B1u + uint32_t(c.day) * 2654435761u + uint32_t(i) * 7919u) & 0xffu) >= 160u) return false;
    n->recalled = 1;
    const int tr = c.traitOf(i) % 10;
    const char *when = toldWhen(c.day - n->day);
    char w[220];
    std::string how;
    switch (n->tone) {
      case kToneKind: snprintf(w, sizeof w, "%sI keep thinking of what you said %s. That was kind of you.", hello ? "Hello again! " : "", when); how = "It pleased you."; break;
      case kToneRude: snprintf(w, sizeof w, tr == kTraitGrumpy ? "%sI haven't forgotten what you said %s." : "%sWhat you said %s... it stung, you know.", hello ? "Hello. " : "", when);
        how = "It hurt you, and you haven't forgotten it."; break;
      case kToneFlirt:
        if (i == sweet) { snprintf(w, sizeof w, "%sI've been smiling all day about what you said %s.", hello ? "There you are. " : "", when); how = "It made you happy: you are sweet on each other."; }
        else { snprintf(w, sizeof w, "%sAbout what you said %s... I didn't quite know what to say.", hello ? "Oh - hello. " : "", when); how = "It flustered you."; }
        break;
      default: snprintf(w, sizeof w, "%sI was thinking about what you told me %s.", hello ? "Hello again! " : "", when); how = "Bring it up the way a friend would: ask about it, or say what you thought.";
    }
    s = TalkSpecial{};
    s.written = w;
    s.task = std::string(hello ? "greet the traveller again, and remind" : "remind") + " them of what they said to you " + when + ": \"" + n->text +
             "\" Speak to them directly, as you. " + how;
    s.chat = true; s.said = n->text;  // (a reply about their words: the typed lines' checks)
    return true;
  }
  // Your sweetheart saw you being sweet on someone else (a compliment, a hug, a dance): it hurts (hurtBy, kWhyJealous)
  // by: they didn't see it, `by` (one close to them, who did) tells them: half the sting. As jealous as they are
  // (jealousyOf): some not at all.
  void jealous(const VillageCtx &c, int other, int act, int by = -1) {
    if (sweet < 0 || sweet == other || size_t(sweet) >= mem.size()) return;
    if (act != kSocCompliment && act != kSocHug && act != kSocDance && act != kSocFlirt) return;
    repAdd(kRepHeart, 4.f, c.groupOf(sweet));  // (seen with someone else: talked about)
    NpcMemory &m = mem[size_t(sweet)];
    m.jealousOf = other; m.jealousBy = by;
    const int pct = jealousyOf(c, sweet);
    if (pct > 0) hurtBy(c, sweet, (act == kSocCompliment ? 14 : act == kSocFlirt ? 24 : 20) * pct / (by >= 0 ? 200 : 100), kWhyJealous);
  }
  // How jealous villager i is, in percent: one in twelve not at all (0); else by their heart: the bold 60, the
  // slow to warm 130, the steady 100
  static int jealousyOf(const VillageCtx &c, int i) {
    if (talkHash(c.seed * 0x1B873593u + uint32_t(i) * 0xCC9E2D51u + 5u) % 12u == 0u) return 0;
    const int hk = heartOf(c, i);
    return hk == kHeartBold ? 60 : hk == kHeartSlow ? 130 : 100;
  }
  // Who'd tell your sweetheart they saw you (main.cpp: one of these near you, your sweetheart out of sight):
  // their kin or a friend, grown, of their village
  bool telltale(const VillageCtx &c, int j) const {
    if (sweet < 0 || j == sweet || size_t(j) >= c.names.size() || passed(j) || young(c, j) || c.groupOf(j) != c.groupOf(sweet)) return false;
    return (c.fam && j < c.fam->n && sweet < c.fam->n && c.fam->kin(sweet, j) != kKinNone) || (rel(c, sweet, j) >= kRelFriend && !atOdds(sweet, j));
  }
  // Your sweetheart's word about it, once (not while upset: coldLine says it)
  bool jealousLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (i != sweet || size_t(i) >= mem.size()) return false;
    NpcMemory &m = mem[size_t(i)];
    if (m.jealousOf < 0 || size_t(m.jealousOf) >= c.names.size() || m.upsetDay >= 0) return false;
    const char *nm = c.names[size_t(m.jealousOf)];
    const int by = m.jealousBy >= 0 && size_t(m.jealousBy) < c.names.size() ? m.jealousBy : -1;
    const char *bn = by >= 0 ? c.names[size_t(by)] : "";
    m.jealousOf = -1; m.jealousBy = -1;
    char w[240];
    const int tr = c.traitOf(i) % 10;
    if (jealousyOf(c, i) == 0) {  // not the jealous sort: and now you know
      m.tasteKnown |= 64;
      if (by >= 0) snprintf(w, sizeof w, "%s tells me you and %s were getting on very well. Ha - %s does love a story. I'm not the jealous sort.", bn, nm, bn);
      else snprintf(w, sizeof w, "I saw you with %s earlier. Ha - don't look so worried. I'm not the jealous sort.", nm);
      s = {w, std::string("the traveller, your sweetheart, was sweet on ") + nm + " earlier. You are not the jealous sort: say so, easy and warm.", {nm}, -1};
      s.writtenOnly = true;
      return true;
    }
    if (by >= 0) snprintf(w, sizeof w, tr == kTraitGrumpy ? "%s says you and %s were very cosy earlier. Just saying." : "%s tells me you were with %s earlier. ...Is there something I should know?", bn, nm);
    else snprintf(w, sizeof w, tr == kTraitJoker || tr == kTraitCheerful ? "I saw you with %s earlier. Should I be worried? Ha. ...Should I?"
                             : tr == kTraitGrumpy ? "You and %s seemed very cosy earlier. Just saying." : "I saw you with %s earlier. ...Never mind. It's nothing.", nm);
    s = {w, std::string(by >= 0 ? std::string(bn) + " told you they saw the traveller, your sweetheart, being sweet on " : std::string("you saw the traveller, your sweetheart, being sweet on ")) + nm + "; mention it, a little jealous.", {nm}, -1};
    s.writtenOnly = true;
    return true;
  }
  // You said no to their asking: they won't ask again (to marry: not for a while; the bold: see romanceBold)
  std::string romanceDeclined(const VillageCtx &c, int i) {
    NpcMemory &m = mem[size_t(i)];
    addLift(i, float(c.day) * 24.f + c.hour, -8, kMoodSad);
    if (sweet == i) { m.askNoDay = c.day; return "Oh. Too soon, perhaps. I'll wait - I don't mind waiting."; }
    ++m.romanceNo; m.youNoDay = c.day;
    if (romanceBold(c, i) && m.romanceNo < kBoldTries) return "Ha! Well - I won't give up hope just yet. Friends till then?";
    if (romanceBold(c, i)) return "All right. I'll stop asking - I promise. Friends, and gladly.";
    return "Oh. ...Of course. Friends, then - and I'm glad of that. Truly.";
  }
  // Once a day: a sweetheart neglected ends it; a missed wedding is put off a day or so.
  void sweetNewDay(const VillageCtx &c) {
    if (sweet < 0 || size_t(sweet) >= mem.size()) return;
    NpcMemory &m = mem[size_t(sweet)];
    if (sweetStage != kMarried && m.friendship < kSweetLeave) {
      sweetEnd = c.day; sweetEndWho = sweet; sweetEndBy = 0; m.askNoDay = c.day; m.sweetGone = 1;
      sweet = -1; sweetWed = -1;
      return;
    }
    if (sweetStage == kEngaged && c.day > sweetWed) sweetMissedWedding(c);
    if (annivYears(c.day - 1) && annivDone != c.day - 1) {  // (your anniversary went by unmarked)
      annivForgot = c.day - 1;
      m.friendship = std::max(0, m.friendship - 6);
      addLift(sweet, float(c.day) * 24.f, -20, kMoodSad);
      hurtBy(c, sweet, 20, kWhyForgot);
    }
  }
  void sweetMissedWedding(const VillageCtx &c) {
    sweetWed = wedDayFrom(c.day - kEngagedDays + 1);
    sweetMissed = 1;
    NpcMemory &m = mem[size_t(sweet)];
    m.friendship = std::max(0, m.friendship - 10);
    addLift(sweet, float(c.day) * 24.f + c.hour, -30, kMoodSad);
  }
  // Your wedding: 0 none soon, 1 tomorrow, 2 today (later), 3 now
  int sweetWeddingPhase(const VillageCtx &c) const {
    if (sweet < 0 || sweetStage != kEngaged) return 0;
    if (sweetWed == c.day + 1) return 1;
    if (sweetWed == c.day) return c.hour < kWedFrom ? 2 : c.hour < kWedTo ? 3 : 0;
    return 0;
  }
  // You were there, under the arbor: married
  void sweetMarry(const VillageCtx &c) {
    if (sweet < 0 || sweetStage != kEngaged) return;
    sweetStage = kMarried; sweetDay = c.day; ++life.weddings;
    deed(c, kDeedWed, sweet, -1, c.groupOf(sweet));
    remember(sweet, kMemOurWedding, c.day);
    if (size_t(sweet) < mem.size()) mem[size_t(sweet)].friendship = std::min(100, mem[size_t(sweet)].friendship + 10);
    for (NpcMemory &o : mem) o.sweetSeen = 0;
  }
  // The first thing your sweetheart (or the one who ended it) says to you today (false: nothing special)
  bool sweetLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (size_t(i) >= mem.size()) return false;
    NpcMemory &m = mem[size_t(i)];
    if (m.sweetGone) {
      m.sweetGone = 0;
      if (sweetEndBy == 2) s = {"I'm sorry. I didn't mean for it to happen. ...They were there, and you weren't.", "you left the traveller for someone else who courted you while the traveller was away; be sorry, but sure.", {}, -1};
      else if (sweetEndBy == 3) s = {"I couldn't stay. Not like that, day after day. I hope one day we can be kind to each other again.", "you left your marriage to the traveller after a long unhappy spell; be sad and quiet, not cruel.", {}, -1};
      else
      s = {sweetEndBy ? "Hello. ...It's all right. I'm glad we can still talk." : "I'm sorry. I couldn't go on, seeing so little of you. I hope you understand.",
           sweetEndBy ? "you and the traveller stopped courting (their choice); be kind and a little sad, glad you can still talk."
                      : "you ended your courtship with the traveller, who'd had little time for you; say sorry, kindly.", {}, -1};
      return true;
    }
    if (sweet != i || m.sweetDay == c.day) return false;
    m.sweetDay = c.day;
    const char *kind = sweetStage == kCourting ? "sweetheart" : sweetStage == kEngaged ? "fiance" : "partner";
    if (sweetMissed && sweetStage == kEngaged) {
      sweetMissed = 0;
      s = {"You weren't there. I stood under the arbor till the sun went down. ...We'll try again. Don't you dare miss it this time.",
           "the traveller, your betrothed, missed your wedding yesterday. Tell them you waited, hurt, but you'll try again.", {"arbor"}, -1};
      s.writtenOnly = true;
      return true;
    }
    const uint32_t h = talkHash(uint32_t(c.day) * 977u + uint32_t(i));
    static const char *kCourt[] = {"There you are! I was hoping I'd see you today.", "I've had you on my mind all morning. Isn't that silly?",
                                   "Hello, you. Walk with me a while?"};
    static const char *kWed[] = {"Good morning, love. Did you sleep well?", "There you are! I kept a seat for you by the fire.",
                                 "Home's nicer with you in it, you know."};
    if (const int y = annivYears(c.day); y && annivDone != c.day) {  // your anniversary
      const char *yw = dayWord(y);
      char w[200];
      static const char *kDo[] = {"Do something with me today - a dance, a picnic, anything. Just us.",
                                  "Let's do something together today, just the two of us.", "Spend a little of today with me, won't you?"};
      if (y == 1) snprintf(w, sizeof w, "A year today since we wed! %s", kDo[h % 3u]);
      else snprintf(w, sizeof w, "%c%s years today since we wed! %s", char(std::toupper(yw[0])), yw + 1, kDo[h % 3u]);
      s = {w, "today is your wedding anniversary with the traveller, your partner; say so happily and ask them to do something with you today.", {"wed"}, -1};
      s.writtenOnly = true;
      return true;
    }
    if (annivForgot >= 0) {  // they forgot it
      const int y = std::max(1, (annivForgot - sweetDay) / kYearDays);
      const char *yw = dayWord(y);
      const bool yest = c.day - annivForgot == 1;
      char w[200];
      if (y == 1) snprintf(w, sizeof w, "You forgot what %s was, didn't you? A year since we wed. ...I'm not cross. Just a little sad.", yest ? "yesterday" : "the other day");
      else snprintf(w, sizeof w, "You forgot what %s was, didn't you? %c%s years since we wed. ...I'm not cross. Just a little sad.", yest ? "yesterday" : "the other day", char(std::toupper(yw[0])), yw + 1);
      annivForgot = -1;
      s = {w, "the traveller, your partner, forgot your wedding anniversary; say so, more sad than cross.", {"forgot"}, -1};
      s.writtenOnly = true;
      return true;
    }
    if (m.awayDays >= 2 && !(sweetStage == kEngaged && sweetWed - c.day <= 1)) {  // you've stayed away
      char w[200];
      const char *dw = dayWord(m.awayDays);
      if (m.awayDays > 10) snprintf(w, sizeof w, sweetStage == kMarried ? "There you are at last! The house has been so quiet without you. Don't go so long again." :
                                                 "There you are at last! I was beginning to think you'd forgotten me.");
      else if (sweetStage == kMarried) snprintf(w, sizeof w, "There you are! %c%s days I've not seen you. The house is too quiet without you.", char(std::toupper(dw[0])), dw + 1);
      else snprintf(w, sizeof w, "You've been away %s days! I was beginning to think you'd forgotten me.", dw);
      s = {w, std::string("you haven't seen the traveller, your ") + kind + ", for days; say how much you missed them.", {}, -1};
      s.writtenOnly = true;
      return true;
    }
    if (loveSaid >= 0 && !(sweetStage == kEngaged && sweetWed - c.day <= 1) && (h >> 7) % 3u == 0u) {  // (a pet name)
      static const char *kPetHello[] = {"Hello, %s. I missed you.", "There you are, %s. Come here.", "Morning, %s. You look lovely today."};
      char w[160];
      snprintf(w, sizeof w, kPetHello[(h >> 9) % 3u], petName(c, i));
      s = {w, std::string("greet the traveller, your ") + kind + ", by your pet name for them, '" + petName(c, i) + "'.", {}, -1};
      s.writtenOnly = true;
      return true;
    }
    if (sweetStage == kEngaged && sweetWed - c.day <= 1) {
      s = {sweetWed == c.day ? "It's today! At three, on the green. Don't be late!" : "Tomorrow we'll be married! At three, on the green. Are you nervous? I am.",
           "you're marrying the traveller at three o'clock on the green; say so, excited.", {"three"}, -1};
      s.must.push_back("green");
    } else if (const std::vector<int> hb = habitsOf(c); sweetStage == kMarried && !hb.empty() && (h >> 12) % 2u == 0u && !upset(i) && ailDay < 0) {  // (your ways together)
      const int k = hb[(h >> 14) % hb.size()];
      m.friendship = std::min(100, m.friendship + 1); m.habitDay = c.day;
      addLift(i, float(c.day) * 24.f + c.hour, 8, kMoodHappy);
      s = {habitSay(k), std::string("you and the traveller have been married a good while; mention one of your little habits together: ") + habitName(k) + ".", {}, -1};
    } else if (sweetStage == kMarried && (h >> 4) % 4u == 0) {  // (how long you've been wed)
      const int y = marriedYears(c.day);
      static const char *kNew[] = {"Still not used to calling you my partner. I like it, though.", "Married! I still have to pinch myself some mornings."};
      static const char *kOld[] = {"All these years, and you still make me smile.", "Remember when we were newlyweds? Feels like yesterday."};
      s = {y == 0 ? kNew[h % 2u] : y >= 2 ? kOld[h % 2u] : "A year and more wed, and I'd not change a thing.",
           y == 0 ? "you married the traveller not long ago; greet them, still giddy about it." : "you and the traveller have been married a good while; greet them fondly.", {}, -1};
    } else s = {sweetStage == kMarried ? kWed[h % 3u] : kCourt[h % 3u], std::string("greet the traveller, your ") + kind + ", fondly.", {}, -1};
    s.writtenOnly = true;
    return true;
  }
  // A married villager on their own wedding anniversary (a wedding you saw come about: couples), once that day
  // Your home rebuilt (the home designer): those who know you remark on it once, for a few days after
  std::vector<int> homeSeen;  // (the build day each has remarked on; not saved: a reload may hear it again)
  static constexpr int kHomeTalkDays = 3;
  bool rebuiltLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (homeBuiltDay < 0 || c.day - homeBuiltDay > kHomeTalkDays || size_t(i) >= mem.size() || mem[size_t(i)].talks < 1) return false;
    if (homeSeen.size() < mem.size()) homeSeen.resize(mem.size(), -1);
    if (homeSeen[size_t(i)] == homeBuiltDay) return false;
    homeSeen[size_t(i)] = homeBuiltDay;
    static const char *kSay[4] = {"I walked past your house - you've rebuilt it! It looks wonderful.",
                                  "Your new house is the talk of the village. Built it yourself, didn't you?",
                                  "I saw your house this morning. All that work! It suits you.",
                                  "You've made your house over! I'd love to see inside one day."};
    s = {kSay[talkHash(uint32_t(i) * 31u + uint32_t(homeBuiltDay)) % 4u],
         "the traveller rebuilt their house with their own hands; you saw it and admire it. Say so warmly.", {"house"}, -1};
    return true;
  }
  bool coupleAnnivLine(const VillageCtx &c, int i, TalkSpecial &s) {
    NpcMemory &m = mem[size_t(i)];
    if (m.talks < 1 || m.annivTold == c.day) return false;
    for (const Couple &e : couples) {
      if (e.stage != kMarried || (e.a != i && e.b != i) || c.day <= e.day || (c.day - e.day) % kYearDays) continue;
      const int o = e.a == i ? e.b : e.a;
      if (passed(o) || size_t(o) >= c.names.size()) continue;
      m.annivTold = c.day;
      const int y = (c.day - e.day) / kYearDays;
      char w[200], t[260];
      if (y == 1) snprintf(w, sizeof w, "%s and I were wed a year ago today! Where does the time go?", c.names[size_t(o)]);
      else snprintf(w, sizeof w, "%s and I were wed %s years ago today! Where does the time go?", c.names[size_t(o)], dayWord(y));
      snprintf(t, sizeof t, "today is your wedding anniversary with %s; tell the traveller, happily.", c.names[size_t(o)]);
      s = {w, t, {c.names[size_t(o)], "wed"}, -1};
      return true;
    }
    return false;
  }
  // Others' word on you and your sweetheart, once each stage
  bool sweetGossip(const VillageCtx &c, int i, TalkSpecial &s) {
    if (sweet < 0 || sweet == i || size_t(i) >= mem.size() || size_t(sweet) >= c.names.size()) return false;
    NpcMemory &m = mem[size_t(i)];
    if (m.talks < 1 || m.sweetSeen == 1 + sweetStage) return false;
    const int ph = sweetWeddingPhase(c);
    if (sweetStage == kEngaged && ph == 0 && m.sweetSeen) return false;
    m.sweetSeen = 1 + sweetStage;
    const char *o = c.names[size_t(sweet)];
    char w[200], t[260];
    if (sweetStage == kCourting) {
      snprintf(w, sizeof w, "You and %s! The whole village is talking. Isn't it lovely?", o);
      snprintf(t, sizeof t, "the traveller is courting %s, and the village is talking; say it's lovely.", o);
    } else if (sweetStage == kEngaged) {
      snprintf(w, sizeof w, "Engaged to %s! I wouldn't miss that wedding for the world.", o);
      snprintf(t, sizeof t, "the traveller is engaged to %s; say you wouldn't miss the wedding.", o);
    } else {
      snprintf(w, sizeof w, "How's married life? %s looks happier than I've ever seen them.", o);
      snprintf(t, sizeof t, "the traveller married %s; ask how married life is, %s looks very happy.", o, o);
    }
    s = {w, t, {o}, -1};
    return true;
  }
  // ---- growing old, passing on ----
  // Everyone ages a year a season (main.cpp sets their looks; c.ages is their age now). Workers retire at
  // kRetireAge and hand their work on (main.cpp); now and then the very old pass on (passingOn: a game option).
  std::vector<int> passedDay;       // per villager: the day they passed on (-1: here)
  std::vector<int> passedAge;       // and how old they were
  std::vector<int> passings;        // who, in order (what villagers have spoken of: NpcMemory::lossHeard)
  std::vector<int> retiredJob;      // per villager: the job they retired from (kJobNone: none; set by main.cpp)
  std::vector<int> heirOf;          // the one who took it over (-1: nobody)
  std::vector<int> tookFrom;        // per villager: whose work they took over (-1: none)
  bool passingOn = true;            // a game option: the very old pass on
  int sweetLost = -1, sweetLostWho = -1;  // the day your partner passed on (-1: no), and who
  bool youGrow = false; float youAge0 = 30.f; int youFrom = 0;  // a game option: you grow old too (from age youAge0 on day youFrom)
  bool passed(int i) const { return i >= 0 && size_t(i) < passedDay.size() && passedDay[size_t(i)] >= 0; }
  // The age villager i passes on at, if passingOn: 84 to 95
  static int lifeSpan(uint32_t seed, int i) { return 84 + int(talkHash(seed * 0x2545F491u + uint32_t(i) * 2654435761u + 17u) % 12u); }
  void growOld(int n) {
    passedDay.resize(size_t(n), -1); passedAge.resize(size_t(n), 0);
    retiredJob.resize(size_t(n), kJobNone); heirOf.resize(size_t(n), -1); tookFrom.resize(size_t(n), -1);
  }
  // Villager i passes on today, at age: everything waiting on them is let go; their kin and friends grieve
  void passOn(const VillageCtx &c, int i, int age) {
    if (i < 0 || size_t(i) >= c.names.size() || passed(i)) return;
    growOld(int(c.names.size()));
    passedDay[size_t(i)] = c.day; passedAge[size_t(i)] = age; passings.push_back(i);
    couples.erase(std::remove_if(couples.begin(), couples.end(), [&](const Couple &k) { return k.a == i || k.b == i; }), couples.end());
    if (match.a == i || match.b == i) match = Match{};
    if (sweet == i) { sweet = -1; sweetLost = c.day; sweetLostWho = i; }
    queued.erase(std::remove_if(queued.begin(), queued.end(), [&](const Errand &e) { return e.giver == i || e.target == i; }), queued.end());
    if (errand.kind != kErrNone && (errand.giver == i || errand.target == i)) {  // (the next one waiting, if any)
      errand = Errand{};
      if (!queued.empty()) { errand = queued.front(); queued.erase(queued.begin()); }
    }
    if (news.giver == i || news.target == i) news.kind = kErrNone;
    for (size_t j = 0; j < needs.size(); ++j) if (int(j) == i || needs[j].other == i) needs[j] = NpcNeed{};
    quarrels.erase(std::remove_if(quarrels.begin(), quarrels.end(), [&](const Quarrel &q) { return q.a == i || q.b == i; }), quarrels.end());
    for (Expecting &e : expecting) if (e.bearer == i) e.bearer = -1;  // (a surrogate gone: the lab's tank takes over)
    expecting.erase(std::remove_if(expecting.begin(), expecting.end(), [&](const Expecting &e) { return e.a == i || e.b == i; }), expecting.end());
    if (visitor == i) visitor = -1;
    if (meetA == i || meetB == i) meetA = meetB = -1;
    const float now = float(c.day) * 24.f + c.hour;
    for (int j = 0; j < int(c.names.size()); ++j)
      if (j != i && size_t(j) < mem.size() && !passed(j) && (mourns(c, j, i) || c.groupOf(j) == c.groupOf(i))) addLift(j, now, mourns(c, j, i) ? -40 : -12, kMoodSad);
  }
  // Is j close to i, by family or friendship (they speak of it themselves)?
  bool mourns(const VillageCtx &c, int j, int i) const {
    return (c.fam && i < c.fam->n && j < c.fam->n && c.fam->kin(j, i) != kKinNone) || rel(c, j, i) >= 60;
  }
  // Their word on someone gone this season, the first time you talk after (in greetingLine): family and friends, then anyone
  bool lossLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (size_t(i) >= mem.size() || mem[size_t(i)].talks < 1 || young(c, i)) return false;
    NpcMemory &m = mem[size_t(i)];
    for (size_t k = size_t(std::max(m.lossHeard, 0)); k < passings.size(); ++k) {
      const int p = passings[k];
      if (c.day - passedDay[size_t(p)] > kSeasonDays) { m.lossHeard = int(k) + 1; continue; }  // (long ago now: not news)
      const bool mine = mourns(c, i, p);
      m.lossHeard = int(k) + 1;
      const char *nm = c.names[size_t(p)];
      const int kin = c.fam && i < c.fam->n && p < c.fam->n ? c.fam->kin(i, p) : kKinNone;
      const int age = passedAge[size_t(p)];
      char w[200], tk[300];
      if (p == sweetLostWho && kin == kKinNone) {  // (yours)
        snprintf(w, sizeof w, "I'm so sorry about %s. They loved you very much, you know. Come and sit by the fire with us any time.", nm);
        snprintf(tk, sizeof tk, "the traveller's partner %s passed on this season; comfort them warmly and invite them to the fire.", nm);
      } else if (kin == kKinPartner) {
        snprintf(w, sizeof w, "The house is so quiet without %s. I keep turning to tell them something. Thank you for coming by.", nm);
        snprintf(tk, sizeof tk, "your partner %s passed on a few days ago; you miss them terribly. Thank the traveller for coming by.", nm);
      } else if (kin != kKinNone) {
        snprintf(w, sizeof w, "We lost %s this season. My %s, and %d good years. I'm glad they had them.", nm, kKinWord[kin], age);
        snprintf(tk, sizeof tk, "%s, your %s, passed on this season at %d; you're sad but glad of their long life.", nm, kKinWord[kin], age);
      } else if (mine) {
        snprintf(w, sizeof w, "I miss %s. We'd sit by the fire of an evening and put the world to rights. %d years, and sharp to the end.", nm, age);
        snprintf(tk, sizeof tk, "your old friend %s passed on this season at %d; you miss your evenings by the fire together.", nm, age);
      } else {
        snprintf(w, sizeof w, "Did you hear about %s? Passed on in their sleep, at %d. We said goodbye by the fire. A good long life.", nm, age);
        snprintf(tk, sizeof tk, "%s passed on peacefully at %d, and the village said goodbye by the fire; tell the traveller gently.", nm, age);
      }
      s = {w, tk, {nm}, age};
      if (kin == kKinPartner || (p == sweetLostWho && kin == kKinNone)) s.number = -1;  // (no age in those)
      s.writtenOnly = true;
      return true;
    }
    return false;
  }
  // Handing work on, said once each (in greetingLine): the one who retired, the one who took it over
  bool workLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (size_t(i) >= mem.size() || size_t(i) >= retiredJob.size() || mem[size_t(i)].talks < 1) return false;
    NpcMemory &m = mem[size_t(i)];
    char w[200], tk[300];
    if (retiredJob[size_t(i)] != kJobNone && !(m.workTold & 1)) {
      m.workTold |= 1;
      const int h = heirOf[size_t(i)];
      static const char *kWork[] = {"", "fishing", "farming", "felling trees", "sweeping the green"};
      const char *jn = kJobName[retiredJob[size_t(i)]], *wk = kWork[std::clamp(retiredJob[size_t(i)], 0, 4)];
      if (h >= 0 && size_t(h) < c.names.size()) {
        snprintf(w, sizeof w, "I've stopped work - %s is the %s now. I just go and tell them how I used to do it. They love that!", c.names[size_t(h)], jn);
        snprintf(tk, sizeof tk, "you've retired as the %s and %s does the work now; you still give them advice, which they put up with.", jn, c.names[size_t(h)]);
        s = {w, tk, {c.names[size_t(h)]}, -1};
      } else {
        snprintf(w, sizeof w, "I've stopped work at last. No more %s for me - just the bench, the sun and whoever stops to talk.", wk);
        snprintf(tk, sizeof tk, "you've retired as the %s; you enjoy the bench, the sun and a chat.", jn);
        s = {w, tk, {}, -1};
      }
      return true;
    }
    if (size_t(i) < tookFrom.size() && tookFrom[size_t(i)] >= 0 && !(m.workTold & 2)) {
      m.workTold |= 2;
      const int f = tookFrom[size_t(i)];
      const char *fn = c.names[size_t(f)];
      snprintf(w, sizeof w, "I'm the %s now - %s handed it on to me. Big boots to fill, but I'm learning.", kJobName[job(i)], fn);
      snprintf(tk, sizeof tk, "you've taken over as the %s from %s; it's a lot to learn but you're proud.", kJobName[job(i)], fn);
      s = {w, tk, {fn}, -1};
      return true;
    }
    return false;
  }
  // An elder's memory of the old days, now and then (in secondLine: 70 and over)
  bool elderLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (size_t(i) >= mem.size() || ageOf(c, i) < 70.f || mem[size_t(i)].talks < 2) return false;
    NpcMemory &m = mem[size_t(i)];
    const uint32_t h = talkHash(c.seed * 977u + uint32_t(i) * 131u + uint32_t(c.day) * 7919u);
    if (m.elderDay == c.day || (h & 3u)) return false;  // (one day in four, once that day)
    m.elderDay = c.day;
    static const char *kOld[][2] = {
      {"In my day we rowed across to the city for flour. Took all morning, and we sang the whole way.", "remember rowing to the city for flour when you were young, singing the whole way"},
      {"When I was young this green was all bramble. We cleared it by hand, a summer's work.", "remember clearing the green of brambles by hand when you were young"},
      {"The winters were harder when I was a child. Snow to the windows, and we loved every bit of it.", "remember the hard snowy winters of your childhood, fondly"},
      {"Slow down, young one. The island's not going anywhere, and neither am I. Not yet, anyway!", "tell the traveller to slow down and enjoy the island; joke that you're not going anywhere yet"}};
    const int k = int((h >> 4) % 4u);
    s = {kOld[k][0], std::string(kOld[k][1]) + "; you're an elder, fond of the old days.", {}, -1};
    s.writtenOnly = true;
    return true;
  }
  // ---- growing old together (relationships round 3, stage 5) ----
  // Your partner poorly (ailDay: since when, -1 well; ailUntil: the day they're up again, sooner for being looked after,
  // later for days nobody came; ailCare: days you looked after them, ailCaredDay the last; ailLast: when the last spell
  // ended; ailMissed: days nobody came; ailThanks: better again, to say when you next talk: 1 you looked after them,
  // 2 you mostly didn't). movedOnTold: the day a friend told you it was time to live again.
  int ailDay = -1, ailUntil = -1, ailCare = 0, ailCaredDay = -1, ailLast = -1, ailMissed = 0, ailThanks = 0, movedOnTold = -1;
  bool married() const { return sweet >= 0 && sweetStage == kMarried && !passed(sweet); }
  int daysWed(const VillageCtx &c) const { return married() && sweetDay >= 0 ? std::max(0, c.day - sweetDay) : 0; }
  // Your partner passed on this last season: courting waits, friends come to comfort you
  bool mourning(const VillageCtx &c) const { return sweet < 0 && sweetLost >= 0 && c.day >= sweetLost && c.day - sweetLost < kSeasonDays; }
  // Your ways together: one more each season you've been married (up to four), picked by the island and who they are
  static constexpr int kHabits = 8;
  std::vector<int> habitsOf(const VillageCtx &c) const {
    std::vector<int> v;
    if (!married()) return v;
    const int n = std::min(4, daysWed(c) / kSeasonDays);
    uint32_t h = talkHash(c.seed * 0x7F4A7C15u + uint32_t(sweet) * 2654435761u);
    while (int(v.size()) < n) {
      const int k = int(h % uint32_t(kHabits));
      if (std::find(v.begin(), v.end(), k) == v.end()) v.push_back(k);
      h = talkHash(h + 0x9E3779B9u);
    }
    return v;
  }
  static const char *habitName(int k) {
    static const char *n[kHabits] = {"a walk together every morning", "tea on your bench of an evening", "finishing each other's sentences",
                                     "humming the same song as you cook", "the same old joke, every day", "warming their cold feet",
                                     "counting the stars on clear nights", "a flower left by the door"};
    return n[std::clamp(k, 0, kHabits - 1)];
  }
  static const char *habitSay(int k) {
    static const char *n[kHabits] = {"Same time tomorrow for our walk? A morning's not a morning without it.",
                                     "I've put the kettle on. The bench, this evening? Our bench.",
                                     "You were just about to say... ha! I knew it. We've been at this too long, you and I.",
                                     "You were humming our song again this morning. Don't ever stop.",
                                     "Knock knock. ...Yes, that one. You still laugh. That's why I married you.",
                                     "My feet were frozen all night. You've spoiled me, you know - I can't sleep without you now.",
                                     "Clear skies tonight. Shall we count the stars again? You always lose count.",
                                     "Was that you, the flower by the door? Every time. Every single time."};
    return n[std::clamp(k, 0, kHabits - 1)];
  }
  // Your partner, first thing: poorly (once a day), better again (thanks, or not), and every other day or so your ways together
  bool togetherLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (i != sweet || size_t(i) >= mem.size() || !married()) return false;
    NpcMemory &m = mem[size_t(i)];
    const float now = float(c.day) * 24.f + c.hour;
    if (ailThanks) {
      s = {ailThanks == 1 ? "Up and about again! You looked after me every day. I don't know what I'd do without you."
                          : "I'm on my feet again. ...It was a long few days, mostly on my own. Never mind - I'm better now.",
           ailThanks == 1 ? "you were poorly and the traveller, your partner, looked after you every day; you're better now; thank them with all your heart."
                          : "you were poorly and your partner, the traveller, hardly came by; you're better now; say so, a little hurt.", {}, -1};
      s.writtenOnly = true;
      ailThanks = 0;
      return true;
    }
    if (ailDay >= 0) {
      if (m.habitDay == c.day) return false;
      m.habitDay = c.day;
      const int d = c.day - ailDay;
      s = {d == 0 ? "I've come over all poorly, love. ...Would you sit with me a while?"
                  : ailCaredDay == c.day - 1 ? "Still poorly, but you being here yesterday helped more than any medicine."
                                             : "Still poorly. The days are long on your own. ...Will you stay a little?",
           "you're poorly in bed; ask the traveller, your partner, to sit with you a while.", {}, -1};
      s.writtenOnly = true;
      return true;
    }
    (void)now;
    return false;  // (your ways together: sweetLine, after the anniversary and missing you)
  }
  // You looked after your poorly partner today (a gift, sitting with them, remembering together): false if you already had
  bool careFor(const VillageCtx &c) {
    if (ailDay < 0 || sweet < 0 || ailCaredDay == c.day) return false;
    ++ailCare; ailCaredDay = c.day;
    if (ailCare >= 2) ailUntil = std::max(c.day + 1, ailUntil - 1);  // (looked after, they mend sooner)
    addLift(sweet, float(c.day) * 24.f + c.hour, 15, kMoodHappy);
    return true;
  }
  std::string careThanks(const VillageCtx &c, int item) const {
    (void)c;
    if (item == kItemHerbs || item == kItemDish + 3) return "Herb tea... just what I needed. You're too good to me, you know.";
    if (item >= kItemDish && item < kItemDish + kDishBase) return "Something warm to eat. You angel. Sit with me while I have it?";
    return "For me? You do spoil me. I feel better already - well, nearly.";
  }
  // Each morning: your partner may fall poorly (from 55, more often the older they are, not twice in two seasons; a test
  // can make it today); poorly, a day nobody came is a day longer (and a little hurt); and in time they're up again
  int forcePoorly = -1;  // (test aid: PVC_POORLY; the day)
  void togetherNewDay(const VillageCtx &c) {
    if (ailDay >= 0) {
      if (!married()) { ailDay = -1; return; }
      if (c.day - 1 >= ailDay && ailCaredDay != c.day - 1) {
        ++ailMissed;
        mem[size_t(sweet)].friendship = std::max(0, mem[size_t(sweet)].friendship - 2);
        ailUntil = std::min(ailUntil + 1, ailDay + 8);
      }
      if (c.day >= ailUntil) {
        ailThanks = ailCare >= 2 ? 1 : 2;
        if (ailCare >= 2) { remember(sweet, kMemCare, c.day); mem[size_t(sweet)].friendship = std::min(100, mem[size_t(sweet)].friendship + 8); }
        lifeNews.push_back(caps0(std::string(c.names[size_t(sweet)]) + " IS WELL AGAIN"));
        ailLast = c.day; ailDay = -1;
      }
      return;
    }
    if (!married() || size_t(sweet) >= mem.size()) return;
    const float age = ageOf(c, sweet);
    const bool force = forcePoorly == c.day;
    if (noIllness || (!force && (age < 55.f || (ailLast >= 0 && c.day - ailLast < 2 * kSeasonDays)))) return;
    const uint32_t h = talkHash(c.seed * 0x85EBCA6Bu + uint32_t(c.day) * 977u + uint32_t(sweet));
    const float p = 0.01f + 0.002f * (age - 55.f);
    if (!force && float(h & 0xffffu) / 65536.f >= p) return;
    ailDay = c.day; ailUntil = c.day + 3 + int((h >> 16) % 3u); ailCare = 0; ailCaredDay = -1; ailMissed = 0;
    lifeNews.push_back(caps0(std::string(c.names[size_t(sweet)]) + " IS POORLY TODAY - LOOK AFTER THEM"));
  }
  static std::string caps0(std::string t) { for (char &q : t) q = char(std::toupper((unsigned char)q)); return t; }
  // Can you remember things together? Your partner (a memory, or the day you met), or a close friend with a couple of
  // memories at least two days old; once a day each
  bool reminisceCan(const VillageCtx &c, int i) const {
    if (size_t(i) >= mem.size() || young(c, i) || passed(i)) return false;
    const NpcMemory &m = mem[size_t(i)];
    if (m.remDay == c.day || (i != sweet && level(i) < 3)) return false;
    int n = i == sweet && m.metDay >= 0 && c.day - m.metDay >= 2;
    for (const SharedMem &e : m.shared) n += c.day - e.day >= 2;
    return n >= (i == sweet ? 1 : 2);
  }
  // REMINISCE and LOOK AFTER THEM (your poorly partner)
  int ageAct(const VillageCtx &c, int i, int act, SocialResult &r) {
    NpcMemory &m = mem[size_t(i)];
    const float now = float(c.day) * 24.f + c.hour;
    if (act == kSocTend) {
      if (!(i == sweet && ailDay >= 0)) { r.res = 2; r.line = "Look after me? I'm right as rain! ...But it's sweet of you to ask."; r.npcExpr = kExprLaugh; r.npcGest = kGestShrug; return 2; }
      if (!careFor(c)) { r.res = 2; r.line = "You've done plenty today, love. Go on - I'll rest. Come by tomorrow?"; r.npcExpr = kExprHappy; r.npcGest = kGestNod; return 2; }
      m.friendship = std::min(100, m.friendship + 3);
      r.line = ailCare == 1 ? "You'll stay a while? ...Just having you here helps. Tell me about your day."
             : ailCare == 2 ? "Another day of you fussing over me. I could get used to this, you know."
                            : "I'm on the mend, I think. You've been so good to me. Better than any doctor.";
      r.npcExpr = kExprHappy; r.npcGest = kGestNone; r.playerGest = kGestPat; r.playerExpr = kExprHappy; r.res = 0;
      return 0;
    }
    if (!reminisceCan(c, i)) {
      r.res = 2; r.npcExpr = kExprSurprised; r.npcGest = kGestShrug;
      r.line = m.remDay == c.day ? "We've done enough remembering for one day. Let's go and make some new memories instead!"
                                 : "Remember what? Ha - we've hardly any memories yet, you and I. Give it time.";
      return 2;
    }
    std::vector<int> can;  // (-1: the day you met)
    if (i == sweet && m.metDay >= 0 && c.day - m.metDay >= 2) can.push_back(-1);
    for (size_t k = 0; k < m.shared.size(); ++k) if (c.day - m.shared[k].day >= 2 && (m.shared[k].told < 0 || c.day - m.shared[k].told >= 3)) can.push_back(int(k));
    if (can.empty()) for (size_t k = 0; k < m.shared.size(); ++k) if (c.day - m.shared[k].day >= 2) can.push_back(int(k));
    if (can.empty()) can.push_back(-1);
    const uint32_t h = talkHash(c.seed * 0x4CF5AD43u + uint32_t(c.day) * 131u + uint32_t(i) * 7u + uint32_t(m.socialN));
    const int k = can[h % can.size()];
    const int yrs = i == sweet ? daysWed(c) / kYearDays : 0;
    if (k < 0) {
      const std::string when = memWhen(m.metDay, c.day);
      std::string t = "Do you remember the day we met? It was " + when + ". I never guessed where it would lead.";
      if (yrs >= 1) t += yrs == 1 ? " A whole year married now." : std::string(" ") + dayWord(yrs) + " years married now.";
      r.line = t;
    } else {
      SharedMem &e = m.shared[size_t(k)];
      std::string title = memoryTitle(c, i, e, false);
      for (char &q : title) q = char(std::tolower((unsigned char)q));
      static const char *kAfter[3] = {"I still smile about it.", "I think about it more than you'd guess.", "Those were good days. These are too."};
      std::string when = memWhen(e.day, c.day);
      if (!when.empty()) when[0] = char(std::toupper((unsigned char)when[0]));
      std::string t = "Remember " + title + "? " + when + "... " + kAfter[(h >> 8) % 3u];
      if (yrs >= 1 && t.size() < 140) t += yrs == 1 ? " A whole year married now." : std::string(" ") + dayWord(yrs) + " years married now.";
      e.told = c.day;
      r.line = t;
    }
    m.remDay = c.day;
    m.friendship = std::min(100, m.friendship + (i == sweet ? 4 : 3));
    addLift(i, now, 12, kMoodHappy);
    if (i == sweet && ailDay >= 0) careFor(c);
    r.npcExpr = kExprHappy; r.npcGest = kGestNod; r.playerExpr = kExprHappy; r.res = 0;
    return 0;
  }
  // Your late partner: a year on (to the day), those close to them say so; after a season, a close friend tells you
  // it's time to live again (once)
  bool griefLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (sweetLostWho < 0 || sweetLost < 0 || size_t(i) >= mem.size() || i == sweetLostWho || young(c, i) || size_t(sweetLostWho) >= c.names.size()) return false;
    NpcMemory &m = mem[size_t(i)];
    const char *nm = c.names[size_t(sweetLostWho)];
    const int d = c.day - sweetLost;
    char w[240], t[300];
    if (d > 0 && d % kYearDays == 0 && m.lossYear != c.day && (mourns(c, i, sweetLostWho) || level(i) >= 2)) {
      m.lossYear = c.day;
      const int y = d / kYearDays;
      if (y == 1) snprintf(w, sizeof w, "A year today since we lost %s. I put flowers on the stone for them this morning.", nm);
      else snprintf(w, sizeof w, "%s years today since we lost %s. I still put flowers on the stone. I always will.", dayWord(y), nm);
      if (y > 1) w[0] = char(std::toupper((unsigned char)w[0]));
      snprintf(t, sizeof t, "today it's %d year(s) since the traveller's partner %s passed on; say so gently, you put flowers on their stone.", y, nm);
      s = {w, t, {nm}, -1}; s.writtenOnly = true;
      return true;
    }
    if (movedOnTold < 0 && sweet < 0 && d >= kSeasonDays && d < 4 * kSeasonDays && (i == bestFriend || level(i) >= 3) && m.talks > 0) {
      movedOnTold = c.day;
      snprintf(w, sizeof w, "It's been a while since we lost %s. They'd want you to be happy, you know. Don't shut your heart away for good.", nm);
      snprintf(t, sizeof t, "the traveller's partner %s passed on a season ago; tell them gently that %s would want them to be happy and love again.", nm, nm);
      s = {w, t, {nm}, -1}; s.writtenOnly = true;
      return true;
    }
    return false;
  }
  // An old villager (60 and over) with their partner: how they met, years ago, and their ways (now and then, once a season)
  bool oldCoupleLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (size_t(i) >= mem.size() || i == sweet || ageOf(c, i) < 60.f || level(i) < 1) return false;
    NpcMemory &m = mem[size_t(i)];
    if (m.talks < 2 || (m.coupleDay >= 0 && c.day - m.coupleDay < kSeasonDays)) return false;
    const int p = partnerOf(c, i);
    if (p < 0 || size_t(p) >= c.names.size() || passed(p)) return false;
    const uint32_t h = talkHash(c.seed * 0xC2B2AE35u + uint32_t(std::min(i, p)) * 7919u + uint32_t(std::max(i, p)) * 31u);
    if ((talkHash(h + uint32_t(c.day)) & 3u) != 0u) return false;
    m.coupleDay = c.day;
    static const char *kMet[6] = {"the midsummer dance", "the market, arguing over the last loaf", "the lake - I fell in and they pulled me out",
                                  "school, when we were knee-high", "a wedding - somebody else's!", "the harvest, picking apples side by side"};
    static const char *kWays[6] = {"brings me tea every morning", "hums when they think I'm not listening", "holds my hand on the walk home",
                                   "laughs at my worst jokes", "saves me the last of the bread", "waits up for me with the lamp lit"};
    const int yrs = std::max(10, int(std::min(ageOf(c, i), ageOf(c, p))) - 20);
    char w[260], t[320];
    snprintf(w, sizeof w, "%s and I met at %s, %d years ago now. And %s still %s.", c.names[size_t(p)], kMet[h % 6u], yrs, c.names[size_t(p)], kWays[(h >> 8) % 6u]);
    snprintf(t, sizeof t, "you and your partner %s met at %s %d years ago; tell the traveller fondly, and that %s still %s.", c.names[size_t(p)], kMet[h % 6u], yrs, c.names[size_t(p)], kWays[(h >> 8) % 6u]);
    s = {w, t, {c.names[size_t(p)]}, yrs}; s.writtenOnly = true;
    return true;
  }
  // ---- children ----
  std::vector<Child> children;      // the island's young (island: from the start, not saved) and babies born since, in order
  std::vector<Expecting> expecting; // babies on the way
  std::vector<Newcomer> newcomers;  // those who came over the water to live here, in order
  std::vector<HomeMove> moves;      // grown children moved into a house of their own, in order
  int newcomerOf(int npc) const { for (size_t k = 0; k < newcomers.size(); ++k) if (newcomers[k].npc == npc && npc >= 0) return int(k); return -1; }
  // Moves and newcomers' arrivals, in order (kind 0: a move, who the villager; 1: newcomers, who the first of them)
  struct HomeNews { int kind, who, day, nc; };
  std::vector<HomeNews> homeNews() const {
    std::vector<HomeNews> v;
    for (const HomeMove &m : moves) v.push_back({0, m.i, m.day, -1});
    for (size_t k = 0; k < newcomers.size(); ++k)
      if (newcomers[k].npc >= 0 && cloneOf(newcomers[k].seed) < 0 && (newcomers[k].partner < 0 || newcomers[k].partner > int(k))) v.push_back({1, newcomers[k].npc, newcomers[k].day, int(k)});
    std::stable_sort(v.begin(), v.end(), [](const HomeNews &a, const HomeNews &b) { return a.day < b.day; });
    return v;
  }
  // Newcomers k (and their partner): "Ylva and Ole Rook" / "Ylva Rook"
  std::string newcomerNames(int k) const {
    const Newcomer &a = newcomers[size_t(k)];
    if (a.partner >= 0 && size_t(a.partner) < newcomers.size()) return a.name + " and " + newcomers[size_t(a.partner)].name + " " + a.surname;
    return a.name + " " + a.surname;
  }
  // The newcomers' first hello (newcomer k, not met yet) or word of a move or newcomers: from the one who
  // moved, their family, or anyone in that village (or a neighbour), each once and within two seasons
  bool homeLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (size_t(i) >= mem.size()) return false;
    NpcMemory &m = mem[size_t(i)];
    char w[240], t[320];
    if (const int k = newcomerOf(i); k >= 0 && m.talks == 0 && cloneOf(newcomers[size_t(k)].seed) < 0) {  // a newcomer, met for the first time
      const Newcomer &a = newcomers[size_t(k)];
      const std::string when = memWhen(a.day, c.day);
      const bool two = a.partner >= 0 && size_t(a.partner) < newcomers.size() && newcomers[size_t(a.partner)].npc >= 0;
      const char *p = two ? c.names[size_t(newcomers[size_t(a.partner)].npc)] : "";
      if (plotFor >= 0 && (k == plotFor || a.partner == plotFor)) {  // the new house you built: they know it was you
        if (two) snprintf(w, sizeof w, "You're the one who built our house! I'm %s %s - %s and I came over on the boat %s. Thank you, truly. It's the best home we've ever had.", a.name.c_str(), a.surname.c_str(), p, when.c_str());
        else snprintf(w, sizeof w, "You're the one who built my house! I'm %s %s - I came over on the boat %s. Thank you, truly. I couldn't have asked for a better home.", a.name.c_str(), a.surname.c_str(), when.c_str());
        snprintf(t, sizeof t, "you are %s %s; you came over the water %s to live in a new house on the island, and the traveller built it with their own hands. Greet them, warmly grateful.", a.name.c_str(), a.surname.c_str(), when.c_str());
        m.friendship = std::min(100, m.friendship + 15);
        s = {w, t, {"house"}, -1};
        return true;
      }
      if (two) snprintf(w, sizeof w, "Hello! I'm %s %s. %s and I came over on the boat %s, to the empty house. Is everyone here this friendly?", a.name.c_str(), a.surname.c_str(), p, when.c_str());
      else snprintf(w, sizeof w, "Hello! I'm %s %s. I came over on the boat %s, to the empty house. I'm still finding my way about!", a.name.c_str(), a.surname.c_str(), when.c_str());
      snprintf(t, sizeof t, "you are %s %s; you came over the water to live on the island %s. Greet the traveller, new and a little unsure.", a.name.c_str(), a.surname.c_str(), when.c_str());
      s = {w, t, {a.surname}, -1};
      return true;
    }
    if (m.talks == 0) return false;  // (first meeting: the normal hello)
    const std::vector<HomeNews> v = homeNews();
    while (m.homeHeard < int(v.size())) {
      const HomeNews &e = v[size_t(m.homeHeard)];
      ++m.homeHeard;
      if (c.day - e.day > 2 * kSeasonDays || e.who < 0 || size_t(e.who) >= c.names.size() || passed(e.who)) continue;  // (old news)
      const char *nm = c.names[size_t(e.who)];
      const bool kin = c.fam && i < c.fam->n && e.who < c.fam->n && c.fam->kin(i, e.who) != kKinNone;
      const int kind = c.fam && i < c.fam->n && e.who < c.fam->n ? c.fam->kin(i, e.who) : kKinNone;
      if (e.kind == 0) {
        if (e.who == i) {
          snprintf(w, sizeof w, "%s", "I've a house of my own now - the empty one! It echoes a bit. Come by and see it some time.");
          snprintf(t, sizeof t, "%s", "you've just moved into a house of your own, the empty one in your village. Invite the traveller round, proud.");
          s = {w, t, {"house"}, -1};
        } else if (kind == kKinChild) {
          snprintf(w, sizeof w, "My %s has a house of their own now. I'm proud, but the place is so quiet without them!", nm);
          snprintf(t, sizeof t, "your grown child %s has moved into a house of their own. You're proud, and miss them.", nm);
          s = {w, t, {nm}, -1};
        } else if (kin || c.groupOf(e.who) == c.groupOf(i)) {
          snprintf(w, sizeof w, "Did you hear? %s has moved into the empty house. A place of their own at last!", nm);
          snprintf(t, sizeof t, "%s has moved into the empty house in the village, a place of their own. Tell the traveller.", nm);
          s = {w, t, {nm}, -1};
        } else continue;
        return true;
      }
      if (e.nc < 0 || newcomerOf(i) >= 0 || c.groupOf(e.who) != c.groupOf(i)) continue;  // (newcomers: their own village tells of them)
      const Newcomer &a = newcomers[size_t(e.nc)];
      const std::string names = newcomerNames(e.nc);
      const bool two = a.partner >= 0;
      snprintf(w, sizeof w, two ? "Have you met %s? They came over on the boat to live in the empty house. Do go and say hello!"
                                : "Have you met %s? New here - came over on the boat to live in the empty house. Do say hello!", names.c_str());
      snprintf(t, sizeof t, "%s came over the water to live in the empty house in the village. Ask the traveller to go and say hello.", names.c_str());
      s = {w, t, {a.surname}, -1};
      return true;
    }
    return false;
  }
  // Newcomers k have arrived: a neighbour would like you to take them something to welcome them
  // (a need: kNeedGift of a loaf of bread; offer says it as a welcome). The neighbour: someone grown in
  // their village with no need of their own, the friendliest to you first. Returns them (-1: nobody).
  int welcomeFrom(const VillageCtx &c, int k) {
    if (k < 0 || size_t(k) >= newcomers.size() || newcomers[size_t(k)].npc < 0) return -1;
    const int who = newcomers[size_t(k)].npc;
    int best = -1, bf = -1;
    for (int j = 0; j < int(c.names.size()) && size_t(j) < needs.size(); ++j) {
      if (j == who || passed(j) || newcomerOf(j) >= 0 || c.groupOf(j) != c.groupOf(who) || ageOf(c, j) < 18.f || needs[size_t(j)].kind != kNeedNone) continue;
      if (errand.kind != kErrNone && errand.giver == j) continue;
      const int f = size_t(j) < mem.size() ? mem[size_t(j)].friendship : 0;
      if (f > bf) { bf = f; best = j; }
    }
    if (best >= 0) needs[size_t(best)] = {kNeedGift, who, 3, c.day, 0};  // (a loaf of bread)
    return best;
  }
  bool welcoming(const VillageCtx &c, int target) const {  // (a gift to newcomers who came this season or last)
    const int k = newcomerOf(target);
    return k >= 0 && cloneOf(newcomers[size_t(k)].seed) < 0 && c.day - newcomers[size_t(k)].day <= 2 * kSeasonDays;
  }
  std::vector<int> births;          // children born at the last newDay (indices; main.cpp takes them: takeBirths)
  int kidsBegun = 0;                // a new game: the first couple has told their news
  int familyNo = -1;                // the day you and your partner last said not yet to a family
  static constexpr int kExpectDays = 5, kKidsMax = 3, kVillagerCap = 64;  // (kVillagerCap: scene.hpp kMaxVillagers)
  float kidAge(const VillageCtx &c, int k) const { return childAgeAt(children[size_t(k)], c.day, c.hour); }
  int childOf(int npc) const { for (size_t k = 0; k < children.size(); ++k) if (children[k].npc == npc && npc >= 0) return int(k); return -1; }
  bool young(const VillageCtx &c, int i) const { return ageOf(c, i) < 14.f; }  // (no errands, jobs, stories or callers)
  bool parentOf(const Child &k, int i) const { return i != -1 && (k.pa == i || k.pb == i); }
  int kidsOf(int a, int b) const { int n = 0; for (const Child &k : children) n += parentOf(k, a) || parentOf(k, b); return n; }
  int babiesOut() const { int n = 0; for (const Child &k : children) n += k.npc < 0; return n; }
  // Could a and b (b may be kYou) have a baby now: married, both 21-44, under kKidsMax between them, the
  // youngest two or more, nothing on the way, room on the island
  bool canExpect(const VillageCtx &c, int a, int b) const {
    const int n = int(c.names.size());
    if (a < 0 || a >= n || (b != kYou && (b < 0 || b >= n || b == a))) return false;
    if (b == kYou) { if (sweet != a || sweetStage != kMarried || !c.home || !homeOwned()) return false; }  // (yours: a home of your own)
    else { int st = -1; if (partnerOf(c, a, &st) != b || st != kMarried || a == sweet || b == sweet) return false; }
    const float aa = ageOf(c, a), ab = b == kYou ? 30.f : ageOf(c, b);
    if (aa < 21.f || aa > 44.f || ab < 21.f || ab > 44.f) return false;
    for (const Expecting &e : expecting) if (e.a == a || e.b == a || e.a == b || e.b == b) return false;
    if (kidsOf(a, b) >= kKidsMax) return false;
    for (size_t k = 0; k < children.size(); ++k) if ((parentOf(children[k], a) || parentOf(children[k], b)) && kidAge(c, int(k)) < 2.f) return false;
    return n + babiesOut() + int(expecting.size()) < kVillagerCap;
  }
  std::string babyName(const VillageCtx &c, uint32_t h, int woman) const {
    for (int t = 0; t < kBabyNameCount; ++t) {
      const char *nm = kBabyNames[woman ? 1 : 0][(h + uint32_t(t) * 7u) % uint32_t(kBabyNameCount)];
      bool taken = false;
      for (const char *o : c.names) taken = taken || !strcmp(o, nm);
      for (const Child &k : children) taken = taken || k.name == nm;
      if (!taken) return nm;
    }
    return "Pip";
  }
  // Once a day: babies due are born; now and then a married couple has news (a new game: one couple at once)
  void kidsNewDay(const VillageCtx &c) {
    births.clear();
    for (size_t e = adopting.size(); e-- > 0;) {  // a child who's come over the water to you
      const Adopting a = adopting[e];
      if (a.due > c.day) continue;
      adopting.erase(adopting.begin() + long(e));
      if (a.a < 0 || size_t(a.a) >= c.names.size() || passed(a.a)) continue;
      const uint32_t h = talkHash(c.seed * 0x7ED55D16u + uint32_t(a.due) * 2861u + 99u);
      Child k; k.pa = a.a; k.pb = kYou; k.born = c.day - a.age * kSeasonDays - 1 - int(h % 5u); k.seed = h * 2654435761u + 0x5Bu; k.woman = int((h >> 9) & 1u);  // (a few days past a birthday: not one on the day they come)
      k.group = c.groupOf(a.a); k.name = babyName(c, h, k.woman); k.firsts = kFirstWord | kFirstSteps | kFirstAdopted; k.care = 10;
      children.push_back(k);
      births.push_back(int(children.size()) - 1);
      addLift(a.a, float(c.day) * 24.f + c.hour, 40, kMoodElated);
    }
    familyNews(c);
    for (size_t e = expecting.size(); e-- > 0;) {
      const Expecting x = expecting[e];
      if (x.due > c.day) continue;
      expecting.erase(expecting.begin() + long(e));
      const int carrier = carrierOf(c, x);
      if (x.cloneOf >= 0) {  // a clone, carried: born like one from the tank (yours alone)
        if (x.cloneOf >= int(c.names.size())) continue;
        for (int q = 0; q < std::clamp(x.n, 1, kCloneMax); ++q) {  // (twins and more: each their own)
          const uint32_t h = talkHash(c.seed * 0x6A09E667u + uint32_t(x.told) * 7919u + uint32_t(x.cloneOf) * 31u + 9u + uint32_t(q) * 0x9E3779B9u);
          makeCloneChild(c, x.cloneOf, x.cloneSecret, h, x.due);
        }
        if (carrier >= 0 && size_t(carrier) < mem.size()) addLift(carrier, float(c.day) * 24.f + c.hour, 40, kMoodElated);
        birthNote(c, x, carrier);
        continue;
      }
      const bool alone = x.a == kYou && x.b == kYou;  // (yours alone, with the lab's help)
      if (!alone && (x.a < 0 || size_t(x.a) >= c.names.size())) continue;
      for (int q = 0; q < std::clamp(x.n, 1, kCloneMax); ++q) {  // (twins and more, the lab's: each their own)
        const uint32_t h = babyHash(c, x, q);
        Child k; k.pa = x.a; k.pb = x.b; k.born = x.due; k.seed = h * 2654435761u + 0x77u; k.woman = babySex(x, q, h);
        k.group = alone ? c.homeGroup : c.groupOf(x.a); k.name = babyName(c, h, k.woman);
        if (alone) k.firsts = kFirstLab;
        k.after = x.after; k.eyes = x.eyes; k.hair = x.hair; k.lean = x.lean >= 0 && x.lean < kShapeLeanN ? kShapeLean[x.lean] : -1;  // (the lab's shaping; lean: the nature itself)
        children.push_back(k);
        births.push_back(int(children.size()) - 1);
      }
      const float now = float(c.day) * 24.f + c.hour;
      for (int p : {x.a, x.b}) if (p >= 0 && size_t(p) < mem.size()) addLift(p, now, 40, kMoodElated);
      if (carrier >= 0 || carrier == kYou || x.bearer == -1) birthNote(c, x, carrier);
    }
    const int n = int(c.names.size());
    int bestA = -1, bestB = -1;
    for (int a = 0; a < n; ++a) {
      const int b = partnerOf(c, a);
      if (b <= a || !canExpect(c, a, b)) continue;
      if (bestA < 0) { bestA = a; bestB = b; }
      const uint32_t h = talkHash(c.seed * 0x68E31DA4u + uint32_t(c.day) * 2246822519u + uint32_t(a) * 3266489917u);
      if (kidsBegun && !noGrowth && (h & 0xffu) < 13u) { expecting.push_back({a, b, c.day, c.day + expectDays(c, a, b)}); }  // (about 1 in 20 a day)
    }
    if (!kidsBegun && !noGrowth && bestA >= 0) { expecting.push_back({bestA, bestB, c.day, c.day + 3}); kidsBegun = 1; }  // (the first couple who can: news at once)
  }
  // Parents' news, the first time you talk after it (in greetingLine): on the way, then born
  bool kidNews(const VillageCtx &c, int i, TalkSpecial &s) {
    if (size_t(i) >= mem.size()) return false;
    NpcMemory &m = mem[size_t(i)];
    char w[200], t[260];
    for (const Expecting &e : expecting) {
      if (e.cloneOf >= 0 || (e.a != i && e.b != i) || m.kidHeard >= e.due + 1 || m.talks < 1) continue;  // (a clone carried: pregLine)
      m.kidHeard = e.due + 1;
      const int days = e.due - c.day;
      if (e.b == kYou) {
        snprintf(w, sizeof w, days > 1 ? "Only %d days now till the baby comes. I keep tidying the same corner over and over!" : "The baby's due any day now. Tomorrow, maybe! Are you ready? I'm not!", days);
        snprintf(t, sizeof t, "you and the traveller, your partner, are expecting a baby in %d days; say so, excited and a bit nervous.", days);
      } else {
        const char *o = c.names[size_t(e.a == i ? e.b : e.a)];
        snprintf(w, sizeof w, "We've news! %s and I are having a baby - in %d days, near enough. Can you believe it?", o, days);
        snprintf(t, sizeof t, "you and %s are expecting a baby in about %d days; tell the traveller, overjoyed.", o, days);
      }
      s = {w, t, {"baby"}, days};
      s.writtenOnly = true;
      return true;
    }
    for (size_t k = children.size(); k-- > 0;) {
      const Child &ch = children[k];
      if (ch.island || !parentOf(ch, i) || kidAge(c, int(k)) >= 1.f || m.kidBorn >= int(k) + 1) continue;
      m.kidBorn = int(k) + 1;
      snprintf(w, sizeof w, ch.pb == kYou ? "Look at %s - asleep again. Our own little one. I still can't quite believe it."
                                          : "The baby's here! We've called the little one %s. Come and say hello, quietly now.", ch.name.c_str());
      snprintf(t, sizeof t, "your new baby %s was born; %s", ch.name.c_str(), ch.pb == kYou ? "tell the traveller, the other parent, softly, full of wonder." : "tell the traveller, proud and tired.");
      s = {w, t, {ch.name}, -1};
      s.writtenOnly = true;
      return true;
    }
    return false;
  }
  // Others' word on it, once each (in secondLine)
  bool kidGossip(const VillageCtx &c, int i, TalkSpecial &s) {
    if (size_t(i) >= mem.size() || mem[size_t(i)].talks < 1 || young(c, i)) return false;
    NpcMemory &m = mem[size_t(i)];
    char w[200], t[260];
    for (const Expecting &e : expecting) {
      if (e.cloneOf >= 0 || e.a == i || e.b == i) continue;
      const bool shape = shaped(e) && (e.a == kYou || e.b == kYou) && m.shapeHeard < e.told + 1;  // (their word on the shaping: even if they'd heard the news before it)
      if (!shape && m.kidHeard >= e.due + 1) continue;
      m.kidHeard = std::max(m.kidHeard, e.due + 1);
      if (shape) {  // (the lab's shaping it: folk have views)
        m.shapeHeard = e.told + 1;
        const int tr = c.traitOf(i) % 10;
        if (tr == kTraitGrumpy || tr == kTraitWorrier || tr == kTraitWise || tr == kTraitShy) {
          static const char *kUneasy[4] = {"Choosing a baby's eyes like ribbons at the market. Hmph. In my day you got what you got, and loved them for it.",
                                           "I heard the lab's choosing things for your baby - their eyes, their nature... What if something goes wrong? It frightens me a little.",
                                           "A child should be a gift, not an order. I don't say it to wound you - only, think on it.",
                                           "I heard about the lab and your baby... I don't know. It doesn't sit quite right with me. I'm sorry."};
          snprintf(w, sizeof w, "%s", kUneasy[tr == kTraitGrumpy ? 0 : tr == kTraitWorrier ? 1 : tr == kTraitWise ? 2 : 3]);
          snprintf(t, sizeof t, "the traveller is having the lab choose things about their baby (its looks, its nature); say you're uneasy about it, by your nature.");
          m.friendship = std::max(0, m.friendship - 2);
        } else {
          snprintf(w, sizeof w, "%s", tr == kTraitCurious ? "The lab's choosing your baby's eyes? How does it work? Can they do it for puppies? Tell me everything!"
                                    : tr == kTraitJoker ? "Heard you ordered your baby from the lab with extra cheerful on top. Ha! I'll have what they're having."
                                                        : "A baby on the way - and the lab helping it along, I hear. Whatever they look like, they'll be loved.");
          snprintf(t, sizeof t, "the traveller is having the lab choose things about their baby; say what you think, warmly, by your nature.");
        }
        s = {w, t, {"baby"}, -1};
        s.never = {"we're having", "we're expecting", "our baby", "i'm expecting"};
        return true;
      }
      if (e.a == kYou) {  // (yours alone, with the lab's help)
        snprintf(w, sizeof w, "A baby of your very own, I hear - with the lab's help! Good for you. Every child needs someone who wants them that much.");
        snprintf(t, sizeof t, "the traveller is having a baby on their own, with the lab's help; congratulate them warmly.");
        s = {w, t, {"baby"}, -1};
        s.never = {"we're having", "we're expecting", "our baby", "i'm expecting"};
        return true;
      }
      if (e.b == kYou) { snprintf(w, sizeof w, "A baby on the way, I hear! You and %s will make wonderful parents.", c.names[size_t(e.a)]);
                         snprintf(t, sizeof t, "the traveller and %s are expecting a baby; congratulate them warmly.", c.names[size_t(e.a)]); }
      else { snprintf(w, sizeof w, "Did you hear? %s and %s are expecting a baby! The whole village is knitting.", c.names[size_t(e.a)], c.names[size_t(e.b)]);
             snprintf(t, sizeof t, "%s and %s are expecting a baby; share the happy news.", c.names[size_t(e.a)], c.names[size_t(e.b)]); }
      s = {w, t, {"baby", c.names[size_t(e.a)]}, -1};
      if (e.b != kYou) s.must.push_back(c.names[size_t(e.b)]);  // (the parents, by name: the model mixed them up)
      s.never = {"we're having", "we're expecting", "we are expecting", "we're going to have", "our baby", "i'm expecting", "i am expecting", "grandparent"};  // (nor made it their own)
      return true;
    }
    for (size_t k = children.size(); k-- > 0;) {
      const Child &ch = children[k];
      if (ch.island || parentOf(ch, i) || kidAge(c, int(k)) >= 1.f || m.kidBorn >= int(k) + 1) continue;
      m.kidBorn = int(k) + 1;
      const char *pa = ch.pa >= 0 && size_t(ch.pa) < c.names.size() ? c.names[size_t(ch.pa)] : "";
      if (ch.pb == kYou) { snprintf(w, sizeof w, "Congratulations! Little %s has your eyes, I'd say. Or %s's. Both!", ch.name.c_str(), pa);
                           snprintf(t, sizeof t, "the traveller and %s have a new baby, %s; congratulate them.", pa, ch.name.c_str()); }
      else { snprintf(w, sizeof w, "Have you seen %s's baby? %s, they've called the little one. Tiny as a loaf!", pa, ch.name.c_str());
             snprintf(t, sizeof t, "%s has a new baby called %s; tell the traveller, charmed.", pa, ch.name.c_str()); }
      s = {w, t, {ch.name}, -1};
      return true;
    }
    return false;
  }
  // A child talking: their own sort of greeting (in greetingLine; 13 and up talk as anyone)
  bool kidLine(const VillageCtx &c, int i, TalkSpecial &s, int line = 0) {
    const int k = childOf(i);
    if (k < 0 || size_t(i) >= mem.size()) return false;
    const Child &ch = children[size_t(k)];
    const float age = kidAge(c, k);
    if (age >= 13.f && age < 18.f && yours(ch) && line == 0) {  // your teen: moods, a crush, a calling
      const uint32_t th = talkHash(uint32_t(c.day) * 577u + uint32_t(i) * 13u);
      std::string l;
      if (heartbroken(c, k)) l = "I don't want to talk about it. ...Okay, maybe later.";
      else if (teenMoody(c, k)) { static const char *kSulk[] = {"Ugh. What.", "I'm fine. Can you not?", "Do you have to talk to me here? People can SEE."}; l = kSulk[th % 3u]; }
      else if (ch.crushState == kCrushTogether && size_t(ch.crush) < c.names.size() && (th & 1u)) l = std::string("Don't make it weird, but ") + c.names[size_t(ch.crush)] + " and I are going down to the lake later. Just as friends. ...Not as friends.";
      else if (ch.crushState == kCrushOn && (th & 1u)) l = "Nothing's going on. Why? Has someone said something? ...Never mind.";
      else if (const int q = calling(c, k); q >= 0 && (th & 2u)) l = std::string("I've decided. I'm going to be ") + callingName(q, ch.woman) + ". You taught me, so it's your fault.";
      else if (!(th & 4u)) return false;  // (half the time: an ordinary hello)
      else { static const char *kTeen[] = {"Hey. ...Thanks for yesterday, I guess.", "Can I stay out late tonight? Everyone else is.", "I'm not hungry. ...What's for supper?"}; l = kTeen[th % 3u]; }
      s = {l, "", {}, -1}; s.writtenOnly = true;
      return true;
    }
    if (age >= 13.f) return false;
    const uint32_t h = talkHash(uint32_t(c.day) * 389u + uint32_t(i) * 31u) + uint32_t(line) * 0x11u;  // (each line of a talk the next one)
    const char *par = ch.pa >= 0 && size_t(ch.pa) < c.names.size() ? c.names[size_t(ch.pa)] : ch.pb >= 0 && size_t(ch.pb) < c.names.size() ? c.names[size_t(ch.pb)] : "";
    char w[200];
    if (yours(ch) && line == 0) {  // yours: what they got up to, or what you taught them
      if (const int mis = mischief(c, k); mis >= 0 && (h & 1u)) { s = {kKidMischief[mis][1], "", {}, -1}; s.writtenOnly = true; return true; }
      int best = -1;
      for (int q = 0; q < kKidSkills; ++q) if (ch.skill[q] >= 2 && (best < 0 || ch.skill[q] > ch.skill[best])) best = q;
      static const char *kProud[kKidSkills] = {"Can we go fishing again? I'll catch a bigger one this time!", "I made toast all by myself this morning! ...It was a bit black.",
                                               "My beans are taller than yesterday. I measured!", "Watch - I can make sparks now! ...Nearly."};
      if (best >= 0 && (h & 6u) == 2u) { s = {kProud[best], "", {}, -1}; s.writtenOnly = true; return true; }
    }
    if (age < 4.f) {
      static const char *kTot[] = {"Hi! Hi hi hi!", "Look! A birdie!", "Up! Up!", "...Hello.", "Doggy? Where doggy?"};
      if (ch.pb == kYou && line == 0 && (h & 0x20u)) snprintf(w, sizeof w, "%s", "Hug! Hug!");
      else snprintf(w, sizeof w, "%s", kTot[(h >> 4) % 5u]);
      s = {w, "", {}, -1};
    } else {
      static const char *kKid[] = {"Hello! Do you want to see how fast I can run?", "I nearly caught a frog by the water. Nearly!",
                                   "{P} says I can stay out till the lamps come on.", "Where did you come from? Is it far? Is it farther than the mountain?",
                                   "When I'm big I'm going to be a fisher. Or a baker. Or both!", "Can you whistle? I'm learning. Listen... pfff!"};
      static const char *kYours[] = {"Hello! I helped {P} make breakfast. Mostly I ate it.", "Can we go see the boats today? Please?",
                                     "I found a shiny stone! It's for you. ...Can I have it back?"};
      std::string l = ch.pb == kYou && (h & 0x20u) ? kYours[(h >> 4) % 3u] : kKid[(h >> 4) % 6u];
      const size_t at = l.find("{P}");
      if (at != std::string::npos) l.replace(at, 3, par);
      snprintf(w, sizeof w, "%s", l.c_str());
      s = {w, "", {}, -1};
    }
    s.writtenOnly = true;
    return true;
  }
  // Your own: START A FAMILY with your partner (married, a home); 0 yes, 1 not yet, 2 can't now
  int familyCan(const VillageCtx &c, int i) const {
    if (i != sweet || sweetStage != kMarried) return 2;
    if (!canExpect(c, i, kYou)) return 2;
    if (familyNo >= 0 && c.day - familyNo < kSeasonDays) return 1;
    return 0;
  }
  int familyAct(const VillageCtx &c, int i, SocialResult &r, bool invited) {
    r = SocialResult{};
    if (c.spiritOf(i) >= 0) {  // (a spirit: not as you'd have one)
      r.res = 2; r.npcExpr = kExprShy; r.npcGest = kGestShrug;
      r.line = "A child? Oh, love... spirits aren't born that way. But the wood is full of little ones who need looking after - and so are you.";
      return 2;
    }
    const int can = familyCan(c, i);
    if (can == 2 || (can == 1 && !invited)) {
      r.res = 2; r.npcExpr = kExprShy; r.npcGest = kGestShrug;
      r.line = can == 1 ? "Let's not rush it. Ask me again another day." : "A family? Oh... not just now, love. Not like this.";
      return 2;
    }
    NpcMemory &m = mem[size_t(i)];
    const uint32_t h = talkHash(c.seed * 0x3C6EF372u + uint32_t(c.day) * 911u + uint32_t(m.socialN++));
    const bool yes = invited || (h & 0xffu) < (m.friendship >= 90 ? 220u : 150u);
    if (!yes) {
      familyNo = c.day; r.res = 1; r.npcExpr = kExprShy; r.npcGest = kGestShrug;
      r.line = "I do want that... just not yet. Give me a little while?";
      return 1;
    }
    expecting.push_back({i, kYou, c.day, c.day + expectDays(c, i, kYou)});
    r.res = 0; r.npcExpr = kExprLaugh; r.npcGest = kGestHug; r.playerGest = kGestHug; r.playerExpr = kExprHappy;
    addLift(i, float(c.day) * 24.f + c.hour, 40, kMoodElated);
    m.kidHeard = expecting.back().due + 1;  // (no need to tell you)
    r.line = invited ? "Really? Oh, love. A little one of our own!" : "Yes! Oh, yes. A little one of our own - I've hoped you'd ask.";
    return 0;
  }
  // Your partner brings it up (propose): -1 not today
  int familyInvite(const VillageCtx &c, int i, std::string &line) const {
    if (familyCan(c, i) != 0 || size_t(i) >= mem.size() || mem[size_t(i)].friendship < 90 || c.day - sweetDay < 3) return -1;
    const uint32_t h = talkHash(c.seed * 0x1D8E4E27u + uint32_t(c.day) * 131u);
    if (h & 3u) return -1;
    line = "Can I ask you something? I've been wondering... would you like a little one? Our own?";
    return kSocFamily;
  }
  std::string familyDeclined(const VillageCtx &c, int i) {
    familyNo = c.day;
    addLift(i, float(c.day) * 24.f + c.hour, -6, kMoodSad);
    return "All right. There's no hurry. I'm happy as we are, truly.";
  }

  // ---- villagers' own love lives (relationships round 2, stage 2) ----
  // A love triangle among them: a courts b, and r is sweet on a too (since day); two of them both sweet on you
  // (youA, youB, since youDay); your ex asking to try again (the day; once a parting)
  struct Triangle { int a = -1, b = -1, r = -1, day = 0; };
  std::vector<Triangle> triangles;
  int youA = -1, youB = -1, youDay = -1;
  // Who's in a triangle with i (as the one wanted, the partner or the rival): its index, -1 none
  int triangleOf(int i) const { for (size_t k = 0; k < triangles.size(); ++k) if (triangles[k].a == i || triangles[k].b == i || triangles[k].r == i) return int(k); return -1; }
  // heartbreak: villager i lost their sweetheart (to whom: by, -1 nobody) on day; they'll speak of it once
  void heartbreak(const VillageCtx &c, int i, int by) {
    if (size_t(i) >= mem.size()) return;
    NpcMemory &m = mem[size_t(i)];
    m.heartDay = c.day; m.heartBy = by; m.heartSaid = 0;
    addLift(i, float(c.day) * 24.f + 7.f, -25, kMoodSad);
  }
  // One couple's date by their village's fire this evening (from kCoupleDateFrom; none on wedding days): false none
  bool coupleDate(const VillageCtx &c, int g, int &a, int &b) const {
    a = b = -1;
    const uint32_t h = talkHash(c.seed * 0x45D9F3Bu + uint32_t(c.day) * 131u + uint32_t(g) * 17u);
    if (h % 3u == 0u) return false;  // (not every evening)
    std::vector<int> can;
    for (size_t k = 0; k < couples.size(); ++k) {
      const Couple &e = couples[k];
      if (e.wedDay == c.day || c.groupOf(e.a) != g || passed(e.a) || passed(e.b) || atOdds(e.a, e.b)) continue;
      if (match.stage > 0 && match.stage < 6 && (e.a == match.a || e.b == match.a || e.a == match.b || e.b == match.b)) continue;
      can.push_back(int(k));
    }
    if (can.empty()) return false;
    const Couple &e = couples[size_t(can[(h >> 4) % uint32_t(can.size())])];
    a = e.a; b = e.b;
    return true;
  }
  // Each morning: triangles start, sour and settle; two of them sweet on you; heartbreak when that's over
  void lovesNewDay(const VillageCtx &c) {
    const int n = int(c.names.size());
    bool settled = false;
    // settling the triangles: after a few days, the one wanted chooses
    for (size_t k = triangles.size(); k-- > 0;) {
      Triangle t = triangles[k];
      const int pk = [&] { for (size_t q = 0; q < couples.size(); ++q) if ((couples[q].a == t.a && couples[q].b == t.b) || (couples[q].a == t.b && couples[q].b == t.a)) return int(q); return -1; }();
      if (pk < 0 || passed(t.a) || passed(t.b) || passed(t.r) || partnerOf(c, t.r) >= 0) { triangles.erase(triangles.begin() + long(k)); continue; }
      relAdd(c, t.r, t.b, -2);  // (no love lost between those two)
      const uint32_t h = talkHash(c.seed * 0x7FEB352Du + uint32_t(c.day) * 59u + uint32_t(t.a) * 31u + uint32_t(t.r));
      if (c.day - t.day < 4 || (c.day - t.day < 7 && h % 3u)) continue;
      const int stay = rel(c, t.a, t.b) + int(h >> 8 & 15u), go = rel(c, t.a, t.r) + int(h >> 12 & 15u) + (couples[size_t(pk)].stage == kCourting ? 0 : -30);
      triangles.erase(triangles.begin() + long(k));
      settled = true;
      if (go > stay) {  // a leaves b for r
        couples.erase(couples.begin() + pk);
        heartbreak(c, t.b, t.r);
        if (canCourt(c, t.a, t.r)) startCourting(c, t.a, t.r, c.day);
        addGossip(kGossipLeftFor, t.a, t.b, c.day, t.r);
      } else {  // a stays with b; r's heart is broken
        relAdd(c, t.a, t.b, 8);
        heartbreak(c, t.r, t.b);
        addGossip(kGossipStayed, t.a, t.b, c.day, t.r);
      }
    }
    // a new triangle now and then: someone single and fond of one of a courting couple
    if (!settled && triangles.size() < 2 && talkHash(c.seed * 0x2F0F3E3u + uint32_t(c.day) * 97u) % 5u == 0u)
      for (const Couple &e : couples) {
        if (e.stage != kCourting) continue;
        bool done = false;
        for (int s = 0; s < 2 && !done; ++s) {
          const int a = s ? e.b : e.a, b = s ? e.a : e.b;
          if (triangleOf(a) >= 0 || triangleOf(b) >= 0) continue;
          int best = -1, br = kRelFriend + 10;
          for (int r = 0; r < n; ++r) {
            if (r == a || r == b || r == sweet || passed(r) || c.groupOf(r) != c.groupOf(a) || c.spiritOf(r) >= 0 || ageOf(c, r) < 20.f || partnerOf(c, r) >= 0 || triangleOf(r) >= 0) continue;
            if (size_t(r) < mem.size() && mem[size_t(r)].heartDay >= 0 && c.day - mem[size_t(r)].heartDay < kSeasonDays) continue;  // (still mending)
            if (heartOf(c, r) == kHeartFriends || std::fabs(ageOf(c, r) - ageOf(c, a)) > 15.f || (c.fam && c.fam->blood(a, r))) continue;
            if (rel(c, r, a) > br) { br = rel(c, r, a); best = r; }
          }
          if (best >= 0) { triangles.push_back({a, b, best, c.day}); relAdd(c, best, b, -10); addGossip(kGossipTriangle, a, b, c.day, best); done = true; }
        }
        if (done) break;
      }
    // two of them sweet on you (you single): they each let it show; choose one and the other's heart breaks
    if (youA >= 0) {
      const bool over = sweet >= 0 || c.day - youDay > 2 * kSeasonDays || passed(youA) || passed(youB);
      if (over) {
        for (int w : {youA, youB})
          if (!passed(w) && w != sweet && size_t(w) < mem.size()) {
            if (sweet >= 0) { heartbreak(c, w, sweet); mem[size_t(w)].friendship = std::max(0, mem[size_t(w)].friendship - 5); }
          }
        youA = youB = -1;
      }
    } else if (sweet < 0 && talkHash(c.seed * 0x1E35A7BDu + uint32_t(c.day) * 13u) % 4u == 0u) {
      int a = -1, b = -1;
      for (int i = 0; i < n && i < int(mem.size()); ++i) {
        if (!canCourtYou(c, i) || heartOf(c, i) == kHeartFriends || mem[size_t(i)].friendship < kSweetAsk - 10 || triangleOf(i) >= 0) continue;
        if (a < 0 || mem[size_t(i)].friendship > mem[size_t(a)].friendship) { b = a; a = i; }
        else if (b < 0 || mem[size_t(i)].friendship > mem[size_t(b)].friendship) b = i;
      }
      if (a >= 0 && b >= 0) { youA = a; youB = b; youDay = c.day; mem[size_t(a)].youSaid = mem[size_t(b)].youSaid = 0; }
    }
  }
  // Their first words today about love: their heartbreak; their rival for you
  bool lovesLine(const VillageCtx &c, int i, TalkSpecial &s) {
    NpcMemory &m = mem[size_t(i)];
    char w[240], t[280];
    if (m.heartDay >= 0 && !m.heartSaid && c.day - m.heartDay <= 3 && level(i) >= 1) {
      m.heartSaid = 1;
      const char *by = m.heartBy >= 0 && size_t(m.heartBy) < c.names.size() ? c.names[size_t(m.heartBy)] : nullptr;
      if (by && m.heartBy == sweet) snprintf(w, sizeof w, "So it's %s, then. ...I hope they know how lucky they are. I'll be all right. Eventually.", by);
      else if (by) snprintf(w, sizeof w, "You'll have heard, I expect. It's %s now. ...I'm fine. I'm not fine. Don't look at me like that.", by);
      else snprintf(w, sizeof w, "We're not courting any more. ...I'm all right. Some days.");
      snprintf(t, sizeof t, "your heart was broken (%s); tell the traveller, trying to be brave.", by ? by : "a parting");
      s = {w, t, {}, -1}; s.writtenOnly = true;
      return true;
    }
    if ((i == youA || i == youB) && !m.youSaid && sweet < 0) {
      m.youSaid = 1;
      const int o = i == youA ? youB : youA;
      snprintf(w, sizeof w, "I saw you with %s the other day. You two seemed... close. Not that it's any of my business. ...Is it?", c.names[size_t(o)]);
      snprintf(t, sizeof t, "you're sweet on the traveller, and so is %s; let it show, a little jealous and hopeful.", c.names[size_t(o)]);
      s = {w, t, {}, -1}; s.writtenOnly = true;
      return true;
    }
    return false;
  }

  // ---- deeper romance (relationships round 2, stage 1) ----
  // What your sweetheart calls you once you've said you love each other (by their nature)
  static const char *petName(const VillageCtx &c, int i) {
    static const char *kPet[10] = {"sunshine", "trouble", "dear", "my heart", "starlight", "love", "sweetheart", "honeybun", "dearest", "darling"};
    return kPet[std::clamp(c.traitOf(i) % 10, 0, 9)];
  }
  bool loveReady(const VillageCtx &c, int i) const {  // ready to hear (or say) "I love you": by their heart
    if (sweet != i || size_t(i) >= mem.size()) return false;
    if (sweetStage != kCourting) return true;
    const int hk = heartOf(c, i);
    const int f = hk == kHeartBold ? 70 : hk == kHeartSlow ? 92 : 85, d = hk == kHeartBold ? 2 : hk == kHeartSlow ? 9 : 5;
    return mem[size_t(i)].friendship >= f && c.day - sweetDay >= d;
  }
  bool honeymoon(int day) const { return sweet >= 0 && sweetStage == kMarried && day - sweetDay < kHoneymoonDays; }
  // can you: 0 yes; 9 not your sweetheart; 6 upset with you; 24 you've written today; 28 give them time (said too soon);
  // 25 not married; 26 not wed a year; 27 renewed this last year; 13 not by a fire
  int loveCan(const VillageCtx &c, int i, int act) const {
    if (sweet != i || size_t(i) >= mem.size()) return 9;
    if (upset(i)) return 6;
    if (act == kSocLoveYou) return loveSaid < 0 && loveTooSoon >= 0 && c.day - loveTooSoon < 3 ? 28 : 0;
    if (act == kSocLoveNote) return noteDay == c.day ? 24 : 0;
    if (sweetStage != kMarried) return 25;
    if (marriedYears(c.day) < 1) return 26;
    if (vowsDay >= 0 && c.day - vowsDay < kYearDays) return 27;
    return c.byFire ? 0 : 13;
  }
  int loveAct(const VillageCtx &c, int i, int act, SocialResult &r) {
    NpcMemory &m = mem[size_t(i)];
    const float now = float(c.day) * 24.f + c.hour;
    const char *pet = petName(c, i);
    char w[240];
    if (const int why = loveCan(c, i, act)) {
      r.res = 2; r.npcExpr = kExprNeutral; r.npcGest = kGestShrug;
      r.line = why == 9 ? "...I think you've got me mixed up with someone." : why == 6 ? "Not now. Not after that."
             : why == 24 ? "Another note? You've written me one today already! Save some words for tomorrow."
             : why == 28 ? "Give me a little time. Please. I'm not going anywhere."
             : why == 25 ? "Renew our vows? We'd have to make them first!" : why == 26 ? "Renew them already? We've not been wed a year yet!"
             : why == 27 ? "We renewed them this year! Once a year's plenty - I remember every word." : "Somewhere special, by a fire - not just anywhere.";
      return 2;
    }
    const bool first = m.socialTimes[act] == 0;
    ++m.socialTimes[act];
    if (act == kSocLoveYou) {
      if (loveSaid < 0) {
        if (!loveReady(c, i)) {
          loveTooSoon = c.day;
          m.friendship = std::max(0, m.friendship - 2); addLift(i, now, -4, kMoodContent);
          r.res = 1; r.npcExpr = kExprShy; r.npcGest = kGestShrug;
          r.line = heartOf(c, i) == kHeartSlow ? "Oh! I... that's - I'm not there yet. I'm sorry. Give me time?" : "Already? I - I like you so much. But give me a little longer, will you?";
          return 1;
        }
        loveSaid = c.day; loveSaidBy = 1;
        m.friendship = std::min(100, m.friendship + 6); addLift(i, now, 30, kMoodElated); remember(i, kMemLove, c.day);
        static const char *kBack[] = {"I love you too. I have for ages - I just didn't dare say it first.", "You do? ...I love you too. Say it again?",
                                      "Oh, thank goodness. I love you too. I've been bursting to tell you."};
        r.line = kBack[talkHash(uint32_t(c.day) + uint32_t(i)) % 3u];
        r.npcExpr = kExprLaugh; r.npcGest = kGestHug; r.playerGest = kGestHug;
        r.toast = std::string("YOU SAID I LOVE YOU - AND ") + c.names[size_t(i)] + " SAID IT BACK";
        return 0;
      }
      if (first) m.friendship = std::min(100, m.friendship + 1);
      addLift(i, now, 8, kMoodHappy);
      snprintf(w, sizeof w, first ? "And I love you, %s. Every day a little more." : "I know, %s. I love you too. You'll wear the words out!", pet);
      r.line = w; r.npcExpr = kExprHappy; r.npcGest = kGestHug; r.playerGest = kGestHug;
      return 0;
    }
    if (act == kSocLoveNote) {
      noteDay = c.day; replyDue = c.day + 1;
      m.friendship = std::min(100, m.friendship + 2); addLift(i, now, 12, kMoodHappy);
      r.line = heartOf(c, i) == kHeartBold ? "A note? For me? ...I'm reading it right now. Oh. OH. I'll write back - tonight." : "A note? For me? I'll read it later. Alone. ...Thank you.";
      r.npcExpr = kExprShy; r.npcGest = kGestNod;
      r.toast = std::string("YOU SLIPPED ") + c.names[size_t(i)] + " A LOVE NOTE - EXPECT A REPLY";
      return 0;
    }
    // renewing your vows by the fire
    vowsDay = c.day;
    m.friendship = std::min(100, m.friendship + 8); addLift(i, now, 35, kMoodElated); remember(i, kMemVows, c.day);
    snprintf(w, sizeof w, "I'd marry you all over again, %s. And again after that. ...Everyone's watching, aren't they? Let them.", pet);
    r.line = w; r.npcExpr = kExprLaugh; r.npcGest = kGestHug; r.playerGest = kGestHug;
    r.toast = std::string("YOU RENEWED YOUR VOWS WITH ") + c.names[size_t(i)] + " BY THE FIRE";
    return 0;
  }
  // A love letter from your sweetheart (a reply, or out of the blue): its words
  std::string loveLetter(const VillageCtx &c, int i, bool reply) const {
    const int tr = c.traitOf(i) % 10;
    const bool said = loveSaid >= 0;
    const char *pet = said ? petName(c, i) : "you";
    static const char *kBody[10] = {"Every day with you is a sunny one, even the rainy ones. ESPECIALLY the rainy ones.",
                                    "I'm no good at this. You make me less grumpy. There. Don't tell anyone.",
                                    "I've written this four times. I get tongue-tied when I see you, so I'm writing instead: I think about you all the time.",
                                    "I keep wondering what you're doing, right now, this minute. Is that strange? I don't care if it is.",
                                    "Last night I dreamed we were sailing across the lake under the stars, and you were laughing. I didn't want to wake up.",
                                    "I've cleared a shelf for your things, in case. No hurry. Just in case.",
                                    "You make the whole island feel like home. I hope I do the same for you.",
                                    "Roses are red, the lake is quite blue, I'm terrible at poems, but I'm good with you.",
                                    "I've lived long enough to know a good thing when I see it. You are a very good thing.",
                                    "Are you eating properly? Sleeping? I worry. That's how you know I care. (I care a lot.)"};
    char w[420];
    if (said) snprintf(w, sizeof w, "Dearest %s, %s %s All my love.", pet, reply ? "your note made my whole day." : "I just wanted to write to you.", kBody[tr]);
    else snprintf(w, sizeof w, "%s %s Yours, warmly.", reply ? "Your note made my whole day." : "I just wanted to write to you.", kBody[tr]);
    return w;
  }
  // Each morning: their reply to your note, a surprise now and then
  void loveNewDay(const VillageCtx &c) {
    if (sweet < 0 || size_t(sweet) >= mem.size() || passed(sweet)) { replyDue = -1; return; }
    const int i = sweet;
    if (loveSaid < 0 && sweetStage != kCourting) { loveSaid = sweetDay; loveSaidBy = 1; }  // (engaged or wed: it's been said, if never in words here)
    auto letter = [&](bool reply) {
      letters.push_back({i, c.day, loveLetter(c, i, reply)});
      if (letters.size() > 12) letters.erase(letters.begin());
      lifeNews.push_back(std::string("A LETTER FROM ") + c.names[size_t(i)] + " - READ IT IN THE VILLAGER BOOK (TAB)");
    };
    if (replyDue >= 0 && c.day >= replyDue) { replyDue = -1; letter(true); gestureDay = c.day; return; }
    if (mem[size_t(i)].friendship < 80 || upset(i) || ailDay >= 0 || (gestureDay >= 0 && c.day - gestureDay < 3)) return;
    const uint32_t h = talkHash(c.seed * 0x0BADC0DEu + uint32_t(c.day) * 37u);
    if (h % 3u) return;
    gestureDay = c.day;
    const char *nm = c.names[size_t(i)];
    switch ((h >> 4) % (sweetStage == kMarried ? 3u : 2u)) {
      case 0:
        if (bag.size() > size_t(kItemFlowers) && bag[size_t(kItemFlowers)] < bagMax()) { ++bag[size_t(kItemFlowers)]; lifeNews.push_back(std::string(nm) + " LEFT WILDFLOWERS AT YOUR DOOR - THEY'RE IN YOUR BAG"); }
        break;
      case 1: letter(false); break;
      default: {
        const int it = dishItem(int((h >> 8) % uint32_t(kDishBase)));
        if (size_t(it) < bag.size() && bag[size_t(it)] < bagMax()) { ++bag[size_t(it)]; lifeNews.push_back(std::string(nm) + " MADE YOU BREAKFAST - A " + kErrandItems[it][0] + " IN YOUR BAG"); }
      }
    }
  }
  // Their first words today: saying it first, when they're ready; the honeymoon; a pet name
  bool loveLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (sweet != i || size_t(i) >= mem.size() || upset(i)) return false;
    char w[240];
    if (loveSaid < 0 && sweetStage == kCourting && loveReady(c, i) && talkHash(c.seed + uint32_t(c.day) * 71u) % 3u == 0u) {
      loveSaid = c.day; loveSaidBy = 2; remember(i, kMemLove, c.day);
      s = {"Can I tell you something? I've been working up to it for days. ...I love you. There. I've said it. You don't have to say anything.",
           "you tell the traveller, your sweetheart, that you love them, for the first time; nervous and brave.", {"love"}, -1};
      s.writtenOnly = true;
      lifeNews.push_back(std::string(c.names[size_t(i)]) + " SAID I LOVE YOU");
      return true;
    }
    if (honeymoon(c.day) && honeyTold != c.day) {
      honeyTold = c.day;
      snprintf(w, sizeof w, "Our honeymoon, %s! Let's not do one sensible thing all day.", loveSaid >= 0 ? petName(c, i) : "love");
      s = {w, "you're on honeymoon with the traveller, newly married; greet them giddy and playful.", {}, -1};
      s.writtenOnly = true;
      return true;
    }
    return false;
  }

  // ---- new kinds of bond (relations and actions, stage 3) ----
  // Your skill in a trade (kJob): 0 none, 1 apprentice, 2 skilled, 3 master (lessons from your teacher in it)
  int tradeSkill(int jb) const { const int l = jb > 0 && jb < kJobKinds ? lessons[jb] : 0; return l >= kLessonsFor[3] ? 3 : l >= kLessonsFor[2] ? 2 : l >= kLessonsFor[1] ? 1 : 0; }
  // a little extra from your skill now and then (a quarter of the time per level; the master: three in four)
  bool tradeBonus(int jb) { return tradeSkill(jb) > 0 && talkHash(0x51ED270Bu + uint32_t(++skillRolls) * 2654435761u) % 4u < uint32_t(tradeSkill(jb)); }
  // can you: 0 yes; 1 not friends enough; 7 a spirit; 8 too young; 9 your sweetheart (best friends); 17 a best friend already
  // (someone else); 18 already your best friend; 19 no trade to teach; 20 already your teacher; 21 a teacher in that trade
  // already; 3 no home of your own; 22 they've a home of their own with family; 23 a housemate already
  int bondCan(const VillageCtx &c, int i, int act) const {
    if (size_t(i) >= mem.size()) return 1;
    if (c.spiritOf(i) >= 0) return 7;
    const int lv = level(i);
    if (act == kSocBestAsk) {
      if (bestFriend == i) return 18;
      if (sweet == i) return 9;
      if (bestFriend >= 0) return 17;
      return lv < 3 ? 1 : 0;
    }
    if (act == kSocMentor) {
      const int jb = job(i);
      if (jb == kJobNone) return 19;
      if (mentor[jb] == i) return tradeSkill(jb) >= 3 ? 20 : 20;
      if (mentor[jb] >= 0 && !passed(mentor[jb])) return 21;
      return lv < 2 ? 1 : 0;
    }
    if (act == kSocMoveIn) {
      if (housemate == i) return 0;  // (asking them to move out)
      if (!homeOwned()) return 3;
      if (ageOf(c, i) < 18.f) return 8;
      if (housemate >= 0) return 23;
      if (sweet == i || partnerOf(c, i) >= 0) return 22;
      for (const Child &ch : children) if (parentOf(ch, i) && childAgeAt(ch, c.day, c.hour) < 18.f) return 22;
      return lv < 3 ? 1 : 0;
    }
    return 1;
  }
  static const char *bondWhyNot(int w) {
    switch (w) {
      case 7: return "I'm a spirit, friend. I'll be here when you need me - but that's not for me.";
      case 8: return "I'm a bit young for that, aren't I?";
      case 9: return "Best friends? I should hope I'm more than that!";
      case 17: return "But you've a best friend already. ...I'm not jealous. Much.";
      case 18: return "We're best friends already, you daft thing!";
      case 19: return "Teach you? I've no trade to teach - I just potter about.";
      case 20: return "I'm teaching you already! Lend me a hand at work, and you'll learn.";
      case 21: return "You've a teacher in this already. I wouldn't tread on their toes.";
      case 3: return "Share your home? You'd need one first!";
      case 22: return "I've my own home and family to think of. But thank you.";
      case 23: return "You've someone sharing with you already, haven't you?";
      default: return "I don't think we know each other well enough for that yet.";
    }
  }
  int bondAct(const VillageCtx &c, int i, int act, SocialResult &r) {
    NpcMemory &m = mem[size_t(i)];
    const float now = float(c.day) * 24.f + c.hour;
    const int tr = c.traitOf(i) % 10;
    if (const int w = bondCan(c, i, act)) { r.res = 2; r.line = bondWhyNot(w); r.npcExpr = kExprNeutral; r.npcGest = kGestShrug; return 2; }
    const uint32_t h = talkHash(c.seed * 0x7F4A7C15u + uint32_t(c.day) * 131u + uint32_t(i) * 7u + uint32_t(act));
    char w[220];
    if (act == kSocBestAsk) {
      const bool yes = m.friendship >= 90 || (h % 100u) < uint32_t(40 + (tr == kTraitWarm || tr == kTraitCheerful ? 30 : 0));
      if (yes) {
        bestFriend = i; bestDay = c.day; m.bestAsked = c.day;
        m.friendship = std::min(100, m.friendship + 5); addLift(i, now, 25, kMoodElated); remember(i, kMemBest, c.day);
        r.line = young(c, i) ? "Best friends? Yes! Forever and ever. Pinky promise." : "Best friends? I thought you'd never ask. Yes - of course, yes!";
        r.npcExpr = kExprLaugh; r.npcGest = kGestHug; r.playerGest = kGestHug;
        r.toast = std::string(c.names[size_t(i)]) + " IS YOUR BEST FRIEND";
        return 0;
      }
      addLift(i, now, -3, kMoodContent);
      r.res = 1; r.line = "Best friends? ...Ask me again when we've been through a bit more together, eh?";
      r.npcExpr = kExprShy; r.npcGest = kGestShrug;
      return 1;
    }
    if (act == kSocMentor) {
      const int jb = job(i);
      const bool keen = tr == kTraitPractical || tr == kTraitWise || tr == kTraitWarm || tr == kTraitCheerful;
      const bool yes = keen || m.friendship >= 70 || (h % 100u) < 50u;
      static const char *kTrade[kJobKinds] = {"", "fishing", "farming", "woodcutting", "keeping the green"};
      if (yes) {
        mentor[jb] = i;
        m.friendship = std::min(100, m.friendship + 3); addLift(i, now, 15, kMoodHappy);
        snprintf(w, sizeof w, "Teach you %s? Gladly! Lend me a hand at work and you'll pick it up - a lesson each day you do.", kTrade[jb]);
        r.line = w; r.npcExpr = kExprHappy; r.npcGest = kGestNod;
        r.toast = std::string(c.names[size_t(i)]) + " WILL TEACH YOU " + kTrade[jb] + " - LEND A HAND AT THEIR WORK";
        return 0;
      }
      r.res = 1; r.line = "Teach you? Oh, I'm no teacher. I'd only muddle you. Ask someone else.";
      r.npcExpr = kExprShy; r.npcGest = kGestShrug;
      return 1;
    }
    // sharing your home (or asking them to move out)
    if (housemate == i) {
      housemate = -1;
      m.friendship = std::max(0, m.friendship - 5); addLift(i, now, -12, kMoodSad);
      r.line = "Oh. I see. ...I'll pack my things. It was nice, while it lasted.";
      r.npcExpr = kExprSad; r.npcGest = kGestShrug;
      r.toast = std::string(c.names[size_t(i)]) + " IS MOVING BACK HOME";
      return 0;
    }
    const bool yes = m.friendship >= 85 || (h % 100u) < uint32_t(tr == kTraitShy || tr == kTraitGrumpy ? 25 : 55);
    if (yes) {
      housemate = i; housemateDay = c.day;
      m.friendship = std::min(100, m.friendship + 4); addLift(i, now, 20, kMoodHappy);
      r.line = "Share your home? Really? Oh, I'd love that. I'll bring my things over today. Bagsy the side by the window!";
      r.npcExpr = kExprLaugh; r.npcGest = kGestCheer;
      r.toast = std::string(c.names[size_t(i)]) + " IS MOVING IN WITH YOU";
      return 0;
    }
    r.res = 1; r.line = "That's kind... but I like my own four walls. Let's stay friends who visit, eh?";
    r.npcExpr = kExprShy; r.npcGest = kGestShrug;
    return 1;
  }
  // A lesson from your teacher, after a hand at their work (lendDone): a word about it, "" if they aren't your teacher
  std::string lessonDone(const VillageCtx &c, int i) {
    const int jb = job(i);
    if (jb <= 0 || jb >= kJobKinds || mentor[jb] != i || lessons[jb] >= kLessonsFor[3]) return "";
    const int was = tradeSkill(jb);
    ++lessons[jb];
    const int now = tradeSkill(jb);
    static const char *kTrade[kJobKinds] = {"", "FISHER", "FARMER", "WOODCUTTER", "KEEPER OF THE GREEN"};
    if (now > was) {
      lifeNews.push_back(std::string(now == 3 ? "YOU'RE A MASTER " : now == 2 ? "YOU'RE A SKILLED " : "YOU'RE AN APPRENTICE ") + kTrade[jb] + " NOW - " +
                         (jb == kJobFisher ? "MORE FISH ON THE LINE" : jb == kJobFarmer ? "BIGGER HARVESTS FROM YOUR GARDEN" : jb == kJobWoodcutter ? "MORE FIREWOOD FROM THE DEADWOOD" : "MORE FROM WHAT YOU GATHER"));
      if (now == 3) { remember(i, kMemLend, c.day, jb); return " There - nothing more I can teach you. You're a master now. I'm proud of you."; }
      return now == 2 ? " You've got the knack of it now! Keep at it." : " That's your first lessons done - you're my apprentice now.";
    }
    return " That's another lesson learned.";
  }
  // Each morning: what bonds do (stage 3): your housemate's chores, your best friend's present now and then,
  // bonds that end; a godchild who walks knows you
  void bondNewDay(const VillageCtx &c) {
    if (housemate >= 0) {
      const int hm = housemate;
      if (passed(hm) || partnerOf(c, hm) >= 0 || !homeOwned()) {
        if (!passed(hm) && size_t(hm) < c.names.size()) lifeNews.push_back(std::string(c.names[size_t(hm)]) + (partnerOf(c, hm) >= 0 ? " HAS MOVED OUT - TO MAKE A HOME WITH THEIR SWEETHEART" : " HAS MOVED BACK HOME"));
        housemate = -1;
      } else {
        int watered = 0;
        for (GardenBed &g : garden) if (g.crop >= 0 && !g.ripe() && g.watered != c.day) { g.watered = c.day; ++watered; }
        std::string t = std::string(c.names[size_t(hm)]);
        if (watered) t += " WATERED YOUR GARDEN";
        if ((c.day - housemateDay) % 2 == 1) {  // supper made, every other day
          const int it = dishItem(int(talkHash(c.seed + uint32_t(c.day) * 13u) % uint32_t(kDishBase)));
          if (size_t(it) < bag.size() && bag[size_t(it)] < bagMax()) { ++bag[size_t(it)]; t += std::string(watered ? " AND" : "") + " LEFT YOU A " + kErrandItems[it][0]; watered = 1; }
        }
        if (watered) lifeNews.push_back(t);
      }
    }
    if (bestFriend >= 0 && size_t(bestFriend) < mem.size()) {
      const NpcMemory &m = mem[size_t(bestFriend)];
      if (m.friendship < 50 || (m.upsetDay >= 0 && c.day - m.upsetDay >= 3)) {
        lifeNews.push_back(std::string("YOU AND ") + c.names[size_t(bestFriend)] + " ARE NO LONGER BEST FRIENDS");
        bestFriend = -1;
      } else if (c.day > bestDay && (c.day - bestDay) % kSeasonDays == 0) bestGiftDay = c.day;  // (a present, once a week)
    }
    for (int k : godchildren)
      if (k >= 0 && size_t(k) < children.size() && children[size_t(k)].npc >= 0 && size_t(children[size_t(k)].npc) < mem.size()) {
        NpcMemory &g = mem[size_t(children[size_t(k)].npc)];
        if (!g.talks) { g.talks = 1; g.friendship = std::max(g.friendship, 50); }  // (they know their godparent)
      }
  }
  // Their first words today about a bond: your best friend's present
  bool bondLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (i != bestFriend || bestGiftDay != c.day) return false;
    bestGiftDay = -1;
    int item = likes(c, i);  // (they give what they'd want themselves)
    if (const int jp = jobProduct(job(i), seasonOf(c.day)); jp >= 0) item = jp;
    if (item < 0 || size_t(item) >= bag.size()) item = kItemFlowers;
    char w[220];
    const bool room = bag[size_t(item)] < bagMax();
    if (room) { ++bag[size_t(item)]; lifeGift = item; lifeGiftFrom = i; }
    snprintf(w, sizeof w, room ? "There you are, best friend! I saw this and thought of you - a %s. No, no, I insist."
                               : "There you are, best friend! I'd a %s for you, but your bag's stuffed full. Next time!", kErrandItems[item][0]);
    s = {w, "you are the traveller's best friend and have a small present for them; give it cheerfully.", {}, -1};
    s.writtenOnly = true;
    return true;
  }

  // ---- villagers bring you their lives (relations and actions, stage 2) ----
  // Birthdays: each villager's day of the year (stable from the island's seed); yours is myBirthday
  int birthdayOf(const VillageCtx &c, int i) const { return int(talkHash(c.seed * 0x5BD1E995u + uint32_t(i) * 2654435761u + 77u) % uint32_t(kYearDays)); }
  static int dayOfYear(int day) { return (day % kYearDays + kYearDays) % kYearDays; }
  bool birthdayToday(const VillageCtx &c, int i) const {
    if (const int k = childOf(i); k >= 0) { const Child &ch = children[size_t(k)]; return c.day > ch.born && (c.day - ch.born) % kSeasonDays == 0 && kidAge(c, k) < 18.5f; }  // (a child: each year of age, a season)
    return c.spiritOf(i) < 0 && !passed(i) && dayOfYear(c.day) == birthdayOf(c, i);
  }
  bool myBirthdayToday(int day) const { return myBirthday >= 0 && dayOfYear(day) == myBirthday; }
  static std::string dayName(int doy) { return std::string(kSeasonName[std::clamp(doy, 0, kYearDays - 1) / kSeasonDays]) + " " + std::to_string(doy % kSeasonDays + 1); }
  // The problem villager i would bring you today (kProb, -1: none) and who it's about (j, -1: nobody)
  int adviceProblem(const VillageCtx &c, int i, int &j) const {
    j = -1;
    if (young(c, i) || c.spiritOf(i) >= 0) return -1;
    int opt[4], who[4], n = 0;
    {  // a quarrel: someone of their village they don't get on with
      int jq = -1, wr = kRelFriend;
      for (int k = 0; k < int(c.names.size()); ++k)
        if (k != i && c.groupOf(k) == c.groupOf(i) && c.spiritOf(k) < 0 && !passed(k) && !young(c, k) && k != sweet && rel(c, i, k) < wr) { wr = rel(c, i, k); jq = k; }
      if (jq >= 0) { opt[n] = kProbQuarrel; who[n++] = jq; }
    }
    if (partnerOf(c, i) < 0 && i != sweet) {
      if (const int cr = crushOf(c, i); cr >= 0) { opt[n] = kProbCrush; who[n++] = cr; }
      else if (ageOf(c, i) >= 22.f) { opt[n] = kProbLonely; who[n++] = -1; }
    }
    if (job(i) != kJobNone && ageOf(c, i) < 66.f) { opt[n] = kProbWork; who[n++] = -1; }
    if (!n) return -1;
    const uint32_t h = talkHash(c.seed * 0x2545F491u + uint32_t(c.day) * 97u + uint32_t(i) * 131u);
    const int k = int(h % uint32_t(n));
    j = who[k];
    return opt[k];
  }
  std::string adviceText(const VillageCtx &c, int i, int p, int j) const {
    const char *o = j >= 0 && size_t(j) < c.names.size() ? c.names[size_t(j)] : "someone";
    static const char *kWork[] = {"", "out on the water", "in the fields", "in the woods", "on the green"};
    const int jb = job(i);
    char w[260];
    switch (p) {
      case kProbQuarrel: snprintf(w, sizeof w, "Can I ask your advice? %s and I had words, and now we're barely speaking. It's eating at me. What should I do?", o); break;
      case kProbCrush: snprintf(w, sizeof w, "Can I tell you something? I'm sweet on %s. I can't stop thinking about them - but I can't find the nerve. What should I do?", o); break;
      case kProbWork: snprintf(w, sizeof w, "Can I ask your advice? Work's wearing me down - %s from dawn to dusk, and I'm so tired of it. What should I do?",
                               jb > 0 && jb < 5 ? kWork[jb] : "at it"); break;
      default: snprintf(w, sizeof w, "Can I tell you something? The evenings are long, on my own. I get so lonely. What should I do?");
    }
    return w;
  }
  // They come to you with something (Village::propose): a kAsk, and how they put it (-1: nothing)
  int lifeInvite(const VillageCtx &c, int i, std::string &line) const {
    if (size_t(i) >= mem.size() || c.spiritOf(i) >= 0 || passed(i)) return -1;
    const NpcMemory &m = mem[size_t(i)];
    const int lv = level(i);
    const uint32_t h = talkHash(c.seed * 0x68E31DA4u + uint32_t(c.day) * 211u + uint32_t(c.hour) * 17u + uint32_t(i) * 101u);
    auto want = [&](int k, int odds) { return forceAsk == k || (forceAsk < 0 && (k < kAskSecret ? (h >> (k - kAskAdvice) * 3) : talkHash(h + uint32_t(k) * 0x9E3779B1u)) % uint32_t(odds) == 0u); };
    char w[260];
    if (const int a = crushAsk(c, i, line); a >= 0 && (forceAsk == kAskCrush || want(kAskCrush, 2))) return a;  // your teen, about a crush
    if (const std::string sl = scrapeLine(c, i); !sl.empty()) { line = sl; return kAskScrape; }  // a neighbour, about your child
    if (const std::string sl = sideLine(c, i); !sl.empty()) { line = sl; return kAskSide; }  // a falling-out: whose side are you on?
    if (mourning(c) && i != sweetLostWho && lv >= 2 && !young(c, i) && m.griefDay < sweetLost && size_t(sweetLostWho) < c.names.size() && want(kAskComfort, 2)) {
      snprintf(w, sizeof w, "I brought you some soup. I keep thinking about %s... How are you holding up?", c.names[size_t(sweetLostWho)]);
      line = w;
      return kAskComfort;  // your partner passed on: a friend comes to comfort you
    }
    // godparent: their baby, born this last week
    for (size_t k = children.size(); k-- > 0;) {
      const Child &ch = children[k];
      if (ch.island || ch.pb == kYou || ch.pa == kYou || !parentOf(ch, i) || c.day - ch.born > kSeasonDays || m.godAsked >= int(k) + 1 || lv < 2) continue;
      if (std::find(godchildren.begin(), godchildren.end(), int(k)) != godchildren.end() || !want(kAskGodparent, 2)) break;
      snprintf(w, sizeof w, "Our little %s is here, and we've been talking... we'd be so glad if you'd be %s godparent. Will you?", ch.name.c_str(), ch.woman ? "her" : "his");
      line = w;
      return kAskGodparent;
    }
    if (dinnerWho < 0 && !young(c, i) && lv >= 1 && birthdayToday(c, i) && c.hour >= 7.f && c.hour < 17.f && want(kAskParty, 2)) {
      line = "It's my birthday today! There's a little party at my house this evening, from seven. You will come, won't you?";
      return kAskParty;
    }
    if (bestFriend < 0 && i != sweet && ageOf(c, i) >= 8.f && m.friendship >= 90 && m.talks >= 8 && (m.bestAsked < 0 || c.day - m.bestAsked >= 2 * kSeasonDays) && want(kAskBest, 4)) {
      line = young(c, i) ? "Will you be my best friend? My proper best friend? Pinky promise?"
                         : "Can I say something soppy? You're the best friend I've ever had. Would you be my best friend - properly, I mean?";
      return kAskBest;
    }
    if (dinnerWho < 0 && !young(c, i) && lv >= 2 && !(i == sweet && sweetStage == kMarried) && c.hour >= 9.f && c.hour < 17.f &&
        (m.supperAsked < 0 || c.day - m.supperAsked >= 5) && want(kAskSupper, 6)) {
      static const char *kDish[] = {"fish stew", "mushroom pie", "vegetable soup", "roast roots", "berry pudding", "herb bread"};
      snprintf(w, sizeof w, "Come for supper tonight? At my house, about seven - I'm making my %s.", kDish[(h >> 20) % 6u]);
      line = w;
      return kAskSupper;
    }
    if (dinnerWho < 0 && !young(c, i) && lv >= 2 && c.hour >= 9.f && c.hour < 17.f && !birthdayToday(c, i) &&
        (m.supperAsked < 0 || c.day - m.supperAsked >= 5) && want(kAskHost, companyOf(c, i) == kCompanyFree ? 18 : 9)) {  // (the quiet ones: now and then)  // their own party: a dance, or dinner with friends
      hostKind = (h >> 13) & 1u ? 2 : 3;
      line = hostKind == 2 ? "I'm having a few friends round this evening - music, dancing, from seven. Come? It won't be the same without you."
                           : "A few of us are having dinner at mine tonight, from seven. Do join us - the more the merrier.";
      return kAskHost;
    }
    int j = -1;
    if (lv >= 2 && m.adviceProb < 0 && (m.adviceDay < 0 || c.day - m.adviceDay >= kSeasonDays) && want(kAskAdvice, 5)) {
      const int p = adviceProblem(c, i, j);
      if (p >= 0) { line = adviceText(c, i, p, j); return kAskAdvice; }
    }
    if (lv >= 1 && m.talks >= 2 && !young(c, i) && (m.qDay < 0 || c.day - m.qDay >= 3) && want(kAskQuestion, 4)) {
      const int q = questionFor(c, i, j);
      if (q >= 0) { line = questionText(c, q, j); return kAskQuestion; }
    }
    if (lv >= 2 && !young(c, i) && (m.secretDay < 0 || c.day - m.secretDay >= 2 * kSeasonDays) && secretOf(i) < 0 && repLevel(c.groupOf(i), kRepGossip) < 2 &&
        want(kAskSecret, repLevel(c.groupOf(i), kRepTrust) >= 2 ? 3 : 6)) {
      int kind = -1, about = -1;
      if (secretFor(c, i, kind, about)) { line = secretText(c, i, kind, about); return kAskSecret; }
    }
    if (lv >= 1 && !young(c, i) && (m.favourDay < 0 || c.day - m.favourDay >= 6) && want(kAskFavour, 7)) {
      int kind = -1, item = -1, x = -1;
      if (favourFor(c, i, kind, item, x)) { line = favourText(c, kind, item, x); return kAskFavour; }
    }
    return -1;
  }
  // Your answer k to their kAsk: their reply (line), a word on screen (toast), how they take it (good)
  // ---- talking and reactions (relationships round 2, stage 3) ----
  // The question villager i would ask you now (kQ; j: whom, for kQOpinion), -1 none: one of yours not yet answered
  // (in a hashed order), else what you make of someone they feel strongly about whom you know
  int questionFor(const VillageCtx &c, int i, int &j) const {
    j = -1;
    if (size_t(i) >= mem.size()) return -1;
    if (forceQ >= 0 && forceQ < kQGlobal) return forceQ;
    const uint32_t h = talkHash(c.seed * 0x3C6EF372u + uint32_t(c.day) * 31u + uint32_t(i) * 7u);
    for (int k = 0; k < kQGlobal && forceQ != kQOpinion; ++k) {
      const int q = int((h + uint32_t(k)) % uint32_t(kQGlobal));
      if (youAns[q] < 0) return q;
    }
    if (mem[size_t(i)].opinionOf >= 0 && forceQ != kQOpinion) return -1;
    int best = -1, br = 0;
    for (int o = 0; o < int(c.names.size()) && o < int(mem.size()); ++o) {
      if (o == i || passed(o) || young(c, o) || c.spiritOf(o) >= 0 || !mem[size_t(o)].talks || c.groupOf(o) != c.groupOf(i)) continue;
      if (c.fam && i < c.fam->n && o < c.fam->n && c.fam->kin(i, o) != kKinNone) continue;  // (not their own family)
      const int rl = std::abs(rel(c, i, o));
      if (rl > br) { br = rl; best = o; }
    }
    if (best < 0) return -1;
    j = best;
    return kQOpinion;
  }
  std::string questionText(const VillageCtx &c, int q, int j) const {
    if (q != kQOpinion) return kQText[q];
    char w[160];
    snprintf(w, sizeof w, kQText[kQOpinion], size_t(j) < c.names.size() ? c.names[size_t(j)] : "them");
    return w;
  }
  // Their own answer to a question about you (kQOpt index): to agree, or not
  int theirAns(const VillageCtx &c, int i, int q) const {
    const uint32_t h = talkHash(c.seed * 0x1B873593u + uint32_t(i) * 0x85EBCA6Bu + uint32_t(q) * 977u);
    const int tr = c.traitOf(i) % 10;
    if (q == kQSeason) {
      static const int kSeasonFor[10] = {1, 3, 0, 2, 2, 1, 0, 1, 3, 0};  // (cheerful summer, grumpy winter, dreamy autumn...)
      return h % 3u ? kSeasonFor[tr] : int(h >> 8) % 4;
    }
    if (q == kQSpirits) { const int mt = magicTaste(tr); return mt > 0 ? 0 : mt < 0 ? 1 : 3; }
    if (q == kQPets) return int(h >> 4) % 2;
    return int(h >> 4) % 4;
  }
  // Your answer k to their question: how they take it (AskResult); they know it, and may pass it on
  AskResult questionAnswer(const VillageCtx &c, int i, int k) {
    AskResult r;
    NpcMemory &m = mem[size_t(i)];
    int j = -1;
    const int q = questionFor(c, i, j);
    m.qDay = c.day;
    if (q < 0) { r.line = "Ha - I've forgotten what I was going to ask. Never mind!"; return r; }
    const float now = float(c.day) * 24.f + c.hour;
    const int tr = c.traitOf(i) % 10, mt = magicTaste(tr), th = theirAns(c, i, q);
    const char *jn = size_t(j) < c.names.size() ? c.names[size_t(j)] : "them";
    char w[240];
    int df = 1;
    auto low = [](const char *x) { std::string o = x; for (char &ch : o) ch = char(std::tolower((unsigned char)ch)); return o; };
    if (q == kQOpinion) {
      m.opinionOf = j;
      const int rl = rel(c, i, j);
      if (k == 0) {
        if (rl >= kRelFriend) { snprintf(w, sizeof w, "Isn't %s just? I'm glad you see it too.", jn); df = 3; r.good = true; }
        else if (rl < 0) { snprintf(w, sizeof w, "Hm. You don't know %s like I do. Still - I'll take your word for it.", jn); df = -1; }
        else { snprintf(w, sizeof w, "A good sort. Yes, I suppose %s is.", jn); r.good = true; }
        if (size_t(j) < mem.size() && (talkHash(uint32_t(c.day) * 13u + uint32_t(i)) & 1u)) mem[size_t(j)].friendship = std::min(100, mem[size_t(j)].friendship + 2);  // (word gets back)
      } else if (k == 1) { snprintf(w, sizeof w, "Ha! That's %s all over. Takes a while to get to know.", jn); r.good = true; }
      else if (k == 2) {
        if (rl < 0) { snprintf(w, sizeof w, "Oh, thank goodness - I thought it was just me! %s is hard work.", jn); df = 2; r.good = true; }
        else if (rl >= kRelFriend) { snprintf(w, sizeof w, "That's my friend you're talking about. ...I'll pretend I didn't hear that."); df = -3; addLift(i, now, -8, kMoodCross); }
        else snprintf(w, sizeof w, "No? Well, we can't all be friends with everyone.");
        if (size_t(j) < mem.size() && mem[size_t(j)].talks && (talkHash(uint32_t(c.day) * 17u + uint32_t(i)) % 3u) != 0u) {  // (word gets back)
          mem[size_t(j)].friendship = std::max(0, mem[size_t(j)].friendship - 3);
          r.toast = std::string("WORD MAY GET BACK TO ") + jn;
        }
      } else snprintf(w, sizeof w, "You should! Go and say hello to %s - tell them I sent you.", jn);
      r.line = w;
      m.friendship = std::clamp(m.friendship + df, 0, 100);
      return r;
    }
    youAns[q] = k; youAnsBy[q] = i;
    m.knowBits |= 1 << q; m.saidBits |= 1 << q;
    const std::string mine = low(kQOpt[q][th]), yours = low(kQOpt[q][k]);
    switch (q) {
      case kQFrom:
        if (k == 3) snprintf(w, sizeof w, "%s", tr == kTraitCurious ? "Ooh, a mystery! I'll find out one day, you'll see." : tr == kTraitWise ? "Fair enough. What matters is that you're here now." : "Fair enough. We all came from somewhere.");
        else {
          static const char *kFrom[3] = {"A city! All those people - I'd be lost in a day. Do you miss it?", "A farm! Then you'll know your way round a garden better than most of us.",
                                         "The mountains! No wonder you climb our hills as if they were nothing."};
          snprintf(w, sizeof w, "%s", kFrom[k]); df = tr == kTraitCurious ? 3 : 2; r.good = true;
        }
        break;
      case kQSeason:
        if (k == th) { snprintf(w, sizeof w, "Me too! %c%s is the best of them, I always say.", char(std::toupper(yours[0])), yours.c_str() + 1); df = 3; r.good = true; }
        else snprintf(w, sizeof w, "%c%s? Really? I'm a %s person myself. Still - each to their own.", char(std::toupper(yours[0])), yours.c_str() + 1, mine.c_str());
        break;
      case kQHope:
        if (k == 1) snprintf(w, sizeof w, "%s", mt > 0 ? "Magic! Oh, I'd love to see that. Promise you'll show me?" : mt < 0 ? "Magic... well. Be careful with it, that's all I'll say." : "Magic! Ha - you'd better not turn me into a toad.");
        else {
          static const char *kHope[4] = {"A home of your own. That's a good thing to want. The best, maybe.", "", "Love! Ha - well, you've come to the right island. Or so they say.",
                                         "Every corner? You'll want good boots. And to watch out for the wolves."};
          snprintf(w, sizeof w, "%s", kHope[k]);
        }
        df = 2; r.good = mt >= 0 || k != 1;
        if (k == 2 && i != sweet && canCourtYou(c, i) && m.friendship >= kSweetAsk - 10) { snprintf(w, sizeof w, "Love? Oh! ...Is that so. Well. Good luck with that. ...Really."); addLift(i, now, 6, kMoodHappy); }
        break;
      case kQPets:
        if (k == th) { snprintf(w, sizeof w, "Exactly! I knew I liked you for a reason."); df = 3; r.good = true; }
        else if (k == 2) { snprintf(w, sizeof w, "Ha! Can't choose? I suppose that's fair."); df = 2; r.good = true; }
        else if (k == 3) snprintf(w, sizeof w, "Neither! Well. More room on the bench, I suppose.");
        else snprintf(w, sizeof w, "%c%s? Hm. We'll have to agree to disagree. %c%s are better.", char(std::toupper(yours[0])), yours.c_str() + 1, char(std::toupper(mine[0])), mine.c_str() + 1);
        break;
      case kQSpirits: {
        bool met = false;
        for (int sp = 0; sp < kSpirits; ++sp) met = met || (spiritNpc[sp] >= 0 && size_t(spiritNpc[sp]) < mem.size() && mem[size_t(spiritNpc[sp])].talks > 0);
        if (k == 2 && met) { snprintf(w, sizeof w, "%s", mt > 0 ? "You've MET them? Oh, you have to tell me everything. Everything!" : mt < 0 ? "You've met them. ...I'd rather not know more. Truly." : "You've met them! Well, I never."); df = mt >= 0 ? 3 : 0; r.good = mt >= 0; }
        else if (k == 2) { snprintf(w, sizeof w, "Ha! You're pulling my leg."); df = 0; }
        else if (k == th) { snprintf(w, sizeof w, "%s", th == 0 ? "So do I. You can feel them sometimes, can't you? Up on the hills." : th == 1 ? "Nor me. Stories for children, if you ask me." : "No, nor me. Who's to say?"); df = 3; r.good = true; }
        else snprintf(w, sizeof w, "%s", mt > 0 ? "Oh, they're real. You'll see." : "Hm. Well, maybe you're right. I'll think about it.");
        break;
      }
    }
    r.line = w;
    m.friendship = std::clamp(m.friendship + df, 0, 100);
    if (r.good) addLift(i, now, 6, kMoodHappy);
    return r;
  }
  // Word of your answers gets round: each morning, someone who knows one may tell a friend in their village
  void answersNewDay(const VillageCtx &c) {
    const int n = std::min(int(c.names.size()), int(mem.size()));
    for (int q = 0; q < kQGlobal; ++q) {
      if (youAns[q] < 0) continue;
      for (int a = 0; a < n; ++a) {
        if (!(mem[size_t(a)].knowBits >> q & 1) || passed(a)) continue;
        for (int b = 0; b < n; ++b) {
          if (b == a || (mem[size_t(b)].knowBits >> q & 1) || passed(b) || c.groupOf(b) != c.groupOf(a) || c.spiritOf(b) >= 0 || rel(c, a, b) < kRelFriend) continue;
          if (talkHash(c.seed * 0x27D4EB2Fu + uint32_t(c.day) * 101u + uint32_t(a) * 31u + uint32_t(b) * 7u + uint32_t(q)) % 4u == 0u) mem[size_t(b)].knowBits |= 1 << q;
        }
      }
    }
  }
  // What villager i knows of you (the villager book, after "you"): "came from the mountains, love winter"
  std::string knownOfYou(int i) const {
    if (size_t(i) >= mem.size()) return "";
    std::string o;
    for (int q = 0; q < kQGlobal; ++q)
      if (youAns[q] >= 0 && (mem[size_t(i)].knowBits >> q & 1)) o += (o.empty() ? "You " : ", ") + std::string(kQFact[q][youAns[q]]);
    return o;
  }
  // Their line about your answers (greetingLine): one they heard from someone else, once; or, from whoever asked,
  // now and then, what you said and how it's going (your home, magic, love, the season you love)
  bool aboutYouLine(const VillageCtx &c, int i, TalkSpecial &s) {
    NpcMemory &m = mem[size_t(i)];
    char w[260], t[300];
    for (int q = 0; q < kQGlobal; ++q) {
      if (youAns[q] < 0 || !(m.knowBits >> q & 1) || (m.saidBits >> q & 1) || youAnsBy[q] == i) continue;
      m.saidBits |= 1 << q;
      const char *by = size_t(youAnsBy[q]) < c.names.size() && youAnsBy[q] >= 0 ? c.names[size_t(youAnsBy[q])] : "Someone";
      const int k = youAns[q];
      static const char *kHeard[kQGlobal][4] = {
          {"%s tells me you came from a city across the sea! What's it like, a city?", "%s says you grew up on a farm. That explains the green fingers.",
           "%s says you're from the mountains! Is it true the snow never melts up there?", "%s says you won't say where you came from. A mystery! I like a mystery."},
          {"%s says spring's your favourite. Good choice - everything new.", "%s tells me you love the summer. Long evenings, warm nights - who doesn't?",
           "%s says you're an autumn person. The colours! I quite agree.", "%s says you love winter! Brr. You're braver than me."},
          {"%s says you're hoping for a home of your own here. I hope you find it.", "%s tells me you want to learn magic. Is that true?",
           "%s says you came here looking for love! Ha - any luck?", "%s says you mean to see every corner of the island. Mind the wolves."},
          {"%s says you're a cat person. Hm! I'll forgive you.", "%s tells me you're a dog person. Good!", "%s says you love cats and dogs both. Can't argue with that.",
           "%s says you don't care for cats or dogs. Not even a little?"},
          {"%s says you believe in the spirits. Do you really?", "%s says you don't believe in the spirits. Wise, maybe.", "%s says you've MET the spirits! Is it true?",
           "%s says you're not sure about the spirits. Nor am I."}};
      snprintf(w, sizeof w, kHeard[q][k], by);
      snprintf(t, sizeof t, "%s told you something about the traveller (they %s); bring it up, curious and friendly.", by, kQFact[q][k]);
      s = {w, t, {}, -1}; s.writtenOnly = true;
      return true;
    }
    if (m.aboutDay >= 0 && c.day - m.aboutDay < 6) return false;
    const uint32_t h = talkHash(uint32_t(c.day) * 0x2545F491u + uint32_t(i) * 37u);
    if (h % 3u) return false;
    for (int k2 = 0; k2 < kQGlobal; ++k2) {
      const int q = int((h >> 4) + uint32_t(k2)) % kQGlobal;
      if (youAnsBy[q] != i) continue;
      const int k = youAns[q];
      w[0] = 0;
      if (q == kQSeason && seasonOf(c.day) == k) snprintf(w, sizeof w, "%s! Your favourite. You must be loving this.", k == 0 ? "Spring at last" : k == 1 ? "Summer" : k == 2 ? "Look at the leaves turning" : "Snow on the hills");
      else if (q == kQHope && k == 0) snprintf(w, sizeof w, "%s", homeOwned() ? "You've your own home now, just as you hoped. I'm glad." : "Still hoping for a home of your own? Keep at it.");
      else if (q == kQHope && k == 1) snprintf(w, sizeof w, "%s", magicAwake() ? "You've learned your magic, just like you wanted! I knew you would." : "Any closer to learning that magic of yours?");
      else if (q == kQHope && k == 2) snprintf(w, sizeof w, "%s", sweet >= 0 && sweet != i ? "Found that love you were after, I see! Good for you." : sweet == i ? "You said you came looking for love. ...Did you find it?" : "Still looking for love? Don't give up.");
      else if (q == kQFrom && k < 3) snprintf(w, sizeof w, "%s", k == 0 ? "Do you ever miss the city?" : k == 1 ? "Bet your old farm never grew turnips like ours." : "Miss the mountains? Our hills must seem small.");
      if (!w[0]) continue;
      m.aboutDay = c.day;
      snprintf(t, sizeof t, "you remember what the traveller told you (they %s); bring it up warmly.", kQFact[q][k]);
      s = {w, t, {}, -1}; s.writtenOnly = true;
      return true;
    }
    return false;
  }
  // What each villager is proud of (a compliment there lands best; teasing there stings): by nature
  int prideOf(const VillageCtx &c, int i) const {
    static const int kPride[10] = {kTopicLooks, kTopicWork, kTopicLooks, kTopicMagic, kTopicMagic, kTopicWork, kTopicCook, kTopicLooks, kTopicMagic, kTopicCook};
    const uint32_t h = talkHash(c.seed * 0x9E3779B9u + uint32_t(i) * 131u + 77u);
    return h % 4u ? kPride[c.traitOf(i) % 10] : int(h >> 8) % kTopics;
  }
  // What they make of how you look (reactLine): what you carry, horns or wings, soaked, up at all hours; and
  // your heartbreak, from friends. Once a day each, the same thing not again for five days.
  bool reactLine(const VillageCtx &c, int i, TalkSpecial &s) {
    NpcMemory &m = mem[size_t(i)];
    if (m.reactDay == c.day || !m.talks) return false;
    char w[260], t[300];
    const int tr = c.traitOf(i) % 10, mt = magicTaste(tr), lv = level(i);
    if (sweet < 0 && sweetEndWho >= 0 && sweetEndWho != i && c.day - sweetEnd <= 3 && lv >= 1 && m.comfortDay != sweetEnd) {  // your heartbreak
      m.comfortDay = sweetEnd; m.reactDay = c.day;
      const char *x = size_t(sweetEndWho) < c.names.size() ? c.names[size_t(sweetEndWho)] : "them";
      snprintf(w, sizeof w, tr == kTraitJoker ? "I heard about you and %s. ...I'd tell you a joke, but I think you need a hug more. Here." : tr == kTraitPractical ? "I heard about you and %s. Keep busy - it helps. And come by if you want company." : "I heard about you and %s. I'm so sorry. If you need anything - anything - you know where I am.", x);
      snprintf(t, sizeof t, "the traveller's romance with %s just ended; comfort them kindly.", x);
      m.friendship = std::min(100, m.friendship + 1);
      s = {w, t, {}, -1}; s.writtenOnly = true;
      return true;
    }
    const uint32_t h = talkHash(uint32_t(c.day) * 0x6A09E667u + uint32_t(i) * 53u);
    if (h % 2u) return false;
    int key = -1; w[0] = 0;
    const char *nm = c.youCarryName.empty() ? "that" : c.youCarryName.c_str();
    if (c.youWet) { key = 20; snprintf(w, sizeof w, "%s", tr == kTraitWorrier ? "You're soaked through! You'll catch your death - get by a fire!" : "You're dripping! Been swimming in the lake?"); }
    else if (c.youOdd & 2) { key = 11; snprintf(w, sizeof w, "%s", tr == kTraitCurious ? "Wings! Can you actually fly with those? Go on, show me!" : tr == kTraitWorrier ? "Oh! Wings. ...Do they flap? Please don't flap them near me." : "Wings! Well, I never. They suit you."); }
    else if (c.youOdd & 1) { key = 10; snprintf(w, sizeof w, "%s", tr == kTraitCurious ? "Are those horns real? Can I touch them? Just a little?" : tr == kTraitGrumpy ? "Horns now, is it. Mind you don't catch them on my washing line." : "Horns! That's a look. A bold one."); }
    else if (c.youOdd & 4) { key = 12; snprintf(w, sizeof w, "%s", tr == kTraitJoker ? "Is that a tail? Ha! Does it wag when you're happy?" : "Is that... a tail? It suits you, oddly."); }
    else if (c.youOdd & 8) { key = 13; snprintf(w, sizeof w, "Who's that under there? Oh - it's you! You gave me a turn."); }
    else if (c.youCarry == kUseMusic) { key = 1; snprintf(w, sizeof w, tr == kTraitGrumpy ? "Don't you dare start strumming that %s at me." : tr == kTraitDreamy || tr == kTraitCheerful ? "Is that a %s? Play us something! Press I - go on!" : "A %s! Can you really play it?", nm); }
    else if (c.youCarry == kUseMelee || c.youCarry == kUseBow) {
      key = 2;
      snprintf(w, sizeof w, tr == kTraitWorrier ? "Must you carry that %s about? It makes me nervous." : tr == kTraitPractical ? "Good to see you ready, with the wolves about. Keep that %s close." :
                            tr == kTraitWarm ? "Off hunting with that %s? Be careful out there." : tr == kTraitWise ? "A %s is a tool like any other. Use it kindly." :
                            tr == kTraitShy ? "Oh! That %s... you won't point it at anyone, will you?" : "Going hunting with that %s? Bring back a deer and I'll cook it.", nm);
      if (tr == kTraitWorrier) m.friendship = std::max(0, m.friendship - 1);
    }
    else if (c.youCarry == kUseMagic) {
      key = 3;
      snprintf(w, sizeof w, "%s", mt > 0 ? "Is that a real sceptre? Show me a spell! Just a small one!" : mt < 0 ? "Put that sceptre away, would you? Magic's nothing to play with." : "A sceptre! Very grand. Are you royalty now?");
      if (mt > 0) m.friendship = std::min(100, m.friendship + 1);
    }
    else if (c.youCarry == kUseHammer) { key = 4; snprintf(w, sizeof w, "%s", tr == kTraitPractical ? "Building something? Need a hand? I'm good with a hammer." : "A hammer! Building something, are you?"); }
    else if (c.youCarry == kUseRacket) { key = 5; snprintf(w, sizeof w, "A racket! Fancy a game? Talk to me and we'll play."); }
    else if (c.youCarryName == "contraption") { key = 7; snprintf(w, sizeof w, "%s", tr == kTraitCurious ? "What on earth is that contraption? Where did you get it? What does it do?" : "What is that thing you're carrying? It looks... unfriendly."); }
    else if (c.youCarry == kUseBag) { key = 6; snprintf(w, sizeof w, "Off somewhere with that %s? Not leaving us, I hope!", nm); }
    else if (c.hour >= 23.f || c.hour < 4.f) { key = 21; snprintf(w, sizeof w, "%s", tr == kTraitDreamy ? "You're up late too? The stars are lovely tonight." : "Still up? It's the middle of the night!"); }
    if (key < 0 || !w[0] || (m.reactK == key && m.reactDay >= 0 && c.day - m.reactDay < 5)) return false;
    m.reactDay = c.day; m.reactK = key;
    snprintf(t, sizeof t, "react, by your nature, to how the traveller looks today (%s).", key >= 20 ? (key == 20 ? "soaked" : "up late") : key >= 10 ? "something unusual about them" : nm);
    s = {w, t, {}, -1}; s.writtenOnly = true;
    return true;
  }
  // An inside joke (born of a joke, a tease or a prank that went down well): brought up now and then, and once
  // it's a running joke (kJokeRunning), with a laugh that warms them a little
  bool jokeLine(const VillageCtx &c, int i, TalkSpecial &s) {
    NpcMemory &m = mem[size_t(i)];
    if (m.jokeK < 0 || m.jokeK >= kJokes || (m.jokeDay >= 0 && c.day - m.jokeDay < 3)) return false;
    if (talkHash(uint32_t(c.day) * 0x510E527Fu + uint32_t(i) * 29u) % 3u) return false;
    m.jokeDay = c.day;
    const bool running = m.jokeN >= kJokeRunning;
    if (running && m.friendship < 100) m.friendship = std::min(100, m.friendship + 1);
    char t[200];
    snprintf(t, sizeof t, "bring up your inside joke with the traveller (%s), laughing.", kJokeName[m.jokeK]);
    s = {kJokeRecall[m.jokeK][running], t, {}, -1}; s.writtenOnly = true;
    return true;
  }
  // A joke landed (social): an inside joke starts (lv >= 1), or grows. Returns the word on screen, or "".
  std::string jokeGrows(const VillageCtx &c, int i) {
    NpcMemory &m = mem[size_t(i)];
    if (level(i) < 1) return "";
    if (m.jokeK < 0) {
      m.jokeK = int(talkHash(c.seed * 0xA54FF53Au + uint32_t(i) * 61u + uint32_t(c.day)) % uint32_t(kJokes));
      m.jokeN = 1; m.jokeDay = c.day;
      return std::string("AN INSIDE JOKE WITH ") + c.names[size_t(i)] + ": " + kJokeName[m.jokeK];
    }
    if (m.jokeN < 9 && ++m.jokeN == kJokeRunning) return std::string(kJokeName[m.jokeK]) + " IS A RUNNING JOKE WITH " + c.names[size_t(i)] + " NOW";
    return "";
  }
  // What you can say to a kAsk (the box's numbered lines)
  std::vector<std::string> lifeAskOpts(int ask, const VillageCtx &c, int i) const {
    if (ask == kAskAdvice) {
      int j = -1;
      const int p = adviceProblem(c, i, j);
      if (p < 0) return {"I DON'T KNOW WHAT TO SAY"};
      return {kProbOpt[p][0], kProbOpt[p][1], kProbOpt[p][2], "I DON'T KNOW WHAT TO SAY"};
    }
    if (ask == kAskJoin) return joinOpts(c);
    if (ask == kAskCrush) return crushOpts();
    if (ask == kAskScrape) return scrapeOpts();
    if (ask == kAskIntro) return introOpts();
    if (ask == kAskSecret) return secretOpts(c, i);
    if (ask == kAskFavour) return favourOpts(c, i);
    if (ask == kAskSide) return sideOpts();
    if (ask == kAskQuestion) {
      int j = -1;
      const int q = questionFor(c, i, j);
      if (q < 0) return {"NEVER MIND"};
      return {kQOpt[q][0], kQOpt[q][1], kQOpt[q][2], kQOpt[q][3]};
    }
    if (ask == kAskSupper || ask == kAskHost) return {"I'D LOVE TO", "NOT TONIGHT"};
    if (ask == kAskComfort) return {"IT'S HARD", "I'M MANAGING", "TELL ME ABOUT THEM"};
    if (ask == kAskParty) return {"I WOULDN'T MISS IT", "I CAN'T, SORRY"};
    return {"OF COURSE!", "I'M NOT SURE..."};
  }
  // Your answer k to their kAsk (lifeAskOpts) and how it went: AskResult
  AskResult lifeAnswer(const VillageCtx &c, int i, int ask, int k) {
    AskResult r;
    if (size_t(i) >= mem.size()) return r;
    NpcMemory &m = mem[size_t(i)];
    const float now = float(c.day) * 24.f + c.hour;
    const char *me = c.names[size_t(i)];
    char w[220];
    if (ask == kAskAdvice) {
      int j = -1;
      const int p = adviceProblem(c, i, j);
      m.adviceDay = c.day;
      if (p < 0 || k >= 3) { r.line = "Oh. Well - thank you for listening, anyway. That helps a bit."; m.friendship = std::min(100, m.friendship + 1); return r; }
      m.adviceProb = p; m.adviceChoice = k; m.adviceJ = j; m.adviceRes = 0;
      m.friendship = std::min(100, m.friendship + 2);  // (for listening)
      static const char *kSay[kProbKinds][3] = {
          {"Say sorry first... even if it wasn't all my fault? ...You're right. Someone has to.", "Let it cool off a while. Yes. Maybe that's wiser.",
           "Better off without them? ...Maybe. I'll think about it."},
          {"Just tell them? Oh, my heart. ...All right. I'll do it. Soon. Probably.", "Get to know them better first. Yes - slowly. I can do slowly.",
           "Forget them... I suppose that would be easier. Wouldn't it?"},
          {"A day off? I can't remember the last one. ...Maybe I will.", "Keep at it. You're right, it'll pass. It always does.", "Something new? ...Huh. I hadn't thought of that."},
          {"The dances? Me? ...Well. Maybe just to watch.", "My friends. Yes - I've been hiding away, haven't I?", "You would? ...That would mean a lot. I'll hold you to it, mind."}};
      r.line = kSay[p][k]; r.good = true;
      r.toast = std::string("YOU GAVE ") + me + " YOUR ADVICE";
      return r;
    }
    if (ask == kAskQuestion) return questionAnswer(c, i, k);
    if (ask == kAskJoin) return joinAnswer(c, k);
    if (ask == kAskCrush) return crushAnswer(c, i, k);
    if (ask == kAskScrape) return scrapeAnswer(c, i, k);
    if (ask == kAskIntro) return introAnswer(c, i, k);
    if (ask == kAskSecret) return secretAnswer(c, i, k);
    if (ask == kAskFavour) return favourAnswer(c, i, k);
    if (ask == kAskSide) return sideAnswer(c, i, k);
    if (ask == kAskComfort) {  // a friend come to comfort you
      m.griefDay = c.day;
      const char *nm = sweetLostWho >= 0 && size_t(sweetLostWho) < c.names.size() ? c.names[size_t(sweetLostWho)] : "them";
      static const char *kFeast[3] = {"at the feast, laughing till they cried", "out on the lake at dawn, singing to the fish", "dancing by the fire at midwinter, terribly"};
      if (k == 0) {
        r.line = "Of course it is. Come by any time - you shouldn't be on your own. Here, the soup's still warm.";
        m.friendship = std::min(100, m.friendship + 4);
        if (bag[size_t(kItemDish)] < bagMax()) { ++bag[size_t(kItemDish)]; r.toast = std::string(me) + " LEFT YOU A BOWL OF SOUP"; for (char &q : r.toast) q = char(std::toupper((unsigned char)q)); }
      } else if (k == 1) {
        r.line = "That's the spirit. But don't be brave on my account, mind - I'm here, whenever you need.";
        m.friendship = std::min(100, m.friendship + 2);
      } else {
        snprintf(w, sizeof w, "I remember %s %s. They loved you so much, you know. Everyone could see it.", nm, kFeast[talkHash(c.seed + uint32_t(i) * 31u) % 3u]);
        r.line = w;
        m.friendship = std::min(100, m.friendship + 5);
      }
      addLift(i, now, 6, kMoodContent);
      r.good = true;
      return r;
    }
    if (ask == kAskSupper || ask == kAskParty || ask == kAskHost) {
      m.supperAsked = c.day;
      const int dk = ask == kAskParty ? 1 : ask == kAskHost ? std::clamp(hostKind, 2, 3) : 0;
      if (k == 0) {
        dinnerWho = i; dinnerDay = c.day; dinnerKind = dk;
        r.line = dk == 1 ? "Wonderful! Seven o'clock, at mine. Everyone will be there." : dk == 2 ? "Wonderful! Bring your dancing feet." : dk == 3 ? "Lovely! Seven, then. I'll set a place for you."
                         : "Lovely! About seven, then - don't be late, it won't keep.";
        r.good = true;
        snprintf(w, sizeof w, "%s AT %s'S TONIGHT - FROM 7 PM, AT THEIR HOME", dk == 1 ? "A BIRTHDAY PARTY" : dk == 2 ? "A DANCE" : dk == 3 ? "A DINNER PARTY" : "SUPPER", me);
        r.toast = w;
      } else {
        addLift(i, now, -4, kMoodSad);
        r.line = dk == 1 ? "Oh. ...Never mind. Another year." : dk >= 2 ? "Oh, that's a shame. Another time, then." : "Another night, then. The offer stands.";
      }
      return r;
    }
    if (ask == kAskBest) {
      m.bestAsked = c.day;
      if (k == 0) {
        bestFriend = i; bestDay = c.day; m.friendship = std::min(100, m.friendship + 5);
        addLift(i, now, 25, kMoodElated);
        remember(i, kMemBest, c.day);
        r.line = young(c, i) ? "Yes! Best friends forever! You can't take it back now." : "Best friends. Ha! I knew you'd say yes. ...I'd have been mortified if you hadn't.";
        r.good = true;
        r.toast = std::string(me) + " IS YOUR BEST FRIEND";
      } else {
        addLift(i, now, -8, kMoodSad);
        r.line = "Oh. ...Right. Too soon, maybe. Still friends, though?";
      }
      return r;
    }
    if (ask == kAskGodparent) {
      int kid = -1;
      for (size_t q = children.size(); q-- > 0;)
        if (!children[q].island && parentOf(children[q], i) && c.day - children[q].born <= kSeasonDays) { kid = int(q); break; }
      if (kid < 0) return r;
      m.godAsked = kid + 1;
      const Child &ch = children[size_t(kid)];
      if (k == 0) {
        godchildren.push_back(kid);
        for (int pp : {ch.pa, ch.pb})
          if (pp >= 0 && size_t(pp) < mem.size()) { mem[size_t(pp)].friendship = std::min(100, mem[size_t(pp)].friendship + 5); addLift(pp, now, 18, kMoodHappy); }
        snprintf(w, sizeof w, "You will? Oh - %s, did you hear? You've a godparent now. The best one there is.", ch.name.c_str());
        r.line = w; r.good = true;
        r.toast = "YOU'RE GODPARENT TO " + ch.name;
      } else {
        r.line = "Of course - it's a lot to ask. Come and see the little one anyway, won't you?";
      }
      return r;
    }
    return r;
  }
  // The supper (or party) you said yes to: now's the time (from half past six till ten)
  bool supperDue(const VillageCtx &c) const { return dinnerWho >= 0 && dinnerDay == c.day && c.hour >= 18.5f && c.hour < 22.f; }
  // You came: a good evening. dish: what they send you home with (-1: no room). Returns the word on screen.
  std::string supperHave(const VillageCtx &c, int &dish) {
    dish = -1;
    const int i = dinnerWho;
    dinnerWho = -1;
    if (size_t(i) >= mem.size()) return "";
    NpcMemory &m = mem[size_t(i)];
    const float now = float(c.day) * 24.f + c.hour;
    const bool party = dinnerKind >= 1, bday = dinnerKind == 1;
    m.friendship = std::min(100, m.friendship + (party ? 6 : 8) + (bday && m.giftDay == c.day ? 4 : 0));
    addLift(i, now, 20, kMoodHappy);
    remember(i, bday ? kMemBirthday : party ? kMemParty : kMemSupper, c.day, party && !bday ? 2 : -1);
    int guests = 0;
    if (party)  // their friends were there: a good evening with them too
      for (int j = 0; j < int(mem.size()) && j < int(c.names.size()); ++j)
        if (j != i && mem[size_t(j)].talks && !passed(j) && c.groupOf(j) == c.groupOf(i) && rel(c, i, j) >= kRelFriend) {
          mem[size_t(j)].friendship = std::min(100, mem[size_t(j)].friendship + 2); ++guests; }
    const int r = int(talkHash(c.seed + uint32_t(c.day) * 7u + uint32_t(i)) % uint32_t(kDishBase));
    const int it = dishItem(r);
    if (size_t(it) < bag.size() && bag[size_t(it)] < bagMax()) { ++bag[size_t(it)]; dish = it; }
    const std::string fr = guests ? std::to_string(guests) + " FRIENDS OF THEIRS THERE" : "A LOVELY EVENING";
    std::string t = bday ? std::string(c.names[size_t(i)]) + "'S BIRTHDAY PARTY - " + fr
                  : dinnerKind == 2 ? std::string("THE DANCE AT ") + c.names[size_t(i)] + "'S - " + (guests ? fr + ", DANCING TILL LATE" : "DANCING TILL LATE")
                  : dinnerKind == 3 ? std::string("DINNER AT ") + c.names[size_t(i)] + "'S - " + fr
                                    : std::string("SUPPER AT ") + c.names[size_t(i)] + "'S - A LOVELY EVENING";
    if (dish >= 0) t += std::string(" (THEY SENT YOU HOME WITH A ") + kErrandItems[dish][0] + ")";
    return t;
  }
  // Each morning: your birthday; a supper you missed; how the advice you gave went
  void lifeNewDay(const VillageCtx &c) {
    if (myBirthday < 0) myBirthday = (int(talkHash(c.seed * 0x3C6EF372u) % uint32_t(kYearDays)) + (c.day > 0 ? 0 : 10)) % kYearDays;
    if (myBirthday == dayOfYear(c.day) && c.day < 3) myBirthday = (myBirthday + kSeasonDays) % kYearDays;  // (not on the first days)
    if (myBirthdayToday(c.day)) lifeNews.push_back("IT'S YOUR BIRTHDAY - HAPPY BIRTHDAY!");
    if (dinnerWho >= 0 && dinnerDay < c.day) {  // you never came
      if (size_t(dinnerWho) < mem.size()) {
        NpcMemory &m = mem[size_t(dinnerWho)];
        m.stoodUp = dinnerKind + 1;
        m.friendship = std::max(0, m.friendship - (dinnerKind ? 4 : 6));
        addLift(dinnerWho, float(c.day) * 24.f + 7.f, -10, kMoodSad);
      }
      dinnerWho = -1;
    }
    if (bestFriend >= 0 && passed(bestFriend)) bestFriend = -1;
    for (int i = 0; i < int(mem.size()) && i < int(c.names.size()); ++i) {
      NpcMemory &m = mem[size_t(i)];
      if (m.adviceProb < 0 || m.adviceRes || c.day < m.adviceDay + 2) continue;
      const int p = m.adviceProb, k = m.adviceChoice, j = m.adviceJ, tr = c.traitOf(i) % 10;
      const uint32_t h = talkHash(c.seed * 0x1B873593u + uint32_t(m.adviceDay) * 59u + uint32_t(i));
      bool good = k == kProbRight[p][tr] || h % 100u < 25u;
      if (p == kProbLonely && k == 2) good = m.lastTalkDay > m.adviceDay;  // (you promised to come by: did you?)
      if (p == kProbQuarrel && k == 2) good = h % 100u < 15u;            // (cutting someone off rarely helps)
      const bool jOk = j >= 0 && j < int(c.names.size()) && !passed(j);
      if (p == kProbQuarrel && jOk) relAdd(c, i, j, k == 2 ? -15 : good ? (k == 0 ? 25 : 15) : -5);
      if (p == kProbCrush && jOk) {
        if (k == 0 && good && canCourt(c, i, j)) startCourting(c, i, j, c.day);
        else if (k == 0) relAdd(c, i, j, -5);
        else if (k == 1) relAdd(c, i, j, good ? 15 : 3);
      }
      if (p == kProbLonely && k == 0 && good)
        if (const int cr = crushOf(c, i); cr >= 0 && canCourt(c, i, cr)) relAdd(c, i, cr, 12);
      m.adviceRes = good ? 1 : 2;
      m.friendship = std::clamp(m.friendship + (good ? 6 : -2), 0, 100);
      addLift(i, float(c.day) * 24.f + 7.f, good ? 15 : -6, good ? kMoodHappy : kMoodSad);
      if (good) remember(i, kMemAdvice, c.day, p);
    }
  }
  // Their first words today about their life: how your advice went, a supper you missed, their birthday, yours
  bool lifeLine(const VillageCtx &c, int i, TalkSpecial &s) {
    NpcMemory &m = mem[size_t(i)];
    char w[260], t[300];
    if (m.stoodUp) {
      const bool party = m.stoodUp >= 2;
      const int k = m.stoodUp;
      m.stoodUp = 0;
      snprintf(w, sizeof w, "%s", k == 3 ? "You missed my dance last night. I kept looking at the gate. ...Next time, then."
                                  : k == 4 ? "We kept a place laid for you at dinner last night. ...It stayed empty. Never mind."
                                  : party ? "You missed my party. Everyone asked where you'd got to. ...I kept you some cake, anyway."
                                          : "I waited supper for you last night. ...Never mind. It kept, more or less.");
      snprintf(t, sizeof t, "the traveller said they'd come to your %s last night and never came; say so, hurt but not unkind.", k == 3 ? "dance" : k == 4 ? "dinner party" : party ? "birthday party" : "supper");
      s = {w, t, {}, -1}; s.writtenOnly = true;
      return true;
    }
    if (m.adviceRes) {
      const int p = m.adviceProb, k = m.adviceChoice;
      const bool good = m.adviceRes == 1;
      const char *o = m.adviceJ >= 0 && size_t(m.adviceJ) < c.names.size() ? c.names[size_t(m.adviceJ)] : "them";
      m.adviceRes = 0; m.adviceProb = -1;
      static const char *kGood[kProbKinds][3] = {
          {"I said sorry to %s, like you told me. We had a good laugh about it in the end. Thank you.", "I gave it a few days, and %s came round on their own. You were right.",
           "I've stopped bothering with %s. And you know what? I feel lighter."},
          {"I told %s how I feel... and they feel the same! I can hardly believe it. Thank you!", "I've been getting to know %s, like you said. We get on so well!",
           "I've put %s out of my head. It's for the best. I'm all right, truly."},
          {"I took a day off, like you said. I feel like a new %s.", "I kept at it, and it's eased off. Thank you for the push.", "I tried something new - and I love it! I feel like myself again."},
          {"I went to the dance! I even danced. Twice. Thank you.", "I've been seeing more of my friends. The evenings fly by now.", "You kept your word - you came by. It's made all the difference."}};
      static const char *kBad[kProbKinds][3] = {
          {"I said sorry to %s like you said... and they just turned their back. Well.", "I gave it time, but %s and I are worse than ever.", "I stopped speaking to %s. Now I just miss them."},
          {"I told %s how I feel. They... don't. I could have died. Well, I didn't.", "I tried getting to know %s better. They hardly noticed me.", "I tried to forget %s. I can't."},
          {"I took a day off and spent it worrying. Never again.", "I kept at it, like you said. I'm worn to a thread.", "I tried something new. I was hopeless at it."},
          {"I went to the dance. I stood by the wall all night.", "I tried seeing more of my friends. They're all so busy.", "You said you'd come by more often. ...You didn't."}};
      snprintf(w, sizeof w, good ? kGood[p][k] : kBad[p][k], p == kProbWork ? (k == 0 ? "person" : o) : o);
      snprintf(t, sizeof t, "you took the traveller's advice (%s) about %s and it went %s; tell them.", kProbOpt[p][k],
               p == kProbQuarrel ? "a quarrel" : p == kProbCrush ? "someone you're sweet on" : p == kProbWork ? "being worn down by work" : "being lonely", good ? "well" : "badly");
      s = {w, t, {}, -1}; s.writtenOnly = true;
      return true;
    }
    if (birthdayToday(c, i) && m.bdayWished != c.day && m.talks) {
      m.bdayWished = c.day;
      if (level(i) >= 1) m.friendship = std::min(100, m.friendship + 2);
      const int age = int(ageOf(c, i));
      snprintf(w, sizeof w, young(c, i) ? "It's my birthday! I'm %d now. %d!" : "It's my birthday today - %d, would you believe. Don't tell anyone. Well - tell everyone.", age, age);
      snprintf(t, sizeof t, "it's your birthday today; you're %d. Tell the traveller, pleased.", age);
      s = {w, t, {"birthday"}, -1}; s.writtenOnly = true;
      return true;
    }
    if (myBirthdayToday(c.day) && level(i) >= 1 && m.bdayGift != c.day && !young(c, i)) {
      m.bdayGift = c.day;
      int item = level(i) >= 2 ? likes(c, i) : kItemFlowers;
      if (item < 0 || size_t(item) >= bag.size()) item = kItemFlowers;
      const bool room = bag[size_t(item)] < bagMax();
      if (room) ++bag[size_t(item)];
      snprintf(w, sizeof w, room ? "Happy birthday! Here - a little something for you: %s. Don't say I never give you anything."
                                 : "Happy birthday! I'd a little something for you, but your bag's full. The thought counts, doesn't it?", kErrandItems[item][0]);
      snprintf(t, sizeof t, "it's the traveller's birthday today; wish them happy birthday%s.", room ? " and give them a small present" : "");
      s = {w, t, {"birthday"}, -1}; s.writtenOnly = true;
      if (room) { lifeGift = item; lifeGiftFrom = i; }
      return true;
    }
    return false;
  }
  // takes the children born at the last newDay (main.cpp gives them a house, a look and later a villager)
  std::vector<int> takeBirths() { std::vector<int> b; b.swap(births); return b; }

  // ---- the matchmaker (kStoryCrush) ----
  // Who villager i is sweet on (-1: nobody): someone they could court who they get on well with
  int crushOf(const VillageCtx &c, int i) const {
    int best = -1, br = kRelFriend + 5;
    for (int j = 0; j < int(c.names.size()); ++j)
      if (canCourt(c, i, j) && !atOdds(i, j) && rel(c, i, j) > br) { br = rel(c, i, j); best = j; }
    return best;
  }
  bool matchOn() const { return match.stage >= 1 && match.stage <= 4; }
  // their favorite grows wild and is in season: bring it (else they've one put by)
  bool crushBring(const VillageCtx &c) const {
    const int it = likes(c, match.b);
    return c.forage && it >= kItemHerbs && it <= kItemBerries && inSeasonAhead(it, c.day);
  }
  // A secret villager i confides, or the next chapter of it (false: not now). One at a time; a few
  // days between one ending and the next.
  bool crushOffer(const VillageCtx &c, int i, TalkSpecial &s) {
    NpcMemory &m = mem[size_t(i)];
    if (!errandRoom() || givesErrand(i) || friendLevel(m.friendship) < 1 || young(c, i)) return false;
    int ch;
    if (!matchOn()) {
      if (match.stage == 5 && c.day - match.day < 3) return false;
      if (lastHelped_ == i || (match.stage == 5 && match.a == i && match.result == 1)) return false;
      const int b = crushOf(c, i);
      const uint32_t h = talkHash(c.seed * 0x2C1B3C6Du + uint32_t(c.day) * 911u + uint32_t(i) * 131u);
      if (b < 0 || (h & 3u) != 0u) return false;  // (a quarter of the days they might)
      match = Match{i, b, 0, c.day, -1, -1};
      ++life.crushes;
      ch = 1;
    } else if (match.a == i && match.stage < 3) {
      if (!canCourt(c, match.a, match.b)) { match.stage = 5; match.result = -1; match.day = c.day; return false; }  // (someone else got there first)
      ch = match.stage + 1;
      if (ch == 2 && !crushBring(c)) ch = 3;
      if (ch == 3 && match.day >= c.day) return false;  // (a night to find the nerve)
    } else return false;
    const StoryStep &st = kStory[kStoryCrush][ch - 1];
    Errand e;
    e.kind = st.kind; e.giver = i; e.story = kStoryCrush * 4 + ch; e.item = ch == 3 ? st.item : likes(c, match.b); e.count = ch == 2 ? st.count : 0;
    if (ch != 2) e.target = match.b;
    shelve();
    errand = e;
    s = storyLine(c, st.offer);
    ++m.errands;
    return true;
  }
  void finishCrush(const VillageCtx &c, int who) {
    const int ch = errand.story % 4;
    NpcMemory &m = mem[size_t(match.a)];
    ++favors; ++m.helped;
    remember(match.a, kMemHelp, c.day);
    m.friendship = std::min(100, m.friendship + kFriendHelp);
    match.stage = ch; match.day = c.day;
    if (ch == 3) { match.stage = 4; match.dateDay = c.hour < kDateAsk - 0.5f ? c.day : c.day + 1; }
    lastHelped_ = who;
    errand = Errand{};
    promote();
  }
  // The evening by the fire (main.cpp has the two meet there from kDateFrom on dateDay)
  bool dateTonight(const VillageCtx &c) const { return match.stage == 4 && match.dateDay == c.day && c.hour >= kDateFrom && c.hour < kDateTo; }
  // ... and the asking: yes or no, from how well they get on (you nearby: a little more nerve)
  bool dateAsk(const VillageCtx &c, bool youThere) {
    if (match.stage != 4) return false;
    const int a = match.a, b = match.b;
    const int r = rel(c, a, b);
    float p = 0.3f + 0.012f * float(r - kRelFriend) + (youThere ? 0.1f : 0.f);
    if (!canCourt(c, a, b)) p = 0.f;
    p = std::clamp(p, 0.f, 0.95f);
    const uint32_t h = talkHash(c.seed * 0x7A3F1C2Bu + uint32_t(match.dateDay) * 613u + uint32_t(a) * 7919u + uint32_t(b));
    const bool yes = float(h & 0xffffu) / 65536.f < p;
    const float now = float(c.day) * 24.f + c.hour;
    ++life.asked;
    match.stage = 5; match.result = yes ? 1 : 0; match.day = c.day;
    mem[size_t(a)].matchTold = mem[size_t(b)].matchTold = 0;
    if (yes) {
      ++life.matched;
      startCourting(c, a, b, c.day);
      for (int k : {a, b}) { mem[size_t(k)].friendship = std::min(100, mem[size_t(k)].friendship + kFriendMatch); addLift(k, now, 30, kMoodElated); }
      remember(a, kMemMatch, c.day, -1, b); remember(b, kMemMatch, c.day, -1, a);
    } else {
      addLift(a, now, -24, kMoodSad);
      relAdd(c, a, b, -3);
    }
    return yes;
  }
  // What villager i says about how the evening went, once (false: nothing to say)
  bool matchLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (match.stage != 5 || match.result < 0 || (i != match.a && i != match.b) || size_t(i) >= mem.size() || mem[size_t(i)].matchTold) return false;
    mem[size_t(i)].matchTold = 1;
    const char *o = c.names[size_t(i == match.a ? match.b : match.a)];
    char w[220], t[300];
    if (match.result == 1 && i == match.a) {
      snprintf(w, sizeof w, "%s said yes! I still can't believe it. I'd never have found the nerve without you. Thank you, truly.", o);
      snprintf(t, sizeof t, "%s said yes when you asked them out by the fire. Thank the traveller, overjoyed: you'd never have found the nerve without them.", o);
    } else if (match.result == 1) {
      snprintf(w, sizeof w, "So it was you who carried that note! %s and I... well. Thank you. I'd been hoping they'd ask.", o);
      snprintf(t, sizeof t, "the traveller carried %s's note, and now you and %s are courting. Thank them shyly: you'd been hoping %s would ask.", o, o, o);
    } else if (i == match.a) {
      snprintf(w, sizeof w, "%s said no. Kindly, but no. ...It's all right. Thank you for helping me be brave.", o);
      snprintf(t, sizeof t, "%s turned you down, kindly, by the fire. Tell the traveller it's all right, a little sad; thank them for helping you be brave.", o);
    } else {
      snprintf(w, sizeof w, "I had to tell %s no. I hope they're all right. It took courage to ask, I know.", o);
      snprintf(t, sizeof t, "you turned %s down when they asked you out. Tell the traveller you hope %s is all right; it took courage.", o, o);
    }
    s = {w, t, {o}, -1};
    s.writtenOnly = true;
    return true;
  }
  // The wedding: an invitation (the day before, or that morning), or a word at it (false: nothing new)
  bool weddingLine(const VillageCtx &c, int i, TalkSpecial &s) {
    int k = -1;
    const int ph = weddingPhase(c, &k);
    if (ph == 0 || k < 0 || size_t(i) >= mem.size()) return false;
    NpcMemory &m = mem[size_t(i)];
    const Couple &e = couples[size_t(k)];
    if (m.wedHeard == e.wedDay * 4 + ph) return false;
    if (ph == 3 && m.wedHeard >= e.wedDay * 4) { m.wedHeard = e.wedDay * 4 + ph; return false; }  // (told already: no more)
    m.wedHeard = e.wedDay * 4 + ph;
    const char *a = c.names[size_t(e.a)], *b = c.names[size_t(e.b)];
    const bool ours = i == e.a || i == e.b;
    const char *o = ours ? c.names[size_t(i == e.a ? e.b : e.a)] : "";
    const char *when = ph == 1 ? "tomorrow" : "this afternoon";
    char w[220], t[300];
    if (ph == 3 && ours) {
      snprintf(w, sizeof w, "You came! Isn't it a beautiful day for it? %s looks wonderful.", o);
      snprintf(t, sizeof t, "it's your wedding to %s, on the green right now, and the traveller came. Welcome them, glowing.", o);
    } else if (ph == 3) {
      snprintf(w, sizeof w, "Don't they look happy? %s and %s! I always knew those two would.", a, b);
      snprintf(t, sizeof t, "%s and %s are being married on the green right now. Say how happy they look.", a, b);
    } else if (ours) {
      snprintf(w, sizeof w, "%s and I are getting married %s! On the green, by the fire, at three. You will come?", o, when);
      snprintf(t, sizeof t, "you and %s are getting married %s, on the green by the fire at three o'clock. Invite the traveller.", o, when);
    } else {
      snprintf(w, sizeof w, "Have you heard? %s and %s are getting married %s, on the green at three! The whole village will be there.", a, b, when);
      snprintf(t, sizeof t, "%s and %s are getting married %s on the green at three o'clock. Tell the traveller; the whole village will be there.", a, b, when);
    }
    s = {w, t, {ours ? o : a}, -1};
    if (!ours) s.must.push_back(b);
    if (ph != 3) s.must.push_back(ph == 1 ? "tomorrow" : "afternoon");
    return true;
  }
  // ---- families ----
  // What villager i would tell you about their family, in order (each once: NpcMemory::kinTold):
  // first those on the island, then those who aren't. kind: kKin; who: the villager (or -1, then
  // gone: the index into Families::gone).
  struct KinFact { int kind, who, gone; };
  std::vector<KinFact> familyFacts(const VillageCtx &c, int i) const {
    std::vector<KinFact> v;
    if (!c.fam || i < 0 || i >= c.fam->n) return v;
    for (int j = 0; j < c.fam->n; ++j) if (const int k = c.fam->kin(i, j); k && !passed(j)) v.push_back({k, j, -1});  // (passed on: told as gone)
    std::stable_sort(v.begin(), v.end(), [](const KinFact &x, const KinFact &y) { return x.kind < y.kind; });
    for (size_t g = 0; g < c.fam->gone[size_t(i)].size(); ++g) v.push_back({c.fam->gone[size_t(i)][g].kin, -1, int(g)});
    return v;
  }
  // The next thing villager i tells you about their family (false: nothing more, or not today)
  bool familyLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (!c.fam || size_t(i) >= mem.size()) return false;
    NpcMemory &m = mem[size_t(i)];
    const std::vector<KinFact> v = familyFacts(c, i);
    if (m.kinTold >= int(v.size()) || m.talks < 1) return false;
    const KinFact f = v[size_t(m.kinTold)];
    const std::string sur = c.fam->surnameOf(i);
    char w[240], t[320];
    if (f.who >= 0) {
      const char *j = c.names[size_t(f.who)];
      const std::string vj = c.villageOf(i, f.who);
      const int years = 4 + int(talkHash(c.seed + uint32_t(std::min(i, f.who)) * 31u) % uint32_t(std::max(4.f, std::min(ageOf(c, i), ageOf(c, f.who)) - 22.f)));
      switch (f.kind) {
        case kKinPartner:
          snprintf(w, sizeof w, "%s and I have been married %d years now. Still makes me laugh every single day.", j, years);
          snprintf(t, sizeof t, "you and %s have been married %d years; they still make you laugh every day.", j, years);
          break;
        case kKinParent:
          snprintf(w, sizeof w, vj.empty() ? "Have you met %s? My parent. Still tells me how to do everything, mind!" : "My parent %s lives over in %s. I should visit more.", j, vj.c_str());
          snprintf(t, sizeof t, "%s is your parent%s%s. Say something fond about them.", j, vj.empty() ? "" : ", living in ", vj.c_str());
          break;
        case kKinChild:
          snprintf(w, sizeof w, vj.empty() ? "%s's my child, you know. All grown up now. I'm so proud of them." : "My child %s lives over in %s now. All grown up!", j, vj.c_str());
          snprintf(t, sizeof t, "%s is your grown child%s%s. Say you're proud of them.", j, vj.empty() ? "" : ", living in ", vj.c_str());
          break;
        case kKinSibling:
          if (!vj.empty()) snprintf(w, sizeof w, "My sibling %s lives over in %s. We %ss are spread far and wide!", j, vj.c_str(), sur.c_str());
          else snprintf(w, sizeof w, "%s's my sibling. We fought like cats as children. Now I couldn't do without them.", j);
          snprintf(t, sizeof t, "%s is your sibling%s%s. You fought as children but are close now.", j, vj.empty() ? "" : ", living in ", vj.c_str());
          break;
        case kKinInLaw:
          snprintf(w, sizeof w, "%s? Family, by marriage. We get on, most days!", j);
          snprintf(t, sizeof t, "%s is your in-law, family by marriage. Say you get on, most days.", j);
          break;
        default:
          snprintf(w, sizeof w, "Did you know %s is my %s? The %ss go back a long way on this island.", j, kKinWord[f.kind], sur.c_str());
          snprintf(t, sizeof t, "%s is your %s; the %s family goes back a long way on the island.", j, kKinWord[f.kind], sur.c_str());
      }
      s = {w, t, {j}, f.kind == kKinPartner ? years : -1};
    } else {
      const Absent &g = c.fam->gone[size_t(i)][size_t(f.gone)];
      const char *nm = g.name.c_str();
      if (g.where == kGoneLate && g.day >= 0) {  // (passed on since you came)
        if (g.kin == kKinPartner) snprintf(w, sizeof w, "Some mornings I still set out two cups for %s. Silly, maybe. It keeps them close.", nm);
        else snprintf(w, sizeof w, "My %s %s is gone now, but I tell their stories to anyone who'll listen. You've heard a few!", kKinWord[g.kin], nm);
        snprintf(t, sizeof t, "your %s %s passed on not long ago; you keep their memory close.", kKinWord[g.kin], nm);
      } else if (g.kin == kKinPartner && g.where == kGoneLate) {
        snprintf(w, sizeof w, "My partner %s passed on some years ago. I still set out two cups some mornings.", nm);
        snprintf(t, sizeof t, "your partner %s died some years ago; you still miss them. Say so gently.", nm);
      } else if (g.kin == kKinPartner) {
        snprintf(w, sizeof w, "My partner %s works in the city across the water. Letters every week, mind.", nm);
        snprintf(t, sizeof t, "your partner %s works in the city across the water and writes every week.", nm);
      } else if (g.where == kGoneLate) {
        snprintf(w, sizeof w, "My parent %s taught me everything I know. Gone a long while now, but I miss them every day.", nm);
        snprintf(t, sizeof t, "your parent %s died long ago; they taught you everything you know.", nm);
      } else {
        snprintf(w, sizeof w, "My parent %s moved to the city years ago. Writes every winter, without fail.", nm);
        snprintf(t, sizeof t, "your parent %s moved to the city years ago and writes every winter.", nm);
      }
      s = {w, t, {nm}, -1};
    }
    ++m.kinTold;
    return true;
  }
  // For the language model: villager i's family, as a list (empty: none)
  std::string familySummary(const VillageCtx &c, int i) const {
    std::string o;
    for (const KinFact &f : familyFacts(c, i)) {
      std::string one;
      if (f.who >= 0) one = std::string(c.names[size_t(f.who)]) + " (your " + kKinWord[f.kind] + ")";
      else { const Absent &g = c.fam->gone[size_t(i)][size_t(f.gone)]; one = g.name + " (your " + kKinWord[g.kin] + (g.where == kGoneLate ? ", died years ago)" : ", in the city)"); }
      o += (o.empty() ? "" : ", ") + one;
    }
    int st = 0;
    const int p = partnerOf(c, i, &st);
    if (p >= 0 && st != kMarried) o += (o.empty() ? "" : ", ") + std::string(c.names[size_t(p)]) + (st == kEngaged ? " (engaged to you)" : " (courting you)");
    if (sweet == i) o += std::string(o.empty() ? "" : ", ") + "the traveller (" + (sweetStage == kCourting ? "your sweetheart" : sweetStage == kEngaged ? "engaged to you" : "your partner, married to you") + ")";
    return o;
  }
  // ---- asked about (ASK ABOUT... in the talk menu: kAsk) ----
  // "Alva", "Alva and Bram", "Alva, Bram and Cora", "Alva, Bram, Cora and others"
  static std::string nameList(const std::vector<std::string> &v) {
    std::string o;
    const size_t n = std::min<size_t>(v.size(), 3);
    for (size_t k = 0; k < n; ++k) o += (k == 0 ? "" : k + 1 == n && v.size() <= 3 ? " and " : ", ") + v[k];
    if (v.size() > 3) o += " and others";
    return o;
  }
  // Joins phrases: "a", "a and b", "a, b and c"
  static std::string andList(const std::vector<std::string> &v) {
    std::string o;
    for (size_t k = 0; k < v.size(); ++k) o += (k == 0 ? "" : k + 1 == v.size() ? " and " : ", ") + v[k];
    return o;
  }
  // Villager i's family as they'd name it, kind by kind (kKin; by[kind]: names): their kin on the island
  // (Families), the children they've had and, for one of the young, their parents and siblings
  // (Village::children). youParent: you're one of their parents.
  void kinByKind(const VillageCtx &c, int i, std::vector<std::vector<std::string>> &by, bool &youParent) const {
    by.assign(11, {});
    youParent = false;
    const int n = int(c.names.size());
    auto nm = [&](int j) { return std::string(c.names[size_t(j)]); };
    for (const KinFact &f : familyFacts(c, i)) if (f.who >= 0 && f.kind > 0 && f.kind < 11) by[size_t(f.kind)].push_back(nm(f.who));
    const int k0 = childOf(i);
    if (k0 >= 0) {
      const Child &ch = children[size_t(k0)];
      for (const int p : {ch.pa, ch.pb})
        if (p == kYou) youParent = true;
        else if (p >= 0 && p < n && !passed(p)) by[kKinParent].push_back(nm(p));
      for (size_t k = 0; k < children.size(); ++k) {
        const Child &o = children[k];
        if (int(k) == k0 || !(parentOf(o, ch.pa) || (ch.pb != -1 && parentOf(o, ch.pb))) || (o.npc >= 0 && passed(o.npc))) continue;
        by[kKinSibling].push_back(o.npc >= 0 && o.npc < n ? nm(o.npc) : o.name);
      }
    }
    for (const Child &o : children)
      if (parentOf(o, i) && !(o.npc >= 0 && passed(o.npc))) by[kKinChild].push_back(o.npc >= 0 && o.npc < n ? nm(o.npc) : o.name);
  }
  // Asked about their family: everyone, in a breath (and they've told you all of it: NpcMemory::kinTold)
  void askFamily(const VillageCtx &c, int i, TalkSpecial &s) {
    static const char *kPlural[] = {"", "partners", "parents", "children", "siblings", "grandparents", "grandchildren",
                                    "aunts and uncles", "nieces and nephews", "cousins", "in-laws"};
    std::vector<std::vector<std::string>> by; bool youParent = false;
    kinByKind(c, i, by, youParent);
    std::vector<std::vector<std::string>> byLost(11), byAway(11);
    if (c.fam && i >= 0 && i < c.fam->n)
      for (const Absent &g : c.fam->gone[size_t(i)]) if (g.kin > 0 && g.kin < 11) (g.where == kGoneLate ? byLost : byAway)[size_t(g.kin)].push_back(g.name);
    if (const int k0 = childOf(i); k0 >= 0)  // (one of the young: a parent who's passed on)
      for (const int p : {children[size_t(k0)].pa, children[size_t(k0)].pb})
        if (p >= 0 && size_t(p) < c.names.size() && passed(p)) byLost[kKinParent].push_back(c.names[size_t(p)]);
    std::string first;
    auto phrases = [&](const std::vector<std::vector<std::string>> &b) {  // "my parents Elin and Gustav", kind by kind
      std::vector<std::string> o;
      for (int k = 1; k < 11; ++k) {
        if (b[size_t(k)].empty()) continue;
        if (first.empty()) first = b[size_t(k)][0];
        o.push_back(std::string("my ") + (b[size_t(k)].size() > 1 ? kPlural[k] : kKinWord[k]) + " " + nameList(b[size_t(k)]));
      }
      return o;
    };
    const std::vector<std::string> here = phrases(by), lost = phrases(byLost), away = phrases(byAway);
    const bool yours = sweet == i;
    std::string open = youParent ? "You're my parent, silly! " : yours && sweetStage == kMarried ? "Well, there's you, love! "
                     : yours && sweetStage == kEngaged ? "There's you, soon enough! " : "";
    auto say = [&](size_t nh, bool l, bool a, bool more) {
      std::string o = open;
      if (nh) o += std::string(open.empty() ? "There's " : "And there's ") + andList(std::vector<std::string>(here.begin(), here.begin() + long(nh))) + (more ? ", and more besides." : ".");
      else if (open.empty() && lost.empty() && away.empty()) o += "No family on the island, I'm afraid. Just me and my neighbours!";
      if (l && !lost.empty()) o += std::string(o.empty() ? "" : " ") + "I lost " + andList(lost) + ". I miss them still.";
      if (a && !away.empty()) o += std::string(o.empty() ? "" : " ") + "Then " + andList(away) + (away.size() > 1 || away[0].find(" and ") != std::string::npos ? " live" : " lives") + " across the water.";
      return o;
    };
    std::string w = say(here.size(), true, true, false);
    if (w.size() > 168) w = say(here.size(), true, false, false);
    if (w.size() > 168) w = say(here.size(), false, false, false);
    for (size_t nh = here.size(); w.size() > 168 && nh > 1; ) w = say(--nh, false, false, true);
    s = {w, "", {}, -1};
    if (!first.empty() && w.find(first) != std::string::npos) s.must.push_back(first);
    s.writtenOnly = true;
    if (size_t(i) < mem.size()) mem[size_t(i)].kinTold = std::max(mem[size_t(i)].kinTold, int(familyFacts(c, i).size()));
  }
  // Asked about themselves: their age, their work and their village (the age the one number)
  void askSelf(const VillageCtx &c, int i, TalkSpecial &s) {
    const char *const *kNature = kNatureWords;
    const int age = int(ageOf(c, i));
    const int g = c.groupOf(i);
    const std::string vil = size_t(g) < c.villages.size() && !c.villages[size_t(g)].empty() ? c.villages[size_t(g)] : std::string("the village");
    const char *nature = kNature[std::clamp(c.traitOf(i), 0, 9)];
    if (size_t(i) < mem.size()) mem[size_t(i)].tasteKnown |= 8;  // (the book shows their age and nature now)
    char w[360];
    if (age < 14) {
      snprintf(w, sizeof w, age < 4 ? "Me! I'm %d! ...Is it nap time?" : "I'm %d! I live in %s and I'm going to be the fastest runner on the whole island.",
               age, vil.c_str());
    } else {
      const int jb = job(i), rj = size_t(i) < retiredJob.size() ? retiredJob[size_t(i)] : kJobNone;
      std::string work = jb != kJobNone ? std::string("the ") + kJobName[jb] + " here in " + vil
                       : rj != kJobNone ? std::string("the old ") + kJobName[rj] + " of " + vil + ", retired now"
                       : age < 20 ? "still finding my way, here in " + vil : "happy keeping a quiet life here in " + vil;
      const int co = companyOf(c, i);
      snprintf(w, sizeof w, "Me? I'm %d, and I'm %s. Folk say I'm %s.%s", age, work.c_str(), nature,
               co == kCompanyClose ? " And I do love company - the more visits the better!"
               : co == kCompanyFree ? " I like my own company, mind. A visit now and then suits me best." : "");
      if (co != kCompanyEasy && size_t(i) < mem.size()) mem[size_t(i)].tasteKnown |= 32;
    }
    s = {w, "", {}, age};
    s.writtenOnly = true;
  }
  // Asked who their friends are (and, once you're friendly, who they don't get on with)
  void askFriends(const VillageCtx &c, int i, TalkSpecial &s) {
    std::vector<std::string> fr, rv;
    for (const int j : friendsOf(c, i)) if (!passed(j) && j != sweet) fr.push_back(c.names[size_t(j)]);
    for (const int j : rivalsOf(c, i)) if (!passed(j)) rv.push_back(c.names[size_t(j)]);
    const int q = quarrelWith(i);
    std::string w = fr.empty() ? "Friends? I keep to myself, mostly. Folk are kind enough, mind."
                  : fr.size() == 1 ? "There's " + fr[0] + ". We look out for each other."
                  : "Oh, " + nameList(fr) + ". Couldn't ask for better.";
    if (level(i) < 1) { if (!rv.empty() || q >= 0) w += " The rest I keep to myself, till I know you better."; }
    else if (q >= 0 && !passed(q)) w += std::string(" ") + c.names[size_t(q)] + " and I had words lately. I'd rather not talk about it.";
    else if (!rv.empty()) w += std::string(" As for ") + rv[0] + "... we just don't see eye to eye.";
    s = {w, "", {}, -1};
    if (!fr.empty()) s.must.push_back(fr[0]);
    s.writtenOnly = true;
  }
  // Asked what they make of you: how well you know each other, and anything more
  void askYou(const VillageCtx &c, int i, TalkSpecial &s) {
    const int lv = level(i), f = size_t(i) < mem.size() ? mem[size_t(i)].friendship : 0;
    const int k0 = childOf(i);
    std::string w;
    if (k0 >= 0 && children[size_t(k0)].pb == kYou) w = "You're the best! Well... after the boats. No, you're the best!";
    else if (sweet == i) w = sweetStage == kMarried ? "You? You're my whole heart, you daft thing. Always will be."
                           : sweetStage == kEngaged ? "I'm going to marry you! What more is there to say?"
                           : "I'd say I'm a little sweet on you. As if you hadn't noticed!";
    else if (f < 0) w = "Honestly? We got off on the wrong foot, you and I. But there's time yet.";
    else if (size_t(i) < mem.size() && mem[size_t(i)].talks <= 1) w = "We've barely met! But you seem nice enough.";
    else w = lv == 0 ? "You're still a new face to me. Stop by more often and we'll see!"
           : lv == 1 ? "You're good company. I'm always glad when you stop by."
           : lv == 2 ? "A friend, that's what you are. A good one."
           : "One of my dearest friends, and don't let it go to your head!";
    (void)c;
    s = {w, "", {}, -1};
    s.writtenOnly = true;
  }
  // Asked who's courting: the couples of their village who are courting or engaged (and their own)
  void askCourting(const VillageCtx &c, int i, TalkSpecial &s) {
    std::vector<std::string> v;
    for (const Couple &k : couples) {
      if (k.stage == kMarried || passed(k.a) || passed(k.b) || k.a == i || k.b == i) continue;
      if (c.groupOf(k.a) != c.groupOf(i) && c.groupOf(k.b) != c.groupOf(i)) continue;
      v.push_back(std::string(c.names[size_t(k.a)]) + " and " + c.names[size_t(k.b)] + (k.stage == kEngaged ? ", engaged now" : ""));
    }
    // their own: you, or a partner (courting, engaged or married: the couples, or a family's own pair)
    std::string w;
    int st = kCourting;
    const int pt = sweet == i ? -1 : partnerOf(c, i, &st);
    if (sweet == i)
      w = sweetStage == kCourting ? "Us, of course! Who else?" : sweetStage == kEngaged ? "Us! We're engaged, remember? I'm counting the days."
                                                                                  : "Courting? I'm married to you, love! That's the end of my courting.";
    else if (pt >= 0) {
      const std::string nm = c.names[size_t(pt)];
      w = st == kCourting ? nm + " and me! Don't tell everyone. ...Well, everyone knows."
          : st == kEngaged ? nm + " and me - we're engaged now! The wedding's not far off."
                           : "Not me - I'm married to " + nm + ". My courting days are long done.";
    }
    if (!v.empty()) {
      const std::string l = v.size() > 2 ? v[0] + "; " + v[1] + "; and more" : v.size() > 1 ? v[0] + "; and " + v[1] : v[0];
      w += std::string(w.empty() ? "" : " ") + (w.empty() ? "Well, there's " : "And there's ") + l + ".";
      if (w.size() <= 130) w += " Love's in the air!";
    } else if (w.empty()) w = "Nobody, that I've heard! Though I've my suspicions about one or two...";
    s = {w, "", {}, -1};
    s.writtenOnly = true;
  }
  // ---- your party ----
  static constexpr float kPartyFrom = 18.f, kPartyTo = 22.f;
  // The evening an invitation now is for: tonight if it's not too late to ask, else tomorrow
  int partyEvening(const VillageCtx &c) const { return partyDay >= c.day ? partyDay : c.hour < 17.f ? c.day : c.day + 1; }
  std::vector<int> partyGuests(int day) const {
    std::vector<int> v;
    for (size_t i = 0; i < mem.size(); ++i) if (mem[i].partyFor == day && !passed(int(i))) v.push_back(int(i));
    return v;
  }
  // The kinds you can throw that evening: a dinner and a dance always; your birthday (that evening, or a day either side);
  // one for you two when you're married
  bool partyKindOk(const VillageCtx &c, int k) const {
    const int ev = partyEvening(c);
    if (k == kPartyBirthday) return myBirthday >= 0 && (myBirthdayToday(ev) || myBirthdayToday(ev - 1) || myBirthdayToday(ev + 1));
    if (k == kPartyCouple) return sweet >= 0 && sweetStage == kMarried && !passed(sweet);
    return k == kPartyDinner || k == kPartyDance;
  }
  bool partyAnnivNear(int ev) const {
    for (int d = -3; d <= 3; ++d) if (annivYears(ev + d)) return true;
    return false;
  }
  std::string partyKindLabel(int k, int ev) const { return k == kPartyCouple && partyAnnivNear(ev) ? "YOUR ANNIVERSARY" : kPartyKindName[std::clamp(k, 0, kPartyKinds - 1)]; }
  // A party's planned for the evening invitations are for (asking more guests doesn't ask the kind again)
  bool partyPlanned(const VillageCtx &c) const { return partyDay >= c.day; }
  void partyPlan(const VillageCtx &c, int k) { partyKind = std::clamp(k, 0, kPartyKinds - 1); partyDay = partyEvening(c); }
  // Can villager i be asked (the talk menu's 0)? A neighbour of your house's village, grown, met, not on a trip
  bool canInvite(const VillageCtx &c, int i) const {
    return c.home && homeOwned() && size_t(i) < mem.size() && mem[size_t(i)].talks > 0 && !young(c, i) && !passed(i) && c.groupOf(i) == c.homeGroup && c.spiritOf(i) < 0;
  }
  // You ask villager i to your party: 1 yes, 0 no thank you, -1 can't be asked. Their answer goes by how well you
  // know them, how they like company, their mood and nature; your sweetheart and close friends always come.
  int invite(const VillageCtx &c, int i, std::string &line) {
    if (!canInvite(c, i)) return -1;
    NpcMemory &m = mem[size_t(i)];
    const int day = partyEvening(c), lv = level(i), tr = c.traitOf(i) % 10;
    const char *when = day == c.day ? "tonight" : "tomorrow evening";
    char w[220];
    if (m.partyFor == day) { snprintf(w, sizeof w, "I'll be there %s, don't you worry! Six o'clock, your place.", when); line = w; return 1; }
    const uint32_t h = talkHash(c.seed * 0x51ED27u + uint32_t(day) * 7919u + uint32_t(i) * 131u);
    const Mood md = mood(c, i);
    m.partyAsked = day;
    auto no = [&](const char *t) { line = t; return 0; };
    if (upset(i)) return no("A party? After the way you've been? ...I don't think so.");
    if (md.kind == kMoodUnwell) return no("Oh, I'd love to, but I'm not well at all. Next time, I promise.");
    const int comp = companyOf(c, i), g = c.groupOf(i);
    const bool goodName = repLevel(g, kRepKind) >= 2 || repLevel(g, kRepCharm) >= 2;  // (a good name: harder to say no to)
    const bool sure = i == sweet || lv >= 3 || comp == kCompanyClose || (lv >= 2 && (goodName || partyKind == kPartyBirthday));
    if (!sure) {
      if (lv < 1 && tr != kTraitCheerful && tr != kTraitJoker && !goodName) return no("A party? Oh - that's kind, but we hardly know each other yet.");
      if (comp == kCompanyFree && (h & 3u) == 0u) return no("That's kind of you. But parties aren't really for me - I'd sooner a quiet evening in.");
      if (md.kind == kMoodTired && (h & 1u)) return no("I'm worn out, to be honest. I'd be asleep in my soup. Another time?");
      if (partyKind == kPartyDance && (tr == kTraitShy || tr == kTraitGrumpy) && (h & 4u))
        return no(tr == kTraitShy ? "A dance? Oh... I'd only stand by the wall all night. You'll have more fun without me." : "Dancing? Me? No, thank you. My knees have opinions.");
      if (repLevel(g, kRepTrouble) >= 2 && tr != kTraitJoker && (h & 8u)) return no("I've heard what goes on when you're about. I think I'll keep out of it, thanks.");
    }
    m.partyFor = day;
    partyDay = day;
    const bool anniv = partyKind == kPartyCouple && partyAnnivNear(day);
    if (i == sweet && partyKind == kPartyCouple) snprintf(w, sizeof w, "A party for the two of us? %s I'll help you set out the chairs.", anniv ? "For our anniversary! Oh, love." : "Oh, I like that.");
    else if (i == sweet) snprintf(w, sizeof w, "Your party? Of course I'll come - I'll be first through the gate %s!", when);
    else if (partyKind == kPartyBirthday) snprintf(w, sizeof w, "Your birthday party? I wouldn't miss it! %s at yours - I'll bring you a little something.", day == c.day ? "Tonight" : "Tomorrow evening");
    else if (partyKind == kPartyCouple) snprintf(w, sizeof w, "%s I'd be honoured. I'll come %s.", anniv ? "A party for your anniversary? How lovely -" : "A party for the two of you? How lovely -", when);
    else if (partyKind == kPartyDance && (comp == kCompanyClose || tr == kTraitCheerful)) snprintf(w, sizeof w, "A dance! I'll dust off my good shoes. %s at your place - save me a dance!", day == c.day ? "Tonight" : "Tomorrow evening");
    else if (comp == kCompanyClose) snprintf(w, sizeof w, "A party! Oh, I love a party. %s at your place? I'll be there with bells on!", day == c.day ? "Tonight" : "Tomorrow evening");
    else if (tr == kTraitGrumpy) snprintf(w, sizeof w, "Hmph. A party. ...Fine. I'll come %s. Don't expect me to dance.", when);
    else if (tr == kTraitJoker) snprintf(w, sizeof w, "Is there food? There'd better be food. Ha! Yes, I'll come %s.", when);
    else snprintf(w, sizeof w, "How lovely - yes, I'll come %s. Six o'clock at your house?", when);
    line = w;
    return 1;
  }
  // A guest arrives at your party (main.cpp): a dish from your bag for them if there's one (returns it, -1: none)
  int partyArrive(int i) {
    if (partyCame.size() < mem.size()) partyCame.resize(mem.size(), 0);
    if (partyFed.size() < mem.size()) partyFed.resize(mem.size(), 0);
    if (size_t(i) >= partyCame.size() || partyCame[size_t(i)]) return -2;
    partyCame[size_t(i)] = 1;
    partyFed[size_t(i)] = 0;
    partyGiftNow = -1;
    if (partyKind == kPartyBirthday) {  // a present for you (a thing of their trade, else wildflowers)
      int it = stallGood(job(i), seasonOf(partyDay), 0);
      if (it < 0 || size_t(it) >= bag.size()) it = kItemFlowers;
      if (bag[size_t(it)] < bagMax()) { ++bag[size_t(it)]; partyGiftNow = it; ++partyGifts; }
    }
    for (int d = 0; d < kDishCount; ++d)
      if (bag[size_t(dishItem(d))] > 0) { --bag[size_t(dishItem(d))]; partyFed[size_t(i)] = 1; return dishItem(d); }
    return -1;
  }
  // The guests mingle (main.cpp, every half hour of the evening): two who've come and haven't yet, by chance (two at
  // odds first: they can't avoid each other). Two at odds make up, or have words again; two who hardly know each other
  // may hit it off (chemistry, their natures, a dance helps); friends chat as anywhere. Returns what happened, to follow
  // "A AND B " on screen ("": nothing to tell); a and b are the two.
  std::string partyMingle(const VillageCtx &c, int &a, int &b) {
    a = b = -1;
    std::vector<int> here;
    for (size_t i = 0; i < partyCame.size() && i < c.names.size(); ++i) if (partyCame[i] && !passed(int(i))) here.push_back(int(i));
    if (here.size() < 2) return "";
    std::vector<std::pair<int, int>> cand;
    for (size_t x = 0; x < here.size(); ++x)
      for (size_t y = x + 1; y < here.size(); ++y) {
        const std::pair<int, int> p{here[x], here[y]};
        if (std::find(partyPairs.begin(), partyPairs.end(), p) == partyPairs.end()) cand.push_back(p);
      }
    if (cand.empty()) return "";
    const uint32_t h = talkHash(c.seed * 0x2545F491u + uint32_t(partyDay) * 977u + uint32_t(++partyMingles) * 2654435761u);
    std::pair<int, int> p = cand[h % cand.size()];
    for (const auto &q : cand) if (atOdds(q.first, q.second)) { p = q; break; }
    partyPairs.push_back(p);
    a = p.first; b = p.second;
    const int r = rel(c, a, b), ta = c.traitOf(a) % 10, tb = c.traitOf(b) % 10, pc = pairChem(c, a, b);
    const float roll = float((h >> 8) & 0xffffu) / 65536.f;
    auto rowed = [&]() {
      if (partyRow.size() < mem.size()) partyRow.resize(mem.size(), 0);
      partyRow[size_t(a)] = partyRow[size_t(b)] = 1;
      ++partySour;
      return std::string("HAD WORDS - THE PARTY WENT QUIET FOR A MOMENT");
    };
    if (atOdds(a, b)) {
      float pm = 0.45f + (partyKind == kPartyDinner ? 0.1f : 0.f) + 0.08f * float(pc);
      for (int t : {ta, tb}) { if (t == kTraitWarm || t == kTraitWise) pm += 0.12f; if (t == kTraitGrumpy) pm -= 0.12f; }
      if (roll < pm) { makeUp(c, a, b, false); ++partyMet; return "MADE UP AT YOUR PARTY"; }
      relAdd(c, a, b, -6);
      return rowed();
    }
    if (r < kRelFriend) {  // hardly know each other (or don't much like each other)
      float pg = 0.42f + 0.12f * float(pc) + (r < kRelRival ? -0.25f : 0.f) + (partyKind == kPartyDance ? 0.08f : 0.f);
      for (int t : {ta, tb}) { if (t == kTraitCheerful || t == kTraitWarm || t == kTraitJoker) pg += 0.08f; if (t == kTraitShy) pg -= 0.1f; }
      if (roll < std::clamp(pg, 0.1f, 0.9f)) {
        relAdd(c, a, b, 10);
        ++partyMet;
        if (rel(c, a, b) >= kRelFriend) { addGossip(kGossipFriends, a, b, c.day); return "HIT IT OFF AT YOUR PARTY"; }
        return partyKind == kPartyDance ? "DANCED TOGETHER" : "GOT TALKING";
      }
      if (r < kRelRival && roll > 0.85f) { relAdd(c, a, b, -6); return rowed(); }
      return "";  // (polite nods)
    }
    if (chatTogether(c, a, b) == 1) return rowed();
    ++partyMet;
    return partyKind == kPartyDance ? "DANCED TOGETHER" : "";
  }
  // The party's over: how it went for each guest, from the food (a dinner most), the music (a dance most), enough company,
  // guests getting on (or a row, worst for the two who had words), the kind (a birthday's a birthday; your partner at a
  // party for you two), and your name (a famous troublemaker sets the worriers and the shy on edge); friendship and a
  // shared memory. A great night is talked about. Returns how many came; `say` gets the night in a few words.
  int partyEnd(const VillageCtx &c, std::string &say) {
    const int day = partyDay, kind = partyKind;
    const std::vector<int> g = partyGuests(day);
    int came = 0, fed = 0, hows = 0, asked = 0;
    for (size_t i = 0; i < mem.size(); ++i) asked += mem[i].partyAsked == day;
    for (int i : g) if (size_t(i) < partyCame.size() && partyCame[size_t(i)]) { ++came; fed += partyFed[size_t(i)]; }
    const int hg = c.homeGroup;
    for (int i : g) {
      NpcMemory &m = mem[size_t(i)];
      m.partyWhen = day; m.partyFor = -1;
      if (size_t(i) >= partyCame.size() || !partyCame[size_t(i)]) { m.partyHow = -1; continue; }
      const bool fedI = partyFed[size_t(i)] != 0, music = partyDanced > 0;
      const int tr = c.traitOf(i) % 10;
      int how = kind == kPartyDinner ? (fedI ? 2 : -1) : int(fedI);
      how += kind == kPartyDance ? (music ? 2 : -1) : int(music);
      how += came >= 3;
      how += partyMet > 0 && came >= 2;
      if (partySour) how -= 1;
      if (size_t(i) < partyRow.size() && partyRow[size_t(i)]) how -= 1;
      if (kind == kPartyBirthday) how += 1;
      if (kind == kPartyCouple && i == sweet) how += 2;
      if (repLevel(hg, kRepTrouble) >= 2 && (tr == kTraitWorrier || tr == kTraitShy)) how -= 1;
      how = std::clamp(how, 0, 3);
      m.partyHow = how;
      hows += how;
      if (m.upsetDay < 0) m.friendship = std::min(100, m.friendship + 3 + 2 * how);
      if (kind == kPartyCouple && i == sweet && !annivHonour(c, i)) m.friendship = std::min(100, m.friendship + 4);
      remember(i, kMemParty, day, how);
    }
    const bool great = came >= 3 && hows * 2 >= 5 * came;  // (on average 2.5 of 3)
    std::string what = kind == kPartyDinner ? "YOUR DINNER" : kind == kPartyDance ? "YOUR DANCE" : kind == kPartyBirthday ? "YOUR BIRTHDAY PARTY" : partyAnnivNear(day) ? "YOUR ANNIVERSARY PARTY" : "YOUR PARTY";
    if (came == 0) say = what + ": " + (g.empty() && asked == 0 ? "NOBODY WAS ASKED - A QUIET EVENING IN" : g.empty() ? "NOBODY COULD COME - A QUIET EVENING IN" : "NOBODY CAME. MORE FOOD FOR YOU, AT LEAST");
    else {
      say = what + ": " + std::to_string(came) + (came == 1 ? " GUEST" : " GUESTS");
      if (fed) say += ", " + std::to_string(fed) + " ATE YOUR COOKING";
      if (partyDanced) say += ", MUSIC AND DANCING";
      if (partyGifts) say += ", " + std::to_string(partyGifts) + (partyGifts == 1 ? " PRESENT" : " PRESENTS");
      if (partyMet) say += ", NEW FRIENDS MADE";
      if (partySour) say += partySour == 1 ? ", ONE ROW" : ", ROWS";
      say += great ? " - WHAT A NIGHT!" : came >= 2 && hows >= came ? " - A NICE EVENING" : came >= 2 ? " - IT NEVER QUITE GOT GOING" : " - A QUIET ONE";
    }
    if (great) { deed(c, kDeedParty, -1, -1, hg); repAdd(kRepKind, 3.f, hg); repAdd(kRepCharm, 2.f, hg); }
    else if (came >= 2 && hows >= came) repAdd(kRepKind, 1.f, hg);
    partyEnded = day; partyEndKind = kind; partyDancedLast = partyDanced > 0; partyDay = -1; partyDanced = 0; partyKind = kPartyDinner;
    partyMet = partySour = partyGifts = partyMingles = 0; partyGiftNow = -1;
    partyPairs.clear();
    partyCame.assign(mem.size(), 0); partyRow.assign(mem.size(), 0);  // (partyFed kept for the guests' words tomorrow; reset as each comes)
    return came;
  }
  // The next days: a guest talks about your party (once), one who said yes but didn't come says sorry, and a good friend
  // in the village who wasn't asked lets you know (gently; the ones who love company take it a bit harder)
  bool partyLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (size_t(i) >= mem.size() || partyEnded < 0 || c.day - partyEnded > 3) return false;
    NpcMemory &m = mem[size_t(i)];
    if (m.partySaid >= partyEnded) return false;
    const bool wasNight = c.day == partyEnded;
    const char *when = wasNight ? "tonight" : c.day - partyEnded == 1 ? "last night" : "the other night";
    char w[240];
    if (m.partyWhen == partyEnded && m.partyHow >= 0) {
      static const char *kHow[4] = {"Thanks for having me %s. It was... a quiet one, wasn't it? Still, it was kind of you.",
                                    "Your party %s was nice. Thank you for asking me.",
                                    "What a lovely party %s! I had such a good time.",
                                    "That party %s! Food, dancing, everyone there - the best night I've had in ages!"};
      snprintf(w, sizeof w, kHow[std::clamp(m.partyHow, 0, 3)], when);
      if (m.partyHow == 1 && !partyFedAny(i)) snprintf(w, sizeof w, "Your party %s was nice. Mind, I could have eaten a horse - next time, a bite to eat?", when);
      else if (m.partyHow >= 2 && partyEndKind == kPartyBirthday) snprintf(w, sizeof w, "Happy birthday again! What a party %s. I hope you liked your present.", when);
      else if (m.partyHow >= 2 && partyEndKind == kPartyDance) snprintf(w, sizeof w, "My feet still ache from your dance %s - worth every step!", when);
      else if (m.partyHow >= 2 && partyEndKind == kPartyCouple && i != sweet) snprintf(w, sizeof w, "What a lovely evening %s. You two looked so happy together.", when);
      else if (m.partyHow <= 1 && partyEndKind == kPartyDance && !partyDancedLast) snprintf(w, sizeof w, "A dance with no music %s... we mostly stood about. Still, kind of you to ask me.", when);
    } else if (m.partyWhen == partyEnded) {
      snprintf(w, sizeof w, "I'm so sorry I missed your party %s. I hope it went well without me.", when);
    } else if (!wasNight && level(i) >= 2 && canInvite(c, i) && m.partyAsked != partyEnded) {  // (asked and said no: nothing to say)
      snprintf(w, sizeof w, "%s", "I hear you had a party! My invitation must have got lost on the way... Never mind. Next time?");
      if (companyOf(c, i) == kCompanyClose) m.friendship = std::max(0, m.friendship - 2);  // (the ones who love company: a little put out)
    } else return false;
    m.partySaid = c.day;
    s = {w, "", {}, -1};
    s.writtenOnly = true;
    return true;
  }
  // You're courting a spirit, or married to one: each grown villager who knows you has their say once
  // (and once more when you wed), by their nature. Those fond of magic think the better of you for it
  // (+2), those who mistrust it a little less (-2); the rest just talk.
  bool spiritLoveLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (sweet < 0 || size_t(i) >= mem.size() || i == sweet || c.spiritOf(i) >= 0) return false;
    const int k = c.spiritOf(sweet);
    if (k < 0 || level(i) < 1 || ageOf(c, i) < 16.f) return false;
    NpcMemory &m = mem[size_t(i)];
    const bool wed = sweetStage == kMarried;
    const int bit = wed ? 1024 : 512;
    if (m.spiritTold & bit) return false;
    const int tr = c.traitOf(i) % 10, taste = magicTaste(tr);
    const char *nm = kSpiritPerson[k];
    static const char *kWhat[kSpirits] = {"the forest spirit", "the lake spirit", "a hearth spirit", "the mountain spirit", "the wind spirit", "the moon spirit"};
    char w[320];
    if (wed) {
      if (taste < 0) snprintf(w, sizeof w, tr == kTraitWorrier ? "Married to %s... I do hope you know what you've done. The old tales never end the same way twice."
                                          : "Wed to a spirit. Well. It's your life. I'll not pretend I understand it.", nm);
      else if (taste > 0) snprintf(w, sizeof w, "You married %s! There hasn't been a wedding like that since the old songs. I'm so glad for you both.", nm);
      else if (tr == kTraitJoker) snprintf(w, sizeof w, "Married to %s! Does %s at least do the dishes? No? Spirits. Typical.", nm, kSpiritHe[k]);
      else snprintf(w, sizeof w, "Married to %s! The whole village is still talking about it. Congratulations - I think!", nm);
    } else {
      if (taste < 0) {
        if (tr == kTraitWorrier) snprintf(w, sizeof w, "You and %s? Oh, do be careful. My gran said folk who love the fair ones forget their own kind, and wander off one night for good.", nm);
        else if (tr == kTraitGrumpy) snprintf(w, sizeof w, "Courting %s, I hear. It isn't natural. Find yourself someone with a proper pair of boots.", kWhat[k]);
        else snprintf(w, sizeof w, "Walking out with %s? What do you even do of an evening? It can't come to supper. I'd think hard, if I were you.", kWhat[k]);
      } else if (taste > 0) {
        if (tr == kTraitDreamy) snprintf(w, sizeof w, "You and %s! It's like something out of the old songs. Do you think it'll teach you to hear the trees?", nm);
        else if (tr == kTraitCurious) snprintf(w, sizeof w, "You're courting %s? Then tell me everything: does %s sleep? Feel the cold? Have a favourite color?", nm, kSpiritHe[k]);
        else snprintf(w, sizeof w, "So it's %s, is it? Spirits love long and well, they say. Be kind to %s, and it'll be kind to you.", nm, kSpiritHim[k]);
      } else if (tr == kTraitJoker) snprintf(w, sizeof w, "Courting %s! Bring %s to the feast - we'll save a seat by the %s.", nm, kSpiritHim[k], k == kSpiritLake ? "well" : k == kSpiritHearth ? "fire" : k == kSpiritMountain ? "biggest rock" : k == kSpiritWind ? "open window" : k == kSpiritMoon ? "darkest corner" : "flowers");
      else if (tr == kTraitShy) snprintf(w, sizeof w, "I, um... I heard about you and %s. That's... I think that's lovely, actually.", nm);
      else snprintf(w, sizeof w, "You and %s? Well! The whole village is talking. Can't say I saw that coming.", nm);
    }
    m.spiritTold |= bit | (wed ? 512 : 0);
    if (taste) m.friendship = std::clamp(m.friendship + 2 * taste, 0, 100);
    s = {w, "", {}, -1};
    s.writtenOnly = true;
    return true;
  }
  // The tinker teaches you, a step at a time as you get on: at FRIENDLY their old hammer and pick
  // (stone and iron ore) and the music box; at FRIEND the telescope.
  // ---- samples for the lab (cloning, stage 2) ----
  // A hair you ask for (they say yes by how close you are and their nature; some won't on principle) or take
  // without asking (they may notice; else it may come out within ten days: a scandal). Saved: sample, scandal.
  bool hasSample(int i) const { for (const Sample &sm : samples) if (sm.who == i) return true; return false; }
  // 0: you can ask (or try to take one); else why not: 40 no lab yet, 41 you have theirs, 42 not them (a child, a spirit, the lab's own)
  int sampleCan(const VillageCtx &c, int i) const {
    if (labJoin < 0) return 40;
    if (young(c, i) || c.spiritOf(i) >= 0 || labAt(i) >= 0 || passed(i)) return 42;
    return hasSample(i) ? 41 : 0;
  }
  int sampleAct(const VillageCtx &c, int i, int act, SocialResult &r) {
    NpcMemory &m = mem[size_t(i)];
    const int tr = c.traitOf(i) % 10, lv = level(i);
    const char *me = c.names[size_t(i)];
    const uint32_t h = talkHash(c.seed * 0x5A3B1E9Du + uint32_t(c.day) * 7919u + uint32_t(i) * 104729u + uint32_t(act) * 31u + uint32_t(m.socialTimes[act]));
    char w[300];
    if (const int why = sampleCan(c, i)) {
      r.res = 2; r.npcExpr = kExprSurprised; r.npcGest = kGestShrug;
      r.line = why == 41 ? "You've already got one of mine! How many do you need?" : why == 40 ? "A hair? Whatever for?" : "Ha! Whatever would you want that for?";
      return 2;
    }
    if (upset(i)) { r.res = 2; r.line = "After what you did? No. Absolutely not."; r.npcExpr = kExprCross; r.npcGest = kGestNone; return 2; }
    ++m.socialTimes[act]; ++m.socialN;
    if (act == kSocAskHair) {
      if (m.socialTimes[act] > 1) { r.res = 1; r.line = "I said no. Asking again won't change it."; r.npcExpr = kExprCross; r.npcGest = kGestShrug; return 1; }
      const bool principle = (tr == kTraitWise || tr == kTraitGrumpy || tr == kTraitWorrier) && (h >> 4) % 3u == 0u;  // (some won't, whoever asks)
      float p = 0.1f + 0.2f * float(lv) + (i == sweet ? 0.35f : 0.f) + (familyFolk(i) ? 0.3f : 0.f);
      p += tr == kTraitCurious ? 0.25f : tr == kTraitCheerful || tr == kTraitJoker || tr == kTraitDreamy ? 0.1f : tr == kTraitShy ? -0.05f : tr == kTraitGrumpy ? -0.2f : tr == kTraitWorrier ? -0.15f : 0.f;
      const bool yes = !principle && float((h >> 8) % 1000u) < 1000.f * std::clamp(p, 0.f, 0.95f);
      if (yes) {
        samples.push_back({i, c.day, 0, 0, 0});
        m.friendship = std::min(100, m.friendship + 1);
        static const char *kYes[10] = {"For the lab? Ha! Go on then - here. Make the next one better-looking!", "Hmph. One hair. Don't make a habit of it.",
                                       "Oh! I... suppose so. Here. Just the one?", "A whole other me? Oh, I have so many questions. Here - take two!",
                                       "Imagine... another me, dreaming somewhere. Here.", "One hair, no more. And I want to know what they do with it.",
                                       "For you? Of course. Here - and be gentle with it.", "Here you go. If it grows up handsome, tell everyone it was my idea.",
                                       "I've thought about that lab a great deal. ...Very well. I trust you.", "Is it safe? You're sure? ...All right. Here. Ow."};
        r.line = kYes[tr]; r.res = 0; r.npcExpr = tr == kTraitGrumpy ? kExprNeutral : kExprHappy; r.npcGest = kGestNod;
        r.toast = std::string(me) + " GAVE YOU A HAIR FOR THE LAB";
      } else {
        m.friendship = std::max(0, m.friendship - (principle ? 3 : 1));
        if (principle) r.line = tr == kTraitGrumpy ? "Grow another me in a jar? One of me is plenty, thank you." : tr == kTraitWorrier ? "No. No, no. What if it... no. I couldn't."
                                                    : "Some things shouldn't be made in glass. No - and I'd think hard about it, if I were you.";
        else r.line = lv < 2 ? "A hair? We hardly know each other! No." : "Hm. No - not yet. Ask me again when I know you better.";
        r.res = 1; r.npcExpr = principle ? kExprCross : kExprSurprised; r.npcGest = kGestShrug;
      }
      for (char &q : r.toast) q = char(std::toupper((unsigned char)q));
      return r.res;
    }
    // take one without asking: off a shoulder (easier just after a hug), a stray on their sleeve
    const bool hugged = m.socialTimes[kSocHug] > 0;
    float q = 0.38f - (hugged ? 0.22f : 0.f) + (tr == kTraitCurious || tr == kTraitWorrier ? 0.15f : tr == kTraitDreamy ? -0.12f : tr == kTraitShy ? -0.05f : 0.f) - (lv >= 3 ? 0.05f : 0.f);
    const bool caught = float((h >> 8) % 1000u) < 1000.f * std::clamp(q, 0.06f, 0.7f);
    if (!caught) {
      samples.push_back({i, c.day, 1, 0, 0});
      r.line = hugged ? "...Mm? Everything all right? You're looking at me oddly." : "Hm? Did you say something? ...No? All right, then.";
      r.res = 0; r.npcExpr = kExprNeutral; r.npcGest = kGestNone;
      snprintf(w, sizeof w, "YOU SLIP A HAIR FROM %s'S %s - THEY DIDN'T NOTICE", me, hugged ? "SHOULDER" : "SLEEVE");
      r.toast = w;
      for (char &ch : r.toast) ch = char(std::toupper((unsigned char)ch));
      return 0;
    }
    caughtTaking(c, i);
    static const char *kCaught[10] = {"Ow! Did you just - you pulled my hair! What on earth for?", "Oi! What do you think you're doing? Is that... my hair?",
                                      "Ow! Wh- why would you... I don't understand. Leave me alone.", "Hang on. You took a hair. That's for the lab, isn't it? How dare you!",
                                      "Ow... what? You took one of my hairs? That's... horrible. Why?", "That's my hair. For that lab, I'd wager. Not without asking, you don't.",
                                      "Ow! ...You could have asked. You could have just asked me.", "Ha ha - wait. Ow! That's not funny. You pulled out my hair!",
                                      "I felt that. A hair for the lab, behind my back. I thought better of you.", "Ow! What was that? My hair? What are you going to do with it?!"};
    r.line = kCaught[tr]; r.res = 1; r.npcExpr = kExprCross; r.npcGest = kGestArgue;
    r.toast = std::string(me) + " CAUGHT YOU TAKING A HAIR - THE VILLAGE WILL HEAR OF IT";
    for (char &ch : r.toast) ch = char(std::toupper((unsigned char)ch));
    return 1;
  }
  // Caught taking villager i's hair (or found out later): they're hurt and cross, you're a troublemaker, word goes round
  void caughtTaking(const VillageCtx &c, int i) {
    if (size_t(i) >= mem.size()) return;
    NpcMemory &m = mem[size_t(i)];
    m.friendship = std::max(0, m.friendship - 15);
    hurtBy(c, i, 100, kWhySample);
    repAdd(kRepTrouble, 6.f, c.groupOf(i));
    repAdd(kRepGossip, 3.f, c.groupOf(i));
    scandals.push_back({i, c.day});
    if (scandals.size() > 6) scandals.erase(scandals.begin());
  }
  // Each morning: a hair taken without asking may come out (within ten days, more likely with a curious one)
  void samplesNewDay(const VillageCtx &c) {
    for (Sample &sm : samples) {
      if (!sm.secret || sm.found || sm.who < 0 || size_t(sm.who) >= mem.size() || passed(sm.who) || c.day <= sm.day || c.day - sm.day > 10) continue;
      const uint32_t h = talkHash(c.seed * 0x3C6EF372u + uint32_t(c.day) * 131u + uint32_t(sm.who) * 7u);
      const int tr = c.traitOf(sm.who) % 10;
      if (h % 100u < (tr == kTraitCurious || tr == kTraitWorrier ? 10u : 6u)) {
        sm.found = 1;
        caughtTaking(c, sm.who);
        famNews.push_back(std::string(c.names[size_t(sm.who)]) + " FOUND OUT YOU TOOK A HAIR OF THEIRS FOR THE LAB - THE VILLAGE IS TALKING");
        for (char &q : famNews.back()) q = char(std::toupper((unsigned char)q));
      }
    }
  }
  // Word of a scandal (the last three days, in their village): from anyone but the one wronged, once each
  bool scandalLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (size_t(i) >= mem.size() || !mem[size_t(i)].talks || young(c, i) || c.spiritOf(i) >= 0) return false;
    if (scandalHeard.size() < mem.size()) scandalHeard.resize(mem.size(), -1);
    for (int k = int(scandals.size()) - 1; k >= 0; --k) {
      const Scandal &sd = scandals[size_t(k)];
      if (sd.who == i || sd.who < 0 || size_t(sd.who) >= c.names.size() || c.day - sd.day > 3 || c.groupOf(sd.who) != c.groupOf(i) || scandalHeard[size_t(i)] >= sd.day * 64 + k) continue;
      scandalHeard[size_t(i)] = sd.day * 64 + k;
      const char *o = c.names[size_t(sd.who)];
      const int tr = c.traitOf(i) % 10;
      const uint32_t h = talkHash(uint32_t(i) * 31u + uint32_t(sd.day));
      char w[260], t[300];
      if (labAt(i) >= 0) snprintf(w, sizeof w, "Everyone's talking about %s's hair. Please - we need this island to trust us. Ask, next time.", o);
      else if (tr == kTraitCurious || tr == kTraitJoker) snprintf(w, sizeof w, "Is it true? You plucked a hair off %s for that lab? Ha! The whole village is talking. %s", o, h % 2u ? "What were you thinking?" : "Bold, I'll give you that.");
      else if (tr == kTraitWarm || tr == kTraitShy) snprintf(w, sizeof w, "I heard about %s's hair. That wasn't kind. ...I'll be keeping an eye on mine.", o);
      else snprintf(w, sizeof w, "So it's true about you and %s's hair. Stealing bits of people for the lab. People are talking, and not kindly.", o);
      snprintf(t, sizeof t, "the village is gossiping that the traveller took a hair from %s for the lab without asking; tell them what you think of it.", o);
      s = {w, t, {o, "hair"}, -1};
      s.writtenOnly = true;
      return true;
    }
    return false;
  }
  // ---- clones (cloning, stage 3) ----
  // At the lab, with one of its staff: grow a clone from a hair you hold, in the middle tank. A baby (kCloneBabyDays: a child of
  // yours alone, with the original's face, hair, skin and build but a name and nature of their own) or force-grown (overnight:
  // an adult twin with no memories and a nature like the original's, who lives with you: main.cpp makes them a newcomer).
  // Costs: kCloneCost (creative: nothing); grown takes magic too (your magic awake, all your power at once). One at a time.
  int cloneOf(uint32_t seed) const { for (size_t k = 0; k < clones.size(); ++k) if (clones[k].seed == seed && seed) return int(k); return -1; }
  int cloneOfNpc(int npc) const {  // clone k whose villager this is (-1: not a clone)
    if (npc < 0) return -1;
    if (const int ck = childOf(npc); ck >= 0 && (children[size_t(ck)].firsts & kFirstClone)) return cloneOf(children[size_t(ck)].seed);
    if (const int nk = newcomerOf(npc); nk >= 0) return cloneOf(newcomers[size_t(nk)].seed);
    return -1;
  }
  int cloneNpc(int k) const {  // clone k's villager (-1: not walking yet)
    const CloneMade &cm = clones[size_t(k)];
    for (const Child &ch : children) if ((ch.firsts & kFirstClone) && ch.seed == cm.seed) return ch.npc;
    for (const Newcomer &nc : newcomers) if (nc.seed == cm.seed) return nc.npc;
    return -1;
  }
  // 0: you can ask villager i (one of the staff) to grow one; else why not: 50 not the staff, 51 no hair to grow from, 52 the tank's in use
  int cloneCan(const VillageCtx &, int i) const {
    if (labAt(i) < 0) return 50;
    if (samples.empty()) return 51;
    return cloning.empty() ? 0 : 52;
  }
  // Progress of the clone in the tank now (0 none; a baby 0..1, grown 1..2: scene.hpp's lab draws its shape in the middle tank)
  float cloneTank(int day, float hour) const {
    if (cloning.empty()) {  // (a baby of yours the lab's growing in the tank instead of being carried: the same shape)
      for (const Expecting &e : expecting)
        if (e.bearer == -1) return std::clamp((float(day - e.told) + hour / 24.f) / float(std::max(1, e.due - e.told)), 0.02f, 1.f);
      return 0.f;
    }
    const Cloning &cl = cloning[0];
    const float p = std::clamp((float(day - cl.start) + hour / 24.f) / float(std::max(1, cl.due - cl.start)), 0.02f, 1.f);
    return cl.adult ? 1.f + p : p;
  }
  // pick: which sample (index into samples; main.cpp's list). 0 begun, 1 not now (what it takes), 2 can't
  int cloneAct(const VillageCtx &c, int i, int act, int pick, SocialResult &r, int n = 1) {
    const bool adult = act == kSocCloneAdult;
    n = std::clamp(n, 1, kCloneMax);
    const int k = labAt(i);
    char w[320];
    r.npcExpr = kExprNeutral; r.npcGest = kGestNone;
    if (const int why = cloneCan(c, i)) {
      r.res = 2;
      r.line = why == 50 ? "Grow a what? You'll want the lab for that - and the people who run it."
             : why == 51 ? "We can't begin from nothing. Bring us a sample - a single hair will do - and ask its owner first, if you're wise."
                         : "The tank's still in use. One life at a time - come back when this one's ready.";
      return 2;
    }
    if (pick < 0 || size_t(pick) >= samples.size()) { r.res = 2; r.line = "Whose? Show me which sample, and we'll begin."; return 2; }
    const Sample sm = samples[size_t(pick)];
    if (sm.who < 0 || size_t(sm.who) >= c.names.size()) { r.res = 2; r.line = "This sample's spoiled. I'm sorry."; samples.erase(samples.begin() + pick); return 2; }
    const char *o = c.names[size_t(sm.who)];
    if (!creative) {
      for (int q = 0; q < 2; ++q)
        if (have(kCloneCost[adult][q][0]) < kCloneCost[adult][q][1] * n) {
          r.res = 1; r.npcGest = kGestShrug;
          if (n > 1) {
            snprintf(w, sizeof w, "%d at once takes %d times the makings: %d lumps of iron ore and %d %s. Bring them, and we'll begin.", n, n,
                     kCloneCost[adult][0][1] * n, kCloneCost[adult][1][1] * n, adult ? "pearls from the lake" : "bundles of herbs");
            r.line = w;
            return 1;
          }
          r.line = adult ? "To force-grow a grown body overnight takes a great deal: three lumps of iron ore for the frame, and a pearl from the lake to "
                           "hold the spark. Bring them, and we'll begin."
                         : "For a baby we need two lumps of iron ore for the tank's workings, and two bundles of herbs for the growing broth. Bring "
                           "them, and we'll begin.";
          return 1;
        }
    }
    if (adult && !creative && !freeMagic && (!magicAwake() || power < kPowerMax)) {
      r.res = 1; r.npcGest = kGestShrug;
      r.line = !magicAwake() ? "Force-growing takes magic as well as machines - and some of it must be yours. Come back when your own magic has woken."
                             : "It takes all your power at once, poured in with mine. Come back when it's full - it comes back overnight.";
      return 1;
    }
    if (!creative) for (int q = 0; q < 2; ++q) bag[size_t(kCloneCost[adult][q][0])] -= kCloneCost[adult][q][1] * n;
    if (adult && !creative && !freeMagic) power = 0;
    samples.erase(samples.begin() + pick);
    cloning.push_back({sm.who, adult ? 1 : 0, c.day, c.day + (adult ? kCloneAdultDays : kCloneBabyDays), sm.secret ? (sm.found ? 2 : 1) : 0, n});
    if (adult) {
      static const char *kGo[kLabStaff] = {
          "Then we begin. Lucien grows the body tonight, faster than nature ever would, and Aurelia wakes it. Give her your hands - she'll need your power. Come at dawn.",
          "Accelerated growth, then. Twenty years in a night - the tank will run hot. Aurelia does the waking; lend her your power. Come back in the morning.",
          "Hands on the glass. Now - give me everything you have. ...There. I feel it. By dawn, %s's twin will open their eyes."};
      snprintf(w, sizeof w, kGo[std::max(k, 0)], o);
    } else {
      static const char *kGo[kLabStaff] = {
          "%s's hair, a little of the machine, a little of the old magic. Three days in the warm, and you'll have a baby to take home.",
          "Reading the pattern now... a fine one. It goes in the middle tank. Three days, and a baby with %s's face will be ready for you.",
          "I'll sing to it, you know - the tanks like a song. Three days, and %s's little double will be ready to meet you."};
      snprintf(w, sizeof w, kGo[std::max(k, 0)], o);
    }
    if (n > 1) {  // (several at once: the outer tanks too)
      static const char *kMany[3] = {"twins", "triplets", "four"};
      if (!adult) snprintf(w, sizeof w, "%s, then - every tank in the lab, each with %s's face. Three days, and they'll be ready to come home together.",
                           n == 4 ? "Four" : n == 3 ? "Triplets" : "Twins", o);
      else snprintf(w, sizeof w, "%d at once? Then the outer tanks as well - %s, grown overnight, all with %s's face. Hands on the glass; come at dawn.", n, kMany[n - 2], o);
    }
    r.line = w; r.res = 0; r.npcExpr = kExprHappy; r.npcGest = kGestNod;
    if (n > 1) snprintf(w, sizeof w, adult ? "%d GROWN CLONES OF %s ARE GROWING IN THE LAB - READY AT DAWN" : "%d CLONES OF %s ARE GROWING IN THE LAB - READY IN %d DAYS", n, o, kCloneBabyDays);
    else snprintf(w, sizeof w, adult ? "A GROWN CLONE OF %s IS GROWING IN THE LAB - READY AT DAWN" : "A CLONE OF %s IS GROWING IN THE LAB - READY IN %d DAYS", o, kCloneBabyDays);
    r.toast = w;
    for (char &ch : r.toast) ch = char(std::toupper((unsigned char)ch));
    return 0;
  }
  // Each morning: a clone that's ready. A baby is born to you (births: main.cpp names them); a grown one waits for main.cpp (adultReady)
  void clonesNewDay(const VillageCtx &c) {
    for (size_t e = cloning.size(); e-- > 0;) {
      const Cloning cl = cloning[e];
      if (cl.due > c.day) continue;
      cloning.erase(cloning.begin() + long(e));
      if (cl.who < 0 || size_t(cl.who) >= c.names.size()) continue;
      for (int q = 0; q < std::clamp(cl.n, 1, kCloneMax); ++q) {  // (several at once: each their own seed, name and nature)
        const uint32_t h = talkHash(c.seed * 0x6A09E667u + uint32_t(cl.start) * 7919u + uint32_t(cl.who) * 31u + 5u + uint32_t(q) * 0x9E3779B9u);
        if (!cl.adult) { makeCloneChild(c, cl.who, cl.secret, h, c.day); continue; }
        CloneMade cm; cm.of = cl.who; cm.adult = 1; cm.secret = cl.secret; cm.day = c.day;
        cm.seed = (h * 2654435761u + 0xC1u) | 1u;
        while (cloneOf(cm.seed) >= 0) cm.seed += 2u;
        clones.push_back(cm); adultReady.push_back(cm);
      }
    }
  }
  std::vector<CloneMade> takeAdultClones() { std::vector<CloneMade> v; v.swap(adultReady); return v; }
  // What a clone stirs up: the original's first word of it (warm if the hair was given; if it was taken, the secret's out), the grown
  // one's first words, and folk's opinions (once each, within two seasons; some find it wonderful, some uncanny, kin feel it's family)
  bool cloneLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (clones.empty() || size_t(i) >= mem.size() || upset(i) || c.spiritOf(i) >= 0 || young(c, i)) return false;
    NpcMemory &m = mem[size_t(i)];
    const int tr = c.traitOf(i) % 10;
    char w[320], t[320];
    if (const int me = cloneOfNpc(i); me >= 0 && clones[size_t(me)].adult && !(clones[size_t(me)].met & 2)) {  // the grown clone: their first words
      CloneMade &cm = clones[size_t(me)];
      cm.met |= 2;
      const char *o = size_t(cm.of) < c.names.size() ? c.names[size_t(cm.of)] : "someone";
      snprintf(w, sizeof w, "You're the one who grew me. I opened my eyes in the glass %s, and I knew how to speak and walk and nothing else. They say I have "
               "%s's face. Will you help me find out who I am?", memWhen(cm.day, c.day).c_str(), o);
      snprintf(t, sizeof t, "you are a clone of %s, grown overnight in the lab %s by the traveller; you have no memories, only %s's face. Greet the traveller, "
               "wondering and a little lost.", o, memWhen(cm.day, c.day).c_str(), o);
      m.talks = std::max(m.talks, 1); m.friendship = std::max(m.friendship, 45);
      s = {w, t, {o, "clone"}, -1};
      s.writtenOnly = true;
      return true;
    }
    for (size_t k = 0; k < clones.size(); ++k) {  // the original: their first word of it, once
      CloneMade &cm = clones[k];
      if (cm.of != i || (cm.met & 1)) continue;
      cm.met |= 1;
      const char *what = cm.adult ? "a grown stranger walking about with my face" : "a baby at your house with my face";
      if (cm.secret == 1) {  // taken without asking, and they never knew: now they do
        cm.secret = 2;
        for (Sample &sm : samples) if (sm.who == i) sm.found = 1;
        caughtTaking(c, i);
        snprintf(w, sizeof w, "There's %s. My face! I never gave you a hair - you took it, didn't you? You grew a copy of me behind my back. How could you?", what);
        snprintf(t, sizeof t, "the traveller secretly took your hair and grew a clone of you in the lab (%s); you've just found out. Confront them, hurt and furious.",
                 cm.adult ? "a grown one" : "a baby");
      } else if (cm.secret == 2) {
        m.friendship = std::max(0, m.friendship - 4);
        snprintf(w, sizeof w, "So you went ahead and did it. %s - from the hair you stole off me. I hope you can look it in the eye.", cm.adult ? "A grown me" : "A little me");
        snprintf(t, sizeof t, "the traveller grew a clone of you from a hair they stole from you; you knew about the hair already. Be cold and bitter about it.");
      } else {
        m.friendship = std::min(100, m.friendship + 4);
        static const char *kGlad[10] = {"I've seen %s! It's the strangest thing - like looking into a pond that looks back. I think I like them.",
                                        "Hmph. I've seen %s. Poor thing's got my nose. Well - be good to them. I'll keep an eye out.",
                                        "I... saw %s. It was like meeting myself. I didn't know what to say. Is that silly?",
                                        "I met %s! Do they like the same things as me? Dream the same dreams? I have to know everything!",
                                        "%s... it's like a dream I had once, of another me somewhere. Look after them for me.",
                                        "I've seen %s. My face, their own soul, Seraphine says. I believe her. Treat them as their own person.",
                                        "There's %s, and it's all thanks to my hair! I feel like a proud aunt. Or a mother. Or a twin?",
                                        "I've seen %s - one of me was trouble enough, they'll say! Ha! Bring them by.",
                                        "Oh, I worried about this. But I've seen %s now, and... I couldn't help it, I smiled.",
                                        "%s! I gave that hair, so I suppose I'm family to them now. That's... rather lovely."};
        char nm[96];
        snprintf(nm, sizeof nm, cm.adult ? "my grown twin" : "the little one with my face");
        snprintf(w, sizeof w, kGlad[tr], nm);
        if (w[0] >= 'a' && w[0] <= 'z') w[0] = char(w[0] - 'a' + 'A');
        snprintf(t, sizeof t, "you gave the traveller a hair and they grew a clone of you in the lab (%s). You've just seen them: react, moved and a little unsettled.",
                 cm.adult ? "a grown one" : "a baby");
      }
      s = {w, t, {"clone"}, -1};
      s.writtenOnly = true;
      return true;
    }
    if (m.talks == 0 || labAt(i) >= 0) return false;
    if (cloneHeard.size() < mem.size()) cloneHeard.resize(mem.size());
    std::vector<char> &heard = cloneHeard[size_t(i)];
    if (heard.size() < clones.size()) heard.resize(clones.size(), 0);
    for (size_t k = 0; k < clones.size(); ++k) {  // folk's opinions, once each
      const CloneMade &cm = clones[k];
      if (heard[k] || cm.of == i || c.day - cm.day > 2 * kSeasonDays || cm.of < 0 || size_t(cm.of) >= c.names.size()) continue;
      if (cloneOfNpc(i) == int(k) || (c.groupOf(i) != c.homeGroup && c.groupOf(i) != c.groupOf(cm.of))) continue;
      heard[k] = 1;
      const char *o = c.names[size_t(cm.of)];
      const bool kin = c.fam && i < c.fam->n && cm.of < c.fam->n && c.fam->kin(i, cm.of) != kKinNone;
      if (kin) snprintf(w, sizeof w, "%s with %s's face. I don't know what to call them - but they're family, I suppose. Bring them to supper.", cm.adult ? "A grown stranger" : "A baby", o);
      else if (tr == kTraitGrumpy) snprintf(w, sizeof w, "You grew another %s in a jar. It isn't natural. Mark my words, no good comes of playing at being the spirits.", o);
      else if (tr == kTraitWorrier) snprintf(w, sizeof w, "Another %s? From the lab? Oh, it gives me the shivers. What if they're not... right? Are they right?", o);
      else if (tr == kTraitWise) snprintf(w, sizeof w, "A clone of %s. The same face, a different life. We'll see what the island makes of it - and what it makes of the island.", o);
      else if (tr == kTraitCurious) snprintf(w, sizeof w, "You really grew a clone of %s? How long did it take? Does it remember anything? I have a hundred questions!", o);
      else if (tr == kTraitJoker) snprintf(w, sizeof w, "Two of %s now? The island's not big enough! Ha - no, it's wonderful. Mostly.", o);
      else if (tr == kTraitShy) snprintf(w, sizeof w, "I, um, heard about %s's clone. It's a bit strange... but they looked lovely.", o);
      else snprintf(w, sizeof w, "The whole village is talking about %s's clone! Science and magic - whatever next?", o);
      snprintf(t, sizeof t, "the traveller grew a clone of %s in the lab. Tell them what you make of it, by your nature.", o);
      if (tr == kTraitGrumpy || tr == kTraitWorrier) m.friendship = std::max(0, m.friendship - 1);
      s = {w, t, {o, "clone"}, -1};
      s.writtenOnly = true;
      return true;
    }
    return false;
  }
  // ---- carrying a baby (cloning, stage 4: pregnancy) ----
  // Who carries the baby on the way (Expecting): the woman of the two (you, if your character is one), a clone's whoever offered
  // (e.a: a villager or kYou); -1 nobody (two men: it simply arrives, as before)
  int carrierOf(const VillageCtx &c, const Expecting &e) const {
    if (e.bearer != -3) return e.bearer;  // (as the lab arranged)
    if (e.cloneOf >= 0) return e.a;
    if (e.b == kYou) return c.youWoman ? kYou : c.womanOf(e.a) ? e.a : -1;
    return c.womanOf(e.a) ? e.a : c.womanOf(e.b) ? e.b : -1;
  }
  int expectDays(const VillageCtx &c, int a, int b) const { Expecting e; e.a = a; e.b = b; return carrierOf(c, e) != -1 ? kCarryDays : kExpectDays; }
  int expectOf(const VillageCtx &c, int who) const {  // the baby who (a villager, or kYou) is carrying (-1: none)
    if (who == -1) return -1;
    for (size_t k = 0; k < expecting.size(); ++k) if (carrierOf(c, expecting[k]) == who) return int(k);
    return -1;
  }
  // How far along who is (0 not carrying .. 1 due): main.cpp's belly (CharacterParams::bump) and your slower step
  float carryProgress(const VillageCtx &c, int who) const {
    const int k = expectOf(c, who);
    if (k < 0) return 0.f;
    const Expecting &e = expecting[size_t(k)];
    return std::clamp((float(c.day - e.told) + c.hour / 24.f) / float(std::max(1, e.due - e.told)), 0.f, 1.f);
  }
  bool youExpecting() const { for (const Expecting &e : expecting) if (e.b == kYou || e.a == kYou) return true; return false; }
  void makeCloneChild(const VillageCtx &c, int of, int secret, uint32_t h, int born) {  // a baby clone, yours alone (the tank's, or carried)
    CloneMade cm; cm.of = of; cm.adult = 0; cm.secret = secret; cm.day = c.day;
    cm.seed = (h * 2654435761u + 0xC1u) | 1u;
    while (cloneOf(cm.seed) >= 0) cm.seed += 2u;
    clones.push_back(cm);
    Child k; k.pa = kYou; k.pb = kYou; k.born = born; k.seed = cm.seed; k.woman = c.womanOf(of) ? 1 : 0;
    k.group = c.homeGroup; k.name = babyName(c, h, k.woman); k.firsts = kFirstClone;
    children.push_back(k);
    births.push_back(int(children.size()) - 1);
  }
  // Word of a carried birth (famNews): at home, who was there (Aurelia, once the lab's here), and how it went (care: easier)
  void birthNote(const VillageCtx &c, const Expecting &e, int carrier) {
    const bool yours = e.b == kYou || carrier == kYou;
    if (carrier == -1) {  // (grown in the lab's tank)
      if (yours) famNews.push_back(e.n > 1 ? "YOUR BABIES ARE READY AT THE LAB - SERAPHINE BRINGS THEM HOME, WRAPPED IN WHITE" : "YOUR BABY IS READY AT THE LAB - SERAPHINE BRINGS THEM HOME, WRAPPED IN WHITE");
      return;
    }
    if (carrier != kYou && (carrier < 0 || size_t(carrier) >= c.names.size())) return;
    const bool surro = carrier != kYou && carrier != e.a && carrier != e.b && e.cloneOf < 0;  // (carried for you)
    if (!yours && (carrier < 0 || size_t(carrier) >= mem.size() || mem[size_t(carrier)].talks == 0)) return;
    const std::string mother = carrier == kYou ? "YOU" : c.names[size_t(carrier)];
    const char *aid = labJoin < 0 ? "THE MIDWIFE" : carrier >= 0 && labAt(carrier) == 2 ? "SERAPHINE" : "AURELIA";
    std::string m = mother + (surro ? " GAVE BIRTH TO YOUR BABY AT HOME, " : " GAVE BIRTH AT HOME, ") + aid + " AT " + (carrier == kYou ? "YOUR" : "HER") + " SIDE - " +
                    (e.care >= 6 || e.eased ? "AN EASY BIRTH, AND A HAPPY ONE" : e.care >= 3 ? "MOTHER AND BABY ARE WELL" : "A LONG NIGHT, BUT MOTHER AND BABY ARE WELL");
    if (e.n > 1) {
      if (const size_t at = m.find("AND BABY ARE"); at != std::string::npos) m.replace(at, 12, "AND BABIES ARE");
      if (const size_t at = m.find("YOUR BABY AT"); at != std::string::npos) m.replace(at, 12, "YOUR BABIES AT");
      m += e.n == 2 ? " - TWINS!" : e.n == 3 ? " - TRIPLETS!" : " - FOUR OF THEM!";
    }
    for (char &q : m) q = char(std::toupper((unsigned char)q));
    famNews.push_back(m);
  }
  // A clone carried instead of grown in the tank: who'd carry it for you. You, if your character's a woman; else your wife;
  // else a close friend (a woman 18-44, friendship 75 and up) who offers: the closest. -1: nobody (and why: no one)
  int cloneCarrier(const VillageCtx &c) const {
    if (c.youWoman) return kYou;
    auto free = [&](int j) {
      if (j < 0 || size_t(j) >= mem.size() || size_t(j) >= c.names.size() || !c.womanOf(j) || passed(j) || upset(j) || c.spiritOf(j) >= 0 || labAt(j) >= 0) return false;
      const float a = ageOf(c, j);
      if (a < 18.f || a > 44.f) return false;
      for (const Expecting &e : expecting) if (e.a == j || e.b == j) return false;
      return true;
    };
    if (sweet >= 0 && sweetStage == kMarried && free(sweet)) return sweet;
    int best = -1, bf = 74;
    for (int j = 0; j < int(c.names.size()); ++j) if (free(j) && mem[size_t(j)].friendship > bf) { bf = mem[size_t(j)].friendship; best = j; }
    return best;
  }
  int cloneCarryAct(const VillageCtx &c, int i, int pick, SocialResult &r, int n = 1) {
    n = std::clamp(n, 1, kCloneMax);
    r.npcExpr = kExprNeutral; r.npcGest = kGestNone;
    if (labAt(i) < 0 || samples.empty()) { r.res = 2; r.line = samples.empty() ? "We can't begin from nothing. Bring us a sample - a single hair will do." : "You'll want the lab for that."; return 2; }
    if (pick < 0 || size_t(pick) >= samples.size()) { r.res = 2; r.line = "Whose? Show me which sample, and we'll begin."; return 2; }
    if (youExpecting()) { r.res = 2; r.line = "One little one at a time - you've a baby on the way already."; return 2; }
    const int who = cloneCarrier(c);
    if (who == -1) {
      r.res = 1; r.npcGest = kGestShrug;
      r.line = "A mother's warmth does what no glass can - but it needs a mother. Your wife, or a dear friend who'd offer. No one's free to just now; the tank will do as well.";
      return 1;
    }
    char w[320];
    if (!creative && have(kItemHerbs) < 2 * n) {
      r.res = 1; r.npcGest = kGestShrug;
      if (n > 1) { snprintf(w, sizeof w, "Two bundles of herbs for each little one - %d in all, for the tonic she'll take each morning. Bring them, and we'll begin.", 2 * n); r.line = w; }
      else r.line = "Two bundles of herbs for the tonic she'll take each morning, and that's all. Bring them, and we'll begin.";
      return 1;
    }
    if (!creative) bag[size_t(kItemHerbs)] -= 2 * n;
    const Sample sm = samples[size_t(pick)];
    samples.erase(samples.begin() + pick);
    Expecting e; e.a = who; e.b = kYou; e.told = c.day; e.due = c.day + kCarryDays; e.cloneOf = sm.who; e.cloneSecret = sm.secret ? (sm.found ? 2 : 1) : 0; e.n = n;
    if (who >= 0) { e.saidDay = c.day; mem[size_t(who)].kidHeard = e.due + 1; addLift(who, float(c.day) * 24.f + c.hour, 25, kMoodHappy); }
    expecting.push_back(e);
    const char *o = size_t(sm.who) < c.names.size() ? c.names[size_t(sm.who)] : "them";
    if (who == kYou) snprintf(w, sizeof w, "Then you'll carry %s's little double yourself. Lie back - Aurelia will do the rest. Six days; come to us if anything feels wrong.", o);
    else if (who == sweet) snprintf(w, sizeof w, "%s will carry it for you both - a baby should start out warm, she says, not in glass. Six days, and %s's little double will be born at home.", c.names[size_t(who)], o);
    else snprintf(w, sizeof w, "%s has offered to carry it for you - a true friend. Bless her. Six days, and %s's little double will be born at home.", c.names[size_t(who)], o);
    if (n > 1) {  // (more than one: the same words, and how many)
      static const char *kMany[3] = {"Twins", "Triplets", "Four of them"};
      std::string ws = w;
      for (const char *one : {"little double will be", "little double yourself"}) if (const size_t at = ws.find(one); at != std::string::npos) ws.insert(at + 13, "s");
      if (const size_t at = ws.find("carry it"); at != std::string::npos) ws.replace(at, 8, "carry them");
      snprintf(w, sizeof w, "%s", ws.c_str());
      const size_t l = strlen(w);
      snprintf(w + l, sizeof w - l, " %s - all with the same face.", kMany[n - 2]);
    }
    r.line = w; r.res = 0; r.npcExpr = kExprHappy; r.npcGest = kGestNod;
    const std::string what = n > 1 ? std::string(n == 2 ? "TWIN" : n == 3 ? "TRIPLET" : "QUADRUPLET") + " CLONES OF " : std::string("A CLONE OF ");
    r.toast = who == kYou ? std::string("YOU'RE CARRYING ") + what + o + " - DUE IN 6 DAYS" : std::string(c.names[size_t(who)]) + " IS CARRYING " + what + o + " FOR YOU - DUE IN 6 DAYS";
    for (char &ch : r.toast) ch = char(std::toupper((unsigned char)ch));
    return 0;
  }
  // Looking after her: rest (once a day, anyone who's carrying), a check-up at the lab (once; the baby's yours, and the lab's here)
  int carryCan(const VillageCtx &c, int i, int act) const {
    const int k = expectOf(c, i);
    if (k < 0) return 60;
    const Expecting &e = expecting[size_t(k)];
    if (act == kSocRest) return e.restDay == c.day ? 61 : 0;
    if (e.b != kYou || labJoin < 0) return 62;
    return e.checkup ? 63 : 0;
  }
  int carryAct(const VillageCtx &c, int i, int act, SocialResult &r) {
    NpcMemory &m = mem[size_t(i)];
    const int tr = c.traitOf(i) % 10;
    const int why = carryCan(c, i, act);
    r.npcExpr = kExprNeutral; r.npcGest = kGestNone;
    if (why) {
      r.res = 2; r.npcGest = kGestShrug;
      r.line = why == 61 ? "I've had my feet up half the day already! Any more and I'll take root." : why == 63 ? "Aurelia's seen us already - all's well. Thank you, though."
             : why == 62 ? "A check-up? Oh, the midwife says all's well." : "Feet up? Whatever for?";
      return 2;
    }
    Expecting &e = expecting[size_t(expectOf(c, i))];
    const bool yours = e.b == kYou;
    const float now = float(c.day) * 24.f + c.hour;
    if (act == kSocRest) {
      e.restDay = c.day; e.care += yours ? 2 : 1;
      m.friendship = std::min(100, m.friendship + 2);
      addLift(i, now, 15, kMoodHappy);
      static const char *kRest[10] = {"Feet up, a cushion behind me - oh, that's lovely. I could get used to being fussed over.",
                                      "Hmph. I'm not made of glass. ...Fine. Five minutes. Bring me that stool.",
                                      "Oh - you don't have to... thank you. My back's been aching, if I'm honest.",
                                      "Fine, I'll sit - if you tell me everything that's happened today. Everything!",
                                      "Mm. I'll close my eyes a moment. I keep dreaming of the baby's face...",
                                      "Rest is wise. The little one grows while I'm still. Thank you for noticing.",
                                      "Ha! Feet up. Did you know my ankles have vanished? Gone. Two little loaves.",
                                      "If I put my feet up I'll never get them down again! ...Oh, go on then.",
                                      "Yes - yes, I should, shouldn't I? I've been rushing about. Is that bad for it? Tell me it isn't.",
                                      "With you looking after me? I'd rest anywhere. Sit with me a while?"};
      r.line = kRest[tr]; r.res = 0; r.npcExpr = kExprHappy; r.npcGest = kGestNod;
      return 0;
    }
    e.checkup = 1; e.care += 3;
    if (e.cloneOf < 0 && e.woman < 0) e.woman = babySex(e, 0, babyHash(c, e, 0));  // (the baby's sex, as it will be born: decided now, kept)
    const int girl = e.cloneOf >= 0 ? (c.womanOf(e.cloneOf) ? 1 : 0) : e.woman;
    if (e.n > 1) {  // (more than one: every heartbeat, and who they are)
      int girls = 0;
      for (int q = 0; q < e.n; ++q) girls += e.cloneOf >= 0 ? girl : babySex(e, q, babyHash(c, e, q));
      static const char *kNum[5] = {"no", "one", "two", "three", "four"};
      char who[80];
      if (girls == e.n) snprintf(who, sizeof who, "%s girls", kNum[e.n]);
      else if (girls == 0) snprintf(who, sizeof who, "%s boys", kNum[e.n]);
      else snprintf(who, sizeof who, "%s %s and %s %s", kNum[girls], girls == 1 ? "girl" : "girls", kNum[e.n - girls], e.n - girls == 1 ? "boy" : "boys");
      m.friendship = std::min(100, m.friendship + 3);
      addLift(i, now, 25, kMoodElated);
      char w2[300];
      snprintf(w2, sizeof w2, "%s listened, and listened again, and laughed. %s heartbeats, strong ones - %s! I'll need more cradles.",
               labAt(i) == 2 ? "Seraphine" : "Aurelia", e.n == 2 ? "Two" : e.n == 3 ? "Three" : "Four", who);
      r.line = w2; r.res = 0; r.npcExpr = kExprLaugh; r.npcGest = kGestHug; r.playerExpr = kExprHappy;
      r.toast = std::string("A CHECK-UP AT THE LAB: ALL'S WELL - ") + who;
      for (char &ch : r.toast) ch = char(std::toupper((unsigned char)ch));
      return 0;
    }
    m.friendship = std::min(100, m.friendship + 3);
    addLift(i, now, 25, kMoodElated);
    char w[300];
    if (labAt(i) == 2) snprintf(w, sizeof w, "I let Seraphine look me over, for once - and I listened myself. A strong heartbeat - and it's a %s! A little %s. Oh, I can't wait.",
                                girl ? "girl" : "boy", girl ? "daughter" : "son");
    else snprintf(w, sizeof w, "Aurelia put her hands on my belly and listened, and smiled. A strong heartbeat, she says - and it's a %s! A little %s. Oh, I can't wait.",
                  girl ? "girl" : "boy", girl ? "daughter" : "son");
    r.line = w; r.res = 0; r.npcExpr = kExprLaugh; r.npcGest = kGestHug; r.playerExpr = kExprHappy;
    r.toast = std::string("A CHECK-UP AT THE LAB: ALL'S WELL - IT'S A ") + (girl ? "GIRL" : "BOY");
    return 0;
  }
  // ---- the lab's baby care (cloning, stage 5): its choices for a baby of yours on the way ----
  uint32_t babyHash(const VillageCtx &c, const Expecting &e, int q) const {  // baby q's (the first as before; the others fixed whatever the pace)
    return q == 0 ? talkHash(c.seed * 0x1B873593u + uint32_t(e.due) * 6151u + uint32_t(e.a) * 31u)
                  : talkHash(c.seed * 0x1B873593u + uint32_t(e.told) * 6151u + uint32_t(e.a) * 31u + uint32_t(q) * 0x9E3779B9u);
  }
  static int babySex(const Expecting &e, int q, uint32_t h) {  // 1 a girl (the lab's choice, else chance; the first: as told at the check-up)
    if (e.sexPick == kSexGirls) return 1;
    if (e.sexPick == kSexBoys) return 0;
    if (e.sexPick == kSexMixed) return q % 2 == 0 ? 1 : 0;
    return q == 0 && e.woman >= 0 ? e.woman : int((h >> 9) & 1u);
  }
  int labCareOf(const VillageCtx &c) const {  // the baby of yours on the way (yours and a partner's, or a clone carried for you); -1 none
    for (size_t k = 0; k < expecting.size(); ++k) {
      const Expecting &e = expecting[k];
      if (e.a == kYou || e.b == kYou || carrierOf(c, e) == kYou) return int(k);
    }
    return -1;
  }
  // 0: villager i (the lab's staff) can help (a baby of yours on the way: its choices; none: help having one); 70 not the staff
  int labCareCan(const VillageCtx &, int i) const { return labAt(i) < 0 ? 70 : 0; }
  // Who could carry (the lab's help, stage 2): you (a woman), the mother-to-be among the parents a and b (a woman), a friend who'd
  // carry for you (a woman of 18 to 44, friendship 75 and up, not already carrying; the closest first), and -1 the lab's tank.
  // skip: the baby on the way being moved (its own carrier doesn't count as busy)
  std::vector<int> bearers(const VillageCtx &c, int a, int b, int skip = -1) const {
    std::vector<int> v;
    auto busy = [&](int j) {
      for (size_t k = 0; k < expecting.size(); ++k) if (int(k) != skip && (carrierOf(c, expecting[k]) == j || (j >= 0 && (expecting[k].a == j || expecting[k].b == j)))) return true;
      return false;
    };
    if (c.youWoman && !busy(kYou)) v.push_back(kYou);
    for (int p : {a, b})
      if (p >= 0 && size_t(p) < c.names.size() && size_t(p) < mem.size() && c.womanOf(p) && !passed(p) && std::find(v.begin(), v.end(), p) == v.end()) v.push_back(p);
    std::vector<std::pair<int, int>> fr;
    for (int j = 0; j < int(c.names.size()) && size_t(j) < mem.size(); ++j) {
      if (j == a || j == b || !c.womanOf(j) || passed(j) || upset(j) || c.spiritOf(j) >= 0 || labAt(j) >= 0 || mem[size_t(j)].friendship < 75 || busy(j)) continue;
      const float age = ageOf(c, j);
      if (age >= 18.f && age <= 44.f) fr.push_back({-mem[size_t(j)].friendship, j});
    }
    std::sort(fr.begin(), fr.end());
    for (auto &f : fr) v.push_back(f.second);
    v.push_back(-1);
    return v;
  }
  int labPartner(const VillageCtx &c) const { return sweet >= 0 && size_t(sweet) < c.names.size() && !passed(sweet) ? sweet : -1; }
  int labDraftBearer(const VillageCtx &c) {  // (the one being chosen, kept to who can)
    const int a = labWith == 0 ? labPartner(c) : kYou;
    const std::vector<int> v = bearers(c, a >= 0 ? a : -1, -1);
    if (std::find(v.begin(), v.end(), labBearer) == v.end()) labBearer = v[0];
    return labBearer;
  }
  std::string bearerName(const VillageCtx &c, int who, int a, int b) const {
    if (who == kYou) return "YOU";
    if (who == -1) return "THE LAB'S TANK";
    std::string n = size_t(who) < c.names.size() ? c.names[size_t(who)] : "?";
    for (char &ch : n) ch = char(std::toupper((unsigned char)ch));
    return who == a || who == b ? n : n + ", A FRIEND WHO OFFERS";
  }
  // The choices shown, in order (each a labCareRow/labCareSet opt; main.cpp's keys 1.. pick from it): help having one (3); its
  // choices (comfort and the belly only when someone carries it, shaping not for a clone); shaping's page (4)
  std::vector<int> labCareOpts(const VillageCtx &c) const {
    const int k = labCareOf(c);
    if (k < 0) return {0, 1, 2};
    const Expecting &e = expecting[size_t(k)];
    if (labPage == 1 && e.cloneOf < 0) return {0, 1, 2, 3};
    std::vector<int> v = {0, 1, 2};
    if (carrierOf(c, e) != -1) { v.push_back(3); v.push_back(4); }  // (the tank: no comfort or belly to choose)
    v.push_back(5);
    if (e.cloneOf < 0) v.push_back(6);
    return v;
  }
  int labCareRows(const VillageCtx &c) const { return int(labCareOpts(c).size()); }
  static bool shaped(const Expecting &e) { return e.after != 0 || e.eyes >= 0 || e.hair >= 0 || e.lean >= 0; }
  int labCareAct(const VillageCtx &c, int i, SocialResult &r) {  // (main.cpp opens the choices when it can: here, only why not)
    const int why = labCareCan(c, i);
    r.res = why ? 2 : 0; r.npcExpr = why ? kExprNeutral : kExprHappy; r.npcGest = why ? kGestShrug : kGestNod;
    r.line = why == 70 ? "That's the Lumen Lab's work - ask Seraphine, Lucien or Aurelia."
           : why == 71 ? "There's no little one of yours on the way to look after - not yet. Come back when there is."
                       : "Of course. Tell me what you'd like, and we'll see to it.";
    return r.res;
  }
  int carryLen(const VillageCtx &c, const Expecting &e) const {  // days from the news to the birth, by the pace chosen
    const int base = carrierOf(c, e) != -1 ? kCarryDays : kExpectDays;
    return e.pace == 1 ? std::max(2, base / 2) : e.pace == 2 ? base + 3 : base;
  }
  // The choices, as main.cpp lists them (opt 0 how many, 1 boys or girls, 2 pace, 3 comfort, 4 the belly)
  std::string labCareRow(const VillageCtx &c, int opt) {
    const int k = labCareOf(c);
    if (k >= 0 && labPage == 1 && expecting[size_t(k)].cloneOf < 0) {  // (shaping the baby)
      const Expecting &e = expecting[size_t(k)];
      std::string other = e.a == kYou ? std::string("THE DONOR") : bearerName(c, e.a, e.a, e.b);
      switch (opt) {
      case 0: return "TAKES AFTER: " + (e.after == 1 ? std::string("YOU") : e.after == 2 ? other : e.a == kYou ? std::string("YOU AND THE DONOR") : "BOTH OF YOU");
      case 1: return std::string("EYES: ") + (e.eyes >= 0 ? kShapeEyeName[e.eyes] : "AS NATURE");
      case 2: return std::string("HAIR: ") + (e.hair >= 0 ? kShapeHairName[e.hair] : "AS NATURE");
      default: return std::string("A LEANING IN THEIR NATURE: ") + (e.lean >= 0 ? kShapeLeanName[e.lean] : "AS NATURE");
      }
    }
    if (k < 0) {  // (nothing on the way: help having one)
      const int pt = labPartner(c);
      if (labWith == 0 && pt < 0) labWith = 1;
      if (opt == 0) return labWith == 0 ? "WITH: YOUR SWEETHEART, " + bearerName(c, pt, pt, -1) : std::string(pt >= 0 ? "WITH: ON YOUR OWN" : "WITH: ON YOUR OWN (NO SWEETHEART)");
      if (opt == 1) return "WHO CARRIES: " + bearerName(c, labDraftBearer(c), labWith == 0 ? pt : -1, -1);
      return creative ? "BEGIN" : "BEGIN - 2 HERBS";
    }
    const Expecting &e = expecting[size_t(k)];
    static const char *kN[4] = {"ONE", "TWINS", "TRIPLETS", "FOUR"}, *kSex[4] = {"AS CHANCE HAS IT", "ALL GIRLS", "ALL BOYS", "ONE OF EACH"},
                      *kShow[3] = {"AS IT COMES", "A LITTLE", "NOT AT ALL"};
    char w[120];
    switch (opt) {
    case 0: snprintf(w, sizeof w, "HOW MANY: %s", kN[std::clamp(e.n, 1, kCloneMax) - 1]); break;
    case 1: snprintf(w, sizeof w, "BOYS OR GIRLS: %s", e.cloneOf >= 0 ? (c.womanOf(e.cloneOf) ? "A GIRL, AS THE ORIGINAL" : "A BOY, AS THE ORIGINAL") : kSex[e.sexPick]); break;
    case 2: {
      const int left = std::max(1, e.due - c.day);
      snprintf(w, sizeof w, "PACE: %s (BORN %s%s)", e.pace == 1 ? "QUICKER" : e.pace == 2 ? "SLOWER" : "AS NATURE", left == 1 ? "TOMORROW" : "IN ", left == 1 ? "" : (std::to_string(left) + " DAYS").c_str());
      break;
    }
    case 3: snprintf(w, sizeof w, "COMFORT: %s", e.eased ? "EASED - NO SICKNESS, CRAVINGS OR WEARINESS" : "AS NATURE"); break;
    case 4: snprintf(w, sizeof w, "THE BELLY SHOWS: %s", kShow[e.show]); break;
    case 5: return "WHO CARRIES: " + bearerName(c, carrierOf(c, e), e.a, e.b) + " (PRESS TO MOVE)";
    default: return shaped(e) ? "SHAPE THE BABY... (CHOSEN)" : "SHAPE THE BABY...";
    }
    return w;
  }
  // Change choice opt to its next setting; the staff's word on it (villager i: who's speaking)
  std::string labCareSet(const VillageCtx &c, int i, int opt) {
    const int k = labCareOf(c);
    if (k < 0) return labStart(c, i, opt);
    Expecting &e = expecting[size_t(k)];
    if (labPage == 1 && e.cloneOf < 0) return shapeSet(c, e, opt);
    if (opt == 6 && e.cloneOf < 0) {
      labPage = 1;
      return "Lucien can read the pattern and nudge it, a little: whose look they take, their eyes, their hair, a leaning in their nature. Only a leaning - "
             "they'll still be their own. Not everyone on this island thinks we should.";
    }
    const int st = std::max(labAt(i), 0);
    switch (opt) {
    case 0:
      e.n = e.n % kCloneMax + 1;
      if (e.n == 1 && e.sexPick == kSexMixed) e.sexPick = kSexChance;
      if (e.n == 1) return "Just the one, then. One heartbeat - and all of our attention.";
      return st == 1 ? "A second pattern, split from the first at the very start. It happens in nature; we simply ask it to. More cradles!"
                     : e.n == 2 ? "Twins it is. A little nudge at the very beginning - and two hearts instead of one."
                                : e.n == 3 ? "Triplets! It'll be a full house - and a full belly. We'll keep a close watch."
                                           : "Four. The most we'll do - any more and it wouldn't be safe. Four little ones!";
    case 1:
      if (e.cloneOf >= 0) return "A clone is always as the original was - that part isn't ours to change.";
      e.sexPick = (e.sexPick + 1) % 4;
      if (e.sexPick == kSexMixed && e.n < 2) e.sexPick = kSexChance;
      e.woman = e.sexPick == kSexGirls || e.sexPick == kSexMixed ? 1 : e.sexPick == kSexBoys ? 0 : -1;
      return e.sexPick == kSexChance ? "Back to chance, then. Some things are nicer as a surprise."
           : e.sexPick == kSexGirls ? (e.n > 1 ? "Girls, all of them. A gentle touch on the pattern, and it's done." : "A girl. A gentle touch on the pattern, and it's done.")
           : e.sexPick == kSexBoys ? (e.n > 1 ? "Boys, all of them. A gentle touch on the pattern, and it's done." : "A boy. A gentle touch on the pattern, and it's done.")
                                   : "One of each - well, girls and boys in turn. A family in one go.";
    case 2: {
      e.pace = (e.pace + 1) % 3;
      const int was = e.due;
      e.due = std::max(c.day + 1, e.told + carryLen(c, e));
      for (NpcMemory &mm : mem) if (mm.kidHeard == was + 1) mm.kidHeard = e.due + 1;  // (who's heard the news: still heard, whatever the day)
      const int left = std::max(1, e.due - c.day);
      const std::string when = left == 1 ? "Born tomorrow." : "Born in " + std::to_string(left) + " days.";
      return std::string(e.pace == 1 ? "Quicker, then: a warm tonic, a little of Aurelia's magic, and the days fold up. "
                         : e.pace == 2 ? "Slower, then - more time to get ready. Nothing will hurry them. " : "As nature meant, then. ") + when;
    }
    case 3:
      e.eased = !e.eased;
      return e.eased ? "A tonic each morning, and a charm against the aches. No sickness, no cravings, no heavy feet. Easy days from here."
                     : "No more tonic, then - let nature have its say. Come to us if anything aches.";
    case 5: {  // move the little one to another carrier
      const std::vector<int> v = bearers(c, e.cloneOf >= 0 ? -1 : e.a, e.cloneOf >= 0 ? -1 : e.b, k);
      const int now = carrierOf(c, e);
      auto at = std::find(v.begin(), v.end(), now);
      const int next = at == v.end() || at + 1 == v.end() ? v[0] : *(at + 1);
      if (next == now) return "There's no one else to carry them just now.";
      e.bearer = next; e.crave = -1; e.restDay = -1;
      if (next >= 0 && size_t(next) < mem.size()) { e.saidDay = -1; mem[size_t(next)].kidHeard = std::max(mem[size_t(next)].kidHeard, e.due + 1); addLift(next, float(c.day) * 24.f + c.hour, 20, kMoodHappy); }
      if (next == -1) return "Into the tank, then - warm and safe, and I'll sing to them. They'll grow just as well in the glow.";
      if (next == kYou) return "To you, then. Lie back - Aurelia's hands, a little light, and it's done. You'll feel them soon.";
      char w[220];
      snprintf(w, sizeof w, now == -1 ? "Out of the tank and to %s, then - she's offered, bless her. A baby does like a heartbeat to listen to."
                                      : "To %s, then - gently, by Aurelia's art. Nothing's lost; the little one won't even notice.", c.names[size_t(next)]);
      return w;
    }
    case 4:
    default:
      e.show = (e.show + 1) % 3;
      return e.show == 0 ? "Let it show as it comes, then. You'll be round as a moon by the end!"
           : e.show == 1 ? "Just a little, then - a gentle glamour. Close friends will notice; nobody else need know yet."
                         : "Not at all - a glamour over the belly. You'll look just as ever, right up to the day.";
    }
  }
  // Help having a baby, being chosen (nothing of yours on the way): opt 0 with your sweetheart or on your own, 1 who carries,
  // 2 begin (2 herbs; creative: free). Your sweetheart of any sex and at any stage: the lab makes it possible
  std::string labStart(const VillageCtx &c, int i, int opt) {
    const int pt = labPartner(c);
    if (opt == 0) {
      if (pt < 0) { labWith = 1; return "On your own, then - that's no barrier here. A little of your pattern, a donor's to go with it, and a child of your own."; }
      labWith = 1 - labWith;
      return labWith == 0 ? std::string("With ") + c.names[size_t(pt)] + ", then. A little of each of you - whatever nature says, the lab can make it so."
                          : "On your own, then - that's no barrier here. A little of your pattern, a donor's to go with it, and a child of your own.";
    }
    const int a = labWith == 0 && pt >= 0 ? pt : kYou;
    if (opt == 1) {
      labDraftBearer(c);
      const std::vector<int> v = bearers(c, a >= 0 ? a : -1, -1);
      auto at = std::find(v.begin(), v.end(), labBearer);
      labBearer = at == v.end() || at + 1 == v.end() ? v[0] : *(at + 1);
      if (labBearer == -1) return "The tank, then. It's warm, it's watched day and night, and it never gets tired feet.";
      if (labBearer == kYou) return "You'll carry them yourself, then. We'll be here every step.";
      if (labBearer == a) return std::string(c.names[size_t(labBearer)]) + " will carry them, then. She'll want looking after.";
      return std::string(c.names[size_t(labBearer)]) + " has offered to carry for you - a true friend. We'll look after her as our own.";
    }
    const int who = labDraftBearer(c);
    if (labAt(i) < 0) return "You'll want the lab for that.";
    if (!creative && have(kItemHerbs) < 2) return "Two bundles of herbs for the growing broth, and that's all it takes. Bring them, and we'll begin.";
    if (!creative) bag[size_t(kItemHerbs)] -= 2;
    Expecting e; e.a = a; e.b = kYou; e.told = c.day; e.bearer = who;
    e.due = c.day + carryLen(c, e);
    if (who >= 0 && size_t(who) < mem.size()) { mem[size_t(who)].kidHeard = e.due + 1; addLift(who, float(c.day) * 24.f + c.hour, 30, kMoodElated); }
    if (a >= 0 && a != who && size_t(a) < mem.size()) { mem[size_t(a)].kidHeard = e.due + 1; addLift(a, float(c.day) * 24.f + c.hour, 40, kMoodElated); }
    expecting.push_back(e);
    const int days = e.due - c.day;
    char w[300];
    if (who == -1) snprintf(w, sizeof w, "There - it's begun, in the warm. %d days in the tank, and %s will come home with you.", days, a >= 0 ? "your little one" : "a child of your very own");
    else if (who == kYou) snprintf(w, sizeof w, "There. It's begun - you're carrying %s. %d days; come to us if anything feels wrong.", a >= 0 ? (std::string(c.names[size_t(a)]) + "'s baby and yours").c_str() : "a baby of your very own", days);
    else snprintf(w, sizeof w, "There. It's begun - %s is carrying %s. %d days, and they'll be born at home.", c.names[size_t(who)],
                  who == a ? "your baby" : a >= 0 ? (std::string("the baby for you and ") + c.names[size_t(a)]).c_str() : "your baby for you", days);
    labToast = who == -1 ? "A BABY OF YOURS IS GROWING IN THE LAB - READY IN " + std::to_string(days) + " DAYS"
             : who == kYou ? "YOU'RE CARRYING A BABY - DUE IN " + std::to_string(days) + " DAYS"
                           : bearerName(c, who, a, -1) + " IS CARRYING YOUR BABY - DUE IN " + std::to_string(days) + " DAYS";
    if (const size_t at = labToast.find(", A FRIEND WHO OFFERS"); at != std::string::npos) labToast.erase(at, 21);
    return w;
  }
  // Shaping the baby (page 1 of the care choices): opt 0 who they take after, 1 eyes, 2 hair, 3 a leaning in their nature; each in turn,
  // back to as nature
  std::string shapeSet(const VillageCtx &c, Expecting &e, int opt) {
    char w[240];
    const char *other = e.a == kYou ? "the donor" : e.a >= 0 && size_t(e.a) < c.names.size() ? c.names[size_t(e.a)] : "them";
    switch (opt) {
    case 0:
      e.after = (e.after + 1) % 3;
      if (e.after == 0) return "A little of each, then, as nature mixes it. The best surprise there is.";
      if (e.after == 1) return "Your look, then - your face, your build, the way you stand. A little you, all over again.";
      snprintf(w, sizeof w, "%s's look, then. %s face, %s way of standing.", other, e.a == kYou ? "The donor's" : "Their", e.a == kYou ? "the donor's" : "their");
      if (w[0] >= 'a' && w[0] <= 'z') w[0] = char(w[0] - 'a' + 'A');
      return w;
    case 1:
      e.eyes = e.eyes + 1 >= kShapeEyeN ? -1 : e.eyes + 1;
      if (e.eyes < 0) return "Their eyes as nature chooses, then.";
      snprintf(w, sizeof w, "%s eyes. %s", kShapeEyeName[e.eyes], e.eyes == 6 ? "Violet! A touch of the old magic in that one." : "A small thing - the smallest nudge.");
      for (char *q = w + 1; *q && *q != ' '; ++q) *q = char(std::tolower((unsigned char)*q));
      return w;
    case 2:
      e.hair = e.hair + 1 >= kShapeHairN ? -1 : e.hair + 1;
      if (e.hair < 0) return "Their hair as nature chooses, then.";
      {
        std::string n = kShapeHairName[e.hair];
        for (size_t q = 1; q < n.size(); ++q) n[q] = char(std::tolower((unsigned char)n[q]));
        snprintf(w, sizeof w, "%s hair. %s", n.c_str(), e.hair >= 8 ? "Not a colour nature usually picks - but this is the Lumen Lab." : "Done.");
      }
      return w;
    default:
      e.lean = e.lean + 1 >= kShapeLeanN ? -1 : e.lean + 1;
      if (e.lean < 0) return "Their nature all their own, then. Perhaps that's best.";
      {
        std::string n = kShapeLeanName[e.lean];
        for (char &q : n) q = char(std::tolower((unsigned char)q));
        snprintf(w, sizeof w, "A leaning towards being %s, then. A leaning only - who they become is still theirs.", n.c_str());
      }
      return w;
    }
  }
  // How round who looks (0..1: main.cpp's CharacterParams::bump): how far along, more with more than one, less as the lab chose
  float carryShow(const VillageCtx &c, int who) const {
    const int k = expectOf(c, who);
    if (k < 0) return 0.f;
    const Expecting &e = expecting[size_t(k)];
    return std::min(1.f, carryProgress(c, who) * (1.f + 0.25f * float(std::clamp(e.n, 1, kCloneMax) - 1)) * (e.show == 0 ? 1.f : e.show == 1 ? 0.45f : 0.f));
  }
  bool carryEased(const VillageCtx &c, int who) const { const int k = expectOf(c, who); return k >= 0 && expecting[size_t(k)].eased; }
  // Her day, the first time you talk with her each day (from the day after the news): queasy early on, cravings (bring her it:
  // give), tired and slow near the end, each by her nature. A clone she's carrying for you: her own first word of it.
  bool pregLine(const VillageCtx &c, int i, TalkSpecial &s) {
    const int k = expectOf(c, i);
    if (k < 0 || size_t(i) >= mem.size() || upset(i) || mem[size_t(i)].talks == 0) return false;
    Expecting &e = expecting[size_t(k)];
    const bool surro = e.cloneOf < 0 && i != e.a && i != e.b;  // (carrying for you, as the lab arranged)
    if (e.saidDay == c.day || (c.day == e.told && e.cloneOf < 0 && !surro)) return false;
    e.saidDay = c.day;
    const int tr = c.traitOf(i) % 10;
    const float p = carryProgress(c, i);
    const int left = e.due - c.day;
    const uint32_t h = talkHash(c.seed * 0x85EBCA6Bu + uint32_t(c.day) * 2654435761u + uint32_t(i) * 97u);
    char w[320], t[320];
    if (e.eased && (p < 0.35f || p >= 0.65f || (h & 1u) == 0u)) {  // (the lab's eased it: no sickness, cravings or weariness)
      static const char *kEasy[3] = {"Aurelia's tonic is a wonder. No sickness, no aches - I feel better than I have in years. Is that allowed?",
                                     "%s, and I'm skipping about like a girl. The others at the well can't believe it.",
                                     "Not a single craving, not one sore foot. The lab's done something clever. I'll take it!"};
      const int v = int((h >> 5) % 3u);
      const std::string dl = left <= 1 ? std::string("One day to go") : std::to_string(std::max(left, 1)) + " days to go";
      if (v == 1) snprintf(w, sizeof w, kEasy[1], dl.c_str()); else snprintf(w, sizeof w, "%s", kEasy[v]);
      snprintf(t, sizeof t, "you are carrying a baby (%d days to go) and the lab's tonic keeps you free of sickness and aches; tell the traveller, cheerful.", std::max(left, 1));
      s = {w, t, {"baby"}, -1};
    } else if (p >= 0.25f && (h & 1u) == 0u) {  // a craving: bring it (give)
      const int q = int((h >> 3) % 6u);
      e.crave = kCravings[q]; e.craveDay = c.day;
      static const char *kCrave[4] = {"I'd give anything for some %s right now. Anything. Is that strange? Don't answer that.",
                                      "All I can think about is %s. I dreamt about it. If you happen to have any...",
                                      "%s. That's all. Just... %s. The baby wants it. I'm only the messenger.",
                                      "Is it wrong to want %s for breakfast, lunch and supper? The little one insists."};
      const int v = int((h >> 7) % 4u);
      const char *cw = kCravingWord[q];
      if (v == 2) { snprintf(w, sizeof w, kCrave[2], cw, cw); if (w[0] >= 'a' && w[0] <= 'z') w[0] = char(w[0] - 'a' + 'A'); }
      else snprintf(w, sizeof w, kCrave[v], cw);
      snprintf(t, sizeof t, "you are carrying a baby (%d days to go) and you're craving %s; tell the traveller, half laughing.", left, cw);
      s = {w, t, {cw}, -1};
    } else if (p < 0.35f) {
      static const char *kSick[3] = {"Morning sickness, they call it. Morning, noon and night sickness, more like. Don't mention eggs.",
                                     "I'm all right - just a bit green about the gills. The smell of the fire turns my stomach. Isn't that silly?",
                                     "I keep falling asleep in the afternoon like an old cat. The midwife says that's the baby taking its share."};
      snprintf(w, sizeof w, "%s", kSick[(h >> 5) % 3u]);
      snprintf(t, sizeof t, "you are early in carrying a baby and feeling queasy and sleepy; tell the traveller, wry.");
      s = {w, t, {"baby"}, -1};
    } else if (p >= 0.65f) {
      static const char *kLate[10] = {"%s! I waddle now, you know. Like a happy duck. A very round happy duck.",
                                      "%s more of this. My back aches, my feet ache, and everyone keeps patting me. Stop it.",
                                      "Only %s... I'm a little scared, if I'm honest. Will you be near when it's time?",
                                      "%s to go! Do you think it'll have my nose? What if it hates porridge? What if -",
                                      "%s. It kicks when I sing. I think it likes the old songs best.",
                                      "%s, and all is as it should be. Slower steps, a fuller heart.",
                                      "%s! It has the hiccups. I have the hiccups. We're a hiccup family now.",
                                      "%s, and then no more sleep for years, they tell me. I'm sleeping now. Goodnight.",
                                      "%s... is the cradle ready? The blankets? Oh, I've forgotten something, I know it.",
                                      "%s. Hold my hand a moment? There - did you feel it move?"};
      const std::string dl = left <= 1 ? std::string("One day") : std::to_string(left) + " days";
      snprintf(w, sizeof w, kLate[tr], tr == 2 ? (left <= 1 ? "one day" : dl.c_str()) : dl.c_str());
      snprintf(t, sizeof t, "you are near the end of carrying a baby (%d days to go): tired, slow and full of feeling; tell the traveller, by your nature.", std::max(left, 1));
      s = {w, t, {"baby"}, std::max(left, 1)};
    } else {
      static const char *kMid[10] = {"I'm glowing, apparently. Everyone says so. It might just be the soup.",
                                     "Hmph. Everyone wants to touch my belly now. Ask first, I say. Ask first!",
                                     "I felt it move this morning - just a flutter. I cried. Don't tell anyone.",
                                     "Did you know it can hear us already? Say something nice. Go on!",
                                     "I hum to it in the evenings. I think it hums back. Probably that's my stomach.",
                                     "Half way. The days go slowly and the weeks go fast, my mother used to say.",
                                     "I'm eating for two, and the other one has terrible taste. Pickles in honey!",
                                     "I've been knitting. Badly. It'll have one long sleeve and one short. Fashionable!",
                                     "Is it normal to feel this tired? To feel this happy? Both at once? The midwife says yes.",
                                     "Sometimes I just sit with my hands on it and think about who they'll be."};
      snprintf(w, sizeof w, "%s", kMid[tr]);
      snprintf(t, sizeof t, "you are half way through carrying a baby; tell the traveller how it's going, by your nature.");
      s = {w, t, {"baby"}, -1};
    }
    if (surro && c.day == e.told) {  // (carrying your baby for you: her own word of it, the day she offered)
      const char *o = e.a >= 0 && size_t(e.a) < c.names.size() ? c.names[size_t(e.a)] : nullptr;
      if (o) snprintf(w, sizeof w, "I'm carrying the little one for you and %s - can you believe it? I'll look after them like my own until they're yours.", o);
      else snprintf(w, sizeof w, "I'm carrying your little one for you - can you believe it? I'll look after them like my own until they're yours.");
      snprintf(t, sizeof t, "you've offered to carry the traveller's baby for them, as the lab arranged; tell them you're glad to.");
      s = {w, t, {"baby"}, -1};
    }
    if (e.cloneOf >= 0 && c.day == e.told) {  // (a clone she's carrying for you: her own word of it, the day she offered)
      const char *o = size_t(e.cloneOf) < c.names.size() ? c.names[size_t(e.cloneOf)] : "someone";
      snprintf(w, sizeof w, "Six days, and %s's little double will be here. I wanted to do this for you - a baby should start out warm, not in glass.", o);
      snprintf(t, sizeof t, "you've offered to carry a clone of %s for the traveller; tell them you're glad to.", o);
      s = {w, t, {o}, -1};
    }
    s.writtenOnly = true;
    return true;
  }
  // Each morning: carrying yourself (your craving, the one from yesterday eaten if it's in your bag; your partner looks after
  // you), and friends calling with gifts for your new baby (for three days after)
  void carryNewDay(const VillageCtx &c) {
    if (const int k = expectOf(c, kYou); k >= 0) {
      Expecting &e = expecting[size_t(k)];
      const uint32_t h = talkHash(c.seed * 0xC2B2AE35u + uint32_t(c.day) * 31u + 3u);
      char w[200];
      if (e.crave >= 0 && e.craveDay == c.day - 1 && bag[size_t(e.crave)] > 0) {
        --bag[size_t(e.crave)]; e.care += 2;
        snprintf(w, sizeof w, "YOU ATE THE %s YOU'VE BEEN CRAVING - MUCH BETTER", kErrandItems[e.crave][1]);
        famNews.push_back(w);
        for (char &ch : famNews.back()) ch = char(std::toupper((unsigned char)ch));
      }
      const float p = std::clamp(float(c.day - e.told) / float(std::max(1, e.due - e.told)), 0.f, 1.f);
      if (c.day > e.told && c.day < e.due && e.eased) {
        snprintf(w, sizeof w, "DAY %d OF %d CARRYING - THE LAB'S TONIC KEEPS YOU WELL", c.day - e.told, e.due - e.told);
        famNews.push_back(w);
      } else if (c.day > e.told && c.day < e.due) {
        const int q = int((h >> 3) % 6u);
        e.crave = kCravings[q]; e.craveDay = c.day;
        snprintf(w, sizeof w, "DAY %d OF %d CARRYING - TODAY YOU CRAVE %s%s", c.day - e.told, e.due - e.told, kErrandItems[kCravings[q]][1], p >= 0.6f ? "; YOU TIRE EASILY, AND WALK SLOWER" : "");
        famNews.push_back(w);
        for (char &ch : famNews.back()) ch = char(std::toupper((unsigned char)ch));
        if (sweet >= 0 && sweetStage == kMarried && size_t(sweet) < c.names.size() && !passed(sweet) && (c.day - e.told) % 2 == 1) {
          e.care += 1;
          famNews.push_back(std::string(c.names[size_t(sweet)]) + " MADE YOU BREAKFAST AND MADE YOU PUT YOUR FEET UP");
          for (char &ch : famNews.back()) ch = char(std::toupper((unsigned char)ch));
        }
      }
    }
    for (size_t k = 0; k < children.size(); ++k) {  // your new baby: friends call with something for them
      const Child &ch = children[k];
      if (!yours(ch) || (ch.firsts & kFirstAdopted) || c.day - ch.born < 1 || c.day - ch.born > 3) continue;
      int best = -1, bf = 39;
      const uint32_t h = talkHash(c.seed * 0x27D4EB2Fu + uint32_t(c.day) * 131u + uint32_t(k) * 7u);
      for (int j = 0; j < int(c.names.size()) && size_t(j) < mem.size(); ++j) {
        if (passed(j) || young(c, j) || c.spiritOf(j) >= 0 || mem[size_t(j)].talks == 0 || j == sweet || parentOf(ch, j)) continue;  // (not the family: friends)
        const int f = mem[size_t(j)].friendship + int((h >> (j % 24)) & 15u);  // (a little luck in who comes)
        if (f > bf) { bf = f; best = j; }
      }
      if (best < 0) continue;
      static const int kBabyGift[4] = {4, 0, 6, 2};  // (a wool scarf, honey, jam, eggs)
      const int g = kBabyGift[(h >> 4) % 4u];
      bag[size_t(g)] += 1;
      std::string m = std::string(c.names[size_t(best)]) + " CAME BY TO MEET " + ch.name + ", WITH A " + kErrandItems[g][0] + " FOR YOU";
      for (char &q : m) q = char(std::toupper((unsigned char)q));
      famNews.push_back(m);
    }
  }
  bool labLine(const VillageCtx &c, int i, TalkSpecial &s) {
    const int k = labAt(i);
    if (k < 0 || size_t(i) >= mem.size() || upset(i)) return false;
    static const char *kHello[kLabStaff] = {
        "Welcome to the Lumen Lab. I'm Seraphine Vale, its director. We came to this island because it's quiet, and because the old magic "
        "runs close to the surface here. Science and spirit, side by side - that's how new life is made.",
        "Lucien Ardent, geneticist. Don't mind the tanks - they hum when they're happy. Every living thing carries its whole pattern in a "
        "single hair. Give me one, and I can read it like a book.",
        "Aurelia Lumen. They call me the lab's biomancer: I do the part machines can't - the spark. Lucien grows the body; I wake it. "
        "Between us, very little is impossible."};
    static const char *kSay[kLabStaff][3] = {
        {"Some here think we're too perfect to trust. I don't blame them - we were made with great care, in a lab much like this one.",
         "Every life in those tanks begins with a sample: a hair, a drop, a breath of someone. Then patience. Then a little magic.",
         "I love the evenings on this island. The fire on the green, the singing... we never had that where we come from."},
        {"The tanks keep the liquid at body warmth to a tenth of a degree. Life is fussy. So am I.",
         "A clone isn't a copy, you know. The same face, the same hair - but their own heart, their own mind. Nature still gets a say.",
         "I tried the fish stew at the fire last night. Unscientific, but excellent."},
        {"Machines can grow a body, but they can't give it a soul. That part takes a spell - and a little of my own light.",
         "A baby can grow here in the tanks, or be carried by a mother who wants to. A mother's warmth does what no glass can.",
         "The spirits of this island were wary of us at first. The lake's still is."}};
    char t[320];
    if (!(labTold & (1 << k))) {
      labTold |= 1 << k; labSaidDay[k] = c.day;
      snprintf(t, sizeof t, "you are %s %s, %s, grown in a lab yourself and flawless to look at; greet the traveller and tell them what the lab is: science and magic making new life.",
               kLabFirst[k], kLabSurname[k], kLabRole[k]);
      s = {kHello[k], t, {kLabSurname[k], "lab"}, -1};
      s.writtenOnly = true;
      return true;
    }
    for (Sample &sm : samples) {  // a sample you've brought them that they haven't seen yet: where did it come from?
      if (sm.shown || sm.who < 0 || size_t(sm.who) >= c.names.size()) continue;
      sm.shown = 1; labSaidDay[k] = c.day;
      const char *o = c.names[size_t(sm.who)];
      char w[300];
      if (sm.secret) snprintf(w, sizeof w, "%s's hair. ...They don't know, do they? I can tell. We'll keep it safe - but if they find out, this "
                              "island won't be kind to you. Or to us.", o);
      else snprintf(w, sizeof w, "%s's hair, freely given. Good. A life should begin with a yes. We'll keep it safe and cold till you're ready.", o);
      snprintf(t, sizeof t, "you are %s %s, %s; the traveller has brought a sample of %s's hair for the lab%s.", kLabFirst[k], kLabSurname[k], kLabRole[k], o,
               sm.secret ? ", taken without asking: you can tell, and you warn them" : ", given freely: you approve");
      s = {w, t, {o}, -1};
      s.writtenOnly = true;
      return true;
    }
    if (labSaidDay[k] == c.day || talkHash(uint32_t(c.day) * 31u + uint32_t(k) * 7u) % 3u != 0u) return false;
    labSaidDay[k] = c.day;
    const char *w = kSay[k][talkHash(uint32_t(c.day) * 17u + uint32_t(k)) % 3u];
    snprintf(t, sizeof t, "you are %s %s, %s; talk with the traveller about the lab's work.", kLabFirst[k], kLabSurname[k], kLabRole[k]);
    s = {w, t, {"lab"}, -1};
    s.writtenOnly = true;
    return true;
  }
  bool tinkerLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (i != tinker || size_t(i) >= mem.size() || upset(i)) return false;
    NpcMemory &m = mem[size_t(i)];
    const int lv = level(i);
    if (!(tinkerTold & 1) && lv >= 1) {
      tinkerTold |= 1; pick = true;
      m.friendship = std::min(100, m.friendship + kFriendTalk);
      s = {"You've the look of someone who wonders how things work. Here - my old pick. Stone on the steep slopes; iron ore up high, where the rock "
           "shows rust. Ore and firewood make a music box - I've written how in your workbench's book of inventions.",
           "you are the village tinker; give the traveller your old hammer and pick for stone and iron ore, and teach them to make a music box at their workbench.",
           {"pick"}, -1};
      s.writtenOnly = true;
      return true;
    }
    if ((tinkerTold & 1) && !(tinkerTold & 2) && lv >= 2) {
      tinkerTold |= 2;
      s = {"Ever wanted a closer look at the stars? Two lumps of ore for the tube, a chunk of stone polished to a mirror, a bit of wood for the legs. "
           "A telescope! Set it by your window. I've drawn you the plan in your workbench's book of inventions.",
           "you are the village tinker; teach the traveller, now a friend, to build a telescope at their workbench, from ore, stone and wood.",
           {"telescope"}, -1};
      s.writtenOnly = true;
      return true;
    }
    if (c.mill && millStage < 0 && (tinkerTold & 3) == 3 && lv >= 2 && madeInvention()) {  // the mill: brought up
      millStage = 0; millTold = 0;
      s = {"Your inventions got me thinking. We grind our flour by hand here - it near breaks your back. A water wheel on the lake shore "
           "could turn a millstone for the whole village! Stone for the footings first: eight chunks, brought to the site by the water.",
           "you are the village tinker; tell the traveller your dream: a water mill on the lake shore to grind the village's flour, instead of "
           "grinding by hand. Ask them to bring stone to the building site by the water for the footings.", {"mill"}, -1};
      s.writtenOnly = true;
      return true;
    }
    if (millStage >= 1 && millTold < millStage) {  // the mill: a stage stood
      const int st = std::min(millStage, kMillStages);
      millTold = st;
      static const char *kSaid[kMillStages][2] = {
          {"The footings are set in the lake! Now the wheel: six bundles of firewood for the paddles, three lumps of ore for the rims and axle.",
           "the mill's stone footings are set in the lake. The wheel is next: firewood for its paddles, iron ore for its rims and axle."},
          {"The wheel's on its axle - give it a push and it turns! Last, the millhouse: stone for the walls, ore for the millstone's spindle.",
           "the mill's wheel is up on its axle. Last comes the millhouse: stone for its walls, and iron ore for the millstone's spindle."},
          {"Listen - hear the wheel? The mill's grinding! Fresh flour for every oven in the village, and bread at your door each morning. Thank you.",
           "the water mill is finished and grinding. Celebrate; the whole village will have flour, and promise the traveller a fresh loaf every morning."}};
      s = {kSaid[st - 1][0], kSaid[st - 1][1], {"mill"}, -1};
      if (st >= kMillStages && c.shop) {  // (and with time on their hands now, a workshop)
        s.written += " With the wheel doing the grinding, I'll have my hands free at last - I'm putting up a proper workshop beside my house.";
        s.task += " Say that with the mill grinding, you'll finally have time to put up a proper workshop beside your house.";
      }
      if (st >= kMillStages) { m.friendship = std::min(100, m.friendship + 3); remember(i, kMemHelp, millDay >= 0 ? millDay : 0); }
      return true;
    }
    // The workshop open: the clock (FRIEND), then the weathervane once you've made the clock, then the cart (CLOSE FRIEND)
    if (shopOpen() && !(tinkerTold & 4) && (tinkerTold & 3) == 3 && lv >= 2) {
      tinkerTold |= 4;
      s = {"Come and see my workshop! A bench of my own, and room to think. Here's the first thing I worked out at it: a clock. Iron wheels, "
           "a pendulum, a tall case of firewood. Set it and it'll have you up at whatever hour you like. The plan's in your book of inventions.",
           "you are the village tinker, proud of the new workshop beside your house. Show it off, and teach the traveller to build a clock at "
           "their workbench from iron ore and firewood: set it, and it wakes them at the hour they choose.", {"clock", "workshop"}, -1};
      s.writtenOnly = true;
      return true;
    }
    if ((tinkerTold & 4) && !(tinkerTold & 8) && lv >= 2 && pieceCount(kPieceClock) > 0) {
      tinkerTold |= 8;
      s = {"How's that clock keeping? Now, here's one for your yard: a weathervane. An iron rooster on a post - it turns to the wind, and the wind "
           "tells you what tomorrow brings. Ore and a bit of wood. I've put it in your book.",
           "you are the village tinker; teach the traveller to build a weathervane for their yard from iron ore and wood: an iron rooster on "
           "a post that turns to the wind and tells tomorrow's weather.", {"weathervane"}, -1};
      s.writtenOnly = true;
      return true;
    }
    if ((tinkerTold & 8) && !(tinkerTold & 16) && lv >= 3) {
      tinkerTold |= 16;
      s = {"You've been hauling wood and stone up and down these hills by the armful - I've watched you. Let me give you my best plan yet: a cart. "
           "Iron-rimmed wheels, a good deep bed. Keep it in your yard and you'll bring home twice the load. It's in your book.",
           "you are the village tinker, now a close friend; give the traveller your best plan: a cart with iron-rimmed wheels, kept in their "
           "yard, so firewood, stone and ore come home two at a time.", {"cart"}, -1};
      s.writtenOnly = true;
      return true;
    }
    if (c.pathLamps && lampStage < 0 && shopOpen() && (tinkerTold & 8) && lv >= 2) {  // the path lamps: asked for
      lampStage = 0;
      s = {"Have you walked the paths after dark? Black as a boot. I've a mind to light them: iron lamp posts, a candle in each, all the way "
           "round the village. Four lumps of ore and four bundles of firewood would do it - bring them to me, or leave them at my workshop.",
           "you are the village tinker; the village paths are dark at night and you want to put up iron lamp posts along them. Ask the "
           "traveller to bring four lumps of iron ore and four bundles of firewood to your workshop.", {"lamp"}, -1};
      s.writtenOnly = true;
      return true;
    }
    if (lampsAsked() && !lampsReady()) {  // the path lamps: you hand over what you've brought
      const int n = lampsGive(c.day);
      if (n > 0) {
        char w[200];
        if (lampsReady()) snprintf(w, sizeof w, "That's the lot! I'll be up half the night at the forge - but by morning, the paths will have their lamps.");
        else snprintf(w, sizeof w, "Good, good - that's a start. I still want %s for the lamps.", lampsWants().c_str());
        s = {w, "", {"lamp"}, -1};
        s.writtenOnly = true;
        return true;
      }
    }
    if (pumpAsked() && !pumpReady()) {  // the pump: you hand over what you've brought
      const int n = pumpGive(c.day);
      if (n > 0) {
        char w[200];
        if (pumpReady()) snprintf(w, sizeof w, "That's all of it! I'll sink the pipe tonight - by morning the green will have its pump.");
        else snprintf(w, sizeof w, "That'll do for a start. I still want %s for the pump.", pumpWants().c_str());
        s = {w, "", {"pump"}, -1};
        s.writtenOnly = true;
        return true;
      }
    }
    if (forgeAsked() && !forgeReady()) {  // the forge: you hand over what you've brought
      const int n = forgeGive(c.day);
      if (n > 0) {
        char w[200];
        if (forgeReady()) snprintf(w, sizeof w, "That's everything! I'll lay the hearth tonight - come morning, the forge will be lit.");
        else snprintf(w, sizeof w, "Good stone, that. I still want %s for the forge.", forgeWants().c_str());
        s = {w, "", {"forge"}, -1};
        s.writtenOnly = true;
        return true;
      }
    }
    if (lampsUp() && !lampTold) {  // the path lamps: up
      lampTold = 1;
      m.friendship = std::min(100, m.friendship + 3); remember(i, kMemHelp, lampDay >= 0 ? lampDay : 0);
      s = {"Did you see them last night? Every path lit, all the way round! Old Ma said she walked to the green after dark for the first "
           "time in years. That's your ore in those posts, you know.",
           "you are the village tinker; you and the traveller lit the village paths with iron lamp posts, and the whole village is "
           "walking out after dark now. Thank them warmly.", {"lamp"}, -1};
      return true;
    }
    if (c.forge && forgeStage < 0 && lampTold && shopOpen() && lv >= 2) {  // the forge: asked for
      forgeStage = 0;
      s = {"Those lamp posts set me thinking. Cold iron only bends so far - what I need is a forge, right beside the workshop. Six chunks of "
           "stone for the hearth, two lumps of ore for the grate. Then I could make you proper tools: iron, not my old cast-offs.",
           "you are the village tinker; after the lamp posts you want to build a forge beside your workshop to work iron properly. Ask the "
           "traveller for six chunks of stone and two lumps of iron ore, and promise to help them make proper iron tools at it.", {"forge"}, -1};
      s.writtenOnly = true;
      return true;
    }
    if (forgeUp() && !forgeTold) {  // the forge: built
      forgeTold = 1;
      m.friendship = std::min(100, m.friendship + 3); remember(i, kMemHelp, forgeDay >= 0 ? forgeDay : 0);
      s = {"Feel that heat! The forge is yours as much as mine. Bring ore and a bundle of firewood and work the bellows: an iron axe bites "
           "deeper, an iron pick splits stone like bread, and an iron hook keeps the fish on.",
           "you are the village tinker; the forge you and the traveller built is lit. Tell them they can forge iron tools at it from ore and "
           "firewood: an iron axe, an iron pick, an iron fish hook, each better than the old ones.", {"forge"}, -1};
      return true;
    }
    if (c.pump && pumpStage < 0 && forgeTold && lv >= 2) {  // the pump: asked for
      pumpStage = 0;
      s = {"Every bucket in this village comes up from the lake by hand. With the forge I can cast a proper pump - set it on the green, a stone "
           "trough under it, and everyone gets their water there. Four chunks of stone and three lumps of ore, if you'd fetch them.",
           "you are the village tinker; now you have a forge, you want to cast an iron hand pump with a stone trough for the village green, so "
           "nobody has to carry water up from the lake. Ask the traveller for four chunks of stone and three lumps of iron ore.", {"pump"}, -1};
      s.writtenOnly = true;
      return true;
    }
    if (pumpUp() && !pumpTold) {  // the pump: up
      pumpTold = 1;
      m.friendship = std::min(100, m.friendship + 3); remember(i, kMemHelp, pumpDay >= 0 ? pumpDay : 0);
      s = {"Have you seen the green this morning? Half the village round the pump, filling buckets and swapping news. Fill yours there too - "
           "a couple of buckets will water your whole garden.",
           "you are the village tinker; the pump you and the traveller built is up on the green, and the villagers gather round it to fetch "
           "water and talk. Tell the traveller they can fill buckets there to water their whole garden.", {"pump"}, -1};
      return true;
    }
    return false;
  }
  // The miller (once the mill's done): their hello, then at FRIEND a fourth sack of flour a day for you
  // The magic mirror: what villager i thinks of you, their heart and mood, and what they'd love to be given
  // (now known: likeKnown). As shown on screen.
  std::string mirrorLine(const VillageCtx &c, int i) {
    if (size_t(i) >= mem.size() || size_t(i) >= c.names.size()) return "";
    NpcMemory &m = mem[size_t(i)];
    std::string r = std::string("The mirror shows ") + c.names[size_t(i)] + ": ";
    static const char *kLv[4] = {"hardly knows you", "likes you well enough", "counts you a friend", "holds you dear"};
    if (sweet == i) r += sweetStage >= kMarried ? "loves you with all their heart" : "is head over heels for you";
    else if (upset(i)) r += "is still cross with you";
    else if (smitten(c, i)) r += "is giddy over you today";
    else if (m.hurt > 0) r += std::string(kLv[level(i)]) + ", but is a little hurt";
    else r += kLv[level(i)];
    if (sweet < 0 && sweet != i && canCourtYou(c, i) && heartOf(c, i) != kHeartFriends && m.friendship >= 65 && !upset(i)) r += " - and wonders if you'll ever ask them out";
    r += std::string(". They're ") + kMoodWords[mood(c, i).kind];
    const int pt = partnerOf(c, i), cr = pt < 0 && !smitten(c, i) ? crushOf(c, i) : -1;  // (a love potion today: nobody else in their head)
    if (pt >= 0 && size_t(pt) < c.names.size()) r += std::string(", devoted to ") + c.names[size_t(pt)];
    else if (cr >= 0 && size_t(cr) < c.names.size()) r += std::string(", and secretly sweet on ") + c.names[size_t(cr)];
    else if (heartOf(c, i) == kHeartFriends && ageOf(c, i) >= 20.f) r += ", and not the courting kind";
    r += std::string(". They'd love a ") + kErrandItems[likes(c, i)][0] + ".";
    m.likeKnown = 1;
    return r;
  }
  // Who the crystal ball and the mirror show, in turn: the villagers you've met (not spirits), fondest first.
  std::vector<int> gazeList(const VillageCtx &c) const {
    std::vector<int> v;
    for (int i = 0; i < int(mem.size()) && i < int(c.names.size()); ++i)
      if (mem[size_t(i)].talks > 0 && !passed(i) && spiritAt(i) < 0 && c.spiritOf(i) < 0) v.push_back(i);
    std::stable_sort(v.begin(), v.end(), [&](int a, int b) { return mem[size_t(a)].friendship > mem[size_t(b)].friendship; });
    return v;
  }
  // What villager i says, come over at your call (the come hither spell): by their taste for magic and how well they know you.
  std::string calledLine(const VillageCtx &c, int i) const {
    if (size_t(i) >= mem.size()) return "You called?";
    const int mt = magicTaste(c.traitOf(i)), lv = level(i);
    if (smitten(c, i)) return "I heard you calling, clear as a bell - I'd have come from twice as far. What is it?";
    if (mt < 0) return lv >= 2 ? "Was that you, in my head? Don't do that, it gave me the shivers. ...Well, I'm here now. What is it?"
                               : "I heard my name on the wind and my feet just walked. I don't like it. What do you want?";
    if (mt > 0) return "Your voice, right in my ear, from right across the village! Magic! What did you call me for?";
    return lv >= 2 ? "I heard you call - funny, you sounded close. What can I do for you?" : "Did you call me? I could have sworn I heard my name.";
  }
  // Talking while the body swap spell holds (c.swapped: who has your looks), once a swap each, by who they are:
  // the one wearing your face (by how they took it), your sweetheart, the swapped one's partner, and the rest
  // by nature. And the morning after, the one who wore your face (swapAfter).
  bool swapLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (size_t(i) >= mem.size()) return false;
    const int tr = c.traitOf(i) % 10, mt = magicTaste(c.traitOf(i));
    const uint32_t h = talkHash(c.seed * 0x5A3Bu + uint32_t(swapN) * 131u + uint32_t(i) * 17u);
    auto pick = [&](std::initializer_list<const char *> l) { return *(l.begin() + h % l.size()); };
    char w[360], t[360];
    if (c.swapped < 0) {  // the morning after
      if (i != swapAfter) return false;
      swapAfter = -1;
      snprintf(w, sizeof w, "%s", swapTook == 0 ? pick({"I checked the mirror first thing - just me again. Bit of a shame, really. Do it again sometime?",
                                                         "Back in my own skin! Though I'll miss your long legs. That was the best day I've had all season."})
                                  : swapTook == 2 ? "My own face back, and not a moment too soon. Don't ever do that to me again. I mean it."
                                                  : pick({"I patted my face first thing to be sure. It's mine again. I think I'd rather it stayed that way.",
                                                          "That was the strangest day of my life. I'm still not sure whether to laugh or lie down."}));
      snprintf(t, sizeof t, "yesterday the traveller swapped looks with you by magic until dawn; now you're yourself again. Tell them how you feel about it: %s",
               swapTook == 0 ? "you loved it." : swapTook == 2 ? "you hated it and are still cross." : "it was very strange.");
      s = {w, t, {}, -1}; s.writtenOnly = true;
      return true;
    }
    if (size_t(c.swapped) >= c.names.size()) return false;
    swapHeard.resize(mem.size(), 0);
    if (swapHeard[size_t(i)] == swapN) return false;  // (had their say about this one)
    swapHeard[size_t(i)] = swapN;
    const char *who = c.names[size_t(c.swapped)];
    const char *how = "astonished";
    if (i == c.swapped) {  // the one wearing your face, by how they took it
      if (swapTook == 0)
        snprintf(w, sizeof w, "%s", tr == kTraitJoker ? "I've been practising your walk all day. Look! Nobody's noticed. Best day of my life."
                                    : mt > 0 ? "Your hands are bigger than mine - and there's a little scar here. Fascinating! Real magic, in my own skin. Well, yours."
                                             : pick({"Everyone keeps calling me by your name! I could get used to this. Dawn, you said? Pity.",
                                                     "I went to the pond just to look at myself. At you. Whichever. Ha!"}));
      else if (swapTook == 2)
        snprintf(w, sizeof w, "%s", tr == kTraitGrumpy ? "Don't you smile at me with my own mouth. Put me back. Now."
                                                       : "I don't like it. I don't like it at all. Everyone stares. Dawn - you promise it's dawn?");
      else
        snprintf(w, sizeof w, "%s", tr == kTraitShy ? "Please don't look at me... I mean, at you... oh, I don't know where to look."
                                                    : "It's so strange, seeing my own face on you. Do I really frown like that? You will give it back by morning?");
      how = swapTook == 0 ? "delighted and playful" : swapTook == 2 ? "cross and wanting it undone" : "bewildered";
      snprintf(t, sizeof t, "the traveller cast a spell and you've swapped looks with them until dawn; you're talking to your own face. React, %s.", how);
    } else if (sweet == i) {  // your sweetheart
      snprintf(w, sizeof w, "%s", mt < 0 ? "I'd know you anywhere, even in %s's face. But no holding hands till you look like yourself again."
                                         : "I'd know you anywhere - even in %s's face. Ha! Come and find me at dawn, when you're you.");
      std::string f = w; snprintf(w, sizeof w, f.c_str(), who);
      how = mt < 0 ? "fond but uneasy" : "fond and amused";
      snprintf(t, sizeof t, "you are the traveller's sweetheart; they've swapped looks with %s by magic until dawn, but you know them anyway. React, %s.", who, how);
    } else if (partnerOf(c, c.swapped) == i) {  // the swapped one's own partner
      snprintf(w, sizeof w, mt > 0 || tr == kTraitJoker ? "You're wearing my %s's face, and they've got yours? Ha! I'll have them back by dawn, mind."
                                                       : "That's my %s's face you've got on. I want them back the way they were, by morning.", who);
      how = mt > 0 || tr == kTraitJoker ? "amused" : "protective and cross";
      snprintf(t, sizeof t, "the traveller has swapped looks with your partner %s by magic until dawn. React, %s.", who, how);
    } else {  // everyone else, by nature
      const char *f;
      switch (tr) {
        case kTraitJoker: f = "%s! Oh wait - it's you! Ha! Can you do me next? I've always wanted to be taller."; how = "delighted, joking"; break;
        case kTraitGrumpy: f = "You're not %s. Nobody's fooled. Meddling with folks' faces - it isn't right."; how = "disapproving"; break;
        case kTraitWorrier: f = "%s? No - it's you! What if it doesn't wear off? What if you're stuck? Oh, I don't like this."; how = "anxious"; break;
        case kTraitShy: f = "Oh! %s, I - no... it's you, isn't it? I didn't know where to look. I still don't."; how = "flustered"; break;
        case kTraitPractical: f = "You've %s's face. Fine. Just see it's back by morning - there's work to be done."; how = "unimpressed, practical"; break;
        case kTraitCurious: case kTraitWise: case kTraitDreamy:
          f = "%s? No... the eyes are wrong. It's you in there! How did you do it? Does it feel strange, in someone else's skin?"; how = "fascinated"; break;
        default: f = pick({"Morning, %s - wait. That's not their walk, that's yours! Magic, isn't it? Ha! Does %s know?",
                           "%s, you look - no. That grin's not theirs. Is that you under there? You rascal."}); how = "amused"; break;
      }
      snprintf(w, sizeof w, f, who, who);
      snprintf(t, sizeof t, "the traveller has swapped looks with %s by magic until dawn; you see through it. React, %s.", who, how);
      if (mt > 0) mem[size_t(i)].friendship = std::min(100, mem[size_t(i)].friendship + 1);  // (magic in the village: they love it)
    }
    s = {w, t, {}, -1}; s.writtenOnly = true;
    return true;
  }
  bool millerLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (i != miller || !millDone() || size_t(i) >= mem.size() || upset(i)) return false;
    NpcMemory &m = mem[size_t(i)];
    const int lv = level(i);
    const char *tn = tinker >= 0 && size_t(tinker) < c.names.size() ? c.names[size_t(tinker)] : "the tinker";
    char w[320], tk[320];
    if (!(millerTold & 1)) {
      millerTold |= 1;
      m.friendship = std::min(100, m.friendship + kFriendTalk);
      snprintf(w, sizeof w, "I'm the miller now - %s built the wheel, you brought the stone, and somebody had to keep the stones turning. "
               "Come by the door any day for your flour.", tn);
      snprintf(tk, sizeof tk, "you are the village's new miller at the water mill %s built with the traveller's help; you keep the millstones "
               "turning. Tell the traveller to come by the mill door any day for their flour.", tn);
      s = {w, tk, {"miller"}, -1};
      return true;
    }
    if (!(millerTold & 2) && lv >= 2) {
      millerTold |= 2;
      s = {"You're one of the good ones. From now on there'll be a fourth sack by the door with your name on it, every day.",
           "you are the village miller, and the traveller is now your friend: from now on you'll set aside an extra sack of flour for them every day.",
           {"flour"}, -1};
      return true;
    }
    if (flourDay != c.day) {  // the day's flour, from their hands
      const int n = takeFlour(c.day);
      if (n > 0) {
        static const char *kHand[4] = {"Here - %d sacks, ground this morning. Mind, it's still warm.", "Your flour: %d sacks. Bake something good, and save me a slice.",
                                       "%d sacks for you. The wheel's been singing all day.", "There you are, %d sacks. Fine as dust - the stones are sharp this week."};
        char w[160];
        snprintf(w, sizeof w, kHand[(c.day + i) & 3], n);
        s = {w, "", {"flour"}, -1};
        s.writtenOnly = true;
        return true;
      }
    }
    return false;
  }
  bool partyFedAny(int i) const { return size_t(i) < partyFed.size() && partyFed[size_t(i)]; }
  // The spirits: villagers who like magic, friendly with you, tell you the old stories once your
  // magic wakes, one at a time (the forest first; the lake once they've told you of the forest;
  // the hearth once you've a home of your own); once you're a spirit's friend, they marvel.
  bool spiritLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (size_t(i) >= mem.size() || !magicAwake() || magicTaste(c.traitOf(i)) < 0 || level(i) < 1) return false;
    NpcMemory &m = mem[size_t(i)];
    const bool fond = magicTaste(c.traitOf(i)) > 0;
    char w[320];
    w[0] = 0;
    for (int k = 0; k < kSpirits && !w[0]; ++k) {
      const int t = spiritTrust[k], told = spiritToldBit(k), marv = spiritMarvBit(k);
      if (t >= kSpiritMax && !(m.spiritTold & marv)) {
        static const char *kFond[kSpirits] = {"The forest spirit calls you friend? I've waited my whole life to hear of someone it trusted. Oh, tell me everything.",
                                              "The lake spirit sends you the big fish? My grandfather would have given his boots for that. Tell me how!",
                                              "Your hearth has a spirit, and it's happy? Then yours is the luckiest house in the village. I'll come and warm my hands.",
                                              "The old one on the mountain calls you friend? My grandmother swore it was there, and nobody believed her. Tell me what it's like!",
                                              "The wind spirit! You can run like a hare now, they say. I saw you go past - I thought it was a gust!",
                                              "You've met the moon spirit, and it likes you? Oh, that's the loveliest thing I've heard all year."};
        static const char *kPlain[kSpirits] = {"They say the deer walk right up to you now. The forest spirit's friend! Well I never.",
                                               "Folk say the lake gives you its best fish. The lake spirit's friend! Well I never.",
                                               "They say your stove never quite goes cold now. A hearth spirit, in this day and age!",
                                               "The tinker says your pick goes through rock like butter now. The mountain's friend, is it? Hm!",
                                               "Saw you run past like the wind itself. They say it's on your side now. Well I never.",
                                               "Folk say the moon spirit walks with you in the meadow. Strange times. Strange times."};
        snprintf(w, sizeof w, "%s", fond ? kFond[k] : kPlain[k]);
        m.spiritTold |= marv | told;
      } else if (t == 0 && !(m.spiritTold & told)) {
        if (k == kSpiritForest && !spiritWhere.empty())
          snprintf(w, sizeof w, "You've the magic about you, haven't you? Then you should know: they say a light walks %s by night, after half past eight. "
                   "Shy as a fawn. Go softly - don't run - and bring it mushrooms or berries.", spiritWhere.c_str());
        else if (k == kSpiritLake && !lakeWhere.empty() && (m.spiritTold & 1))
          snprintf(w, sizeof w, "There's another, you know - older than the forest one. On still nights something rises from the water %s, like a shimmer of moonlight. "
                   "It's fond of fish, and wildflowers. Wait at the edge; don't splash about.", lakeWhere.c_str());
        else if (k == kSpiritHearth && homeOwned() && (m.spiritTold & 1))
          snprintf(w, sizeof w, "Every hearth has its spirit, my gran always said. Late at night, go to your stove and look into the fire. "
                   "Bring it firewood, or something good you've cooked. A fed hearth is a happy home.");
        else if (k == kSpiritMountain && !farWhere[0].empty() && (m.spiritTold & 1))
          snprintf(w, sizeof w, "There's something up %s, old as the rock. Shepherds see a light on the top after dark. "
                   "Bring it ore, or good stone - it's no use for flowers - and don't expect a warm welcome.", farWhere[0].c_str());
        else if (k == kSpiritWind && !farWhere[1].empty() && (m.spiritTold & spiritToldBit(kSpiritMountain)))
          snprintf(w, sizeof w, "On blowy nights - grey, gusty ones - a light dances up %s. It loves wildflowers and berries. "
                   "Don't go on a still clear night: it won't be there.", farWhere[1].c_str());
        else if (k == kSpiritMoon && !farWhere[2].empty() && (m.spiritTold & spiritToldBit(kSpiritWind)))
          snprintf(w, sizeof w, "On clear nights, when the moon's out, something silver walks %s. Shy as anything. "
                   "Bring it herbs or mushrooms, and go quietly.", farWhere[2].c_str());
        if (w[0]) m.spiritTold |= told;
      }
    }
    if (!w[0]) return false;
    s = {w, "", {}, -1};
    s.writtenOnly = true;
    return true;
  }
  // A spirit's hello: the first time you meet it as a person, then by how close you are (and, before tonight's
  // gift, a hint at what it would like). In its own voice: never reworded.
  bool spiritHello(const VillageCtx &c, int i, TalkSpecial &s) {
    const int k = c.spiritOf(i);
    if (k < 0 || size_t(i) >= mem.size()) return false;
    NpcMemory &m = mem[size_t(i)];
    static const char *kFirst[kSpirits] = {
        "So. Now you see me as I am. I'm Sylva - the wood's own. You came softly, night after night; I don't forget that.",
        "You can see me now? Good. I'm Marin. I've watched you at the water's edge. Sit with me a while, if you like.",
        "Oh! You can see me! I'm Ember. I live in your stove - well, I'm your stove's, really. Hello, hello!",
        "Hm. So you see me now. I'm Tor. The mountain's. You kept climbing up here with your rocks. Stubborn. I like stubborn.",
        "Ha! You can see me! I'm Skye! I'm the wind - well, the part of it that likes this hill. Want to race?",
        "Oh... you can see me. I'm Lune. I... I've watched you cross the meadow. I'm glad it's you."};
    static const char *kSays[kSpirits][4][2] = {
        {{"The owls told me you were coming.", "Hush... listen. The birches are talking in their sleep."},
         {"You're back. The wood is glad of you - and so am I.", "Walk with me a moment? The night smells of rain and pine."},
         {"There you are. I kept the glade warm for you.", "I watched the deer by moonlight and thought of you."},
         {"My dear one. The whole wood leans toward you when you come.", "Stay till the stars turn. I've so much to show you."}},
        {{"The water is still tonight. Can you hear how deep it is?", "You've come to the edge again. Most folk don't."},
         {"Ah, you. The fish have been asking after you.", "The moon's on the water. It's the best hour for talking."},
         {"I've been waiting. The lake has been restless without you.", "Come, sit by the water. Tell me about your day."},
         {"There you are, my heart. The whole lake is calm when you're here.", "I'd follow you up the river if I could."}},
        {{"Is it late? I lose track, in the fire.", "Psst! Your kettle's been grumbling about you."},
         {"You're home! Did you bring me a log? A little log?", "I warmed your boots. You're welcome."},
         {"My favourite person in the whole house! Which is only you. Still counts!", "Sit, sit. Tell me everything. I'll crackle at the good bits."},
         {"Best friend! This house is the happiest house. I can tell. I'm the stove.", "I'll keep the fire up all night for you. I always do."}},
        {{"You again. Mind the edge.", "Hm. The goats were here earlier. Better company. Quieter."},
         {"Back up the hill? Your legs must be made of oak.", "Sit, if you're stopping. Don't talk too much."},
         {"Good. You came. ...I mean it's adequate that you came.", "I kept the flat stone for you. Nobody else sits on it."},
         {"There you are. The mountain's been heavy without you.", "Stay. The valley's prettier when you're looking at it with me."}},
        {{"Whee - oh! A visitor! Hello hello!", "Did you feel that gust on the way up? That was me. Saying hi!"},
         {"You came back! On a windy night, too. Good, good.", "I blew all your footsteps away so nobody can follow you. You're welcome!"},
         {"My favourite! Race me to the top? I'll let you win. No I won't.", "I told every cloud about you. They're all very jealous."},
         {"My darling! I've been round the whole island twice looking for you!", "Hold on to me. I'll never let you blow away."}},
        {{"Oh... hello. It's a clear night. That's when I'm here.", "You came very quietly. Thank you."},
         {"You're back. She's bright tonight, isn't she?", "I thought about you, a little. In the day, when I sleep."},
         {"You came. I was hoping... well. You came.", "Walk with me in the silver? It's nicer with two."},
         {"My love. The meadow's brighter when you're in it.", "Stay with me till she sets. Please."}}};
    char w[240];
    if (!(m.spiritTold & spiritFirstBit(k))) { m.spiritTold |= spiritFirstBit(k); snprintf(w, sizeof w, "%s", kFirst[k]); }
    else {
      const int lv = std::clamp(level(i), 0, 3);
      const uint32_t h = talkHash(uint32_t(c.day) * 31u + uint32_t(i) * 7u);
      std::string t = kSays[k][lv][h & 1u];
      if (spiritNight[k] != nightOf(c.day, c.hour) && spiritTrust[k] < kSpiritMax)
        t += k == kSpiritHearth ? " (It eyes your bag hopefully: firewood, or something you've cooked.)"
           : k == kSpiritLake ? " (A gift of fish or wildflowers would please it.)" : k == kSpiritMountain ? " (It would take ore, or stone.)"
           : k == kSpiritWind ? " (It would love wildflowers or berries.)" : k == kSpiritMoon ? " (Herbs or mushrooms would please " + std::string(kSpiritHim[k]) + ".)"
           : " (It would love mushrooms or berries.)";
      snprintf(w, sizeof w, "%s", t.c_str());
    }
    s = {w, "", {}, -1};
    s.writtenOnly = true;
    return true;
  }
  // ---- shared memories (kMem) ----
  // You and villager i did something together worth remembering (the latest of each kind, counted)
  void remember(int i, int kind, int day, int a = -1, int b = -1) {
    if (i < 0 || kind < 0 || kind >= kMemKinds) return;
    if (size_t(i) >= mem.size()) mem.resize(size_t(i) + 1);
    std::vector<SharedMem> &v = mem[size_t(i)].shared;
    for (SharedMem &e : v)
      if (e.kind == kind) { if (e.day != day) ++e.n; e.day = day; e.a = a; e.b = b; return; }
    v.push_back({kind, day, a, b, 1, -1});
  }
  const SharedMem *memoryOf(int i, int kind) const {
    if (size_t(i) >= mem.size()) return nullptr;
    for (const SharedMem &e : mem[size_t(i)].shared) if (e.kind == kind) return &e;
    return nullptr;
  }
  // When it was, as they'd say it on day `now` ("the other day", "earlier this spring", "last summer", "years ago")
  static std::string memWhen(int day, int now) {
    static const char *kSeason[] = {"spring", "summer", "autumn", "winter"};
    const int d = now - day;
    if (d <= 0) return "today";
    if (d == 1) return "yesterday";
    if (d < 4) return "the other day";
    if (d >= 2 * kYearDays) return "years ago now";
    if (d >= kYearDays) return "a year or so back";
    if (seasonOf(day) == seasonOf(now) && d < kSeasonDays) return std::string("earlier this ") + kSeason[seasonOf(day)];
    return std::string("last ") + kSeason[seasonOf(day)];
  }
  // What it was, in the villager book ("A PICNIC - LAST SPRING")
  std::string memoryTitle(const VillageCtx &c, int i, const SharedMem &e, bool when = true) const {
    std::string t = kMemName[std::clamp(e.kind, 0, kMemKinds - 1)];
    if (e.kind == kMemPicnic && e.n > 1) t = "PICNICS";
    else if (e.kind == kMemSpirit && e.a >= 0 && e.a < kSpirits) t = kSpiritActMem[e.a];
    else if (e.kind == kMemDate && e.a >= 0 && e.a < kDatePlaces) t = kDateName[e.a];
    else if (e.kind == kMemGift && e.a >= 0 && e.a < kItemKinds) t = std::string("THE ") + kErrandItems[e.a][0];
    else if ((e.kind == kMemPeace || e.kind == kMemMatch) && e.b >= 0 && size_t(e.b) < c.names.size())
      t += std::string(" WITH ") + c.names[size_t(e.b)];
    (void)i;
    if (when) t += " - " + memWhen(e.day, c.day);
    for (char &ch : t) ch = char(std::toupper((unsigned char)ch));
    return t;
  }
  // Villager i brings up something you did together (false: nothing to, or not today): not before
  // they're FRIENDLY, at most every third day, something at least two days old, and each thing once
  // until it happens again (or a year has gone by)
  bool memoryLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (size_t(i) >= mem.size()) return false;
    NpcMemory &m = mem[size_t(i)];
    if (level(i) < 1 || m.talks < 1 || (m.recallDay >= 0 && c.day - m.recallDay < 3) || m.shared.empty()) return false;
    std::vector<size_t> can;
    for (size_t k = 0; k < m.shared.size(); ++k) {
      const SharedMem &e = m.shared[k];
      if (c.day - e.day < 2) continue;
      if (e.told >= e.day && c.day - e.told < kYearDays) continue;
      if ((e.kind == kMemPeace || e.kind == kMemMatch || e.kind == kMemWedding) && (e.b < 0 || passed(e.b))) continue;  // (theirs is gone: lossLine speaks of them)
      can.push_back(k);
    }
    if (can.empty()) return false;
    const uint32_t h = talkHash(c.seed * 0x9E3779B1u + uint32_t(c.day) * 131u + uint32_t(i) * 17u);
    SharedMem &e = m.shared[can[(h >> 8) % can.size()]];
    const std::string when = memWhen(e.day, c.day);
    const char *wn = when.c_str();
    const char *b = e.b >= 0 && size_t(e.b) < c.names.size() ? c.names[size_t(e.b)] : "";
    const char *it = e.a >= 0 && e.a < kItemKinds ? kErrandItems[e.a][0] : "";
    static const char *kJobWork[] = {"work", "nets", "fields", "logs", "green"};
    const bool many = e.n >= 3, joker = c.traitOf(i) == kTraitJoker;
    char w[240], t[320];
    std::vector<std::string> must;
    switch (e.kind) {
      case kMemPicnic:
        if (many) snprintf(w, sizeof w, "All our picnics... that %s %s was the best of them, mind. When's the next one?", it[0] ? it : "lunch", wn);
        else snprintf(w, sizeof w, "Remember our picnic %s? Sitting out on the grass like that. We should do it again.", wn);
        snprintf(t, sizeof t, "you and the traveller had a picnic together %s. Remember it fondly; suggest another.", wn);
        must = {"picnic"};
        break;
      case kMemCatch:
        snprintf(w, sizeof w, joker ? "I'm still sore from our game of catch %s. You throw like a mule kicks!" : "I still smile about our game of catch %s. You've quite an arm!", wn);
        snprintf(t, sizeof t, "you and the traveller played catch together %s. Bring it up, smiling.", wn);
        must = {"catch"};
        break;
      case kMemSong:
        snprintf(w, sizeof w, "That song we sang by the fire %s... I've been humming it ever since.", wn);
        snprintf(t, sizeof t, "you and the traveller sang a song together by the fire %s; you can't get it out of your head.", wn);
        must = {"song"};
        break;
      case kMemDance:
        snprintf(w, sizeof w, joker ? "Remember our dance %s? My poor feet still haven't forgiven you!" : "Remember our dance %s? I hadn't danced like that in years.", wn);
        snprintf(t, sizeof t, "you danced with the traveller %s. Remember it warmly.", wn);
        must = {"dance"};
        break;
      case kMemHug:
        snprintf(w, sizeof w, "You know, that hug %s came just when I needed it. Thank you.", wn);
        snprintf(t, sizeof t, "the traveller hugged you %s, just when you needed it. Thank them, a little shyly.", wn);
        must = {"hug"};
        break;
      case kMemJoke:
        snprintf(w, sizeof w, "I told your joke to half the village %s. Nobody laughed like I did!", wn);
        snprintf(t, sizeof t, "the traveller told you a joke %s that you've since retold to everyone. Say so, laughing.", wn);
        must = {"joke"};
        break;
      case kMemCheer:
        snprintf(w, sizeof w, "You cheered me up %s, when I was low. I haven't forgotten that.", wn);
        snprintf(t, sizeof t, "you were low %s and the traveller cheered you up. Say you haven't forgotten.", wn);
        must = {"cheered"};
        break;
      case kMemPeace:
        snprintf(w, sizeof w, "If you hadn't talked me round %s, %s and I might still not be speaking.", wn, b);
        snprintf(t, sizeof t, "the traveller helped you make peace with %s %s. Thank them for it.", b, wn);
        must = {b};
        break;
      case kMemGift:
        snprintf(w, sizeof w, isDish(e.a) ? "That %s you cooked me %s... I can still taste it." : isCraft(e.a) ? "I still have that %s you made me %s. It's one of my favorite things."
                              : "That %s you brought me %s? Still my favorite. You remembered!", it, wn);
        snprintf(t, sizeof t, "the traveller gave you a %s %s and you still treasure the memory.", it, wn);
        must = {kErrandItems[std::clamp(e.a, 0, kItemKinds - 1)][1]};
        break;
      case kMemLend:
        snprintf(w, sizeof w, many ? "You've lent me a hand at the %s more times than I can count. I'm grateful, truly."
                                   : "Thanks again for the hand with the %s %s. Made the day fly by.", kJobWork[std::clamp(e.a, 0, 4)], wn);
        snprintf(t, sizeof t, "the traveller helped you at your work %s. Thank them again.", wn);
        must = {kJobWork[std::clamp(e.a, 0, 4)]};
        break;
      case kMemHelp:
        if (many) snprintf(w, sizeof w, "%s", "You've helped me more times than I can count. Not many would.");
        else snprintf(w, sizeof w, "I haven't forgotten how you helped me %s. Not many would have bothered.", wn);
        snprintf(t, sizeof t, "the traveller did you a favor %s and you haven't forgotten it.", wn);
        must = {"help"};
        break;
      case kMemGame:
        snprintf(w, sizeof w, "Remember our game %s? I've been practising. You won't be so lucky next time!", wn);
        snprintf(t, sizeof t, "you played a game with the traveller %s; tease them about a rematch.", wn);
        must = {};
        break;
      case kMemStories:
        snprintf(w, sizeof w, "I keep thinking of the stories we told by the fire %s. You tell them so well.", wn);
        snprintf(t, sizeof t, "you swapped stories with the traveller by the fire %s; say you enjoyed it.", wn);
        must = {};
        break;
      case kMemSupper:
        snprintf(w, sizeof w, "Supper at mine %s was lovely. You must come again - I mean it.", wn);
        snprintf(t, sizeof t, "the traveller came to supper at your home %s; say you enjoyed it and ask them again.", wn);
        must = {};
        break;
      case kMemBirthday:
        snprintf(w, sizeof w, "You came to my birthday party %s! It wouldn't have been the same without you.", wn);
        snprintf(t, sizeof t, "the traveller came to your birthday party %s; say how glad you were.", wn);
        must = {};
        break;
      case kMemAdvice:
        snprintf(w, sizeof w, "I still think about the advice you gave me %s. You were right, you know.", wn);
        snprintf(t, sizeof t, "the traveller gave you good advice %s and it worked out; thank them again.", wn);
        must = {};
        break;
      case kMemLove:
        snprintf(w, sizeof w, "Do you remember the first time we said I love you, %s? I do. Every word.", wn);
        snprintf(t, sizeof t, "you and the traveller first said I love you %s; remember it tenderly.", wn);
        must = {"love"};
        break;
      case kMemVows:
        snprintf(w, sizeof w, "Renewing our vows by the fire %s... I'd do it every year if you'd let me.", wn);
        snprintf(t, sizeof t, "you renewed your wedding vows with the traveller by the fire %s; say how much it meant.", wn);
        must = {};
        break;
      case kMemBest:
        snprintf(w, sizeof w, "Best friends since %s! Who'd have thought it, when we first met?", wn);
        snprintf(t, sizeof t, "you and the traveller became best friends %s; say how glad you are.", wn);
        must = {};
        break;
      case kMemCooked:
        snprintf(w, sizeof w, "That meal we cooked together %s - I've made it twice since!", wn);
        snprintf(t, sizeof t, "you cooked a meal with the traveller %s and have made it again since; say so.", wn);
        must = {};
        break;
      case kMemKiss:
        snprintf(w, sizeof w, "Do you remember our first kiss, %s? My heart still skips thinking of it.", wn);
        snprintf(t, sizeof t, "you and the traveller shared your first kiss %s. Mention it softly, a little shy.", wn);
        must = {"kiss"};
        break;
      case kMemDate: {
        static const char *kSay[kDatePlaces] = {"Our walk by the lake %s, under the moon... I think about it more than I should.",
                                                "The night we lay on the hill and watched the stars, %s. I still look up and think of you.",
                                                "That dinner at yours %s! Nobody's ever cooked for me like that.",
                                                "Dancing by the fire with you %s - my feet still remember it."};
        static const char *kDid[kDatePlaces] = {"walked by the lake under the moon", "watched the stars from the hill", "had dinner at the traveller's home", "danced by the fire"};
        const int k = std::clamp(e.a, 0, kDatePlaces - 1);
        snprintf(w, sizeof w, kSay[k], wn);
        snprintf(t, sizeof t, "you %s with the traveller %s. Remember it warmly.", kDid[k], wn);
        must = {};
        break;
      }
      case kMemWalk:
        snprintf(w, sizeof w, many ? "I do like our walks. That one %s especially. Shall we go again soon?" : "That walk we took %s was lovely. We should go again some time.", wn);
        snprintf(t, sizeof t, "you went for a walk with the traveller %s. Say you'd like to go again.", wn);
        must = {"walk"};
        break;
      case kMemWedding:
        snprintf(w, sizeof w, "You came to our wedding %s. %s and I still talk about it.", wn, b);
        snprintf(t, sizeof t, "the traveller came to your wedding to %s %s. Say you both still talk about it.", b, wn);
        must = {"wedding"};
        break;
      case kMemSweet:
        snprintf(w, sizeof w, "Do you remember the day I said yes? That was %s, and my heart was going like a drum!", wn);
        snprintf(t, sizeof t, "you said yes when the traveller asked you out, %s. Remember it, glowing.", wn);
        must = {"yes"};
        break;
      case kMemOurWedding:
        snprintf(w, sizeof w, "Our wedding day, %s, under the arbor with everyone there... the best day of my life.", wn);
        snprintf(t, sizeof t, "you married the traveller %s under the arbor. Remember it lovingly.", wn);
        must = {"wedding"};
        break;
      case kMemMadeUp:
        snprintf(w, sizeof w, "We fell out %s, you and I. I'm glad we put it behind us. Friends again!", wn);
        snprintf(t, sizeof t, "you and the traveller fell out %s and made up. Say you're glad of it.", wn);
        must = {"behind"};
        break;
      case kMemSpirit: {
        static const char *kSay[kSpirits] = {"The night we watched the stars, %s - I still look for the Heron and think of you.",
                                             "You sat and listened to the lake with me %s. Hardly anyone ever does. It remembers you.",
                                             "Our fire stories %s! I've told yours to the kettle. It didn't laugh either.",
                                             "You sat on my stone %s and watched the valley. Didn't fidget once. Hm. Good.",
                                             "We listened to the wind together %s! I told it all about you afterwards.",
                                             "We watched the moon rise together %s. I think of it every night she comes up."};
        const int k = std::clamp(e.a, 0, kSpirits - 1);
        snprintf(w, sizeof w, kSay[k], wn);
        static const char *kDid[kSpirits] = {"you watched the stars", "you listened to the lake", "you told fire stories", "you watched the valley", "you listened to the wind", "you watched the moon rise"};
        static const char *kMust[kSpirits] = {"stars", "lake", "stories", "valley", "wind", "moon"};
        snprintf(t, sizeof t, "%s with the traveller %s. Remember it fondly.", kDid[k], wn);
        must = {kMust[k]};
        break;
      }
      case kMemParty:
        snprintf(w, sizeof w, e.a >= 3 ? "Your party %s - I still think about it. When's the next one?" : "I enjoyed your party %s. You should have another!", wn);
        snprintf(t, sizeof t, "you went to the traveller's party %s and enjoyed it. Ask when the next one is.", wn);
        must = {"party"};
        break;
      case kMemAnniv:
        snprintf(w, sizeof w, "Our anniversary %s - you remembered. That meant more to me than I can say.", wn);
        snprintf(t, sizeof t, "the traveller, your partner, remembered your wedding anniversary %s. Say how much it meant.", wn);
        must = {"anniversary"};
        break;
      default:  // kMemMatch
        snprintf(w, sizeof w, "If it weren't for you, %s and I might never have found each other. I won't forget it.", b);
        snprintf(t, sizeof t, "the traveller brought you and %s together. Thank them.", b);
        must = {b};
    }
    s = {w, t, must, -1};
    e.told = c.day; m.recallDay = c.day;
    return true;
  }
  // For the language model and the villager book: the things you've done together, the latest first (at most n)
  std::vector<const SharedMem *> memories(int i, size_t n = 3) const {
    std::vector<const SharedMem *> v;
    if (size_t(i) >= mem.size()) return v;
    for (const SharedMem &e : mem[size_t(i)].shared) v.push_back(&e);
    std::stable_sort(v.begin(), v.end(), [](const SharedMem *x, const SharedMem *y) { return x->day > y->day; });
    if (v.size() > n) v.resize(n);
    return v;
  }
  std::string memorySummary(const VillageCtx &c, int i) const {
    std::string o;
    for (const SharedMem *e : memories(i, 4)) {
      std::string one = memoryTitle(c, i, *e);
      for (char &ch : one) ch = char(std::tolower((unsigned char)ch));
      o += (o.empty() ? "" : "; ") + one;
    }
    return o;
  }
  void askAbout(const VillageCtx &c, int i, int what, TalkSpecial &s) {
    if (const int k = c.spiritOf(i); k >= 0 && what != kAskYou && what != kAskCourting) {  // a spirit, about itself
      static const char *kAns[kSpirits][3] = {
          {"Family? The wood is my family. Every fern and fox in it.", "Me? I'm as old as the oldest oak here, and younger than this spring's leaves. I dream a great deal.",
           "Friends... the owls, the deer. And you, now. Folk in the village tell stories of me, but they don't come."},
          {"I had a sister once - the river. She ran off to the sea long ago.", "I'm the lake's patience, mostly. I've watched this valley a very long time. I listen more than I talk.",
           "The fish, the herons. The fishers who tip their hats to the water. And you."},
          {"Every hearth has one of us. We're all cousins, sort of. We don't visit much. Too far to walk, too small to try!",
           "I'm Ember! I'm small, I'm warm, and I'm extremely good at being a fire. I tell jokes. Some are good.",
           "You! And the kettle, on good days. The kettle's moody."},
          {"Family? The hills. The hills are all my family. And the goats, if they behave.", "I'm the mountain's patience. Its temper, too, some days. Old. Heavy. I don't move much.",
           "Friends? The goats. The eagles, when they bother to land. ...You. Don't let it go to your head."},
          {"Family? I've got a thousand brothers and sisters - every breeze! We never stay in one place long enough to argue.",
           "I'm Skye! I'm the wind on this hill - the playful part. I get bored if I stop. I'm a bit bored now. No I'm not!",
           "Everyone! Kites, gulls, washing on the line. And you. You most."},
          {"Family... only her. The moon. I'm a little of her light, left behind on the ground.", "I'm Lune. I'm... quiet. I'm only here when the sky is clear. The rest of the time I'm a dream.",
           "The owls. The moths. ...You, I hope. If that's all right."}};
      const int a = what == kAskFamily ? 0 : what == kAskSelf ? 1 : 2;
      if (what == kAskSelf && size_t(i) < mem.size()) mem[size_t(i)].tasteKnown |= 8;
      s = {kAns[k][a], "", {}, -1};
      s.writtenOnly = true;
      return;
    }
    if (what == kAskFamily) askFamily(c, i, s);
    else if (what == kAskSelf) askSelf(c, i, s);
    else if (what == kAskFriends) askFriends(c, i, s);
    else if (what == kAskYou) askYou(c, i, s);
    else askCourting(c, i, s);
  }
  // Families whose every member (3 or more on the island) you've talked to
  int familiesMet(const VillageCtx &c) const {
    if (!c.fam) return 0;
    int got = 0;
    for (size_t f = 0; f < c.fam->surname.size(); ++f) {
      int n = 0; bool all = true;
      for (int i = 0; i < c.fam->n; ++i)
        if (c.fam->family[size_t(i)] == int(f)) { ++n; if (size_t(i) >= mem.size() || mem[size_t(i)].talks == 0) all = false; }
      if (n >= 3 && all) ++got;
    }
    return got;
  }

  // ---- villagers among themselves ----
  // How i and j get on (-100..100): where they started (relBase: chance, the same village, their
  // natures) moved by what's happened since (relD, saved). Chatting together brings them closer;
  // now and then a chat goes wrong and they quarrel (a Quarrel: at odds, both cross, the village
  // talks), and a day or two later they make up, or sooner if you talk them round (kSocPeace).
  struct Quarrel { int a = -1, b = -1, day = 0; };
  struct Gossip { int id = 0, kind = 0, a = -1, b = -1, day = 0, c = -1; };  // (c: a third, in a love triangle)
  std::vector<int> relD; int relN = 0;  // relD[i * relN + j] == relD[j * relN + i]
  std::vector<Quarrel> quarrels;
  std::vector<Gossip> gossip; int gossipId = 0;  // the latest few (not saved)
  int chatsTogether = 0;                          // (varies the rolls)
  static int relBase(const VillageCtx &c, int i, int j) {
    if (i == j) return 100;
    if (c.spiritOf(i) >= 0 || c.spiritOf(j) >= 0) return 0;  // (the spirits and the villagers: strangers to each other)
    const int a = std::min(i, j), b = std::max(i, j);
    int r = int(talkHash(c.seed * 0x27D4EB2Du + uint32_t(a) * 7919u + uint32_t(b) * 104729u) % 61u) - 20;  // -20..40
    if (c.groupOf(a) == c.groupOf(b)) r += 12;  // neighbours know each other
    const int ta = c.traitOf(a) % 10, tb = c.traitOf(b) % 10;
    auto pair = [&](int x, int y) { return (ta == x && tb == y) || (ta == y && tb == x); };
    if (ta == tb) r += 6;
    if (ta == kTraitWarm || tb == kTraitWarm) r += 8;
    if (pair(kTraitJoker, kTraitGrumpy)) r -= 18;
    if (pair(kTraitCheerful, kTraitGrumpy)) r -= 10;
    if (pair(kTraitJoker, kTraitWorrier)) r -= 10;
    if (pair(kTraitPractical, kTraitDreamy)) r -= 12;
    if (pair(kTraitCurious, kTraitWise)) r += 10;
    if (pair(kTraitShy, kTraitWarm)) r += 6;
    if (c.fam && a < c.fam->n && b < c.fam->n) {  // family: closer (most of the time)
      const int k = c.fam->kin(a, b);
      r += k == kKinPartner ? 40 : k == kKinParent || k == kKinChild || k == kKinSibling ? 28 : k ? 14 : 0;
    }
    return std::clamp(r, -60, 70);
  }
  int rel(const VillageCtx &c, int i, int j) const {
    const int d = i >= 0 && j >= 0 && i < relN && j < relN ? relD[size_t(i * relN + j)] : 0;
    return std::clamp(relBase(c, i, j) + d, -100, 100);
  }
  void relGrow(int n) {  // (room for n villagers, keeping what's there)
    if (relN >= n) return;
    std::vector<int> o(size_t(n * n), 0);
    for (int a = 0; a < relN; ++a) for (int b = 0; b < relN; ++b) o[size_t(a * n + b)] = relD[size_t(a * relN + b)];
    relD.swap(o); relN = n;
  }
  void relAdd(const VillageCtx &c, int i, int j, int d) {
    relGrow(int(c.names.size()));
    if (i < 0 || j < 0 || i >= relN || j >= relN || i == j) return;
    if (const int pc = std::abs(d) <= 10 ? pairChem(c, i, j) : 0) d = d > 0 ? (d * (4 + pc) + 2) / 4 : -((-d * (4 - pc) + 2) / 4);  // (chemistry: everyday warming faster, or slower; big moments as they are)
    const int v = std::clamp(rel(c, i, j) + d, -100, 100) - relBase(c, i, j);
    relD[size_t(i * relN + j)] = relD[size_t(j * relN + i)] = v;
  }
  // Who villager i is at odds with (-1: nobody), and since when
  int quarrelWith(int i, int *day = nullptr) const {
    for (auto it = quarrels.rbegin(); it != quarrels.rend(); ++it)
      if (it->a == i || it->b == i) { if (day) *day = it->day; return it->a == i ? it->b : it->a; }
    return -1;
  }
  bool atOdds(int i, int j) const {
    for (const Quarrel &q : quarrels) if ((q.a == i && q.b == j) || (q.a == j && q.b == i)) return true;
    return false;
  }
  // i's friends among the villagers (kRelFriend and up, not at odds), the closest first
  std::vector<int> friendsOf(const VillageCtx &c, int i, int min = kRelFriend) const {
    std::vector<std::pair<int, int>> v;
    for (int j = 0; j < int(c.names.size()); ++j)
      if (j != i && !atOdds(i, j)) { const int r = rel(c, i, j); if (r >= min) v.push_back({-r, j}); }
    std::sort(v.begin(), v.end());
    std::vector<int> o;
    for (auto &p : v) o.push_back(p.second);
    return o;
  }
  // ... and those they don't get on with (below kRelRival, or at odds), the worst first
  std::vector<int> rivalsOf(const VillageCtx &c, int i) const {
    std::vector<std::pair<int, int>> v;
    for (int j = 0; j < int(c.names.size()); ++j)
      if (j != i) { const int r = rel(c, i, j); if (r < kRelRival || atOdds(i, j)) v.push_back({r - (atOdds(i, j) ? 200 : 0), j}); }
    std::sort(v.begin(), v.end());
    std::vector<int> o;
    for (auto &p : v) o.push_back(p.second);
    return o;
  }
  void addGossip(int kind, int a, int b, int day, int third = -1) {
    gossip.push_back(Gossip{++gossipId, kind, a, b, day, third});
    if (gossip.size() > 4) gossip.erase(gossip.begin());
  }
  // Villagers i and j have stopped for a chat: 0 they got on, 1 they quarrelled, -1 they won't (at odds).
  int chatTogether(const VillageCtx &c, int i, int j) {
    if (i == j || i < 0 || j < 0) return -1;
    if (atOdds(i, j)) return -1;
    mem.resize(std::max(mem.size(), size_t(std::max(i, j) + 1)));
    const float now = float(c.day) * 24.f + c.hour;
    const int r = rel(c, i, j), ti = c.traitOf(i) % 10, tj = c.traitOf(j) % 10;
    float p = 0.05f + (r < 0 ? -0.005f * float(r) : 0.f);  // the odds of words: worse the less they like each other
    for (int k : {i, j}) {
      const int mk = mood(c, k).kind;
      if (mk == kMoodCross) p += 0.15f;
      if (mk == kMoodTired) p += 0.04f;
    }
    for (int t : {ti, tj}) {
      if (t == kTraitGrumpy) p += 0.06f;
      if (t == kTraitWarm || t == kTraitWise) p -= 0.03f;
    }
    if (r >= kRelClose) p *= 0.4f;
    p = std::clamp(p, 0.01f, 0.5f);
    const uint32_t h = talkHash(c.seed * 0x165667B1u + uint32_t(c.day) * 7919u + uint32_t(c.hour * 4.f) * 131u + uint32_t(std::min(i, j)) * 104729u +
                                uint32_t(std::max(i, j)) * 613u + uint32_t(++chatsTogether) * 2654435761u);
    if (float(h & 0xffffu) / 65536.f < p) {
      relAdd(c, i, j, -12);
      quarrels.push_back(Quarrel{std::min(i, j), std::max(i, j), c.day});
      if (quarrels.size() > 8) quarrels.erase(quarrels.begin());
      if (sideDay != c.day) {  // the one who knows you better comes to you with their side
        int a = -1;
        for (int k : {i, j})
          if (size_t(k) < mem.size() && mem[size_t(k)].talks && level(k) >= 1 && k != sweet && !young(c, k) && c.spiritOf(k) < 0 && (a < 0 || mem[size_t(k)].friendship > mem[size_t(a)].friendship)) a = k;
        if (a >= 0) { sideA = a; sideB = a == i ? j : i; sideDay = c.day; sideAsked = false; }
      }
      for (int k : {i, j}) {  // (words spoil whatever good mood they were in)
        const int l = liftNow(k, now);
        if (l > 0) addLift(k, now, -l, kMoodCross);
        addLift(k, now, -16, kMoodCross);
      }
      addGossip(kGossipQuarrel, i, j, c.day);
      return 1;
    }
    const bool wasClose = r >= kRelClose;
    relAdd(c, i, j, 3);
    addLift(i, now, 6, kMoodHappy); addLift(j, now, 6, kMoodHappy);
    if (!wasClose && rel(c, i, j) >= kRelClose) addGossip(kGossipFriends, i, j, c.day);
    return 0;
  }
  // a and b make up (byYou: you talked them round)
  void makeUp(const VillageCtx &c, int a, int b, bool byYou) {
    quarrels.erase(std::remove_if(quarrels.begin(), quarrels.end(), [&](const Quarrel &q) { return (q.a == a && q.b == b) || (q.a == b && q.b == a); }),
                   quarrels.end());
    relAdd(c, a, b, byYou ? 14 : 8);
    const float now = float(c.day) * 24.f + c.hour;
    if (byYou) { addLift(a, now, 14, kMoodHappy); addLift(b, now, 14, kMoodHappy); }
    addGossip(kGossipMadeUp, a, b, c.day);
  }
  // Once a day: quarrels a couple of days old are made up, more often than not (all by the fourth day).
  void relNewDay(const VillageCtx &c) {
    std::vector<Quarrel> q = quarrels;
    for (const Quarrel &x : q) {
      const int age = c.day - x.day;
      const uint32_t h = talkHash(c.seed * 0x3C6EF372u + uint32_t(c.day) * 31u + uint32_t(x.a) * 7919u + uint32_t(x.b));
      if (age >= 4 || (age >= 2 && (h & 0xffu) < 150u)) makeUp(c, x.a, x.b, false);
    }
  }
  // Gossip about the villagers among themselves that i hasn't passed on yet (the newest, a day old at
  // most, not about them): the line (false: none).
  bool relGossip(const VillageCtx &c, int i, TalkSpecial &s) {
    if (size_t(i) >= mem.size()) return false;
    NpcMemory &m = mem[size_t(i)];
    for (auto it = gossip.rbegin(); it != gossip.rend(); ++it) {
      const Gossip &g = *it;
      if (g.id <= m.heardGossip) break;
      if (g.a == i || g.b == i || g.c == i || c.day - g.day > 1 || size_t(std::max(std::max(g.a, g.b), g.c)) >= c.names.size()) continue;
      m.heardGossip = gossipId;
      const char *a = c.names[size_t(g.a)], *b = c.names[size_t(g.b)];
      char w[220], t[260];
      const uint32_t h = talkHash(uint32_t(g.id) * 977u + uint32_t(i));
      const char *r3 = g.c >= 0 ? c.names[size_t(g.c)] : "";
      const bool lovers = partnerOf(c, g.a) == g.b;
      if (g.kind == kGossipTriangle) {
        snprintf(w, sizeof w, "You didn't hear it from me, but %s is sweet on %s. And %s's courting %s! It'll end in tears, mark my words.", r3, a, a, b);
        snprintf(t, sizeof t, "tell the traveller, as juicy gossip, that %s is sweet on %s, who is courting %s.", r3, a, b);
      } else if (g.kind == kGossipLeftFor) {
        snprintf(w, sizeof w, "Have you heard? %s has left %s - for %s! Poor %s. I knew it would come to this.", a, b, r3, b);
        snprintf(t, sizeof t, "tell the traveller, shocked gossip, that %s left %s for %s.", a, b, r3);
      } else if (g.kind == kGossipStayed) {
        snprintf(w, sizeof w, "%s has chosen %s, and that's that. Poor %s's heart is broken - be kind to them.", a, b, r3);
        snprintf(t, sizeof t, "tell the traveller that %s chose %s over %s, whose heart is broken.", a, b, r3);
      } else if (g.kind == kGossipQuarrel && lovers) {
        snprintf(w, sizeof w, h & 1u ? "%s and %s had a lovers' tiff on the green. Over nothing, by the sound of it." : "Steer clear of %s and %s today - a lovers' tiff. They'll make up.", a, b);
        snprintf(t, sizeof t, "tell the traveller, as gossip, that sweethearts %s and %s had a lovers' tiff.", a, b);
      } else if (g.kind == kGossipMadeUp && lovers) {
        snprintf(w, sizeof w, "%s and %s have kissed and made up. Billing and cooing again, the pair of them.", a, b);
        snprintf(t, sizeof t, "tell the traveller, amused, that sweethearts %s and %s made up after their tiff.", a, b);
      } else if (g.kind == kGossipQuarrel) {
        static const char *kW[] = {"Did you hear? %s and %s had words earlier. Right there on the green!",
                                   "%s and %s have fallen out. I hope it blows over soon.",
                                   "Don't mention %s to %s today. They've had a falling out."};
        snprintf(w, sizeof w, kW[h % 3u], a, b);
        snprintf(t, sizeof t, "tell the traveller, as gossip, that %s and %s had a quarrel and have fallen out.", a, b);
      } else if (g.kind == kGossipMadeUp) {
        snprintf(w, sizeof w, h & 1u ? "%s and %s have made up, I'm glad to say. Friends again." : "Good news: %s and %s are speaking again.", a, b);
        snprintf(t, sizeof t, "tell the traveller, glad, that %s and %s have made up after their quarrel.", a, b);
      } else if (g.kind == kGossipCourting) {
        snprintf(w, sizeof w, h & 1u ? "Have you heard? %s and %s are courting! I saw them walking out together." : "%s and %s, sweethearts! Who'd have thought it?", a, b);
        snprintf(t, sizeof t, "tell the traveller, delighted gossip, that %s and %s have started courting.", a, b);
      } else if (g.kind == kGossipEngaged) {
        snprintf(w, sizeof w, "%s and %s are engaged! There'll be a wedding on the green. Isn't it wonderful?", a, b);
        snprintf(t, sizeof t, "tell the traveller, thrilled, that %s and %s are engaged and will marry on the green.", a, b);
      } else if (g.kind == kGossipParted) {
        snprintf(w, sizeof w, "%s and %s aren't courting any more, I hear. Such a shame.", a, b);
        snprintf(t, sizeof t, "tell the traveller, a little sad, that %s and %s have stopped courting.", a, b);
      } else {
        snprintf(w, sizeof w, h & 1u ? "Have you noticed %s and %s lately? Thick as thieves, those two." : "%s and %s are always off chatting together these days.", a, b);
        snprintf(t, sizeof t, "tell the traveller, as friendly gossip, that %s and %s have become close friends lately.", a, b);
      }
      s = {w, t, {a, b}, -1};
      return true;
    }
    return false;
  }
  // What you said you love, in words (kInterest; -1: none): a liking ("love", "like", "enjoy", "favourite"...)
  // and a word of the interest, not negated ("hate", "don't", "not", "never", "can't")
  static int interestOf(const std::string &said) {
    std::vector<std::string> w;
    std::string cur;
    for (char ch : said + " ") {
      const char l = char(std::tolower((unsigned char)ch));
      if (std::isalpha((unsigned char)l) || l == '\'') cur += l;
      else if (!cur.empty()) { w.push_back(cur); cur.clear(); }
    }
    bool liking = false;
    for (const std::string &x : w) {
      if (x == "hate" || x == "hates" || x == "don't" || x == "dont" || x == "not" || x == "never" || x == "can't" || x == "cant" || x == "dislike") return -1;
      liking = liking || x == "love" || x == "loves" || x == "like" || x == "likes" || x == "enjoy" || x == "enjoys" || x == "adore" || x == "fond" ||
               x == "favourite" || x == "favorite" || x == "passion";
    }
    if (!liking) return -1;
    for (const std::string &x : w)
      for (int k = 0; k < kInterests; ++k)
        for (const char *t : kInterestWords[k]) if (t && x == t) return k;
    return -1;
  }
  // What you said you can't abide (kInterest; -1: none): "hate", "dislike", "can't stand", or "don't/not/never"
  // with a liking ("I don't like dancing"), and a word of the interest
  static int dislikeOf(const std::string &said) {
    std::vector<std::string> w;
    std::string cur;
    for (char ch : said + " ") {
      const char l = char(std::tolower((unsigned char)ch));
      if (std::isalpha((unsigned char)l) || l == '\'') cur += l;
      else if (!cur.empty()) { w.push_back(cur); cur.clear(); }
    }
    bool hate = false, neg = false, liking = false;
    for (size_t q = 0; q < w.size(); ++q) {
      const std::string &x = w[q];
      hate = hate || x == "hate" || x == "hates" || x == "dislike" || x == "loathe" || x == "detest" || ((x == "can't" || x == "cant") && q + 1 < w.size() && w[q + 1] == "stand");
      neg = neg || x == "don't" || x == "dont" || x == "not" || x == "never";
      liking = liking || x == "love" || x == "like" || x == "enjoy" || x == "fond" || x == "into";
    }
    if (!hate && !(neg && liking)) return -1;
    for (const std::string &x : w) if (x == "you" || x == "your" || x == "you're") return -1;  // ("I hate your bread": about them, not you)
    for (const std::string &x : w)
      for (int k = 0; k < kInterests; ++k)
        for (const char *t : kInterestWords[k]) if (t && x == t) return k;
    return -1;
  }
  // You did something you love (fishing, cooking, flowers, singing, dancing, catch, woodwork): counted, for villagers to see
  void doneInterest(int k) { if (k >= 0 && k < kInterests && did[k] < 1000000) ++did[k]; }
  // What the village has seen you do most, done often enough (kInterestSeen); -1: nothing yet
  int interestSeen() const {
    int best = -1;
    for (int k = 0; k < kInterests; ++k) if (did[k] >= kInterestSeen && (best < 0 || did[k] > did[best])) best = k;
    return best;
  }
  // What villager j has from you: the latest interest you said you love (hate = false) or can't abide (hate = true),
  // -1 none; a later word the other way about the same one wins ("I love fishing", then "I hate fishing")
  int toldInterest(int j, bool hate = false) const {
    if (size_t(j) >= mem.size()) return -1;
    const auto &t = mem[size_t(j)].told;
    int other = 0;  // (interests said the other way since: bits)
    for (auto it = t.rbegin(); it != t.rend(); ++it) {
      if (it->tone != 0 && it->tone != 1) continue;  // (kToneNone, kToneKind: about you, not them)
      const int lk = interestOf(it->text), dk = dislikeOf(it->text);
      const int want = hate ? dk : lk, not_ = hate ? lk : dk;
      if (want >= 0 && !(other >> want & 1)) return want;
      if (not_ >= 0) other |= 1 << not_;
    }
    return -1;
  }
  // Villagers who'd pass on what you said to villager i: i, then their friends and kin in their village
  template <class F> int toldAround(const VillageCtx &c, int i, F &&f) const {
    if (const int r = f(i); r != -1) return r;
    for (const int j : friendsOf(c, i))
      if (!passed(j) && c.groupOf(j) == c.groupOf(i)) if (const int r = f(j); r != -1) return r;
    if (c.fam && i < c.fam->n)
      for (int j = 0; j < c.fam->n && j < int(c.names.size()); ++j)
        if (j != i && !passed(j) && c.fam->kin(i, j) != kKinNone && c.groupOf(j) == c.groupOf(i)) if (const int r = f(j); r != -1) return r;
    return -1;
  }
  // An interest of yours villager i knows of: what you told them (from = i), what you told a friend or kin of
  // theirs in their village (from = them), or else what everyone's seen you do (from = -2), unless you said you
  // can't abide it. -1: none.
  int interestKnown(const VillageCtx &c, int i, int &from) const {
    from = -1;
    const int k = toldAround(c, i, [&](int j) { const int t = toldInterest(j); if (t >= 0) from = j; return t; });
    if (k >= 0) return k;
    const int sk = interestSeen();
    if (sk < 0 || size_t(i) >= mem.size() || mem[size_t(i)].talks < 1 || dislikeKnown(c, i) == sk) return -1;
    from = -2;
    return sk;
  }
  // What villager i knows of your tastes, in words for the language model ("" none): "they love fishing (Erik told you)"
  std::string interestSummary(const VillageCtx &c, int i) const {
    std::string r;
    int from = -1;
    if (const int k = interestKnown(c, i, from); k >= 0) {
      r = std::string("they love ") + kInterestWord[k];
      if (from == -2) r += std::string(" (you've often seen them ") + kInterestSeenAt[k] + ")";
      else if (from != i && from >= 0 && size_t(from) < c.names.size()) r += std::string(" (") + c.names[size_t(from)] + " told you)";
    }
    if (const int d = dislikeKnown(c, i); d >= 0) r += std::string(r.empty() ? "" : "; ") + "they can't abide " + kInterestWord[d];
    return r;
  }
  // Something of yours villager i knows you can't abide (said to them, or to a friend or kin in their village), -1: none
  int dislikeKnown(const VillageCtx &c, int i) const {
    const int r = toldAround(c, i, [&](int j) { return toldInterest(j, true); });
    return r;
  }
  // A worker whose work is what you love asks you to lend a hand at it, once (interestSaid): greetingLine
  bool interestLine(const VillageCtx &c, int i, TalkSpecial &s) {
    NpcMemory &m = mem[size_t(i)];
    if (m.talks < 1 || young(c, i) || job(i) == kJobNone || upset(i)) return false;
    int from = -1;
    const int k = interestKnown(c, i, from);
    if (k < 0 || kInterestJob[k] != job(i) || (m.interestSaid >> k & 1)) return false;
    m.interestSaid |= 1 << k;
    static const char *kWhere[kJobKinds] = {"", "at the lake", "in the fields", "in the woods", ""};
    char w[240];
    if (from == -2) snprintf(w, sizeof w, "I've seen you %s so often - you must love it! Come and lend me a hand %s some time - just ask while I'm at work.", kInterestSeenAt[k], kWhere[job(i)]);
    else if (from == i) snprintf(w, sizeof w, "You said you love %s! Come and lend me a hand %s some time - just ask while I'm at work.", kInterestWord[k], kWhere[job(i)]);
    else snprintf(w, sizeof w, "%s tells me you love %s! Come and lend me a hand %s some time - just ask while I'm at work.", c.names[size_t(from)], kInterestWord[k], kWhere[job(i)]);
    s = {w, "", {kInterestWord[k]}, -1};
    s.writtenOnly = true;
    return true;
  }
  // Villagers come to you: something villager i would like to do with you now (a kSoc act, -1: nothing),
  // and how they put it. gathering: a dance or a feast on their green now; fireNear: by the village fire.
  int propose(const VillageCtx &c, int i, bool gathering, bool fireNear, std::string &line) const {
    if (size_t(i) >= mem.size()) return -1;
    const NpcMemory &m = mem[size_t(i)];
    const int lv = level(i), tr = c.traitOf(i) % 10;
    const Mood md = mood(c, i);
    if (const std::string sl = scrapeLine(c, i); !sl.empty() && m.talks) { line = sl; return kAskScrape; }  // (a neighbour with a broken window: friend or not)
    if (m.talks == 0 || m.upsetDay >= 0 || md.kind == kMoodUnwell || md.kind == kMoodCross || md.kind == kMoodTired) return -1;
    if (lv < 1 && tr != kTraitCheerful && tr != kTraitCurious && tr != kTraitJoker) return -1;  // (strangers: only the outgoing)
    if (forceAsk >= 0) if (const int la = lifeInvite(c, i, line); la >= 0) return la;  // (tests: PVC_LIFEASK)
    if (md.kind == kMoodSad && lv >= 2) { line = "Oh, it's you. ...I could really use a hug right now."; return kSocHug; }
    if (const int da = rivalPicks(c, i, line); da >= 0) return da;  // (a rival: a bone to pick with you)
    if (const int ra = romanceInvite(c, i, line); ra >= 0) return ra;  // (asking you out: yours to answer)
    if (const int fa = familyInvite(c, i, line); fa >= 0) return fa;  // (a family of your own: yours to answer)
    if (const int d = missing(c, i)) {  // days apart: they've come looking for you
      char w[160];
      if (i == sweet) { line = "There you are! I've been looking everywhere for you. Come here - I've missed you."; return kSocHug; }
      if (d > 10) snprintf(w, sizeof w, "There you are! I've not seen you in ages - come and tell me everything.");
      else snprintf(w, sizeof w, "There you are! I've not seen you in %s days - come and tell me everything.", dayWord(d));
      line = w;
      return kSocChat;
    }
    if (sweet == i && !(talkHash(c.seed + uint32_t(c.day) * 53u + uint32_t(c.hour)) & 1u)) return sweetPropose(c, i, fireNear, line);
    if (const int la = lifeInvite(c, i, line); la >= 0) return la;  // (their life: advice, supper, a party, best friends, a godparent)
    const uint32_t h = talkHash(c.seed * 0x9E3779B9u + uint32_t(c.day) * 389u + uint32_t(c.hour) * 31u + uint32_t(i) * 7717u);
    int opt[8], no = 0;
    if (gathering && lv >= 1) opt[no++] = kSocDance;
    if (fireNear && (c.hour >= 18.f || gathering) && lv >= 1) opt[no++] = kSocSing;
    if (!c.rain && c.hour >= 11.f && c.hour < 15.f && lv >= 2) opt[no++] = kSocPicnic;
    if (!c.rain && c.hour >= 8.f && c.hour < 18.5f && lv >= 1) opt[no++] = kSocCatch;
    if ((md.kind == kMoodHappy || md.kind == kMoodElated) && lv >= 1) opt[no++] = kSocHighFive;
    if (tr == kTraitJoker || (h & 3u) == 0u) opt[no++] = kSocJoke;
    opt[no++] = kSocChat;
    if (const int dk = dislikeKnown(c, i); dk >= 0) {  // never what you said you can't abide
      const int bad = dk == kIntMusic ? kSocSing : dk == kIntDancing ? kSocDance : dk == kIntGames ? kSocCatch : dk == kIntCooking ? kSocPicnic : -1;
      int nn = 0;
      for (int k = 0; k < no; ++k) if (opt[k] != bad) opt[nn++] = opt[k];
      no = nn;
    }
    {  // something you said you love, if it's on today (half the time)
      int from = -1;
      const int k = interestKnown(c, i, from);
      const int want = k == kIntMusic ? kSocSing : k == kIntDancing ? kSocDance : k == kIntGames ? kSocCatch : k == kIntCooking ? kSocPicnic : -1;
      const bool on = want == kSocSing || want == kSocDance ? lv >= 1 : want == kSocCatch ? (!c.rain && c.hour >= 8.f && c.hour < 18.5f && lv >= 1)
                    : want == kSocPicnic ? (!c.rain && c.hour >= 11.f && c.hour < 15.f && lv >= 2) : false;
      if (on && (h >> 12 & 1u)) {
        static const char *kAsk[kInterests] = {"", "You said you love good food - I've packed a picnic. Share it with me?", "", "You said you love singing! Sing with me?",
                                               "You said you love dancing - come on, dance with me!", "You said you love games - fancy a game of catch?", "", "", ""};
        static const char *kHeard[kInterests] = {"", "%s says you love good food - so I've packed a picnic. Share it with me?", "", "%s says you love singing! Sing with me?",
                                                 "%s says you love dancing - come on, show me!", "%s tells me you love games - fancy a game of catch?", "", "", ""};
        static const char *kSeen[kInterests] = {"", "You're always at the cooking fire - so I've packed you a picnic. Share it with me?", "",
                                                "I hear you singing all over the island! Sing with me?", "You're always first to dance - come on, dance with me!",
                                                "You're always up for a game - fancy a round of catch?", "", "", ""};
        char w[200];
        if (from == -2) snprintf(w, sizeof w, "%s", kSeen[k]);
        else if (from == i) snprintf(w, sizeof w, "%s", kAsk[k]); else snprintf(w, sizeof w, kHeard[k], c.names[size_t(from)]);
        line = w;
        return want;
      }
    }
    if (lv >= 2 && (h >> 4 & 1u))  // a friend: again, something you did together before
      for (int k = 0; k < no; ++k) {
        static const int kMemFor[] = {kSocPicnic, kMemPicnic, kSocCatch, kMemCatch, kSocSing, kMemSong, kSocDance, kMemDance, kSocJoke, kMemJoke};
        int mk = -1;
        for (int q = 0; q < 10; q += 2) if (kMemFor[q] == opt[k]) mk = kMemFor[q + 1];
        const SharedMem *e = mk >= 0 ? memoryOf(i, mk) : nullptr;
        if (!e || e->day >= c.day) continue;
        char w[180];
        const std::string when = memWhen(e->day, c.day);
        switch (opt[k]) {
          case kSocPicnic: snprintf(w, sizeof w, "Another picnic? We had such a time of it %s. I've packed extra!", when.c_str()); break;
          case kSocCatch: snprintf(w, sizeof w, "Fancy another game of catch? I've been practising since last time!"); break;
          case kSocSing: snprintf(w, sizeof w, "Sing with me again? I still hum the one we sang %s.", when.c_str()); break;
          case kSocDance: snprintf(w, sizeof w, "Dance with me again? You've the best feet on the green. Well - nearly."); break;
          default: snprintf(w, sizeof w, "I've a new one for you - better than last time, I promise!");
        }
        line = w;
        return opt[k];
      }
    const int act = opt[(h >> 8) % uint32_t(no)];
    switch (act) {
      case kSocDance: line = "Come on, come and dance! Nobody's watching. Well - everybody is. Come on!"; break;
      case kSocSing: line = "Sing with me? Everyone knows this one - you'll pick it up."; break;
      case kSocPicnic: line = "I've packed far too much lunch again. Share it with me? I've a blanket."; break;
      case kSocCatch: line = tr == kTraitCurious ? "I found a ball in the long grass. Fancy a game of catch?" : "Fancy a game of catch? I've a ball here."; break;
      case kSocHighFive: line = "What a day! Come on - up top!"; break;
      case kSocJoke: line = "Here - have you heard this one? You'll love it."; break;
      default:
        line = lv < 1 ? "Hello again! I hope you don't mind - I wanted to say hello properly."
             : tr == kTraitCurious ? "There you are! Tell me what you've been up to - I want to hear everything."
             : "There you are! Got a minute? I could do with a chat.";
    }
    return act;
  }
  // You said no to what they came to you with: a little sting (it passes).
  void declined(const VillageCtx &c, int i, int act = -1) {
    if (size_t(i) >= mem.size()) return;
    addLift(i, float(c.day) * 24.f + c.hour, -6, kMoodSad);
    hurtBy(c, i, act == kSocHug ? 18 : act == loveAct(c, i) ? 12 : 8, kWhyDeclined);  // (turned down: a hug when low, or what they love, most)
  }
  // ---- the wardrobe: clothes you own (Garment), what you wear of them (worn: an index per slot, -1 none) ----
  std::vector<Garment> clothes;
  int worn[kWearSlots] = {-1, -1, -1, -1};
  int newest = kWearTop;  // the slot last changed (what the villagers remark on; not saved)
  // Wear garment k in that slot (-1: none there; bare feet, no hat)
  void wear(int slot, int k) {
    if (slot < 0 || slot >= kWearSlots) return;
    if (k >= 0 && (size_t(k) >= clothes.size() || clothes[size_t(k)].slot != slot)) return;
    if (k < 0 && slot < kWearShoes) return;  // (a top and a bottom: always something)
    worn[slot] = k; newest = slot;
  }
  // Add a garment you now own (its index; -1: the wardrobe's full)
  int addGarment(int slot, int style, const float *rgb, int from) {
    if (int(clothes.size()) >= kClothesMax || slot < 0 || slot >= kWearSlots) return -1;
    Garment g; g.slot = slot; g.style = style; g.from = from;
    for (int k = 0; k < 3; ++k) g.rgb[k] = rgb[k];
    clothes.push_back(g);
    return int(clothes.size()) - 1;
  }
  // The garment of that slot, style and color you own (-1: none)
  int findGarment(int slot, int style, const float *rgb) const {
    for (size_t k = 0; k < clothes.size(); ++k) {
      const Garment &g = clothes[k];
      if (g.slot == slot && g.style == style && std::fabs(g.rgb[0] - rgb[0]) + std::fabs(g.rgb[1] - rgb[1]) + std::fabs(g.rgb[2] - rgb[2]) < 0.01f)
        return int(k);
    }
    return -1;
  }
  // What you're wearing, as a number that changes when your clothes do (0 never: "not seen yet")
  uint32_t outfitHash() const {
    uint32_t h = 2166136261u;
    for (int sl = 0; sl < kWearSlots; ++sl) {
      const int k = worn[sl];
      uint32_t v = k < 0 || size_t(k) >= clothes.size() ? 0xffu : uint32_t(clothes[size_t(k)].style) + 1u;
      if (k >= 0 && size_t(k) < clothes.size())
        for (int c = 0; c < 3; ++c) v = v * 64u + uint32_t(std::lround(clothes[size_t(k)].rgb[c] * 50.f));
      h = (h ^ v) * 16777619u;
    }
    return h ? h : 1u;
  }
  // Sew one of that slot's style, undyed (linen), and wear it: 0 done, 1 not the makings, 2 the wardrobe's full, 3 can't be sewn
  int sew(int slot, int style) {
    int item; const int n = sewCost(slot, style, item);
    if (n < 0) return 3;
    bag.resize(size_t(kItemKinds));
    if (!creative && bag[size_t(item)] < n) return 1;
    const int k = addGarment(slot, style, slot == kWearHat && style == 3 ? kStraw : kLinen, -1);
    if (k < 0) return 2;
    if (!creative) bag[size_t(item)] -= n;
    worn[slot] = k; newest = slot; ++life.sewn;
    return 0;
  }
  // Dye what you wear in that slot with dye d (one of its makings from the bag): 0 done, 1 not in the bag,
  // 2 nothing worn there, 3 it's that color already
  int dye(int slot, int d) {
    if (slot < 0 || slot >= kWearSlots || d < 0 || d >= kDyeCount) return 2;
    const int k = worn[slot];
    if (k < 0 || size_t(k) >= clothes.size()) return 2;
    Garment &g = clothes[size_t(k)];
    if (dyeOf(g.rgb) == d) return 3;
    bag.resize(size_t(kItemKinds));
    if (!creative && bag[size_t(kDyes[d].item)] <= 0) return 1;
    if (!creative) --bag[size_t(kDyes[d].item)];
    for (int c = 0; c < 3; ++c) g.rgb[c] = kDyes[d].rgb[c];
    newest = slot; life.dyes |= 1 << d;
    return 0;
  }
  // Villager i's favorite color (a dye)
  int favDye(const VillageCtx &c, int i) const { return int(talkHash(c.seed * 977u + uint32_t(i) * 7919u + 5u) % uint32_t(kDyeCount)); }
  // Their line about what you wear (greetingLine): a friend at FRIEND level makes you something
  // in their favorite color, once; they notice when your clothes have changed since they last saw
  // you (your sweetheart seeing someone else's work: a jealous pang, kin aside); with nothing new,
  // now and then what of theirs you wear (by name, every few days), their color, or (a FRIEND, after
  // ten days) not seeing what they made you. Pleased once a day by what they made you or their color.
  bool outfitLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (size_t(i) >= mem.size()) return false;
    NpcMemory &m = mem[size_t(i)];
    char w[260], t[300];
    if (friendLevel(m.friendship) >= 2 && !m.sewnFor && int(clothes.size()) < kClothesMax) {
      m.sewnFor = 1; m.tasteKnown |= 16;
      const int fd = favDye(c, i);
      const uint32_t h = talkHash(c.seed * 31u + uint32_t(i) * 101u + 3u);
      const int slot = h % 3u == 2u ? kWearHat : int(h % 2u);
      const int style = slot == kWearTop ? int(h / 7u % 5u) : slot == kWearBottom ? int(h / 7u % 4u) : 1 + int(h / 7u % 3u);
      addGarment(slot, style, kDyes[fd].rgb, i);
      const char *what = kStyleWord[slot][style];
      snprintf(w, sizeof w, "I made you something: a %s %s! %c%s's my favorite color. Try it on at home, in your wardrobe.",
               kDyes[fd].name, what + (strncmp(what, "pair of ", 8) ? 0 : 8), char(std::toupper(kDyes[fd].name[0])), kDyes[fd].name + 1);
      snprintf(t, sizeof t, "you and the traveller are good friends: give them a %s %s you made for them yourself. %s is your favorite color. Tell them to try it on at home.",
               kDyes[fd].name, what, kDyes[fd].name);
      s = {w, t, {kDyes[fd].name}, -1};
      s.writtenOnly = true;
      return true;
    }
    const uint32_t now = outfitHash();
    const uint32_t seen = m.outfitSeen;
    m.outfitSeen = now;
    if (!m.talks) return false;
    const int fd = favDye(c, i), lv = level(i);
    const bool mine = i == sweet;
    const uint32_t h = talkHash(uint32_t(c.day) * 0x9E37u + uint32_t(i) * 131u + 17u);
    // what you wear of theirs (the first found), and whether anything is in their favorite color
    int theirsK = -1; bool fav = false, owns = false;
    for (int sl = 0; sl < kWearSlots; ++sl)
      if (worn[sl] >= 0 && size_t(worn[sl]) < clothes.size()) {
        fav = fav || dyeOf(clothes[size_t(worn[sl])].rgb) == fd;
        if (theirsK < 0 && clothes[size_t(worn[sl])].from == i) theirsK = worn[sl];
      }
    for (const Garment &g : clothes) owns = owns || g.from == i;
    const bool theirs = theirsK >= 0;
    if (theirs || m.giftWornDay < 0) m.giftWornDay = c.day;  // (unknown, after a load: from today)
    // pleased, once a day, by what they made you or their color, new or not
    if (seen && (fav || theirs) && m.outfitDay != c.day) {
      m.outfitDay = c.day;
      m.friendship = std::min(100, m.friendship + kFriendOutfit);
      addLift(i, float(c.day) * 24.f + c.hour, mine && theirs ? 12 : 8, kMoodHappy);
    }
    // the thing of theirs you wear, by name ("moss green scarf"; re-dyed: whatever color it is now)
    std::string giftName;
    if (theirs) {
      const Garment &g = clothes[size_t(theirsK)];
      const char *gw = kStyleWord[g.slot][g.style];
      if (!strncmp(gw, "pair of ", 8)) gw += 8;
      const int gd = dyeOf(g.rgb);
      giftName = std::string(gd >= 0 ? kDyes[gd].name : "") + (gd >= 0 ? " " : "") + gw;
    }
    if (!seen || seen == now) {  // nothing new: now and then, what of theirs you wear; their color; or missing it
      if (theirs && lv >= 1 && c.day - m.giftSaidDay >= 3 && (h & 1u)) {
        m.giftSaidDay = c.day;
        if (mine) snprintf(w, sizeof w, sweetStage == kMarried ? "There's the %s I made you. You do wear it well, love." : "You're wearing the %s I made you again. I like that more than I can say.", giftName.c_str());
        else {
          static const char *kWorn[4] = {"Still wearing the %s I made you! I can't tell you how glad that makes me.", "There's the %s I made you! You wear it well, you know.",
                                         "You're in the %s I made you again - it's really yours now, isn't it?", "That %s I made you looks better every time I see it on you."};
          snprintf(w, sizeof w, kWorn[(h >> 1) % 4u], giftName.c_str());
        }
        snprintf(t, sizeof t, "the traveller is wearing the %s you made for them, as they often do. Say how glad it makes you.", giftName.c_str());
        s = {w, t, {"made"}, -1};
        s.writtenOnly = true;
        return true;
      }
      if (fav && !theirs && c.day - m.favSaidDay >= 4 && h % 3u == 0u) {  // (in what they made you: that's said above)
        m.favSaidDay = c.day; m.tasteKnown |= 16;
        const char *col = strrchr(kDyes[fd].name, ' ') ? strrchr(kDyes[fd].name, ' ') + 1 : kDyes[fd].name;
        snprintf(w, sizeof w, "%s again! You know just how to cheer me up.", kDyes[fd].name);
        w[0] = char(std::toupper((unsigned char)w[0]));
        snprintf(t, sizeof t, "the traveller is in %s again, your favorite color. Say it cheers you up.", kDyes[fd].name);
        s = {w, t, {col}, -1};
        s.writtenOnly = true;
        return true;
      }
      if (owns && !theirs && lv >= 2 && c.day - m.giftWornDay >= 10 && c.day - m.giftMissDay >= 14) {
        m.giftMissDay = c.day;
        snprintf(w, sizeof w, "I've not seen you in what I made you for a while. No matter - I only hope it still fits!");
        s = {w, "you made the traveller some clothes, and haven't seen them worn in a while. Mention it lightly, no hard feelings.", {"made"}, -1};
        s.writtenOnly = true;
        return true;
      }
      return false;
    }
    // what's new: the last thing changed, if it's worn (else the top, the bottom, the hat or the shoes)
    int slot = worn[newest] >= 0 && size_t(worn[newest]) < clothes.size() ? newest : -1;
    for (int sl : {kWearTop, kWearBottom, kWearHat, kWearShoes})
      if (slot < 0 && worn[sl] >= 0 && size_t(worn[sl]) < clothes.size()) slot = sl;
    if (slot < 0) return false;
    const Garment &g = clothes[size_t(worn[slot])];
    const int d = dyeOf(g.rgb);
    const char *what = kStyleWord[slot][g.style];
    if (!strncmp(what, "pair of ", 8)) what += 8;
    const int other = g.from >= 0 && g.from != i && size_t(g.from) < c.names.size() && !passed(g.from) ? g.from : -1;  // (someone else's work)
    bool written = false;
    if (theirs) {
      m.giftSaidDay = c.day;
      if (mine) snprintf(w, sizeof w, "You're wearing the %s I made you! Every time I see you in it, I smile.", giftName.c_str());
      else snprintf(w, sizeof w, "You're wearing the %s I made you! It looks even better on you than I'd hoped.", giftName.c_str());
      snprintf(t, sizeof t, "the traveller is wearing the %s you made for them. Say how pleased you are, warmly.", giftName.c_str());
    } else if (fav) {
      m.favSaidDay = c.day;
      snprintf(w, sizeof w, "Oh, %s! That's my favorite color, you know. It suits you.", kDyes[fd].name);
      m.tasteKnown |= 16;
      snprintf(t, sizeof t, "the traveller is wearing %s, your favorite color. Say so, delighted, and that it suits them.", kDyes[fd].name);
    } else if (other >= 0 && mine && !(c.fam && i < c.fam->n && other < c.fam->n && c.fam->kin(i, other) != kKinNone)) {
      // your sweetheart, seeing what someone else made you: a pang, as jealous as they are
      const char *by = c.names[size_t(other)];
      const int pct = jealousyOf(c, i);
      if (pct > 0) {
        snprintf(w, sizeof w, "That %s - %s made it for you? Hm. It's... very nice.", what, by);
        hurtBy(c, i, 8 * pct / 100, kWhyJealous);
        snprintf(t, sizeof t, "the traveller, your sweetheart, is wearing a %s that %s made for them. Say it's nice, a little jealous.", what, by);
      } else {
        m.tasteKnown |= 64;
        snprintf(w, sizeof w, "Is that %s's work? Lovely - they've a good eye. You look wonderful.", by);
        snprintf(t, sizeof t, "the traveller, your sweetheart, is wearing a %s that %s made for them. You're not the jealous sort: admire it.", what, by);
      }
      written = true;
    } else if (other >= 0) {  // what someone else made you
      const char *by = c.names[size_t(other)];
      if (partnerOf(c, i) == other) snprintf(w, sizeof w, "That %s - %s made that, didn't they? I'd know that stitching anywhere. I live with it!", what, by);
      else snprintf(w, sizeof w, "That %s - is it %s's work? I'd know their hand anywhere. It suits you.", what, by);
      snprintf(t, sizeof t, "the traveller is wearing a %s that %s made for them. Recognize the work and say it suits them.", what, by);
    } else {
      static const char *kNew[3] = {"Is that a new %s%s%s? Very smart!", "Look at you, in a %s%s%s! It suits you.", "Ooh, I like the %s%s%s. New, isn't it?"};
      const bool linen = std::fabs(g.rgb[0] - kLinen[0]) + std::fabs(g.rgb[1] - kLinen[1]) + std::fabs(g.rgb[2] - kLinen[2]) < 0.06f;
      const char *cn = d >= 0 ? kDyes[d].name : linen ? "linen" : "";
      snprintf(w, sizeof w, kNew[talkHash(now + uint32_t(i)) % 3u], cn, *cn ? " " : "", what);
      snprintf(t, sizeof t, "the traveller is wearing something new since you last saw them: a %s%s%s. Compliment it, briefly.", cn, *cn ? " " : "", what);
    }
    const char *word = strrchr(what, ' ') ? strrchr(what, ' ') + 1 : what;  // (the word a reply must hold: "shirt", "hat"...)
    const char *col = strrchr(kDyes[fd].name, ' ') ? strrchr(kDyes[fd].name, ' ') + 1 : kDyes[fd].name;  // ("blue", "yellow"...)
    s = {w, t, {theirs ? std::string("made") : fav ? std::string(col) : std::string(word)}, -1};
    if (other >= 0 && !theirs && !fav) s.must = {c.names[size_t(other)]};
    if (written || (other >= 0 && !theirs && !fav && partnerOf(c, i) == other)) s.writtenOnly = true;  // (the stitching, a sweetheart's pang: written)
    return true;
  }
  // ---- close bonds: missing you, coming to find you, saying goodbye ----
  // How many days a friend (FRIEND or more) or your sweetheart has gone without seeing you, if they've
  // missed you (kCompanyMiss, as they like company; your sweetheart 2, 3 if free); else 0
  int missing(const VillageCtx &c, int i) const {
    if (size_t(i) >= mem.size() || young(c, i)) return 0;
    const NpcMemory &m = mem[size_t(i)];
    if (!m.talks || m.lastTalkDay < 0) return 0;
    const int d = c.day - m.lastTalkDay;
    const int co = companyOf(c, i);
    if (i == sweet) return d >= (co == kCompanyFree ? 3 : 2) ? d : 0;
    return level(i) >= 2 && d >= kCompanyMiss[co] ? d : 0;
  }
  // They came over to you (Villagers come to you): that's your talk for the day
  void cameToYou(const VillageCtx &c, int i) {
    if (size_t(i) >= mem.size()) return;
    NpcMemory &m = mem[size_t(i)];
    if (m.lastTalkDay != c.day) { m.lastTalkDay = c.day; m.friendship = std::min(100, m.friendship + kFriendTalk); }
    m.awayDays = 0;
  }
  // A friend's first hello after days apart (your sweetheart's: sweetLine)
  bool missedLine(const VillageCtx &c, int i, TalkSpecial &s) {
    NpcMemory &m = mem[size_t(i)];
    const int d = m.awayDays, lv = level(i);
    const int co = companyOf(c, i);
    if (d < kCompanyMiss[co] || lv < 2 || i == sweet || young(c, i) || m.talks < 1) return false;
    m.awayDays = 0;
    m.tasteKnown |= 32;  // (they missed you, after however long: now you know how they are)
    char w[200];
    const char *dw = dayWord(d);
    const char D = char(std::toupper(dw[0]));
    if (d > 10) snprintf(w, sizeof w, lv == 3 ? "There you are at last! I've missed you, you know. Don't stay away so long." : "Well, look who it is! It's been ages. Where have you been hiding?");
    else if (lv == 3) snprintf(w, sizeof w, "There you are! %c%s days and not a word - I was starting to worry about you.", D, dw + 1);
    else snprintf(w, sizeof w, "Well, look who it is! It's been %s days. I'd started to wonder where you'd got to.", dw);
    s = {w, lv == 3 ? "you haven't seen the traveller, one of your closest friends, for days; say you missed them and were worried."
                    : "you haven't seen the traveller, a friend of yours, for days; say so, glad to see them.", {}, -1};
    return true;
  }
  // How they like your company, on the first hello of the day (friendly or more, not your sweetheart: sweetLine).
  // Free: back after a few days (not yet missing you): just right, a little more friendship; day after day
  // (kCompanyStreak): a bit much (that day's talk gave nothing). Close: the second day running or more, now and then.
  bool companyLine(const VillageCtx &c, int i, TalkSpecial &s) {
    NpcMemory &m = mem[size_t(i)];
    const int co = companyOf(c, i), lv = level(i), d = m.awayDays;
    if (co == kCompanyEasy || lv < 1 || i == sweet || young(c, i) || m.talks < 1 || upset(i)) return false;
    const uint32_t h = talkHash(uint32_t(c.day) * 89u + uint32_t(i) * 7919u);
    if (co == kCompanyFree && d >= 3 && d < kCompanyMiss[co]) {
      m.friendship = std::min(100, m.friendship + 2);
      m.tasteKnown |= 32; m.awayDays = 0;
      s = {h & 1u ? "There you are. A few days to myself and then a good visit - that's just how I like it."
                  : "Ah, good to see you. Not too often, not too seldom - you've got the knack of it.",
           "the traveller visits after a few days away. You like some room between visits: say this was just right, glad to see them.", {}, -1};
      return true;
    }
    if (co == kCompanyFree && m.streak == kCompanyStreak) {  // (once, the day it starts to be a bit much)
      m.tasteKnown |= 32;
      s = {lv >= 2 ? "You again! Ha - you'll wear a path to my door. I like a bit of room now and then, you know."
                   : "Back again? I don't mind... much. I'm one for a bit of peace and quiet, that's all.",
           "the traveller has come to see you every day for days. You like some room: say so, kindly, with a smile.", {}, -1};
      return true;
    }
    if (co == kCompanyClose && m.streak >= 2 && lv >= 2 && h % 3u == 0u) {
      m.tasteKnown |= 32;
      s = {lv >= 3 ? "Back again! I do love it when you come by every day. It makes the whole day better."
                   : "You came again! I like seeing you every day, you know.",
           "the traveller came to see you again today, as yesterday. You love company: say how glad you are.", {}, -1};
      return true;
    }
    return false;
  }
  // What they say as you leave (talk choice 5), if anything: friends and your sweetheart see you off
  bool farewell(const VillageCtx &c, int i, std::string &line) const {
    if (size_t(i) >= mem.size() || !mem[size_t(i)].talks || young(c, i)) return false;
    const int lv = level(i);
    const bool late = c.hour >= 20.f || c.hour < 4.f;
    const uint32_t h = talkHash(uint32_t(c.day) * 131u + uint32_t(i) * 17u + uint32_t(c.hour * 4.f));
    if (i == sweet) {
      static const char *kWed[] = {"Don't be long, love. I'll keep the fire going.", "Off you go, then. Come home safe."};
      static const char *kCourt[] = {"Already? ...Come and find me again soon.", "Go on, then. I'll be wondering about you all day."};
      line = sweetStage == kMarried ? (late ? "Sleep well, love. Don't stay out too late." : kWed[h % 2u])
           : sweetStage == kEngaged ? "Not long now! Go on - I'll see you soon." : (late ? "Good night... Sweet dreams." : kCourt[h % 2u]);
      return true;
    }
    if (lv >= 3) {
      static const char *kClose[] = {"Mind how you go, friend. Come back soon!", "Take care of yourself out there. I mean it!",
                                     "Off you go, then - but don't be a stranger."};
      line = late ? "Good night, my friend. Sleep well." : kClose[h % 3u];
      return true;
    }
    if (lv == 2) {
      line = late ? "Good night! See you tomorrow." : h & 1u ? "Bye for now! Good to see you." : "See you soon!";
      return true;
    }
    return false;
  }
  // ---- tastes, falling out with you and making up ----
  // What villager i most loves to do with you, and can't abide (kSoc; from their nature, their own pick of it)
  int loveAct(const VillageCtx &c, int i) const { return kTraitLoves[c.traitOf(i) % 10][talkHash(c.seed * 5u + uint32_t(i) * 7907u + 1u) % 3u]; }
  int hateAct(const VillageCtx &c, int i) const {
    const int tr = c.traitOf(i) % 10;
    int h = kTraitHates[tr][talkHash(c.seed * 11u + uint32_t(i) * 7919u + 2u) % 3u];
    return h == loveAct(c, i) ? kTraitHates[tr][0] : h;
  }
  bool upset(int i) const { return size_t(i) < mem.size() && mem[size_t(i)].upsetDay >= 0; }
  struct Fallout { int i = -1, day = 0, why = 0; };
  std::vector<Fallout> fallouts;  // falling-outs with you, in order (others pass them on: falloutLine; not saved)
  // Something you did hurt villager i (amount before their nature: kHurtTake); at kUpsetAt they're upset with you
  void hurtBy(const VillageCtx &c, int i, int amount, int why) {
    if (size_t(i) >= mem.size() || amount <= 0 || young(c, i)) return;
    NpcMemory &m = mem[size_t(i)];
    m.hurt = std::min(100, m.hurt + amount * kHurtTake[c.traitOf(i) % 10] / 100);
    if (m.upsetDay >= 0 || m.hurt < kUpsetAt || !m.talks) return;
    m.upsetDay = c.day; m.upsetWhy = why; m.amends = 0; m.coldDay = -1;
    m.friendship = std::max(0, m.friendship - 8);
    addLift(i, float(c.day) * 24.f + c.hour, -15, kMoodCross);
    fallouts.push_back({i, c.day, why});
  }
  // 5 SAY SORRY while they're upset with you (talk choice 7): 0 forgiven, 1 not yet, 2 you've said it today, 3 nothing to be sorry for
  int sorry(const VillageCtx &c, int i, std::string &line) {
    if (!upset(i)) { line = "Sorry? Whatever for?"; return 3; }
    NpcMemory &m = mem[size_t(i)];
    const int tr = c.traitOf(i) % 10;
    if (m.sorryDay == c.day) { line = tr == kTraitGrumpy ? "You've said. I heard you the first time." : "I know. You said. Give me a little time."; return 2; }
    m.sorryDay = c.day;
    if (c.day - m.upsetDay < kForgiveDays[tr] && !m.amends) {
      static const char *kNotYet[10] = {"", "Sorry, is it? We'll see.", "I... I know. I just need a little while.", "",
                                        "I know you are. Let me sit with it a while.", "Noted. Give it a day or two.", "", "",
                                        "Words are a start. Time does the rest.", "I want to believe you. I just keep going over it."};
      line = kNotYet[tr][0] ? kNotYet[tr] : "I know you're sorry. I just need a little time.";
      return 1;
    }
    static const char *kForgive[10] = {"Oh, forget it - I already have! Friends again?", "Hmph. ...Fine. Apology accepted. Don't make a habit of it.",
                                       "Thank you for saying so. It means a lot. Let's forget it.", "Apology accepted! Now - what have you been up to?",
                                       "Let's let it drift away, like clouds. All forgiven.", "Right. That's settled, then. No harm done.",
                                       "Oh, come here. Of course I forgive you.", "Forgiven! But you owe me a laugh, mind.",
                                       "We all stumble. What matters is that you came back. All's well.", "Oh, thank goodness. I was so worried we'd never be right again."};
    line = kForgive[tr];
    m.upsetDay = -1; m.hurt = 0; m.amends = 0;
    m.friendship = std::min(100, m.friendship + 6);
    addLift(i, float(c.day) * 24.f + c.hour, 15, kMoodHappy);
    remember(i, kMemMadeUp, c.day);
    return 0;
  }
  // Their first words to you while upset, once a day (or, having let it go on their own, the word they have about it)
  bool coldLine(const VillageCtx &c, int i, TalkSpecial &s) {
    NpcMemory &m = mem[size_t(i)];
    if (m.forgave == 2) {
      m.forgave = 0;
      s = {"I've been mulling it over. Let's put that business behind us, shall we? Life's too short.",
           "you were upset with the traveller some days ago and have decided to let it go; say so, a little stiffly.", {}, -1};
      s.writtenOnly = true;
      return true;
    }
    if (m.upsetDay < 0) return false;
    if (m.coldDay == c.day) {  // (again today: short)
      s = {c.traitOf(i) % 10 == kTraitGrumpy ? "What now?" : "Was there something else?", "you are upset with the traveller; answer briefly and coolly.", {}, -1};
      s.writtenOnly = true;
      return true;
    }
    const bool fresh = m.coldDay < m.upsetDay;
    m.coldDay = c.day;
    char w[200];
    const int why = m.upsetWhy;
    if (fresh) {
      if (why == kWhyDeclined) snprintf(w, sizeof w, "Oh. It's you. I'd rather not talk just now - you've turned me down once too often.");
      else if (why == kWhyGift) snprintf(w, sizeof w, "Oh. It's you. After that present... I'd rather not talk just now.");
      else if (why == kWhyJealous && m.jealousOf >= 0 && size_t(m.jealousOf) < c.names.size()) {
        if (m.jealousBy >= 0 && size_t(m.jealousBy) < c.names.size())
          snprintf(w, sizeof w, "Oh. It's you. %s told me about you and %s. ...I'd rather not talk just now.", c.names[size_t(m.jealousBy)], c.names[size_t(m.jealousOf)]);
        else snprintf(w, sizeof w, "Oh. It's you. I saw you with %s. ...I'd rather not talk just now.", c.names[size_t(m.jealousOf)]);
        m.jealousOf = -1; m.jealousBy = -1;
      } else if (why == kWhyJealous) snprintf(w, sizeof w, "Oh. It's you. I know what I saw. ...I'd rather not talk just now.");
      else if (why == kWhyForgot) { snprintf(w, sizeof w, "Oh. It's you. Our anniversary came and went without a word from you. ...I'd rather not talk just now."); annivForgot = -1; }
      else if (why == kWhyRude) snprintf(w, sizeof w, "Oh. It's you. After what you said to me... I'd rather not talk just now.");
      else if (why == kWhySecret) snprintf(w, sizeof w, "Oh. It's you. I told you that in confidence, and you went and told. ...I'd rather not talk just now.");
      else if (why == kWhySample) snprintf(w, sizeof w, "Oh. It's you. Pulling a hair off me for that lab, behind my back. ...I'd rather not talk just now.");
      else snprintf(w, sizeof w, "Oh. It's you. I don't care for %s, you know. I'd rather not talk just now.", kHateWords[std::clamp(why, 0, kSocKinds - 1)][0] ? kHateWords[std::clamp(why, 0, kSocKinds - 1)] : "that");
    } else {
      static const char *kCold[10] = {"Oh... hello. I'm not really myself today.", "Hmph. Still here, are you?", "Oh... hello.", "Hello. I'm not in the mood for questions.",
                                      "Oh. It's you.", "Hello. I've things to be getting on with.", "I'm still a little hurt, if I'm honest.", "No jokes today. I'm not laughing.",
                                      "Hello. Some things take time to mend.", "I keep going over it, you know. What happened."};
      snprintf(w, sizeof w, "%s", kCold[c.traitOf(i) % 10]);
    }
    s = {w, "you are upset with the traveller over something they did; greet them coolly and briefly.", {}, -1};
    s.writtenOnly = true;
    return true;
  }
  // Others' word on your falling out with someone (their village, a friend or kin of theirs; within three days; once)
  bool falloutLine(const VillageCtx &c, int j, TalkSpecial &s) {
    if (size_t(j) >= mem.size() || fallouts.empty()) return false;
    NpcMemory &m = mem[size_t(j)];
    if (m.talks < 1 || m.falloutHeard >= int(fallouts.size())) return false;
    for (int k = int(fallouts.size()) - 1; k >= m.falloutHeard; --k) {
      const Fallout &f = fallouts[size_t(k)];
      if (f.i == j || !upset(f.i) || c.day - f.day > 3 || size_t(f.i) >= c.names.size()) continue;
      const bool close = (c.fam && c.fam->kin(j, f.i) != kKinNone) || rel(c, j, f.i) >= kRelFriend;
      if (!close || (j < int(c.group.size()) && f.i < int(c.group.size()) && c.group[size_t(j)] != c.group[size_t(f.i)])) continue;
      m.falloutHeard = int(fallouts.size());
      const char *nm = c.names[size_t(f.i)];
      const int tr = c.traitOf(f.i) % 10;
      char w[200];
      snprintf(w, sizeof w, kForgiveDays[tr] >= 2 ? "I hear you and %s have fallen out. Say sorry - though they take a while to come round, mind."
                                                  : "I hear you and %s have fallen out. Go and say sorry - they'll come round.", nm);
      s = {w, std::string("the traveller has fallen out with ") + nm + ", a friend of yours; tell them, kindly, to go and apologize.", {nm}, -1};
      return true;
    }
    m.falloutHeard = int(fallouts.size());
    return false;
  }
  // Each day: hurt fades; one upset for long enough lets it go on their own (no memory of making up)
  void hurtNewDay(const VillageCtx &c) {
    for (size_t i = 0; i < mem.size(); ++i) {
      NpcMemory &m = mem[i];
      m.hurt = std::max(0, m.hurt - kHurtFade);
      if (m.upsetDay >= 0 && c.day - m.upsetDay >= 2 * kForgiveDays[c.traitOf(int(i)) % 10] + 5) { m.upsetDay = -1; m.hurt = 0; m.amends = 0; m.forgave = 2; }
    }
  }
  // ---- life goals (kGoals) ----
  // How far along a goal's measure you are
  int goalMetric(const VillageCtx &c, int metric) const {
    auto level = [&](int lv, bool away) {
      bool others = false;
      for (size_t i = 0; i < c.group.size(); ++i) others = others || c.group[i] != 0;
      int n = 0;
      for (size_t i = 0; i < mem.size(); ++i)
        if (friendLevel(mem[i].friendship) >= lv && (!away || !others || (i < c.group.size() && c.group[i] != 0))) ++n;
      return n;
    };
    switch (metric) {
      case kMetFriendly: return level(1, false);
      case kMetFriends: return level(2, false);
      case kMetClose: return level(3, false);
      case kMetPeace: return life.peace;
      case kMetAwayFriend: return level(1, true);
      case kMetHome: return homeOwned() ? 1 : 0;
      case kMetPlaced: { int n = 0; for (const HomePiece &p : pieces) n += p.placed && !pieceYard(p.kind); return n; }
      case kMetYard: return yardPlaced();
      case kMetYardLamp: return yardPlaced(kPieceLamp);
      case kMetYardFence: return yardPlaced(kPieceFence) + yardPlaced(kPieceGate);
      case kMetYardPraise: return life.yardPraise;
      case kMetPetAdopt: return c.petsYours;
      case kMetPetFed: return c.petFedDays;
      case kMetPetPlay: return c.petPlays;
      case kMetPetMet: return life.petMet;
      case kMetPetJoy: return c.petJoy;
      case kMetFamily: return familiesMet(c);
      case kMetCrush: return life.crushes;
      case kMetAsked: return life.asked;
      case kMetMatched: return life.matched;
      case kMetWedding: return life.weddings;
      case kMetShow: { int n = 0; for (int k = 0; k < kCraftCount; ++k) n += onShow[k] != 0; return n; }
      case kMetGuests: return life.guests;
      case kMetMeals: return life.meals;
      case kMetCooked: return life.cooked;
      case kMetDishGifts: return life.dishGifts;
      case kMetRecipes: return __builtin_popcount(unsigned(life.dishes) & ((1u << kDishBase) - 1u));  // (the village's own recipes: no mill needed)
      case kMetFeast: return life.feasts;
      case kMetGathered: return __builtin_popcount(unsigned(life.gathered) & (0xfu << kItemHerbs));
      case kMetFish: return fishCaught;
      case kMetHarvests: return life.harvests;
      case kMetFishSeasons: return __builtin_popcount(unsigned(life.fishSeasons) & 0xfu);
      case kMetSewn: return life.sewn;
      case kMetDyes: return __builtin_popcount(unsigned(life.dyes));
      case kMetWornGift: return life.wornGift;
      case kMetClothes: return int(clothes.size());
      case kMetOrbs: return c.collected;
      case kMetPlaces: return __builtin_popcount(c.discovered);
      case kMetAwayMet: {
        bool others = false;
        for (size_t i = 0; i < c.group.size(); ++i) others = others || c.group[i] != 0;
        for (size_t i = 0; i < mem.size(); ++i)
          if (mem[i].talks > 0 && (!others || (i < c.group.size() && c.group[i] != 0))) return 1;
        return 0;
      }
      case kMetOrbsAll: return c.collected > 0 && c.orbsLeft == 0 && !c.orbsOff ? 1 : 0;
      case kMetProject: return projStage + 1;
      case kMetProjHelp: return life.projHelp;
    }
    return 0;
  }
  // The next milestone of goal g, with how far along ("Cook 10 dishes  3/10"); empty when it's done
  std::string goalNext(const VillageCtx &c, int g) const {
    if (g < 0 || g >= kGoalKinds || goalSteps[g] >= kGoalSteps) return "";
    const GoalStep &st = kGoals[g][goalSteps[g]];
    std::string t = st.what;
    if (st.need > 1) t += "  " + std::to_string(std::min(goalMetric(c, st.metric), st.need)) + "/" + std::to_string(st.need);
    return t;
  }
  // Check every goal's next milestones (in order); each one reached is marked and its reward put in
  // the bag (as much as fits). Returns them as goal * kGoalSteps + step. quiet: only mark them (a game
  // just loaded: what was done before the goals came in, or before the save, isn't news).
  std::vector<int> goalUpdate(const VillageCtx &c, bool quiet = false) {
    for (int sl = 0; sl < kWearSlots; ++sl)  // (wearing a friend's work: remembered)
      if (worn[sl] >= 0 && size_t(worn[sl]) < clothes.size() && clothes[size_t(worn[sl])].from >= 0) life.wornGift = 1;
    std::vector<int> done;
    bag.resize(size_t(kItemKinds));
    for (int g = 0; g < kGoalKinds; ++g)
      while (goalSteps[g] < kGoalSteps) {
        const GoalStep &st = kGoals[g][goalSteps[g]];
        if (goalMetric(c, st.metric) < st.need) break;
        if (quiet) { ++goalSteps[g]; continue; }
        if (st.reward >= 0 && st.reward < kItemKinds) bag[size_t(st.reward)] = std::min(bagMax(), bag[size_t(st.reward)] + st.rewardN);
        done.push_back(g * kGoalSteps + goalSteps[g]);
        ++goalSteps[g];
      }
    return done;
  }
  // A villager's word about a life goal you've finished since they last remarked on one (greetingLine)
  bool goalLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (size_t(i) >= mem.size()) return false;
    NpcMemory &m = mem[size_t(i)];
    const int fresh = goalsDone() & ~m.goalHeard;
    if (!fresh) return false;
    m.goalHeard |= fresh;
    if (!m.talks || friendLevel(m.friendship) < 1) return false;  // (strangers don't hear, or don't say)
    int g = 0;
    while (!(fresh & (1 << g))) ++g;
    static const char *kSaid[kGoalKinds][2] = {
        {"Everyone speaks well of you, you know. Here and over the hill. You've a gift for friendship.",
         "the traveller has become a friend to nearly everyone, even in the next village. Say how well everyone speaks of them."},
        {"Your house is a proper home now, isn't it? Furniture, guests, a meal on the table. You've settled in.",
         "the traveller has made their house a real home: furniture, guests, meals. Say they've truly settled in."},
        {"They say you've cooked every dish there is, and fed half the village. I'd ask for a recipe, but I'd burn it.",
         "the traveller has become a fine cook, cooking every dish and sharing them. Admire it, with a joke about your own cooking."},
        {"Fish in every season, a garden, the woods' harvest... You live off the land like you were born to it.",
         "the traveller lives off the land now: fishing in every season, gardening, gathering. Admire it."},
        {"Did you make that yourself? Every color I've seen you in, you dyed with your own hands. You've quite a wardrobe.",
         "the traveller makes and dyes all their own clothes now. Admire their wardrobe."},
        {"Every orb on the island found! People will be telling that story for years.",
         "the traveller has found every glowing orb on the island. Be amazed, say it will be told for years."},
        {"Without you that bridge would still be talk. Everyone knows whose hands were in it.",
         "the traveller helped build the bridge across the narrows from start to finish. Say everyone knows it."},
        {"People walk the long way round just to pass your yard. The fences, the lamps, the flowers: it's the prettiest in the village.",
         "the traveller's yard, with its fences, lamp posts and flowers, is the prettiest in the village. Say people go out of their way to pass it."},
        {"That stray you took in! Look at it now, glossy and happy. You've the knack with animals.",
         "the traveller took in a stray and made it the happiest pet on the island. Say they have a knack with animals."},
        {"You know every family on the island by now, and half the sweethearts besides. A proper matchmaker, you are!",
         "the traveller knows every family on the island and has brought sweethearts together. Tease them fondly as the village matchmaker."}};
    s = {kSaid[g][0], kSaid[g][1], {}, -1};
    (void)c;
    return true;
  }
  // Your pet in conversation: a villager who's talked to you before makes a fuss of a pet of yours they
  // haven't met (NpcMemory::petSeen; c.petNear: the one with you), once. Else, while a stray's still
  // about, the first villager who knows you tells you of it (Village::strayTold).
  bool petLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (size_t(i) >= mem.size()) return false;
    NpcMemory &m = mem[size_t(i)];
    if (!m.talks) return false;
    if (c.petNear >= 0 && c.petNear < 2 && !(m.petSeen & (1 << c.petNear)) && !c.petName.empty()) {
      m.petSeen |= 1 << c.petNear;
      ++life.petMet;
      m.friendship = std::min(100, m.friendship + 1);
      const std::string n = c.petName;
      switch ((c.petNear == 0 ? 0 : 3) + i % 3) {  // (a few ways of saying it, by who's saying it)
        case 0: s = {"Is that your dog? Hello, " + n + "! Who's a good dog, then? Yes, you are.",
                     "the traveller's dog, " + n + ", is with them. Greet the dog by name and make a fuss of it.", {"dog"}, -1}; break;
        case 1: s = {"And who's this? " + n + ", is it? What a handsome dog. Mind, those paws are muddy!",
                     "the traveller has a dog called " + n + ". Say it's a handsome dog, with muddy paws.", {"dog"}, -1}; break;
        case 2: s = {"Oh, you've got a dog now! " + n + " - that's a fine name. I had a dog when I was young.",
                     "the traveller has a dog now, called " + n + ". Say it's a fine name; you had a dog once.", {"dog"}, -1}; break;
        case 3: s = {"A cat that walks with you? Hello, " + n + ". Cats don't follow just anybody, you know.",
                     "the traveller's cat, " + n + ", walks with them. Greet the cat by name; say cats don't follow just anybody.", {"cat"}, -1}; break;
        case 4: s = {"Is that cat following you? " + n + "! Well, you've been chosen. There's no arguing with a cat.",
                     "the traveller's cat, " + n + ", follows them about. Say they've been chosen; nobody argues with a cat.", {"cat"}, -1}; break;
        default: s = {"Hello, " + n + ". What a fine cat - look at those whiskers. Keeps the mice down, I'll bet.",
                      "the traveller has a cat called " + n + ". Admire its whiskers; say it keeps the mice down.", {"cat"}, -1}; break;
      }
      return true;
    }
    const int tell = c.strays & ~strayTold;
    if (!tell || m.talks < 2) return false;
    const int k = tell & 1 ? 0 : 1;
    strayTold |= 1 << k;
    if (k == 0) s = {"Have you seen the stray dog by the green? Thin as a rake, poor thing. Someone ought to feed it, and keep at it.",
                     "there's a thin stray dog that hangs about the village green. Say someone ought to feed it, and keep feeding it.", {"dog"}, -1};
    else s = {"There's a stray cat about the houses, grey and striped. Won't let anyone near, but I'd wager a fish would change its mind.",
              "a grey striped stray cat lives about the houses and won't let anyone near. Say a fish might change its mind.", {"cat"}, -1};
    return true;
  }
  // Your yard in conversation: a FRIENDLY villager who's talked to you remarks on a kind of thing in
  // it they haven't mentioned yet (NpcMemory::yardSeen), the newest kind first.
  bool yardLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (!c.home || size_t(i) >= mem.size()) return false;
    NpcMemory &m = mem[size_t(i)];
    if (!m.talks || friendLevel(m.friendship) < 1) return false;
    int k = -1;
    for (int j = int(pieces.size()) - 1; j >= 0 && k < 0; --j) {
      const HomePiece &p = pieces[size_t(j)];
      if (p.placed && pieceYard(p.kind) && !(m.yardSeen & (1 << (p.kind - kPieceYard0)))) k = p.kind;
    }
    if (k < 0) return false;
    m.yardSeen |= 1 << (k - kPieceYard0);
    ++life.yardPraise;
    static const char *kSaid[kPieceKinds - kPieceYard0][2] = {
        {"I saw your new fence going up. Good straight pickets! That'll keep the rabbits honest.",
         "the traveller has put up a picket fence round their yard. Admire it, and joke that it'll keep the rabbits out."},
        {"A gate of your own! A place feels like a proper home once there's a gate to lean on.",
         "the traveller has hung a gate in their yard. Say a gate to lean on makes a place feel like home."},
        {"That bench in your yard looks just the place to sit of an evening. Save me a spot on it.",
         "the traveller has put a garden bench in their yard. Say it looks a fine place to sit of an evening, and ask to be saved a spot."},
        {"Your lamp post was the first light I saw coming home last night. It's a cheerful thing.",
         "the traveller has put up a lamp post in their yard. Say it was the first light you saw coming home last night, and it's cheerful."},
        {"The flowers in your planters are coming on nicely. You've a green thumb.",
         "the traveller has planters of flowers in their yard. Admire the flowers, say they have a green thumb."},
        {"An arbor, with flowers on it! Next you'll have roses climbing all over it.",
         "the traveller has built a flowered arbor in their yard. Admire it, imagine roses climbing it."},
        {nullptr, nullptr}, {nullptr, nullptr}, {nullptr, nullptr},  // (the indoor inventions)
        {"A weathervane in your yard! I'll look to your rooster before I hang my washing out.",
         "the traveller has put up a weathervane in their yard. Say you'll look to it before hanging your washing out."},
        {"Is that your own cart in the yard? Well, look at you! You'll be hauling for the whole village next.",
         "the traveller has a cart of their own in their yard. Tease them that they'll be hauling for the whole village next."},
        {nullptr, nullptr}, {nullptr, nullptr}};  // (the crystal ball and the mirror: indoors)
    static const char *kWord[kPieceKinds - kPieceYard0] = {"fence", "gate", "bench", "lamp", "flowers", "arbor", "", "", "", "weathervane", "cart", "", ""};
    s = {kSaid[k - kPieceYard0][0], kSaid[k - kPieceYard0][1], {kWord[k - kPieceYard0]}, -1};
    return true;
  }
  // The village project in conversation: the woodcutter (FRIENDLY), or anyone you're friends with,
  // brings the bridge up; once a stage is done each villager who knows you remarks on it once.
  bool projLine(const VillageCtx &c, int i, TalkSpecial &s) {
    if (!c.bridge || size_t(i) >= mem.size()) return false;
    NpcMemory &m = mem[size_t(i)];
    const int lv = friendLevel(m.friendship);
    if (projStage < 0) {
      if (!m.talks || !((job(i) == kJobWoodcutter && lv >= 1) || lv >= 2)) return false;
      projStage = 0; m.projHeard = 0;
      s = {"You know the way to the next village goes right round the lake? For years we've talked of a bridge across the "
           "narrows. Let's build it! Timber first: bring firewood to the site by the narrows, and we'll put the posts in.",
           "tell the traveller the village has long wanted a bridge across the lake's narrows, the way to the next village, and "
           "ask for their help: bring firewood to the building site by the narrows for the posts.", {"bridge"}, -1};
      s.writtenOnly = true;
      return true;
    }
    if (m.projHeard >= projStage || !m.talks || lv < 1) return false;
    const int st = projStage;
    m.projHeard = st;
    static const char *kSaid[kProjStages][2] = {
        {"The posts are in at the narrows! Next the deck: more timber, and we'll have planks across.",
         "the bridge's posts are in. Say so, and that the deck is next: more timber for the planks."},
        {"You can walk out on the bridge already! Railings next: timber, and herbs for the rope.",
         "the bridge's deck is laid; people can walk on it. The railings are next: timber, and herbs twisted into rope."},
        {"The bridge is open! Half the walk to the next village, and you helped build it. Thank you.",
         "the bridge across the narrows is finished. Celebrate, thank the traveller for their help."}};
    s = {kSaid[st - 1][0], kSaid[st - 1][1], {"bridge"}, -1};
    if (st >= kProjStages) m.friendship = std::min(100, m.friendship + 3);
    return true;
  }
  // Something to share at a picnic from the bag: a dish first, then bread, apples, berries... (-1: nothing)
  int picnicFood() const {
    static const int kPicnic[] = {kItemDish, kItemDish + 1, kItemDish + 2, kItemDish + 4, 3, 5, kItemBerries, 6, 0, 2, kItemTomatoes, kItemCarrots};
    for (int k : kPicnic) if (size_t(k) < bag.size() && bag[size_t(k)] > 0) return k;
    return -1;
  }

 private:
  int lastHelped_ = -1;  // they just thanked you: no new errand in the same breath
  void shelve() { if (errand.kind != kErrNone) { queued.insert(queued.begin(), errand); errand = Errand{}; } }  // (a new one in hand)
  void promote() { if (errand.kind == kErrNone && !queued.empty()) { errand = queued.front(); queued.erase(queued.begin()); } }

  void addToBag(int item, int from) {
    bag.resize(size_t(kItemKinds));
    if (item >= 0 && item < kItemKinds && bag[size_t(item)] < bagMax()) { ++bag[size_t(item)]; giftItem = item; giftFrom = from; }
  }
  void finish(int who) {
    if (size_t(errand.giver) < needs.size()) needs[size_t(errand.giver)] = NpcNeed{};  // met
    ++favors;
    ++mem[size_t(errand.giver)].helped;
    remember(errand.giver, kMemHelp, needDay);
    NpcMemory &g = mem[size_t(errand.giver)];
    g.friendship = std::min(100, g.friendship + kFriendHelp);
    if (errand.target >= 0 && errand.kind == kErrDeliver) mem[size_t(errand.target)].friendship = std::min(100, mem[size_t(errand.target)].friendship + kFriendHelped);
    // two times in three, the one you helped gives you something (when it's their line)
    const uint32_t h = talkHash(uint32_t(newsId) * 977u + uint32_t(errand.giver) * 31u);
    if (who == errand.giver && h % 3u != 0u) {  // (a worker: often some of their work; else not herbs)
      const int jp = kJobProduct[job(who)];
      addToBag(jp >= 0 && (h >> 12) % 2u ? jp : kGiftItems[(h >> 4) % 7u], who);
    }
    news = errand; ++newsId;
    mem[size_t(errand.giver)].heardNews = mem[size_t(who)].heardNews = newsId;
    if (errand.target >= 0) mem[size_t(errand.target)].heardNews = newsId;
    lastHelped_ = who;
    errand = Errand{};
    promote();
  }

  // The errand that meets villager i's need (false: none possible right now).
  bool offer(const VillageCtx &c, int i, TalkSpecial &s) {
    const int n = int(c.names.size());
    const NpcNeed &nd = needs[size_t(i)];
    uint32_t h = talkHash(c.seed * 2654435761u + uint32_t(i) * 977u + uint32_t(mem[size_t(i)].errands) * 131u);
    Errand e; e.giver = i; e.need = nd.kind;
    switch (nd.kind) {
      case kNeedGift: case kNeedLonely: e.kind = kErrDeliver; e.target = nd.other; e.item = nd.item; break;
      case kNeedBorrow: e.kind = kErrBorrow; e.target = nd.other; e.item = nd.item; break;
      case kNeedLost: case kNeedSick:
        if (!placeItem(c, i, h, e)) return false;  // nowhere clear near them
        e.kind = kErrFetch;
        if (nd.kind == kNeedSick) e.item = kItemHerbs;
        break;
      case kNeedCurious: if (c.pois.empty()) return false; e.kind = kErrVisit; break;
      case kNeedOrbs: if (c.orbsLeft <= 0) return false; e.kind = kErrOrbs; break;
      case kNeedMeal:
        if (!c.cooking || !isDish(nd.item)) return false;
        e.kind = kErrMeal; e.item = nd.item; e.ix = c.fireX; e.iz = c.fireZ;
        break;
      case kNeedGather:
        if (nd.item < kItemHerbs || nd.item >= kItemKinds) return false;
        e.kind = kErrGather; e.item = nd.item; e.count = 2 + int((h >> 6) % 2u);
        break;
      case kNeedMend:
        if (nd.item != kItemStone && nd.item != kItemOre) return false;
        e.kind = kErrGather; e.item = nd.item; e.count = 2 + int((h >> 6) % 2u); e.start = mendThing(i, nd.day, nd.item);
        break;
      default: return false;
    }
    if ((e.kind == kErrDeliver || e.kind == kErrBorrow) && (n < 2 || e.target < 0 || e.target >= n || e.target == i)) return false;
    char w[200], t[256];
    if (e.kind == kErrMeal) {
      const char *dish = kErrandItems[e.item][0];
      snprintf(w, sizeof w, (h >> 13) & 1u ? "I've been on my feet all day and I've nothing left for cooking. Would you make me a %s? It takes %s."
                                           : "I'm too worn out to cook tonight. Could you make me a %s on the village fire? You'll need %s.",
               dish, kRecipes[dishOf(e.item)].words);
      snprintf(t, sizeof t, "ask the traveller a favor: you are too tired to cook; would they cook you a %s on the village fire.", dish);
      s = {w, t, {kErrandItems[e.item][1]}, -1};
    } else if (e.kind == kErrGather && e.need == kNeedMend) {
      const MendJob &mj = kMend[e.start];
      snprintf(w, sizeof w, mj.ask, e.count);
      snprintf(t, sizeof t, "ask the traveller, who is handy, to help mend your %s: they would need to dig %d %s.", mj.thing, e.count, itemPlural(e.item));
      s = {w, t, {kErrandItems[e.item][1]}, e.count};
    } else if (e.kind == kErrGather) {
      static const char *kAsk[] = {"My herb jar is empty. Would you gather me %d %s? They grow on the hillsides.",
                                   "I'm making soup tonight. Could you find me %d %s? Look under the trees.",
                                   "The house could use some color. Would you pick me %d %s from the meadows?",
                                   "I've a mind to bake a pie. Would you bring me %d %s? They grow by the bushes."};
      const char *pl = kItemPlural[e.item - kItemHerbs];
      snprintf(w, sizeof w, kAsk[e.item - kItemHerbs], e.count, pl);
      snprintf(t, sizeof t, "ask the traveller a favor: gather %d %s for you; they grow wild on the island.", e.count, pl);
      s = {w, t, {kErrandItems[e.item][1]}, e.count};
    } else if (e.kind == kErrDeliver && e.need == kNeedLonely) {
      const char *to = c.names[e.target];
      snprintf(w, sizeof w, "I haven't seen %s in days, and I miss them. Would you take them this letter?", to);
      snprintf(t, sizeof t, "ask the traveller a favor: you miss your friend %s; would they take this letter to %s. You hand it over now.", to, to);
      s = {w, t, {"letter", to}, -1};
    } else if (e.kind == kErrBorrow) {
      const char *word = kErrandItems[e.item][1], *to = c.names[e.target];
      snprintf(w, sizeof w, (h >> 13) & 1u ? "I've run out of %s, and %s always has plenty. Would you ask them for some?"
                                           : "We're all out of %s at home! Would you ask %s if they can spare some?", word, to);
      snprintf(t, sizeof t, "ask the traveller a favor: you have run out of %s; would they ask %s for some and bring it to you.", word, to);
      s = {w, t, {word, to}, -1};
    } else if (e.kind == kErrFetch && e.need == kNeedSick) {
      const std::string &p = c.pois[e.poi];
      snprintf(w, sizeof w, "I've caught a fever I can't shake. The herbs that grow out by %s would help... would you pick me some?", p.c_str());
      snprintf(t, sizeof t, "you are ill with a fever; weakly ask the traveller to pick you some herbs that grow at %s.", p.c_str());
      s = {w, t, {"herbs", p}, -1};
    } else if (e.kind == kErrDeliver && welcoming(c, e.target)) {
      const char *item = kErrandItems[e.item][0], *to = c.names[e.target];
      snprintf(w, sizeof w, "Have you met %s yet? New here, from over the water. Would you take them this %s from me, to say welcome?", to, item);
      snprintf(t, sizeof t, "ask the traveller a favor: %s has just come over the water to live here; would they take them this %s from you, as a welcome. You hand it over now.", to, item);
      s = {w, t, {kErrandItems[e.item][1], to}, -1};
    } else if (e.kind == kErrDeliver) {
      const char *item = kErrandItems[e.item][0], *to = c.names[e.target];
      snprintf(w, sizeof w, (h >> 13) & 1u ? "Could you do me a favor? Take this %s to %s for me. You'll find them about the village."
                                           : "Would you bring this %s to %s? I'd go myself, but I'm needed here.", item, to);
      snprintf(t, sizeof t, "ask the traveller a favor: take this %s to %s, who lives here in the village. You hand it over now.", item, to);
      s = {w, t, {kErrandItems[e.item][1], to}, -1};
    } else if (e.kind == kErrFetch) {
      const char *item = kErrandItems[e.item][0];
      const std::string &p = c.pois[e.poi];
      const float age = size_t(i) < c.ages.size() ? c.ages[size_t(i)] : 40.f;
      if (age > 55.f) snprintf(w, sizeof w, "I left my %s at %s, and my knees won't take me back there. Would you fetch it for me?", item, p.c_str());
      else snprintf(w, sizeof w, (h >> 13) & 1u ? "I put my %s down at %s and walked off without it! Would you bring it back for me?"
                                              : "Silly me, I left my %s at %s. Could you fetch it? I'd be so grateful.", item, p.c_str());
      snprintf(t, sizeof t, "ask the traveller a favor: you left your %s at %s; would they fetch it and bring it back to you.", item, p.c_str());
      s = {w, t, {kErrandItems[e.item][1], p}, -1};
    } else if (e.kind == kErrVisit) {
      // somewhere they haven't been, if there is such a place
      int np = int(c.pois.size()), pick = int((h >> 4) % uint32_t(np));
      for (int k = 0; k < np; ++k) if (!(c.discovered >> ((pick + k) % np) & 1u)) { pick = (pick + k) % np; break; }
      e.poi = pick;
      const std::string &p = c.pois[e.poi];
      const float age = size_t(i) < c.ages.size() ? c.ages[size_t(i)] : 40.f;
      const char *why = age > 55.f ? "My legs won't take me that far." : (h >> 12) & 1u ? "I never seem to find the time." : "I've always wondered what it's like.";
      const char *whyT = age > 55.f ? "you are too old to walk that far" : (h >> 12) & 1u ? "you never find the time" : "you have always wondered what it is like";
      snprintf(w, sizeof w, "Would you go and see %s for me? %s Then come back and tell me.", p.c_str(), why);
      snprintf(t, sizeof t, "ask the traveller a favor: go to %s (%s), then come back and tell you about it. Do not say where it is.", p.c_str(), whyT);
      s = {w, t, {p}, -1};
    } else {
      e.count = std::min(c.orbsLeft, 2 + int((h >> 4) % 2u));
      e.start = c.collected;
      snprintf(w, sizeof w, (h >> 13) & 1u ? "Those glowing orbs... If you find %d more, come back and show me?"
                                           : "I've never seen one of those orbs up close. Find %d more and bring them by?", e.count);
      snprintf(t, sizeof t, "ask the traveller a favor: find %d more of the glowing orbs and come back to show you.", e.count);
      s = {w, t, {"orb"}, e.count};
    }
    s.writtenOnly = true;
    shelve();
    errand = e;
    return true;
  }

};
