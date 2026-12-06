#pragma once

#include "core/containers.hpp"
#include "core/types.hpp"

namespace gz::app {

// One-step-per-frame deferred job queue (needed for GameData SetInt flushes and multi-frame ops).
class JobQueue {
 public:
  using StepFn = bool (*)(void* ctx) noexcept;  // returns true while still running, false when done

  constexpr JobQueue() noexcept = default;

  bool push(StepFn fn, void* ctx = nullptr) noexcept;
  void tick() noexcept;
  void clear() noexcept { jobs_.clear(); }
  bool empty() const noexcept { return jobs_.empty(); }

 private:
  struct Entry {
    StepFn fn = nullptr;
    void* ctx = nullptr;
  };
  FixedVec<Entry, 32> jobs_{};
};

JobQueue& job_queue() noexcept;

}  // namespace gz::app
