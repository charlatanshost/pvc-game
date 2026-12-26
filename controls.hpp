// Controls (settings, stage 3): mouse look, field of view and the keys you can rebind. Kept in saves/settings.txt
// for every game (menu.hpp GameSettings holds the numbers; this file the tables and the remapping).
//
// Rebinding is one translation where key presses arrive (main.cpp): the key you chose for an action becomes that
// action's default key, and the default key takes the place of the one you chose (a swap), so the rest of the
// game keeps testing its usual keys. Keycaps on screen translate back the other way (KeyMap::shown).
#pragma once
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

using KeyCode32 = unsigned long;  // an X11 KeySym (lowercase letters are their ASCII codes)

enum { kActForward = 0, kActBack, kActLeft, kActRight, kActRun, kActJump, kActDown, kActTalk, kActPick, kActUse,
       kActFly, kActView, kActCharacter, kActBook, kActEmote, kActMagic, kActions };
// what each does (the settings rows), its default key, and the keycap the game's hints draw for it
static const char *kActName[kActions] = {"Move forward", "Move back", "Move left", "Move right", "Run", "Jump, fly up", "Charms, dive",
                                         "Talk, use, sit", "Pick up, gather", "Use what you hold", "Fly", "Camera view", "Your character",
                                         "Your book", "Emotes", "Magic"};
static const KeyCode32 kActDefault[kActions] = {'w', 's', 'a', 'd', 0xffe1 /*Shift_L*/, ' ', 'c', 'e', 'q', 'i', 'f', 'v', 0xff09 /*Tab*/, 'j', 'z', 'm'};

// Keys you can't bind: fixed shortcuts (and what they do, for the refusal)
static inline const char *reservedKey(KeyCode32 k) {
  if (k >= '0' && k <= '9') return "choosing (1-9)";
  if (k >= 0xffbe && k <= 0xffc9) return "a shortcut (F1-F12)";
  switch (k) {
    case 0xff1b: return "the menu";
    case 0xff0d: case 0xff8d: return "choosing";
    case 0xff08: return "rubbing out";
    case 0xffe2: return "running (the right Shift)";
    case 0xfe20: return "the pages";
    case '[': case ']': return "the time of day";
    case 'g': return "the weather";
    case 'l': return "the day's turning";
    case 'r': return "a new game";
    case 'h': return "designing your home";
    case 'k': return "a new look";
    case 'p': case 'o': case 'b': case 'n': case 'u': case 'x': case 't': return "a display shortcut";
    case '-': case '=': return "the picture's quality";
    default: return nullptr;
  }
}

// A key's name on a keycap ("W", "SPACE", "UP", "CTRL")
static inline std::string keyName(KeyCode32 k) {
  if (k >= 'a' && k <= 'z') return std::string(1, char(k - 'a' + 'A'));
  if (k > ' ' && k < 127) return std::string(1, char(k));
  switch (k) {
    case ' ': return "SPACE";
    case 0xffe1: case 0xffe2: return "SHIFT";
    case 0xffe3: case 0xffe4: return "CTRL";
    case 0xffe9: case 0xffea: return "ALT";
    case 0xff09: return "TAB";
    case 0xff52: return "UP";
    case 0xff54: return "DOWN";
    case 0xff51: return "LEFT";
    case 0xff53: return "RIGHT";
    case 0xffe5: return "CAPS";
    case 0xff63: return "INS";
    case 0xffff: return "DEL";
    case 0xff50: return "HOME";
    case 0xff57: return "END";
    case 0xff55: return "PGUP";
    case 0xff56: return "PGDN";
    default: break;
  }
  if (k >= 0xffb0 && k <= 0xffb9) return "NUM" + std::to_string(int(k - 0xffb0));
  char b[16]; snprintf(b, sizeof b, "#%lX", k); return b;
}

struct KeyMap {
  KeyCode32 bind[kActions];  // the key you press for each action
  std::vector<std::pair<KeyCode32, KeyCode32>> remap;  // pressed -> what the game sees (built by build())
  KeyMap() { for (int a = 0; a < kActions; ++a) bind[a] = kActDefault[a]; }
  bool isDefault() const { for (int a = 0; a < kActions; ++a) if (bind[a] != kActDefault[a]) return false; return true; }
  // The translation, as a permutation: for each action the key you chose gives its default; whatever key gave
  // that default before swaps over (so no key is lost, and one bound never breaks another).
  void build() {
    remap.clear();
    auto f = [&](KeyCode32 k) { for (auto &p : remap) if (p.first == k) return p.second; return k; };
    auto inv = [&](KeyCode32 v) {
      for (auto &p : remap) if (p.second == v) return p.first;
      for (auto &p : remap) if (p.first == v) return KeyCode32(0);  // (v itself maps elsewhere and nothing maps to v: can't happen)
      return v;
    };
    auto set = [&](KeyCode32 k, KeyCode32 v) {
      for (auto &p : remap) if (p.first == k) { p.second = v; return; }
      remap.push_back({k, v});
    };
    for (int a = 0; a < kActions; ++a) {
      const KeyCode32 q = bind[a], d = kActDefault[a];
      if (f(q) == d) continue;
      const KeyCode32 p = inv(d), fq = f(q);
      set(p, fq); set(q, d);
    }
    std::vector<std::pair<KeyCode32, KeyCode32>> keep;
    for (auto &p : remap) if (p.first != p.second) keep.push_back(p);
    remap.swap(keep);
  }
  KeyCode32 pressed(KeyCode32 k) const { for (auto &p : remap) if (p.first == k) return p.second; return k; }
  // The key the player presses for what the game calls k (the inverse: for keycaps)
  KeyCode32 physical(KeyCode32 k) const { for (auto &p : remap) if (p.second == k) return p.first; return k; }
  // Bind action a to key k: 0 done, 1 that key is reserved (why: reservedKey), 2 done, swapped with *other
  // (which now has a's old key)
  int set(int a, KeyCode32 k, int *other = nullptr) {
    if (a < 0 || a >= kActions) return 1;
    if (k >= 'A' && k <= 'Z') k = k - 'A' + 'a';
    if (reservedKey(k)) return 1;
    int o = -1;
    for (int b = 0; b < kActions; ++b) if (b != a && bind[b] == k) o = b;
    if (o >= 0) bind[o] = bind[a];
    bind[a] = k;
    if (other) *other = o;
    build();
    return o >= 0 ? 2 : 0;
  }
  void reset(int a) { if (a >= 0 && a < kActions) { int o = -1; set(a, kActDefault[a], &o); } }
  void resetAll() { for (int a = 0; a < kActions; ++a) bind[a] = kActDefault[a]; build(); }
  // A keycap's label as the game wrote it ("E", "WASD", "W S", "SHIFT") in the keys you press
  std::string shown(const char *label) const {
    const std::string l = label;
    if (remap.empty()) return l;
    if (l == "WASD") {
      if (bind[kActForward] == 0xff52 && bind[kActBack] == 0xff54 && bind[kActLeft] == 0xff51 && bind[kActRight] == 0xff53) return "ARROWS";
      const std::string w = keyName(bind[kActForward]), a = keyName(bind[kActLeft]), s = keyName(bind[kActBack]), d = keyName(bind[kActRight]);
      if (w.size() == 1 && a.size() == 1 && s.size() == 1 && d.size() == 1) return w + a + s + d;
      return w + " " + a + " " + s + " " + d;
    }
    std::string out, tok;
    auto flush = [&]() {
      if (tok.empty()) return;
      KeyCode32 k = 0;
      if (tok.size() == 1) k = KeyCode32(std::tolower((unsigned char)tok[0]));
      else if (tok == "SPACE") k = ' ';
      else if (tok == "SHIFT") k = 0xffe1;
      else if (tok == "TAB") k = 0xff09;
      out += k ? keyName(physical(k)) : tok;
      tok.clear();
    };
    for (char ch : l) { if (ch == ' ' || ch == '/') { flush(); out += ch; } else tok += ch; }
    flush();
    return out;
  }
  // saves/settings.txt: "key <action> <keysym>", only those changed
  void write(FILE *f) const { for (int a = 0; a < kActions; ++a) if (bind[a] != kActDefault[a]) fprintf(f, "key %d %lx\n", a, bind[a]); }
  bool read(const char *line) {
    int a = -1; unsigned long k = 0;
    if (sscanf(line, "key %d %lx", &a, &k) != 2 || a < 0 || a >= kActions || !k || reservedKey(k)) return false;
    for (int b = 0; b < kActions; ++b) if (b != a && bind[b] == k) bind[b] = bind[a];  // (a clash in the file: swap, as set does)
    bind[a] = k;
    return true;
  }
};

// Mouse sensitivity and field of view: the choices (the settings rows)
static const float kSensChoice[7] = {0.4f, 0.6f, 0.8f, 1.f, 1.3f, 1.7f, 2.2f};
static const char *kSensName[7] = {"Very slow", "Slow", "A little slow", "Normal", "A little fast", "Fast", "Very fast"};
static const int kFovChoice[6] = {55, 60, 67, 75, 85, 95};  // degrees, top to bottom (67: the camera's focal length 1.5)
static inline float fovFocal(int deg) { return deg == 67 ? 1.5f : 1.f / std::tan(float(deg) * 3.14159265f / 360.f); }  // (67 is 1.5 exactly, as it always was)  // (vertical field of view -> focal length)
