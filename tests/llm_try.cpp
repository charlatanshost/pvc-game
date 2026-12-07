// Try the NPC dialogue model outside the game: prints the template line and the
// model's line (and whether it passed the checks) for a set of situations.
//   tests/llm_try.sh [model.gguf]
#include "../dialogue.hpp"
#include "../llm.hpp"
#include <cstdlib>

int main(int argc, char **argv) {
  const char *model = argc > 1 ? argv[1] : "third_party/models/bonsai-8b/Bonsai-8B-Q1_0.gguf";
  DialogueLLM llm(model, getenv("LLM_THREADS") ? atoi(getenv("LLM_THREADS")) : 24);
  while (!llm.ready() && !llm.failed()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  if (llm.failed()) { printf("no model\n"); return 1; }
  struct Case { const char *name; float age; int trait; bool home; float hour; int weather; bool rain; float orbB, orbD; const char *poi; float poiB, poiD; };
  const Case cases[] = {
      {"Hugo", 69, 8, false, 10.5f, 1, false, 45, 120, "Mirror Lake", 300, 210},
      {"Ida", 23, 7, false, 18.5f, 2, false, 200, 18, "High Peak", 120, 640},
      {"Tomas", 78, 1, true, 21.5f, 0, false, 270, 340, "North Cape", 10, 700},
      {"Rosa", 38, 6, false, 14.f, 3, true, 135, 75, "Grey Crags", 80, 380},
  };
  int pass = 0, total = 0; float ms = 0;
  for (const Case &c : cases)
    for (int line = 0; line < 4; ++line) {
      TalkInfo t{};
      t.name = c.name; t.age = c.age; t.trait = npcTrait(c.trait); t.goingHome = c.home; t.line = line; t.met = 0;
      t.hour = c.hour; t.weather = c.weather; t.rain = c.rain; t.orbsLeft = 20;
      t.orbBearing = c.orbB; t.orbDist = c.orbD; t.poiName = c.poi; t.poiBearing = c.poiB; t.poiDist = c.poiD;
      std::string raw = llm.askWait(npcPrompt(t), 60, 1 + line);
      std::string clean = npcClean(raw, c.name);
      bool ok = npcCheck(t, clean);
      pass += ok; ++total; ms += llm.lastMs();
      printf("%-5s %d %s %5.0f ms %2d tok | %s\n       template: %s\n", c.name, line, ok ? "OK  " : "FAIL", llm.lastMs(), llm.lastTokens(),
             clean.c_str(), npcSay(t).c_str());
    }
  printf("passed %d/%d, mean %.0f ms\n", pass, total, ms / total);
}
