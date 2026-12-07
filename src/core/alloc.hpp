#pragma once

#include <array>
#include <cstddef>
#include <cstring>

#include "core/types.hpp"

namespace gz {

// TODO(PORT_TODO PT-17): Add move-only GameBuf (over aligned_alloc/free) and
// ScopedHandle<H, CloseFn> / ScopeExit RAII guards here (ARCHITECTURE.md §3.1, §3.2).
// Simple aligned bump arena over a caller-owned byte buffer (zero hidden heap allocations).
class ScratchArena : NonCopyable {
 public:
  constexpr ScratchArena(u8* storage, usize capacity) noexcept
      : base_(storage), capacity_(capacity), offset_(0) {}

  void reset() noexcept { offset_ = 0; }
  usize used() const noexcept { return offset_; }
  usize remaining() const noexcept { return capacity_ - offset_; }

  void* alloc(usize size, usize align = 16) noexcept {
    if (align == 0 || (align & (align - 1)) != 0)
      return nullptr;
    const uptr base_addr = reinterpret_cast<uptr>(base_);
    const uptr cur = base_addr + offset_;
    const uptr aligned_addr = (cur + (align - 1)) & ~(align - 1);
    const usize aligned = static_cast<usize>(aligned_addr - base_addr);
    if (aligned > capacity_ || size > capacity_ - aligned)
      return nullptr;
    void* p = base_ + aligned;
    offset_ = aligned + size;
    return p;
  }

 private:
  u8* base_;
  usize capacity_;
  usize offset_;
};

// Fixed-size .bss memory pool with first-fit coalescing free list (replaces memfile.c's bespoke pool).
template <usize CapacityBytes>
class FixedPool : NonCopyable {
  static_assert(CapacityBytes >= 256 && (CapacityBytes % 16) == 0);

  struct BlockHeader {
    usize size;  // payload size in bytes (16-byte aligned)
    bool free;
    BlockHeader* next;
  };
  static constexpr usize kHeaderSize = (sizeof(BlockHeader) + 15u) & ~usize{15u};

 public:
  constexpr FixedPool() noexcept = default;

  void reset() noexcept {
    initialized_ = true;
    // TODO(PORT_TODO PT-07): Start BlockHeader lifetime with placement new / std::construct_at
    // here and when splitting blocks (raw reinterpret_cast violates object lifetime rules).
    auto* head = reinterpret_cast<BlockHeader*>(storage_.data());
    head->size = CapacityBytes - kHeaderSize;
    head->free = true;
    head->next = nullptr;
    head_ = head;
  }

  void* alloc(usize bytes) noexcept {
    if (!initialized_)
      reset();
    if (bytes == 0)
      return nullptr;
    const usize want = (bytes + 15u) & ~usize{15u};
    for (BlockHeader* b = head_; b != nullptr; b = b->next) {
      if (!b->free || b->size < want)
        continue;
      if (b->size >= want + kHeaderSize + 16u) {
        auto* split = reinterpret_cast<BlockHeader*>(reinterpret_cast<u8*>(b) + kHeaderSize + want);
        split->size = b->size - want - kHeaderSize;
        split->free = true;
        split->next = b->next;
        b->size = want;
        b->next = split;
      }
      b->free = false;
      return reinterpret_cast<u8*>(b) + kHeaderSize;
    }
    return nullptr;
  }

  bool owns(const void* ptr) const noexcept {
    const auto* p = static_cast<const u8*>(ptr);
    return p >= storage_.data() && p < storage_.data() + CapacityBytes;
  }

  void free(void* ptr) noexcept {
    if (!ptr || !owns(ptr))
      return;
    auto* b = reinterpret_cast<BlockHeader*>(static_cast<u8*>(ptr) - kHeaderSize);
    b->free = true;
    // Coalesce adjacent free blocks.
    for (BlockHeader* cur = head_; cur != nullptr && cur->next != nullptr;) {
      if (cur->free && cur->next->free) {
        cur->size += kHeaderSize + cur->next->size;
        cur->next = cur->next->next;
      } else {
        cur = cur->next;
      }
    }
  }

  usize free_bytes() const noexcept {
    if (!initialized_)
      return CapacityBytes - kHeaderSize;
    usize sum = 0;
    for (const BlockHeader* b = head_; b != nullptr; b = b->next) {
      if (b->free)
        sum += b->size;
    }
    return sum;
  }

 private:
  alignas(16) std::array<u8, CapacityBytes> storage_{};
  BlockHeader* head_ = nullptr;
  bool initialized_ = false;
};

}  // namespace gz
