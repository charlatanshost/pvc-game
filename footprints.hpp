// Footprints in the snow: the player and the villagers leave a print every step while they
// walk on snowy ground. They fill in over a day and a half (faster while it snows) and go
// with the snow. Kept here world-wide (a ring); the ones near the player go to the GPU as a
// list and a grid of cells (scene.hpp SnowPrints), which the snow shading reads (snowPrintAt).
// Not saved.
// No SYCL here: scene.hpp keeps SnowPrints in WorldState, tests/footprints_test.cpp runs the rest.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

// The GPU's view: the newest prints near the player as a list, and a grid of cells around
// the player naming up to kPrintSlots prints that reach into each.
constexpr int kMaxPrints = 1024, kPrintN = 96, kPrintSlots = 4;
constexpr float kPrintCell = 0.5f;  // m: the grid covers kPrintN * kPrintCell around the player
struct SnowPrints {
  int n; float x0, z0; int _p;                   // prints p[0, n); the grid's corner
  uint16_t cell[kPrintN * kPrintN][kPrintSlots];  // indexes into p (0xffff: none)
  float p[kMaxPrints][4];                         // x, z, and the facing (sin, cos) times how fresh it is (0..1]
};

struct Footprints {
  struct Print { float x, z, yaw, born; };  // born: on the fill clock (clock())
  struct Walker { float x = 0, z = 0, dist = 0; int foot = 0; bool on = false; };
  static constexpr size_t kKeep = 8192;     // prints kept world-wide (oldest go first)
  static constexpr float kLife = 36.f;      // game hours until one has filled in

  // The fill clock: game hours, running faster while snow falls (new snow fills the prints).
  void tick(float day, float hour, float dtHours, float snowing) {
    extra_ += dtHours * 5.f * snowing;
    now_ = day * 24.f + hour + extra_;
  }
  float clock() const { return now_; }

  // Walker w (0: the player, 1 + i: villager i) is at (x, z), walking at speed (m/s); on:
  // their feet are on snowy ground (not in the air, on a floor or a rock). True: a new print.
  bool step(int w, float x, float z, float speed, bool on) {
    if (int(walkers_.size()) <= w) walkers_.resize(size_t(w) + 1);
    Walker &k = walkers_[size_t(w)];
    const float dx = x - k.x, dz = z - k.z, d = std::sqrt(dx * dx + dz * dz);
    if (!on || !k.on || d > 2.f) { k = Walker{x, z, 0.f, k.foot, on}; return false; }  // (a jump or a teleport: start over)
    if (d < 1e-4f) return false;
    k.x = x; k.z = z; k.dist += d;
    const float stride = std::clamp(0.3f + 0.11f * speed, 0.32f, 0.85f);  // longer strides running
    bool added = false;
    while (k.dist >= stride) {
      k.dist -= stride;
      k.foot ^= 1;
      const float fx = dx / d, fz = dz / d, side = k.foot ? 0.085f : -0.085f;
      Print p{x - fx * k.dist + fz * side, z - fz * k.dist - fx * side, std::atan2(fx, fz), now_};
      add(p);
      added = true;
    }
    return added;
  }
  void add(const Print &p) {
    if (all_.size() < kKeep) all_.push_back(p); else all_[head_] = p;
    head_ = (head_ + 1) % kKeep;
    ++serial_;
  }
  size_t size() const { return all_.size(); }
  uint32_t serial() const { return serial_; }  // changes with every new print

  // The GPU's view: the freshest prints near (cx, cz), each in the cells it reaches into.
  // Returns the bytes worth uploading (the header, the cells and p[0, n)).
  size_t build(SnowPrints &sp, float cx, float cz) const {
    const float half = 0.5f * kPrintN * kPrintCell;
    sp.n = 0;
    sp.x0 = std::floor((cx - half) / 2.f) * 2.f; sp.z0 = std::floor((cz - half) / 2.f) * 2.f;
    std::memset(sp.cell, 0xff, sizeof sp.cell);
    const size_t m = all_.size();
    for (size_t j = 0; j < m && sp.n < kMaxPrints; ++j) {  // newest first
      const Print &p = all_[(head_ + kKeep - 1 - j) % kKeep];  // (while filling up, head_ == m)
      const float age = now_ - p.born, w = 1.f - std::clamp((age - 0.3f * kLife) / (0.7f * kLife), 0.f, 1.f);
      if (w <= 0.02f) continue;
      constexpr float r = 0.14f;  // the print's reach from its middle
      const int i0 = int(std::floor((p.x - r - sp.x0) / kPrintCell)), i1 = int(std::floor((p.x + r - sp.x0) / kPrintCell));
      const int j0 = int(std::floor((p.z - r - sp.z0) / kPrintCell)), j1 = int(std::floor((p.z + r - sp.z0) / kPrintCell));
      if (i1 < 0 || j1 < 0 || i0 >= kPrintN || j0 >= kPrintN) continue;
      bool used = false;
      for (int jj = std::max(j0, 0); jj <= std::min(j1, kPrintN - 1); ++jj)
        for (int ii = std::max(i0, 0); ii <= std::min(i1, kPrintN - 1); ++ii) {
          uint16_t *c = sp.cell[jj * kPrintN + ii];
          for (int s = 0; s < kPrintSlots; ++s)
            if (c[s] == 0xffff) { c[s] = uint16_t(sp.n); used = true; break; }
        }
      if (!used) continue;  // (every cell it reaches is full of newer ones: trodden over)
      float *q = sp.p[sp.n++];
      q[0] = p.x; q[1] = p.z; q[2] = std::sin(p.yaw) * w; q[3] = std::cos(p.yaw) * w;
    }
    return offsetof(SnowPrints, p) + sizeof(float) * 4 * size_t(sp.n);
  }

 private:
  std::vector<Print> all_;
  size_t head_ = 0;
  std::vector<Walker> walkers_;
  float now_ = 0.f, extra_ = 0.f;
  uint32_t serial_ = 0;
};
