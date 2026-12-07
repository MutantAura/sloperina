#pragma once

#include <array>
#include <span>
#include <type_traits>
#include <utility>

#include "core/types.hpp"

namespace gz {

// Fixed-capacity vector (zero heap allocation, trivially usable in .bss / stack).
// TODO(PORT_TODO PT-07): Constrain T with std::is_trivially_destructible_v<T> (or use
// alignas(T) std::byte storage + std::construct_at/destroy_at), and add back()/emplace_back().
template <typename T, usize Capacity>
class FixedVec {
 public:
  constexpr usize size() const noexcept { return count_; }
  constexpr bool empty() const noexcept { return count_ == 0; }
  constexpr bool full() const noexcept { return count_ >= Capacity; }
  constexpr usize capacity() const noexcept { return Capacity; }

  constexpr void clear() noexcept { count_ = 0; }
  constexpr void pop_back() noexcept {
    if (count_ > 0)
      --count_;
  }

  constexpr bool push_back(const T& v) noexcept {
    if (count_ >= Capacity)
      return false;
    data_[count_++] = v;
    return true;
  }

  constexpr bool push_back(T&& v) noexcept {
    if (count_ >= Capacity)
      return false;
    data_[count_++] = std::move(v);
    return true;
  }

  constexpr T& operator[](usize i) noexcept { return data_[i]; }
  constexpr const T& operator[](usize i) const noexcept { return data_[i]; }

  constexpr T* begin() noexcept { return data_.data(); }
  constexpr T* end() noexcept { return data_.data() + count_; }
  constexpr const T* begin() const noexcept { return data_.data(); }
  constexpr const T* end() const noexcept { return data_.data() + count_; }

  constexpr std::span<T> span() noexcept { return {data_.data(), count_}; }
  constexpr std::span<const T> span() const noexcept { return {data_.data(), count_}; }

 private:
  std::array<T, Capacity> data_{};
  usize count_ = 0;
};

// Fixed-capacity ring buffer (overwrites oldest on push when full).
template <typename T, usize Capacity>
class RingBuf {
  static_assert(Capacity >= 1);

 public:
  constexpr usize size() const noexcept { return count_; }
  constexpr bool empty() const noexcept { return count_ == 0; }
  constexpr usize capacity() const noexcept { return Capacity; }

  constexpr void clear() noexcept {
    head_ = 0;
    count_ = 0;
  }

  constexpr void push(const T& v) noexcept {
    const usize idx = (head_ + count_) % Capacity;
    data_[idx] = v;
    if (count_ < Capacity)
      ++count_;
    else
      head_ = (head_ + 1) % Capacity;
  }

  constexpr const T& operator[](usize i) const noexcept { return data_[(head_ + i) % Capacity]; }
  constexpr T& operator[](usize i) noexcept { return data_[(head_ + i) % Capacity]; }

 private:
  std::array<T, Capacity> data_{};
  usize head_ = 0;
  usize count_ = 0;
};

// Type-safe bitmask wrapper for scoped enums.
// TODO(PORT_TODO PT-07): Currently unused across src/. Use C++23 std::to_underlying, add
// |=, &=, ~, and adopt for MemPerm, Npad buttons (btn::*), and NVN pool/barrier flags.
template <typename Enum>
  requires std::is_enum_v<Enum>
class BitFlags {
 public:
  using Raw = std::underlying_type_t<Enum>;

  constexpr BitFlags() noexcept = default;
  constexpr explicit BitFlags(Raw raw) noexcept : bits_(raw) {}
  constexpr BitFlags(Enum bit) noexcept : bits_(static_cast<Raw>(bit)) {}

  constexpr Raw raw() const noexcept { return bits_; }
  constexpr bool any() const noexcept { return bits_ != 0; }
  constexpr bool has(Enum bit) const noexcept {
    const auto m = static_cast<Raw>(bit);
    return (bits_ & m) == m;
  }
  constexpr void set(Enum bit) noexcept { bits_ |= static_cast<Raw>(bit); }
  constexpr void clear(Enum bit) noexcept { bits_ &= ~static_cast<Raw>(bit); }
  constexpr void toggle(Enum bit) noexcept { bits_ ^= static_cast<Raw>(bit); }

  constexpr BitFlags operator|(BitFlags o) const noexcept { return BitFlags(bits_ | o.bits_); }
  constexpr BitFlags operator&(BitFlags o) const noexcept { return BitFlags(bits_ & o.bits_); }
  constexpr bool operator==(const BitFlags&) const noexcept = default;

 private:
  Raw bits_ = 0;
};

}  // namespace gz
