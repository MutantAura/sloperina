#pragma once

#include <array>

#include "core/containers.hpp"
#include "core/types.hpp"

namespace gz::app {

using JobKey = u32;

constexpr JobKey make_job_key(u8 kind, u32 id) noexcept {
  return (static_cast<u32>(kind) << 24) | (id & 0xFFFFFFu);
}

enum class JobStatus : u8 {
  Continue = 0,
  Done = 1,
};

struct JobState {
  u32 step = 0;
  std::array<u64, 4> args{};
};

// One-step-per-frame deferred job queue with typed JobKey replacement/deduplication.
class JobQueue {
 public:
  using StepFn = bool (*)(void* ctx) noexcept;          // legacy: true = continue, false = done
  using KeyedStepFn = JobStatus (*)(JobState& state) noexcept;

  constexpr JobQueue() noexcept = default;

  bool push(StepFn fn, void* ctx = nullptr) noexcept;
  bool submit(JobKey key, KeyedStepFn fn, std::array<u64, 4> args = {}) noexcept;
  bool is_pending(JobKey key) const noexcept;
  bool cancel(JobKey key) noexcept;

  void tick() noexcept;
  void clear() noexcept { jobs_.clear(); }
  bool empty() const noexcept { return jobs_.empty(); }
  usize size() const noexcept { return jobs_.size(); }

 private:
  struct Entry {
    JobKey key = 0;
    StepFn legacy_fn = nullptr;
    void* legacy_ctx = nullptr;
    KeyedStepFn keyed_fn = nullptr;
    JobState state{};
  };

  void erase_at(usize idx) noexcept;

  FixedVec<Entry, 32> jobs_{};
};

JobQueue& job_queue() noexcept;

}  // namespace gz::app
