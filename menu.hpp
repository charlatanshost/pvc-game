// Saved games, one folder each (the game menu's): saves/<world>/<id>/ holds game.txt (savegame.hpp),
// character.txt (your look) and game.txt.portraits (the villagers' faces). The menu itself (the title
// screen, the pause menu, the list of saves, naming a new game) is drawn and driven in main.cpp.
#pragma once
#include <algorithm>
#include <cstdio>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <string>
#include "controls.hpp"
#include <sys/stat.h>
#include <vector>

// The settings screen's choices (saves/settings.txt, one "key values" line each). resW < 0: fit the screen;
// 0: not chosen (the command line's size, else 1280x720). renderScale < 0: not chosen.
// Controls (controls.hpp): mouse sensitivity and field of view (indices into kSensChoice, kFovChoice), invert Y, the keys.
// Interface (settings, stage 4): text size (0 small, 1 normal, 2 large, 3 larger), how long messages stay (0 short ..
// 3 very long), key hints, a minimal HUD, the talking villagers' model, autosave (0 off, 1 each morning, 2-4 every 5,
// 10, 20 minutes of play).
struct GameSettings { float renderScale = -1.f; int resW = 0, resH = 0; bool fullscreen = false; int sens = 3, fov = 2; bool invertY = false; KeyMap keys;
                      int textSize = 1, msgTime = 1, autosave = 1; bool hints = true, minimalHud = false, talkModel = true;
                      std::string character; int villagerChars = 0; };  // villagerChars: villagers drawn as glTF characters (0 none, 1 a few, 2 half, 3 all)  // character: a rigged glTF model as your body (gltfchar.hpp), its path; empty: MakeHuman
inline GameSettings loadSettings(const std::string &path) {
  GameSettings g;
  if (path.empty()) return g;
  FILE *f = fopen(path.c_str(), "r");
  if (!f) return g;
  char line[512];
  while (fgets(line, sizeof line, f)) {
    char key[64] = {}, a[64] = {}; float v; int w, h, fs, v0;
    if (sscanf(line, "%63s", key) != 1) continue;
    if (!strcmp(key, "renderscale") && sscanf(line, "%*s %f", &v) == 1) g.renderScale = v;
    else if (!strcmp(key, "resolution") && sscanf(line, "%*s %d %d", &w, &h) == 2 && w >= 320 && h >= 200 && w <= 7680 && h <= 4320) { g.resW = w; g.resH = h; }
    else if (!strcmp(key, "resolution") && sscanf(line, "%*s %63s", a) == 1 && !strcmp(a, "screen")) g.resW = g.resH = -1;
    else if (!strcmp(key, "fullscreen") && sscanf(line, "%*s %d", &fs) == 1) g.fullscreen = fs != 0;
    else if (!strcmp(key, "mouse") && sscanf(line, "%*s %d %d", &w, &h) == 2) { g.sens = w >= 0 && w < 7 ? w : 3; g.invertY = h != 0; }
    else if (!strcmp(key, "fov") && sscanf(line, "%*s %d", &w) == 1) g.fov = w >= 0 && w < 6 ? w : 2;
    else if (!strcmp(key, "key")) g.keys.read(line);
    else if (!strcmp(key, "interface") && sscanf(line, "%*s %d %d %d %d", &w, &h, &fs, &v0) == 4) {
      g.textSize = std::clamp(w, 0, 3); g.msgTime = std::clamp(h, 0, 3); g.hints = fs != 0; g.minimalHud = v0 != 0;
    }
    else if (!strcmp(key, "talkmodel") && sscanf(line, "%*s %d", &w) == 1) g.talkModel = w != 0;
    else if (!strcmp(key, "autosave") && sscanf(line, "%*s %d", &w) == 1) g.autosave = std::clamp(w, 0, 4);
    else if (!strcmp(key, "villagerbodies") && sscanf(line, "%*s %d", &w) == 1) g.villagerChars = std::clamp(w, 0, 3);
    else if (!strcmp(key, "character")) {  // (the rest of the line: a path may hold spaces)
      std::string v = line + strlen("character");
      while (!v.empty() && (v.back() == '\n' || v.back() == '\r' || v.back() == ' ')) v.pop_back();
      while (!v.empty() && v[0] == ' ') v.erase(0, 1);
      g.character = v;
    }
  }
  g.keys.build();
  fclose(f);
  return g;
}
inline bool saveSettings(const std::string &path, const GameSettings &g) {
  if (path.empty()) return false;
  FILE *f = fopen(path.c_str(), "w");
  if (!f) return false;
  if (g.renderScale > 0.f) fprintf(f, "renderscale %.2f\n", g.renderScale);
  if (g.resW < 0) fprintf(f, "resolution screen\n");
  else if (g.resW > 0) fprintf(f, "resolution %d %d\n", g.resW, g.resH);
  fprintf(f, "fullscreen %d\n", g.fullscreen ? 1 : 0);
  if (g.sens != 3 || g.invertY) fprintf(f, "mouse %d %d\n", g.sens, int(g.invertY));
  if (g.fov != 2) fprintf(f, "fov %d\n", g.fov);
  g.keys.write(f);
  if (g.textSize != 1 || g.msgTime != 1 || !g.hints || g.minimalHud) fprintf(f, "interface %d %d %d %d\n", g.textSize, g.msgTime, int(g.hints), int(g.minimalHud));
  if (!g.talkModel) fprintf(f, "talkmodel 0\n");
  if (g.autosave != 1) fprintf(f, "autosave %d\n", g.autosave);
  if (!g.character.empty()) fprintf(f, "character %s\n", g.character.c_str());
  if (g.villagerChars) fprintf(f, "villagerbodies %d\n", g.villagerChars);
  fclose(f);
  return true;
}

struct SaveSlot {
  std::string dir;      // its folder (no trailing slash)
  std::string player;   // your name in it ("" before names: an older save)
  int day = 0; float hour = 0.f;
  time_t played = 0;    // when it was last saved
  bool ok = false;      // has a game.txt
};

// The folder for one world's saves: saves/<scene file's name>/ (PVC_SAVES: elsewhere, for tests)
inline std::string savesDir(const std::string &scene) {
  if (const char *e = getenv("PVC_SAVES")) return e;
  std::string s = scene.empty() ? "scene" : scene;
  if (auto k = s.find_last_of('/'); k != std::string::npos) s = s.substr(k + 1);
  if (auto k = s.find_last_of('.'); k != std::string::npos) s = s.substr(0, k);
  return "saves/" + s;
}

// What the list shows of one save (its game.txt's day, hour and your name; its time saved)
inline SaveSlot readSlot(const std::string &dir) {
  SaveSlot s; s.dir = dir;
  const std::string p = dir + "/game.txt";
  FILE *f = fopen(p.c_str(), "r");
  if (!f) return s;
  char line[512];
  while (fgets(line, sizeof line, f)) {
    if (!strncmp(line, "day ", 4)) s.day = atoi(line + 4);
    else if (!strncmp(line, "hour ", 5)) s.hour = float(atof(line + 5));
    else if (!strncmp(line, "saved ", 6)) s.played = time_t(atoll(line + 6));
    else if (!strncmp(line, "player ", 7)) { s.player = line + 7; while (!s.player.empty() && (s.player.back() == '\n' || s.player.back() == '\r')) s.player.pop_back(); }
  }
  fclose(f);
  struct stat st{};
  if (!s.played && stat(p.c_str(), &st) == 0) s.played = st.st_mtime;  // (older saves: the file's time)
  s.ok = true;
  return s;
}

// Every save of this world, the most recently played first
inline std::vector<SaveSlot> listSlots(const std::string &root) {
  std::vector<SaveSlot> v;
  if (DIR *d = opendir(root.c_str())) {
    while (dirent *e = readdir(d)) {
      if (e->d_name[0] == '.') continue;
      SaveSlot s = readSlot(root + "/" + e->d_name);
      if (s.ok) v.push_back(s);
    }
    closedir(d);
  }
  std::sort(v.begin(), v.end(), [](const SaveSlot &a, const SaveSlot &b) { return a.played != b.played ? a.played > b.played : a.dir < b.dir; });
  return v;
}

// A folder for a new save: <root>/<name, in lower case letters>-<n>, the first not taken
inline std::string newSlotDir(const std::string &root, const std::string &player) {
  std::string base;
  for (char c : player) if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) base += char(c | 32);
  if (base.empty()) base = "game";
  for (int n = 1;; ++n) {
    const std::string d = root + "/" + base + "-" + std::to_string(n);
    struct stat st{};
    if (stat(d.c_str(), &st) != 0) return d;
  }
}

// mkdir -p
inline bool makeDirs(const std::string &dir) {
  for (size_t k = 1; k <= dir.size(); ++k)
    if (k == dir.size() || dir[k] == '/') {
      const std::string d = dir.substr(0, k);
      if (mkdir(d.c_str(), 0755) != 0 && errno != EEXIST) return false;
    }
  return true;
}

inline bool copyFile(const std::string &from, const std::string &to) {
  FILE *a = fopen(from.c_str(), "rb");
  if (!a) return false;
  FILE *b = fopen(to.c_str(), "wb");
  if (!b) { fclose(a); return false; }
  char buf[65536]; size_t n;
  bool ok = true;
  while ((n = fread(buf, 1, sizeof buf, a)) > 0) ok = ok && fwrite(buf, 1, n, b) == n;
  fclose(a); fclose(b);
  return ok;
}

// The save from before the menu (saves/game_<world>.txt, and saves/character.txt) becomes the first
// save in the list, once: copied (the old files stay). True if it did.
inline bool adoptOldSave(const std::string &root, const std::string &oldGame, const std::string &oldChar) {
  struct stat st{};
  const std::string mark = root + "/.adopted";  // (once: deleting every save later doesn't bring it back)
  if (stat(oldGame.c_str(), &st) != 0 || !listSlots(root).empty() || ::access(mark.c_str(), F_OK) == 0) return false;
  const std::string d = root + "/first-1";
  if (!makeDirs(d)) return false;
  if (!copyFile(oldGame, d + "/game.txt")) return false;
  copyFile(oldGame + ".portraits", d + "/game.txt.portraits");
  copyFile(oldChar, d + "/character.txt");
  struct timespec ts[2] = {{0, UTIME_OMIT}, st.st_mtim};  // (listed as last played when it was)
  utimensat(AT_FDCWD, (d + "/game.txt").c_str(), ts, 0);
  if (FILE *f = fopen(mark.c_str(), "w")) { fputs("saves/game_<world>.txt was copied to first-1\n", f); fclose(f); }
  return true;
}

// Deleting a save: its files, then its folder
inline bool deleteSlot(const SaveSlot &s) {
  for (const char *f : {"/game.txt", "/game.txt.portraits", "/character.txt", "/game.txt.tmp"}) remove((s.dir + f).c_str());
  return rmdir(s.dir.c_str()) == 0;
}

// "Spring 6, year 1" from a day (main.cpp's seasons: kSeasonDays a season, four a year)
inline std::string slotWhen(int day, int seasonDays) {
  static const char *kS[4] = {"Spring", "Summer", "Autumn", "Winter"};
  const int s = (day / seasonDays) % 4, y = day / (seasonDays * 4) + 1;
  return std::string(kS[s]) + " " + std::to_string(day % seasonDays + 1) + ", year " + std::to_string(y);
}
// When it was last played, as people say it ("today 14:05", "yesterday", "3 Dec")
inline std::string slotPlayed(time_t t) {
  if (!t) return "";
  const time_t now = getenv("PVC_NOW") ? time_t(atoll(getenv("PVC_NOW"))) : time(nullptr);  // (PVC_NOW: test images)
  tm a{}, b{}; localtime_r(&t, &a); localtime_r(&now, &b);
  char buf[32];
  if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) { strftime(buf, sizeof buf, "today %H:%M", &a); return buf; }
  if (now - t < 2 * 86400 && (b.tm_yday - a.tm_yday == 1 || (a.tm_yday > 360 && b.tm_yday == 0))) return "yesterday";
  strftime(buf, sizeof buf, a.tm_year == b.tm_year ? "%e %b" : "%e %b %Y", &a);
  std::string r = buf; while (!r.empty() && r[0] == ' ') r.erase(0, 1);
  return r;
}
