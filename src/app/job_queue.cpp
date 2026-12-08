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

bool JobQueue::submit(JobKey key, KeyedStepFn fn, std::array<u64, 4> args) noexcept {
  if (!fn)
    return false;
  const Entry e{.key = key, .fn = fn, .state = JobState{.step = 0, .args = args},
                .serial = ++next_serial_};
  if (key != 0) {
    for (auto& job : jobs_) {
      if (job.key == key) {
        job = e;
        return true;
      }
    }
  }
  return jobs_.push_back(e);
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
  // The step runs on a copy: it may submit (replace) or cancel its own key, or submit others,
  // which would leave a reference into jobs_ pointing at a different entry.
  Entry job = jobs_[0];
  const bool done = job.fn(job.state) == JobStatus::Done;
  if (jobs_.empty() || jobs_[0].serial != job.serial)
    return;  // replaced or cancelled while running: the new state stands
  if (done) {
    erase_at(0);
  } else {
    jobs_[0].state = job.state;
    ++jobs_[0].state.step;
  }
}

}  // namespace gz::app
