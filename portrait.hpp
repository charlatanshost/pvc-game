// Villagers' portraits for the villager book: a small path-traced head-and-shoulders view of a
// villager, taken while you talk to them (they stand facing you), kept on the GPU in an atlas
// that the UI pass draws from (ui.hpp UiRect::img).
//
// A second WavefrontPT traces it at 4x4 the size (kTrace on a side) from a camera a third of a
// metre in front of their face, one sample a frame for kFrames frames, summed; the last frame
// averages each 4x4 block, tone-maps it with the main view's exposure, and writes the villager's
// atlas slot (128 samples a pixel). Tracing big and averaging down costs one set of launches for
// 16 samples: the launches, not the rays, are most of a small image's time (see FINDINGS).
// A portrait is retaken when their looks change (a hash of their CharacterParams).
#pragma once
#include "wavefront.hpp"
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

class PortraitStudio {
 public:
  static constexpr int kSize = 128, kSlots = 128, kFrames = 8, kSppPerFrame = 1;
  static constexpr int kSuper = 4, kTrace = kSize * kSuper;  // traced at 4x4 the size, averaged down (16 samples a pixel a frame)
  explicit PortraitStudio(sycl::queue &q) : q_(q) {
    wf_ = std::make_unique<WavefrontPT>(q_, kTrace, kTrace);
    sum_ = sycl::malloc_device<V3>(size_t(kTrace) * kTrace, q_);
    atlas_ = sycl::malloc_device<uint32_t>(size_t(kSlots) * kSize * kSize, q_);
    q_.memset(atlas_, 0, sizeof(uint32_t) * size_t(kSlots) * kSize * kSize).wait();
    owner_.assign(kSlots, -1); key_.assign(kSlots, 0); used_.assign(kSlots, 0);
  }
  ~PortraitStudio() { q_.wait(); sycl::free(sum_, q_); sycl::free(atlas_, q_); }
  WavefrontPT &tracer() { return *wf_; }
  const uint32_t *atlas() const { return atlas_; }

  // The slot holding villager i's finished portrait as they look now (key), -1: none
  int slotOf(int i, uint32_t key) const {
    for (int s = 0; s < kSlots; ++s) if (owner_[size_t(s)] == i && key_[size_t(s)] == key && ready_(s)) return s;
    return -1;
  }
  // Kept beside the save (savePath + ".portraits"): each finished portrait with whose it is and
  // their looks' key, RGB8. Binary: "PVCP", version, side, count, then per portrait the villager,
  // the key and side x side x 3 bytes. Load replaces what's there (none in the file: none).
  bool save(const std::string &path) {
    std::vector<int> slots;
    for (int s = 0; s < kSlots; ++s) if (owner_[size_t(s)] >= 0 && done_[s]) slots.push_back(s);
    const size_t n = size_t(kSize) * kSize;
    std::vector<uint32_t> px(n);
    std::vector<uint8_t> rgb(n * 3);
    const std::string tmp = path + ".tmp";
    FILE *f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    const int32_t head[4] = {0x50435650, 1, kSize, int32_t(slots.size())};  // "PVCP"
    bool ok = fwrite(head, sizeof(head), 1, f) == 1;
    for (int s : slots) {
      q_.memcpy(px.data(), atlas_ + size_t(s) * n, sizeof(uint32_t) * n).wait();
      for (size_t k = 0; k < n; ++k) { rgb[3 * k] = uint8_t(px[k] >> 16); rgb[3 * k + 1] = uint8_t(px[k] >> 8); rgb[3 * k + 2] = uint8_t(px[k]); }
      const int32_t who[2] = {owner_[size_t(s)], int32_t(key_[size_t(s)])};
      ok = ok && fwrite(who, sizeof(who), 1, f) == 1 && fwrite(rgb.data(), rgb.size(), 1, f) == 1;
    }
    ok = (fclose(f) == 0) && ok;
    return ok && std::rename(tmp.c_str(), path.c_str()) == 0;
  }
  int load(const std::string &path) {
    if (who_ >= 0) cancel();
    for (int s = 0; s < kSlots; ++s) { owner_[size_t(s)] = -1; done_[s] = false; }
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return 0;
    int32_t head[4];
    int got = 0;
    if (fread(head, sizeof(head), 1, f) == 1 && head[0] == 0x50435650 && head[1] == 1 && head[2] == kSize) {
      const size_t n = size_t(kSize) * kSize;
      std::vector<uint8_t> rgb(n * 3);
      std::vector<uint32_t> px(n);
      for (int e = 0; e < head[3] && got < kSlots; ++e) {
        int32_t who[2];
        if (fread(who, sizeof(who), 1, f) != 1 || fread(rgb.data(), rgb.size(), 1, f) != 1) break;
        for (size_t k = 0; k < n; ++k) px[k] = uint32_t(rgb[3 * k]) << 16 | uint32_t(rgb[3 * k + 1]) << 8 | rgb[3 * k + 2];
        q_.memcpy(atlas_ + size_t(got) * n, px.data(), sizeof(uint32_t) * n).wait();
        owner_[size_t(got)] = who[0]; key_[size_t(got)] = uint32_t(who[1]); done_[got] = true; used_[size_t(got)] = ++clock_;
        ++got;
      }
    }
    fclose(f);
    return got;
  }
  // (test: a slot's picture, written as a PPM)
  bool writePPM(int slot, const char *path) {
    std::vector<uint32_t> px(size_t(kSize) * kSize);
    q_.memcpy(px.data(), atlas_ + size_t(slot) * px.size(), sizeof(uint32_t) * px.size()).wait();
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    fprintf(f, "P6\n%d %d\n255\n", kSize, kSize);
    for (uint32_t c : px) { const unsigned char b[3] = {uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)}; fwrite(b, 1, 3, f); }
    fclose(f);
    return true;
  }
  bool busy() const { return who_ >= 0; }
  int capturing() const { return who_; }
  // Wants one taken? (none, or their looks changed: `key` a hash of what they look like)
  bool wants(int i, uint32_t key) const {
    if (who_ >= 0) return false;
    for (int s = 0; s < kSlots; ++s) if (owner_[size_t(s)] == i) return key_[size_t(s)] != key || !ready_(s);
    return true;
  }
  // Starts one: the slot it had, else a free one, else the one used longest ago
  void begin(int i, uint32_t key) {
    int slot = -1;
    for (int s = 0; s < kSlots && slot < 0; ++s) if (owner_[size_t(s)] == i) slot = s;
    for (int s = 0; s < kSlots && slot < 0; ++s) if (owner_[size_t(s)] < 0) slot = s;
    if (slot < 0) { slot = 0; for (int s = 1; s < kSlots; ++s) if (used_[size_t(s)] < used_[size_t(slot)]) slot = s; }
    owner_[size_t(slot)] = i; key_[size_t(slot)] = key; done_[slot] = false; used_[size_t(slot)] = ++clock_;
    who_ = i; slot_ = slot; frame_ = 0;
  }
  void cancel() { if (who_ >= 0) owner_[size_t(slot_)] = -1; who_ = -1; }
  void touch(int slot) { if (slot >= 0) used_[size_t(slot)] = ++clock_; }

  // The camera a third of a metre in front of a face at `head` turned toward yaw (camera convention)
  static Camera framing(V3 head, float yaw, float dist = 0.36f, float up = 0.02f, float pitch = -0.04f) {
    const V3 f{std::sin(yaw), 0.f, std::cos(yaw)};
    Camera c{};
    c.pos = head + f * dist + V3{0.f, up, 0.f};
    c.yaw = std::atan2(-f.x, -f.z);
    c.pitch = pitch;
    return c;
  }
  // One frame of the portrait being taken (queued after the main view's render: the same world).
  // expoBase: the scene's exposure; expoAuto: the auto exposure factor on the GPU (null: 1).
  // Returns true when this frame finished it.
  bool frame(const Camera &cam, float t, const MeshView &mesh, uint32_t seed, float expoBase, const float *expoAuto) {
    if (who_ < 0) return false;
    wf_->render(cam, t, mesh, kSppPerFrame, seed ^ 0x7a3bu);
    V3 *sum = sum_; const V3 *rad = wf_->radiance; const bool first = frame_ == 0;
    q_.parallel_for(sycl::range<1>(size_t(kTrace) * kTrace), [=](sycl::id<1> id) { sum[id] = first ? rad[id] : sum[id] + rad[id]; });
    const size_t n = size_t(kSize) * kSize;
    if (++frame_ < kFrames) return false;
    // tone-mapped as the main view is (acesTonemap, display gamma), into the slot
    uint32_t *dst = atlas_ + size_t(slot_) * n;
    const float k = 1.f / float(kFrames * kSppPerFrame * kSuper * kSuper);
    q_.parallel_for(sycl::range<1>(n), [=](sycl::id<1> id) {
      const float e = expoBase * (expoAuto ? *expoAuto : 1.f);
      const int x = int(id[0] % kSize), y = int(id[0] / kSize);
      V3 a{0, 0, 0};
      for (int j = 0; j < kSuper; ++j)
        for (int i = 0; i < kSuper; ++i) a = a + sum[size_t(y * kSuper + j) * kTrace + x * kSuper + i];
      V3 c = acesTonemap(a * (k * e));
      c = {sycl::sqrt(sycl::clamp(c.x, 0.f, 1.f)), sycl::sqrt(sycl::clamp(c.y, 0.f, 1.f)), sycl::sqrt(sycl::clamp(c.z, 0.f, 1.f))};
      dst[id] = (uint32_t(c.x * 255.f + 0.5f) << 16) | (uint32_t(c.y * 255.f + 0.5f) << 8) | uint32_t(c.z * 255.f + 0.5f);
    });
    done_[slot_] = true; who_ = -1;
    return true;
  }

 private:
  bool ready_(int s) const { return done_[s]; }
  sycl::queue &q_;
  std::unique_ptr<WavefrontPT> wf_;
  V3 *sum_ = nullptr;
  uint32_t *atlas_ = nullptr;
  std::vector<int> owner_;
  std::vector<uint32_t> key_, used_;
  bool done_[kSlots] = {};
  uint32_t clock_ = 0;
  int who_ = -1, slot_ = -1, frame_ = 0;
};
