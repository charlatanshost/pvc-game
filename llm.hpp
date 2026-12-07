// Optional on-CPU language model for NPC dialogue: PrismML's Bonsai 8B, a 1-bit
// model (Q1_0, 1.15 GB) run by llama.cpp. Built in only when
// third_party/llama.cpp-build exists (PVC_HAVE_LLM, see build.sh).
//
// One worker thread loads the model in the background and answers requests one
// at a time, so the game never waits: ask() queues a prompt and returns an id,
// poll() hands the text over when it is done (about 1-2 s for a short line).
// It runs on the CPU on purpose: the GPU is busy rendering, and Level Zero can't
// give rendering priority over another job, so a model there would stutter frames.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <algorithm>
#include <chrono>
#ifdef PVC_HAVE_LLM
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"  // llama_decode / llama_batch_get_one: still fine
#include <llama.h>
#endif

class DialogueLLM {
 public:
  struct Request { int id; std::string prompt; int maxTokens; uint32_t seed; };

  // Starts loading in the background. threads: CPU threads for generation.
  // warmup: a prompt read once after loading, so its fixed beginning is cached
  // before the first real request (the first conversation then takes ~1 s, not ~4).
  explicit DialogueLLM(const std::string &modelPath, int threads = 24, const std::string &warmup = "") {
#ifdef PVC_HAVE_LLM
    if (!warmup.empty()) { ask(warmup, 1); warm_ = true; }
    worker_ = std::thread([this, modelPath, threads] { run(modelPath, threads); });
#else
    (void)modelPath; (void)threads;
#endif
  }
  ~DialogueLLM() {
    { std::lock_guard<std::mutex> l(m_); quit_ = true; }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
  }
  bool ready() const { return ready_; }    // model loaded
  bool failed() const { return failed_; }  // no model (missing file, not built in)
  float lastMs() const { return lastMs_; } // time of the last answer
  int lastTokens() const { return lastTokens_; }

  // prompt: the complete text in the model's format (see dialogue.hpp). Returns an id for poll().
  int ask(const std::string &prompt, int maxTokens = 48, uint32_t seed = 1) {
    std::lock_guard<std::mutex> l(m_);
    int id = ++nextId_;
    queue_.push_back({id, prompt, maxTokens, seed});
    cv_.notify_one();
    return id;
  }
  // true (and the text) once request id is answered
  bool poll(int id, std::string &out) {
    std::lock_guard<std::mutex> l(m_);
    auto it = done_.find(id);
    if (it == done_.end()) return false;
    out = std::move(it->second);
    done_.erase(it);
    return true;
  }
  // Blocking helper for tests: ask and wait.
  std::string askWait(const std::string &prompt, int maxTokens = 48, uint32_t seed = 1) {
    int id = ask(prompt, maxTokens, seed);
    std::string s;
    while (!poll(id, s)) {
      if (failed_) return "";
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return s;
  }

 private:
#ifdef PVC_HAVE_LLM
  void run(const std::string &path, int threads) {
    llama_log_set([](ggml_log_level, const char *, void *) {}, nullptr);  // quiet
    llama_backend_init();
    llama_model_params mp = llama_model_default_params();
    llama_model *model = llama_model_load_from_file(path.c_str(), mp);
    if (!model) { fprintf(stderr, "Dialogue model: could not load %s\n", path.c_str()); failed_ = true; return; }
    llama_context_params cp = llama_context_default_params();
    cp.n_ctx = 2048; cp.n_batch = 512;
    cp.n_threads = threads; cp.n_threads_batch = threads * 2;  // the prompt pass scales further than generation
    llama_context *ctx = llama_init_from_model(model, cp);
    if (!ctx) { failed_ = true; llama_model_free(model); return; }
    const llama_vocab *vocab = llama_model_get_vocab(model);
    if (warm_) {  // read the warm-up prompt before saying we're ready (it fills the cache)
      Request rq;
      { std::lock_guard<std::mutex> l(m_); rq = std::move(queue_.front()); queue_.pop_front(); }
      generate(ctx, vocab, rq);
    }
    ready_ = true;
    for (;;) {
      Request rq;
      {
        std::unique_lock<std::mutex> l(m_);
        cv_.wait(l, [&] { return quit_ || !queue_.empty(); });
        if (quit_) break;
        rq = std::move(queue_.front()); queue_.pop_front();
      }
      auto t0 = std::chrono::steady_clock::now();
      std::string out = generate(ctx, vocab, rq);
      lastMs_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
      std::lock_guard<std::mutex> l(m_);
      done_[rq.id] = std::move(out);
    }
    llama_free(ctx);
    llama_model_free(model);
    llama_backend_free();
  }

  std::string generate(llama_context *ctx, const llama_vocab *vocab, const Request &rq) {
    // special tokens in the text (<|im_start|> ...) are parsed as tokens
    std::vector<llama_token> toks(rq.prompt.size() + 16);
    int n = llama_tokenize(vocab, rq.prompt.c_str(), int(rq.prompt.size()), toks.data(), int(toks.size()), true, true);
    if (n < 0 || n > 1800) return "";
    toks.resize(n);
    // Reuse the cache for the part of the prompt that matches the last one (the
    // fixed instructions and examples): only the new tail is read. At ~110 tokens/s
    // for reading, that is most of the wait.
    size_t keep = 0;
    while (keep < cached_.size() && keep < toks.size() - 1 && cached_[keep] == toks[keep]) ++keep;
    llama_memory_seq_rm(llama_get_memory(ctx), 0, int(keep), -1);
    cached_.assign(toks.begin(), toks.begin() + keep);
    for (size_t k = keep; k < toks.size(); k += 512) {
      int m = int(std::min<size_t>(512, toks.size() - k));
      if (llama_decode(ctx, llama_batch_get_one(toks.data() + k, m))) { cached_.clear(); llama_memory_clear(llama_get_memory(ctx), true); return ""; }
      cached_.insert(cached_.end(), toks.begin() + k, toks.begin() + k + m);
    }
    llama_sampler *smp = llama_sampler_chain_init(llama_sampler_chain_default_params());
    llama_sampler_chain_add(smp, llama_sampler_init_top_k(40));  // first: the repeat penalty is slow on the full vocabulary
    llama_sampler_chain_add(smp, llama_sampler_init_penalties(llama_vocab_n_tokens(vocab), 64, 1.15f, 0.f, 0.f));
    llama_sampler_chain_add(smp, llama_sampler_init_top_p(0.9f, 1));
    llama_sampler_chain_add(smp, llama_sampler_init_temp(0.7f));
    llama_sampler_chain_add(smp, llama_sampler_init_dist(rq.seed));
    std::string out;
    int produced = 0;
    for (; produced < rq.maxTokens; ++produced) {
      llama_token t = llama_sampler_sample(smp, ctx, -1);
      if (llama_vocab_is_eog(vocab, t)) break;
      char buf[64];
      int len = llama_token_to_piece(vocab, t, buf, sizeof buf, 0, false);  // special tokens print as nothing
      std::string piece(buf, len > 0 ? len : 0);
      if (piece.find("<|") != std::string::npos) break;  // an end-of-turn marker the vocab doesn't flag as end
      size_t nl = piece.find('\n');
      if (nl != std::string::npos) { out += piece.substr(0, nl); if (!out.empty()) break; continue; }  // one line
      out += piece;
      if (llama_decode(ctx, llama_batch_get_one(&t, 1))) break;
      cached_.push_back(t);
    }
    lastTokens_ = produced;
    llama_sampler_free(smp);
    return out;
  }
#endif

#ifdef PVC_HAVE_LLM
  std::vector<llama_token> cached_;  // tokens in the context's cache (sequence 0)
#endif
  std::thread worker_;
  std::mutex m_;
  std::condition_variable cv_;
  std::deque<Request> queue_;
  std::map<int, std::string> done_;
  int nextId_ = 0;
  bool quit_ = false, warm_ = false;
  std::atomic<bool> ready_{false}, failed_{
#ifdef PVC_HAVE_LLM
      false
#else
      true
#endif
  };
  std::atomic<float> lastMs_{0.f};
  std::atomic<int> lastTokens_{0};
};
#ifdef PVC_HAVE_LLM
#pragma GCC diagnostic pop
#endif
