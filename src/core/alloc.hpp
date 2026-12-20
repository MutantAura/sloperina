#pragma once

#include <array>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <span>
#include <utility>

#include "core/types.hpp"

namespace gz {

// Deterministic scope-exit guard (zero overhead, -fno-exceptions safe).
template <typename Fn>
class ScopeExit {
 public:
  constexpr explicit ScopeExit(Fn fn) noexcept : fn_(std::move(fn)) {}
  ScopeExit(const ScopeExit&) = delete;
  ScopeExit& operator=(const ScopeExit&) = delete;
  ~ScopeExit() noexcept {
    if (active_)
      fn_();
  }
  constexpr void release() noexcept { active_ = false; }

 private:
  Fn fn_;
  bool active_ = true;
};

template <typename Fn>
ScopeExit(Fn) -> ScopeExit<Fn>;

// Move-only RAII owning buffer backed by aligned_alloc / free (zero hidden heap allocations).
class GameBuf {
 public:
  constexpr GameBuf() noexcept = default;
  constexpr GameBuf(u8* data, usize size) noexcept : data_(data), size_(size) {}
  GameBuf(const GameBuf&) = delete;
  GameBuf& operator=(const GameBuf&) = delete;
  constexpr GameBuf(GameBuf&& o) noexcept
      : data_(std::exchange(o.data_, nullptr)), size_(std::exchange(o.size_, 0)) {}
  GameBuf& operator=(GameBuf&& o) noexcept {
    if (this != &o) {
      reset();
      data_ = std::exchange(o.data_, nullptr);
      size_ = std::exchange(o.size_, 0);
    }
    return *this;
  }
  // constexpr (with the free guarded) so a GameBuf may live inside a constinit global.
  constexpr ~GameBuf() noexcept {
    if (data_)
      reset();
  }

  [[nodiscard]] static GameBuf alloc(usize size, usize align = 16) noexcept {
    if (size == 0 || align == 0 || (align & (align - 1)) != 0)
      return {};
    const usize rounded = (size + align - 1u) & ~(align - 1u);
    auto* p = static_cast<u8*>(std::aligned_alloc(align, rounded));
    if (!p)
      return {};
    return GameBuf(p, size);
  }

  void reset() noexcept {
    if (data_)
      std::free(data_);
    data_ = nullptr;
    size_ = 0;
  }
  u8* release() noexcept {
    size_ = 0;
    return std::exchange(data_, nullptr);
  }

  constexpr u8* data() noexcept { return data_; }
  constexpr const u8* data() const noexcept { return data_; }
  constexpr usize size() const noexcept { return size_; }
  constexpr bool empty() const noexcept { return data_ == nullptr || size_ == 0; }
  constexpr explicit operator bool() const noexcept { return data_ != nullptr; }
  constexpr std::span<u8> span() noexcept { return {data_, size_}; }
  constexpr std::span<const u8> span() const noexcept { return {data_, size_}; }

 private:
  u8* data_ = nullptr;
  usize size_ = 0;
};

// Simple aligned bump arena over a caller-owned byte buffer (zero hidden heap allocations).
class ScratchArena : NonCopyable {
 public:
  constexpr ScratchArena(u8* storage, usize capacity) noexcept
      : base_(storage), capacity_(capacity), offset_(0) {}

  void reset() noexcept { offset_ = 0; }
  usize used() const noexcept { return offset_; }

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

  // n value-initialized Ts, or an empty span when they don't fit.
  template <typename T>
  std::span<T> array(usize n) noexcept {
    void* p = alloc(sizeof(T) * n, alignof(T) < 16 ? 16 : alignof(T));
    if (!p)
      return {};
    T* items = static_cast<T*>(p);
    for (usize i = 0; i < n; ++i)
      ::new (static_cast<void*>(items + i)) T{};
    return {items, n};
  }

 private:
  u8* base_;
  usize capacity_;
  usize offset_;
};

// Scratch for work on the game thread that is done with it before it returns: one user at a time.
inline constexpr usize kGameScratchBytes = 152u << 10;
alignas(16) inline constinit std::array<u8, kGameScratchBytes> g_game_scratch{};

inline ScratchArena game_scratch() noexcept { return {g_game_scratch.data(), g_game_scratch.size()}; }

// Fixed-size .bss memory pool: best fit, 16-byte block headers with the previous block's size
// (boundary tags), freed blocks merged with free neighbours at once, shrinking in place.
template <usize CapacityBytes>
class FixedPool : NonCopyable {
  static_assert(CapacityBytes >= 256 && (CapacityBytes % 16) == 0 && CapacityBytes <= 0xFFFFFFF0u);

  struct BlockHeader {
    u32 size;       // the whole block, this header included (a multiple of 16)
    u32 prev_size;  // the block before it, or 0 for the first
    u32 used;
    u32 pad;
  };
  static_assert(sizeof(BlockHeader) == 16);
  static constexpr u32 kHeaderSize = sizeof(BlockHeader);
  static constexpr u32 kCap = static_cast<u32>(CapacityBytes);

 public:
  constexpr FixedPool() noexcept = default;

  void reset() noexcept {
    initialized_ = true;
    *at(0) = BlockHeader{kCap, 0, 0, 0};
  }

  void* alloc(usize bytes) noexcept {
    init();
    if (bytes == 0 || bytes > kCap - kHeaderSize)
      return nullptr;
    const u32 need = block_need(bytes);
    u32 best_off = kCap, best_size = kCap + 1u;
    for_each_block([&](u32 off, const BlockHeader* h) noexcept {
      if (!h->used && h->size >= need && h->size < best_size) {
        best_off = off;
        best_size = h->size;
        return best_size != need;
      }
      return true;
    });
    if (best_off >= kCap)
      return nullptr;
    split_tail(best_off, need);
    at(best_off)->used = 1;
    return storage_.data() + best_off + kHeaderSize;
  }

  bool owns(const void* ptr) const noexcept {
    const auto* p = static_cast<const u8*>(ptr);
    return initialized_ && p >= storage_.data() + kHeaderSize && p < storage_.data() + CapacityBytes;
  }

  void free(void* ptr) noexcept {
    u32 off = 0;
    if (!block_of(ptr, off))
      return;
    BlockHeader* h = at(off);
    h->used = 0;
    coalesce_next(off);
    if (h->prev_size && h->prev_size <= off) {
      const u32 prev_off = off - h->prev_size;
      if (!at(prev_off)->used)
        coalesce_next(prev_off);
    }
  }

  // Gives the block's unused tail back, merged with a free block after it.
  void shrink(void* ptr, usize new_bytes) noexcept {
    u32 off = 0;
    if (!block_of(ptr, off))
      return;
    BlockHeader* h = at(off);
    if (new_bytes > h->size - kHeaderSize)
      return;
    const u32 need = block_need(new_bytes);
    if (need > h->size)
      return;
    if (split_tail(off, need))
      coalesce_next(off + need);
  }

  // Whether `bytes` would fit in one run of adjacent blocks that are free or that `reclaimable`
  // (called with a block's payload) says are about to be freed.
  template <typename Pred>
  bool would_fit(usize bytes, Pred reclaimable) const noexcept {
    if (bytes > kCap - kHeaderSize)
      return false;
    const u32 need = block_need(bytes);
    if (!initialized_)
      return need <= kCap;
    u32 run = 0;
    bool fits = false;
    for_each_block([&](u32 off, const BlockHeader* h) noexcept {
      if (!h->used || reclaimable(static_cast<const void*>(storage_.data() + off + kHeaderSize))) {
        run += h->size;
        if (run >= need) {
          fits = true;
          return false;
        }
      } else {
        run = 0;
      }
      return true;
    });
    return fits;
  }

  usize free_bytes() const noexcept {
    if (!initialized_)
      return kCap - kHeaderSize;
    usize total = 0;
    for_each_block([&](u32, const BlockHeader* h) noexcept {
      if (!h->used && h->size > kHeaderSize)
        total += h->size - kHeaderSize;
      return true;
    });
    return total;
  }

 private:
  static constexpr u32 block_need(usize bytes) noexcept {
    return kHeaderSize + static_cast<u32>(bytes ? ((bytes + 15u) & ~usize{15u}) : 16u);
  }
  void init() noexcept {
    if (!initialized_)
      reset();
  }
  BlockHeader* at(u32 off) noexcept { return reinterpret_cast<BlockHeader*>(storage_.data() + off); }
  const BlockHeader* at(u32 off) const noexcept {
    return reinterpret_cast<const BlockHeader*>(storage_.data() + off);
  }
  void coalesce_next(u32 off) noexcept {
    BlockHeader* h = at(off);
    const u32 next_off = off + h->size;
    if (next_off < kCap && !at(next_off)->used) {
      h->size += at(next_off)->size;
      if (off + h->size < kCap)
        at(off + h->size)->prev_size = h->size;
    }
  }
  bool split_tail(u32 off, u32 need) noexcept {
    BlockHeader* h = at(off);
    if (h->size - need < kHeaderSize + 16u)
      return false;
    const u32 rem = h->size - need;
    const u32 tail_off = off + need;
    *at(tail_off) = BlockHeader{rem, need, 0, 0};
    h->size = need;
    if (tail_off + rem < kCap)
      at(tail_off + rem)->prev_size = rem;
    return true;
  }
  template <typename Fn>
  void for_each_block(Fn&& fn) const noexcept {
    for (u32 off = 0; off < kCap;) {
      const BlockHeader* h = at(off);
      if (!h->size || h->size > kCap - off || !fn(off, h))
        break;
      off += h->size;
    }
  }
  // The offset of the used block whose payload is `ptr`.
  bool block_of(const void* ptr, u32& off) noexcept {
    if (!ptr || !owns(ptr))
      return false;
    off = static_cast<u32>(static_cast<const u8*>(ptr) - storage_.data()) - kHeaderSize;
    if (off & 15u)
      return false;
    const BlockHeader* h = at(off);
    return h->used && h->size && h->size <= kCap - off;
  }

  alignas(16) std::array<u8, CapacityBytes> storage_{};
  bool initialized_ = false;
};

// Move-only RAII buffer allocated from a FixedPool<CapacityBytes> (with optional aligned_alloc
// fallback when the fixed pool is full). Zero leaks across state-machine timeouts or early returns.
template <usize CapacityBytes>
class PoolBuf {
 public:
  using Pool = FixedPool<CapacityBytes>;

  constexpr PoolBuf() noexcept = default;
  PoolBuf(const PoolBuf&) = delete;
  PoolBuf& operator=(const PoolBuf&) = delete;
  constexpr PoolBuf(PoolBuf&& o) noexcept
      : pool_(std::exchange(o.pool_, nullptr)),
        data_(std::exchange(o.data_, nullptr)),
        size_(std::exchange(o.size_, 0)) {}
  PoolBuf& operator=(PoolBuf&& o) noexcept {
    if (this != &o) {
      reset();
      pool_ = std::exchange(o.pool_, nullptr);
      data_ = std::exchange(o.data_, nullptr);
      size_ = std::exchange(o.size_, 0);
    }
    return *this;
  }
  constexpr ~PoolBuf() noexcept {
    if (data_)
      reset();
  }

  static PoolBuf alloc(Pool& pool, usize bytes, bool allow_heap_fallback = true) noexcept {
    if (bytes == 0)
      return {};
    if (auto* p = static_cast<u8*>(pool.alloc(bytes)))
      return PoolBuf(&pool, p, bytes);
    if (allow_heap_fallback) {
      const usize rounded = (bytes + 15u) & ~usize{15u};
      if (auto* p = static_cast<u8*>(std::aligned_alloc(16, rounded)))
        return PoolBuf(&pool, p, bytes);
    }
    return {};
  }

  template <typename T>
    requires std::is_trivially_copyable_v<T>
  static PoolBuf alloc_array(Pool& pool, usize count, bool allow_heap_fallback = true) noexcept {
    if (count == 0)
      return {};
    return alloc(pool, sizeof(T) * count, allow_heap_fallback);
  }

  void shrink(usize new_bytes) noexcept {
    if (!data_ || new_bytes >= size_)
      return;
    if (pool_ && pool_->owns(data_))
      pool_->shrink(data_, new_bytes);
    size_ = new_bytes;
  }

  void reset() noexcept {
    if (data_) {
      if (pool_ && pool_->owns(data_))
        pool_->free(data_);
      else
        std::free(data_);
    }
    pool_ = nullptr;
    data_ = nullptr;
    size_ = 0;
  }

  constexpr u8* data() noexcept { return data_; }
  constexpr const u8* data() const noexcept { return data_; }
  template <typename T>
  T* as() noexcept {
    return reinterpret_cast<T*>(data_);
  }
  template <typename T>
  const T* as() const noexcept {
    return reinterpret_cast<const T*>(data_);
  }
  constexpr usize size() const noexcept { return size_; }
  constexpr bool empty() const noexcept { return data_ == nullptr || size_ == 0; }
  constexpr explicit operator bool() const noexcept { return data_ != nullptr; }
  constexpr std::span<u8> span() noexcept { return {data_, size_}; }
  constexpr std::span<const u8> span() const noexcept { return {data_, size_}; }

 private:
  constexpr PoolBuf(Pool* pool, u8* data, usize size) noexcept
      : pool_(pool), data_(data), size_(size) {}

  Pool* pool_ = nullptr;
  u8* data_ = nullptr;
  usize size_ = 0;
};

}  // namespace gz
