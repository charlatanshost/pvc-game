// Decouples rendering from presentation.
//
// vkQueuePresentKHR on X11 + GNOME blocks ~11 ms per call (compositor
// throttling), independent of resolution. If the render loop presented
// directly, the PVC would idle most of each frame. Instead the render loop
// publishes finished frames and a display thread shows the newest one,
// dropping any it never got to (like VK_PRESENT_MODE_MAILBOX, but across the
// two GPUs).
//
// Host buffers cycle through: Free -> Writing (PVC copy in flight) -> Ready ->
// Showing (display GPU reading) -> Free. Four buffers guarantee the render loop
// always finds a free one: at most one each is Writing, Ready and Showing.
#pragma once
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

class DisplayThread {
 public:
  static constexpr int kBuffers = 4;

  // show(i) must not return until buffer i may be overwritten.
  // threaded=false runs show() inline in publish() (used for the XPutImage path).
  DisplayThread(std::function<void(int)> show, bool threaded) : show_(std::move(show)), threaded_(threaded) {
    if (threaded_) thread_ = std::thread([this] { loop(); });
  }
  ~DisplayThread() {
    { std::lock_guard<std::mutex> lk(m_); quit_ = true; }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
  }

  // Claim a free buffer for the PVC to write the next frame into.
  int acquireFree() {
    std::unique_lock<std::mutex> lk(m_);
    int found = -1;
    cv_.wait(lk, [&] {
      for (int i = 0; i < kBuffers; ++i) if (state_[i] == Free) { found = i; return true; }
      return false;
    });
    state_[found] = Writing;
    return found;
  }

  // Buffer i now holds a finished frame.
  void publish(int i) {
    if (!threaded_) { show_(i); std::lock_guard<std::mutex> lk(m_); state_[i] = Free; ++shown; return; }
    {
      std::lock_guard<std::mutex> lk(m_);
      for (int k = 0; k < kBuffers; ++k) if (state_[k] == Ready) { state_[k] = Free; ++dropped; }  // superseded
      state_[i] = Ready;
    }
    cv_.notify_all();
  }

  std::atomic<long> shown{0}, dropped{0};

 private:
  enum State { Free, Writing, Ready, Showing };

  void loop() {
    std::unique_lock<std::mutex> lk(m_);
    while (true) {
      int ready = -1;
      cv_.wait(lk, [&] {
        if (quit_) return true;
        for (int k = 0; k < kBuffers; ++k) if (state_[k] == Ready) { ready = k; return true; }
        return false;
      });
      if (quit_) return;
      state_[ready] = Showing;
      lk.unlock();
      show_(ready);
      lk.lock();
      state_[ready] = Free;
      ++shown;
      cv_.notify_all();
    }
  }

  std::function<void(int)> show_;
  bool threaded_;
  std::thread thread_;
  std::mutex m_;
  std::condition_variable cv_;
  State state_[kBuffers] = {Free, Free, Free, Free};
  bool quit_ = false;
};
