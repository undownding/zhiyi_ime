// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.
#ifndef LAYA_INPUT_CACHE_H_
#define LAYA_INPUT_CACHE_H_

namespace laya {

// Tokenization and the context block of a synchronous score() run on the caller's thread.
// Ephemeral input must leave neither text pieces nor token IDs/KV in shared model caches.
// Other sessions (including concurrent inference on the same model) keep their usual policy.
class InputCacheScope {
 public:
  explicit InputCacheScope(bool ephemeral) : previous_(allowed_) {
    if (ephemeral) allowed_ = false;
  }
  ~InputCacheScope() { allowed_ = previous_; }
  InputCacheScope(const InputCacheScope&) = delete;
  InputCacheScope& operator=(const InputCacheScope&) = delete;

  static bool allowed() { return allowed_; }

 private:
  bool previous_;
  inline static thread_local bool allowed_ = true;
};

}  // namespace laya
#endif
