// Pinned staging for per-frame uploads (USM host memory, a ring).
//
// On this driver a q.memcpy from ordinary (pageable) host memory blocks the CPU until the
// in-order queue reaches it: behind whatever is queued, often the whole frame. From pinned
// memory it returns at once and runs in order like a kernel. So small per-frame uploads
// (sky, items, lights, the player's pose) copy their source in here first:
//   q.memcpy(dst, stage(&x, sizeof x), sizeof x)
// The ring is large next to a frame's uploads (tens of KB), so a slot is reused only many
// frames later, long after its copy has run.
#pragma once
#include <sycl/sycl.hpp>
#include <cstring>

class HostStage {
 public:
  explicit HostStage(sycl::queue &q, size_t bytes = size_t(8) << 20) : q_(q), size_(bytes) {
    buf_ = static_cast<char *>(sycl::malloc_host(bytes, q));
  }
  ~HostStage() { q_.wait(); sycl::free(buf_, q_); }
  HostStage(const HostStage &) = delete;
  HostStage &operator=(const HostStage &) = delete;
  // a pinned copy of n bytes from src, for an async upload
  const void *put(const void *src, size_t n) {
    const size_t a = (n + 63) & ~size_t(63);
    if (a > size_) return src;  // (never: too big to stage, copied from where it is)
    if (off_ + a > size_) off_ = 0;
    char *p = buf_ + off_;
    off_ += a;
    std::memcpy(p, src, n);
    return p;
  }
 private:
  sycl::queue &q_;
  char *buf_;
  size_t size_, off_ = 0;
};

inline HostStage *gStage = nullptr;  // main.cpp sets it up on the render queue
// stage(src, n): a pinned copy of src to upload from (src itself if there's no stage yet)
static inline const void *stage(const void *src, size_t n) { return gStage ? gStage->put(src, n) : src; }
