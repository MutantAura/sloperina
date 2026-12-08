#pragma once

#include <array>
#include <concepts>
#include <cstring>
#include <span>
#include <type_traits>

#include "core/containers.hpp"
#include "core/types.hpp"

namespace gz::platform {

enum class MemPerm : u32 {
  Read = 1u,
  Write = 2u,
  Exec = 4u,
  ReadWrite = 3u,
};

using MemPerms = BitFlags<MemPerm>;

constexpr MemPerms operator|(MemPerm a, MemPerm b) noexcept {
  return MemPerms(a) | MemPerms(b);
}

enum class MemError : u8 {
  NullOrLow,
  Unaligned,
  Unmapped,
  NoPermission,
};

// Abstract guest-memory interface so game/app/feature logic can be unit-tested on host
// with FakeMemory without #include-ing .cpp files.
class IMemory {
 protected:
  ~IMemory() = default;

 public:
  virtual void begin_frame() noexcept = 0;
  virtual bool is_mapped(uptr addr, usize size, MemPerms perm) noexcept = 0;
  virtual Result<void, MemError> read_bytes(uptr addr, std::span<u8> out) noexcept = 0;
  virtual Result<void, MemError> write_bytes(uptr addr, std::span<const u8> in) noexcept = 0;

  template <typename T>
    requires std::is_trivially_copyable_v<T>
  Result<T, MemError> read(uptr addr) noexcept {
    if ((addr & (alignof(T) - 1u)) != 0)
      return Err(MemError::Unaligned);
    // Keep these hot, everywhere-inlined paths as explicit has_value() checks: rewriting them with
    // Result::transform / GZ_TRY grew the NSO's .text by ~10 KB.
    T val{};
    auto r = read_bytes(addr, {reinterpret_cast<u8*>(&val), sizeof(T)});
    if (!r.has_value())
      return Err(r.error());
    return val;
  }

  template <typename T>
    requires std::is_trivially_copyable_v<T>
  Result<void, MemError> write(uptr addr, const T& val) noexcept {
    if ((addr & (alignof(T) - 1u)) != 0)
      return Err(MemError::Unaligned);
    return write_bytes(addr, {reinterpret_cast<const u8*>(&val), sizeof(T)});
  }

  Result<uptr, MemError> read_ptr(uptr addr) noexcept { return read<uptr>(addr); }
};

// Typed, checked guest pointer: impossible to dereference without going through IMemory.
template <typename T>
class GamePtr {
 public:
  constexpr GamePtr() noexcept = default;
  constexpr GamePtr(IMemory* mem, uptr addr) noexcept : mem_(mem), addr_(addr) {}

  constexpr uptr addr() const noexcept { return addr_; }
  constexpr bool valid() const noexcept { return mem_ != nullptr && addr_ >= 0x1000u; }
  constexpr explicit operator bool() const noexcept { return valid(); }

  template <typename U = T>
  constexpr GamePtr<U> at_offset(isize delta) const noexcept {
    if (!valid())
      return {};
    return GamePtr<U>(mem_, static_cast<uptr>(static_cast<isize>(addr_) + delta));
  }

  template <typename U = T>
    requires(std::same_as<U, T> && !std::is_void_v<U> && std::is_trivially_copyable_v<U>)
  Result<U, MemError> read() const noexcept {
    if (!valid())
      return Err(MemError::NullOrLow);
    return mem_->read<U>(addr_);
  }

  template <typename U>
    requires(!std::is_void_v<U> && std::is_trivially_copyable_v<U>)
  Result<U, MemError> read_at(isize offset) const noexcept {
    return at_offset<U>(offset).read();
  }

  template <typename U = T>
    requires(std::same_as<U, T> && !std::is_void_v<U> && std::is_trivially_copyable_v<U>)
  Result<void, MemError> write(const U& val) const noexcept {
    if (!valid())
      return Err(MemError::NullOrLow);
    return mem_->write<U>(addr_, val);
  }

  // Dereference a pointer stored at (addr_ + offset) and wrap it as GamePtr<U>.
  template <typename U = void>
  Result<GamePtr<U>, MemError> follow(isize offset = 0) const noexcept {
    if (!valid())
      return Err(MemError::NullOrLow);
    const uptr ptr_addr = static_cast<uptr>(static_cast<isize>(addr_) + offset);
    auto next = mem_->read_ptr(ptr_addr);
    if (!next.has_value())
      return Err(next.error());
    if (*next < 0x1000u)
      return Err(MemError::NullOrLow);
    return GamePtr<U>(mem_, *next);
  }

 private:
  IMemory* mem_ = nullptr;
  uptr addr_ = 0;
};

// Horizon OS implementation backed by a 4-region per-frame svcQueryMemory cache.
class SafeMem final : public IMemory {
 public:
  constexpr SafeMem() noexcept = default;

  void begin_frame() noexcept override;
  bool is_mapped(uptr addr, usize size, MemPerms perm) noexcept override;
  Result<void, MemError> read_bytes(uptr addr, std::span<u8> out) noexcept override;
  Result<void, MemError> write_bytes(uptr addr, std::span<const u8> in) noexcept override;

 private:
  struct CachedRegion {
    u64 addr = 0;
    u64 size = 0;
    u32 type = 0;
    u32 perm = 0;
  };
  static constexpr usize kCacheSlots = 4;
  std::array<CachedRegion, kCacheSlots> cache_{};
  usize next_slot_ = 0;
};

SafeMem& safe_mem() noexcept;

}  // namespace gz::platform
