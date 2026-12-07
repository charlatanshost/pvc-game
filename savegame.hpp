// Saved games: a small text file per scene (saves/game_<scene>.txt), "key values" per line.
// Written on F5 and when the game exits; read on F9 and when the game starts
// (PVC_NEWGAME=1 starts fresh). Test runs (PVC_DUMP) never read or write it.
#pragma once
#include "game.hpp"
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
  }
  fclose(f);
  d.weather = std::min(std::max(d.weather, 0), 3);
  return got == 2;  // position and orbs are required
}
