#include "app/job_queue.hpp"

namespace gz::app {

namespace {
constinit JobQueue g_jobs{};
}

JobQueue& job_queue() noexcept { return g_jobs; }

bool JobQueue::push(StepFn fn, void* ctx) noexcept {
  if (!fn)
    return false;
  return jobs_.push_back(Entry{fn, ctx});
}

void JobQueue::tick() noexcept {
  if (jobs_.empty())
    return;
  Entry& front = jobs_[0];
  const bool keep_running = front.fn ? front.fn(front.ctx) : false;
  if (!keep_running) {
    for (usize i = 1; i < jobs_.size(); ++i)
      jobs_[i - 1] = jobs_[i];
    // shrink by 1
    FixedVec<Entry, 32> next{};
    for (usize i = 0; i + 1 < jobs_.size(); ++i)
      next.push_back(jobs_[i]);
    jobs_ = next;
  }
}

}  // namespace gz::app
