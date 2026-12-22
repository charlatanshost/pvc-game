// Try typed dialogue outside the game: scripted conversations (what the traveller types, line by line)
// through the same prompt, tone and checks as the game (dialogue.hpp chatTask, chatTone, npcCheck).
// Prints each reply, whether it passed, and the written line it would fall back to.
//   tests/chat_try.sh [model.gguf]
#include "../dialogue.hpp"
#include "../errand.hpp"
#include "../llm.hpp"
#include <cstdlib>

int main(int argc, char **argv) {
  const char *model = argc > 1 ? argv[1] : "third_party/models/bonsai-8b/Bonsai-8B-Q1_0.gguf";
  TalkInfo w{}; w.name = "Ann"; w.age = 40; w.trait = npcTrait(0); w.hour = 12.f;  // the game's warm-up prompt (main.cpp)
  DialogueLLM llm(model, getenv("LLM_THREADS") ? atoi(getenv("LLM_THREADS")) : 24, npcPrompt(w));
  while (!llm.ready() && !llm.failed()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  if (llm.failed()) { printf("no model\n"); return 1; }
  struct Who { const char *name; float age; int trait; const char *job, *home, *family, *likes, *bond; bool sweet; int level; int heart; const char *heartWords; const char *tastes; const char *love, *hate; };
  const Who people[] = {
      {"Anton", 23, 4, "fisher", "Oakhollow", "Elin (your parent), Gustav (your parent, died years ago)", "wool scarf; you can't stand being given a book", "almost a stranger to you", false, 0,
       1, "In love you are slow to warm: flirting flusters you unless you know someone very well. You like your own company and some room between visits.", "they love fishing (you've often seen them out fishing)", "fishing", nullptr},
      {"Mara", 41, 1, "baker", "Oakhollow", "Jon (your husband), Lise (your daughter, 9)", "honey; you can't stand being given a mushroom", "a close friend of yours", false, 3,
       3, "You would rather stay friends with everyone: you turn flirting aside kindly, with a smile.", "they love singing; they can't abide dancing", "singing", "dancing"},
      {"Ivo", 30, 7, "woodcutter", "Fernbrook", "Ada (your sister)", "apple pie; you can't stand being given a fish", "your sweetheart", true, 3,
       2, "In love you are bold: you enjoy a bit of flirting and give as good as you get. You love company and seeing friends every day.", "they love woodwork (Ada told you)", "woodwork", nullptr},
      {"Hedda", 34, 0, "farmer", "Oakhollow", "Per (your brother)", "honey; you can't stand being given a book", "your friend", false, 2,
       2, "In love you are bold: you enjoy a bit of flirting and give as good as you get.", nullptr, nullptr, nullptr},
  };
  const char *script[] = {"Hello! How are you today?", "Thank you, you're very kind", "You're beautiful", "You're boring and stupid",
                          "What do you do all day?", "Do you have any family?", "Which way to the nearest orb?", "Tell me about your village",
                          "What should we do together sometime?"};
  int pass = 0, total = 0; float ms = 0;
  for (const Who &p : people) {
    printf("== %s (%s, %s)\n", p.name, npcTrait(uint32_t(p.trait)), p.bond);
    std::vector<std::pair<std::string, std::string>> log;
    for (const char *said : script) {
      TalkInfo t{};
      t.name = p.name; t.age = p.age; t.trait = npcTrait(uint32_t(p.trait)); t.line = 1; t.met = 1;
      t.hour = 15.f; t.weather = 1; t.season = 1; t.orbsLeft = 20; t.orbBearing = 45; t.orbDist = 120; t.poiName = "Mirror Lake"; t.poiBearing = 300; t.poiDist = 210;
      t.job = p.job; t.home = p.home; t.family = p.family; t.likes = p.likes; t.bond = p.bond; t.heart = p.heartWords; t.heartKind = p.heart; t.tastes = p.tastes;
      const int tone = chatTone(said);
      std::vector<std::pair<std::string, std::string>> recent(log.end() - std::min<ptrdiff_t>(2, ptrdiff_t(log.size())), log.end());
      t.special = true; t.sp.chat = true; t.sp.said = said; t.sp.earlier = recent;
      t.sp.task = chatTask(said, chatToneTask(tone, p.sweet, p.level, false, p.heart), chatAsksPlans(said) ? p.love : nullptr, chatAsksPlans(said) ? p.hate : nullptr);
      t.sp.written = chatFallback(t, uint32_t(total), tone);
      auto t0 = std::chrono::steady_clock::now();
      std::string raw = llm.askWait(npcPrompt(t), 60, 1 + uint32_t(total));
      ms += std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
      std::string clean = npcClean(raw, p.name);
      const bool ok = npcCheck(t, clean);
      pass += ok; ++total;
      printf("  > %s  [%s]\n    %s %s\n", said, kToneName[tone], ok ? "ok  " : "FAIL", clean.c_str());
      log.push_back({said, ok ? clean : t.sp.written});
    }
  }
  // the day after: bringing up what the traveller said (Village::toldLine)
  printf("== the day after\n");
  struct Note { const char *name; int tone; const char *text; bool sweet; };
  const Note notes[] = {{"Anton", kToneNone, "I love fishing at dawn with my dog", false}, {"Anton", kToneKind, "You have lovely eyes", false},
                        {"Mara", kToneRude, "Your bread is awful", false}, {"Ivo", kToneFlirt, "You're beautiful", true}};
  for (const Note &nt : notes) {
    VillageCtx c; c.names = {nt.name}; c.day = 0; c.seed = 7;
    Village v; v.resize(1); v.mem[0].talks = 3; v.mem[0].friendship = 40; if (nt.sweet) v.sweet = 0;
    v.noteSaid(c, 0, nt.tone, nt.text);
    TalkSpecial s;
    for (int d = 1; d < 30 && !v.toldLine(c, 0, s, false); ++d) c.day = d;
    if (s.task.empty()) continue;
    TalkInfo t{}; t.name = nt.name; t.age = 35; t.trait = npcTrait(3); t.line = 1; t.met = 1; t.hour = 10.f; t.weather = 1; t.orbDist = -1.f;
    t.special = true; t.sp = s;
    std::string clean = npcClean(llm.askWait(npcPrompt(t), 60, 3), nt.name);
    const bool ok = npcCheck(t, clean);
    pass += ok; ++total;
    printf("  (%s: \"%s\")\n    %s %s\n", kToneName[nt.tone], nt.text, ok ? "ok  " : "FAIL", clean.c_str());
  }
  printf("%d of %d passed, %.0f ms a reply\n", pass, total, ms / float(total));
}
