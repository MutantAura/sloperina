#include "app/job_queue.hpp"

namespace gz::app {

namespace {
constinit JobQueue g_jobs{};
}

JobQueue& job_queue() noexcept { return g_jobs; }

void JobQueue::erase_at(usize idx) noexcept {
  if (idx >= jobs_.size())
    return;
  for (usize i = idx + 1; i < jobs_.size(); ++i)
    jobs_[i - 1] = jobs_[i];
  jobs_.pop_back();
}

bool JobQueue::push(StepFn fn, void* ctx) noexcept {
  if (!fn)
    return false;
  return jobs_.push_back(Entry{.key = 0, .legacy_fn = fn, .legacy_ctx = ctx});
}

bool JobQueue::submit(JobKey key, KeyedStepFn fn, std::array<u64, 4> args) noexcept {
  if (!fn)
    return false;
  if (key != 0) {
    for (usize i = 0; i < jobs_.size(); ++i) {
      if (jobs_[i].key == key) {
        jobs_[i] = Entry{.key = key, .keyed_fn = fn, .state = JobState{.step = 0, .args = args}};
        return true;
      }
    }
  }
  return jobs_.push_back(
      Entry{.key = key, .keyed_fn = fn, .state = JobState{.step = 0, .args = args}});
}

bool JobQueue::is_pending(JobKey key) const noexcept {
  if (key == 0)
    return false;
  for (usize i = 0; i < jobs_.size(); ++i) {
    if (jobs_[i].key == key)
      return true;
  }
  return false;
}

bool JobQueue::cancel(JobKey key) noexcept {
  if (key == 0)
    return false;
  for (usize i = 0; i < jobs_.size(); ++i) {
    if (jobs_[i].key == key) {
      erase_at(i);
      return true;
    }
  }
  return false;
}

void JobQueue::tick() noexcept {
  if (jobs_.empty())
    return;
  Entry& front = jobs_[0];
  bool done = true;
  if (front.keyed_fn) {
    done = (front.keyed_fn(front.state) == JobStatus::Done);
    if (!done)
      ++front.state.step;
  } else if (front.legacy_fn) {
    done = !front.legacy_fn(front.legacy_ctx);
  }
  if (done)
    erase_at(0);
}

}  // namespace gz::app
