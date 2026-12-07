#pragma once

#include <array>
#include <atomic>

#include "core/types.hpp"

namespace gz {

// Lock-free triple buffer for handing snapshots from the game thread to the render thread
// (replaces C's publish.h macro/struct boilerplate).
template <typename T>
class TripleBuffer : NonCopyable {
 public:
  constexpr TripleBuffer() noexcept = default;

  // Game thread: obtain the currently-owned back buffer to populate.
  T& write_buf() noexcept { return slots_[write_idx_]; }

  // Game thread: publish the populated back buffer and claim the spare buffer for the next frame.
  void publish() noexcept {
    const u32 packed = write_idx_ | kFreshBit;
    const u32 prev = shared_.exchange(packed, std::memory_order_acq_rel);
    write_idx_ = prev & kIndexMask;
  }

  // Game thread: populate back buffer via callback and publish atomically.
  template <typename Fn>
  void publish_with(Fn&& fn) noexcept {
    fn(write_buf());
    publish();
  }

  // Render thread: swap in the newest published buffer if one arrived.
  // Returns true if a fresh snapshot was acquired.
  bool acquire() noexcept {
    const u32 cur = shared_.load(std::memory_order_relaxed);
    if ((cur & kFreshBit) == 0)
      return false;
    const u32 prev = shared_.exchange(read_idx_, std::memory_order_acq_rel);
    read_idx_ = prev & kIndexMask;
    return true;
  }

  // Render thread: read the currently held front buffer.
  const T& read_buf() const noexcept { return slots_[read_idx_]; }

 private:
  static constexpr u32 kIndexMask = 0x3u;
  static constexpr u32 kFreshBit = 0x4u;

  std::array<T, 3> slots_{};
  alignas(64) u32 write_idx_ = 0;
  alignas(64) std::atomic<u32> shared_{1};
  alignas(64) u32 read_idx_ = 2;
};

}  // namespace gz
