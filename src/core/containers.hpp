#pragma once

#include <array>
#include <span>
#include <type_traits>
#include <utility>

#include "core/types.hpp"

namespace gz {

// Fixed-capacity vector (zero heap allocation, trivially usable in .bss / stack): an array and a
// count, all zero when empty. A contiguous range, so it converts to std::span and works with
// range-for and std::ranges algorithms. Adding to a full one fails (push_back false, emplace_back
// nullptr) and changes nothing.
template <typename T, usize Capacity>
  requires std::is_trivially_destructible_v<T>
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

  template <typename U = T>
  constexpr bool push_back(U&& v) noexcept {
    return emplace_back(std::forward<U>(v)) != nullptr;
  }

  constexpr bool push_unique(const T& v) noexcept {
    for (usize i = 0; i < count_; ++i)
      if (data_[i] == v)
        return false;
    return push_back(v);
  }

  template <typename... Args>
  constexpr T* emplace_back(Args&&... args) noexcept {
    if (count_ >= Capacity)
      return nullptr;
    data_[count_] = T(std::forward<Args>(args)...);
    return &data_[count_++];
  }

  // Removes element `i`, shifting later elements down; out-of-range `i` is a no-op.
  constexpr void remove_at(usize i) noexcept {
    if (i >= count_)
      return;
    for (usize j = i + 1; j < count_; ++j)
      data_[j - 1] = std::move(data_[j]);
    --count_;
  }

  // Copies the elements of o, leaving the rest of the capacity as it was.
  constexpr void assign_active(const FixedVec& o) noexcept {
    for (usize i = 0; i < o.count_; ++i)
      data_[i] = o.data_[i];
    count_ = o.count_;
  }

  // Drops the elements from index n on.
  constexpr void truncate(usize n) noexcept {
    if (n < count_)
      count_ = n;
  }

  // Removes every element matching `pred` (order preserved); returns how many were removed.
  template <typename Pred>
  constexpr usize erase_if(Pred pred) noexcept {
    usize kept = 0;
    for (usize i = 0; i < count_; ++i) {
      if (pred(std::as_const(data_[i])))
        continue;
      if (kept != i)
        data_[kept] = std::move(data_[i]);
      ++kept;
    }
    const usize removed = count_ - kept;
    count_ = kept;
    return removed;
  }

  // Appends `v`, first dropping the oldest (front) element when full. Returns the new element.
  constexpr T& insert_evict_front(const T& v) noexcept {
    if (full())
      remove_at(0);
    data_[count_] = v;
    return data_[count_++];
  }

  // First element matching `pred`, or nullptr.
  template <typename Pred>
  constexpr auto* find(this auto& self, Pred pred) noexcept {
    for (usize i = 0; i < self.count_; ++i)
      if (pred(std::as_const(self.data_[i])))
        return &self.data_[i];
    return static_cast<decltype(self.data_.data())>(nullptr);
  }

  constexpr auto& front(this auto& self) noexcept { return self.data_[0]; }
  constexpr auto& back(this auto& self) noexcept { return self.data_[self.count_ - 1]; }

  constexpr auto& operator[](this auto& self, usize i) noexcept { return self.data_[i]; }

  constexpr auto* data(this auto& self) noexcept { return self.data_.data(); }

  constexpr auto* begin(this auto& self) noexcept { return self.data_.data(); }
  constexpr auto* end(this auto& self) noexcept { return self.data_.data() + self.count_; }

  constexpr auto span(this auto& self) noexcept { return std::span{self.data_.data(), self.count_}; }

 private:
  std::array<T, Capacity> data_{};
  usize count_ = 0;
};

// Type-safe bitmask wrapper for scoped enums (C++23 std::to_underlying).
template <typename Enum>
  requires std::is_enum_v<Enum>
class BitFlags {
 public:
  using Raw = std::underlying_type_t<Enum>;

  constexpr BitFlags() noexcept = default;
  constexpr explicit BitFlags(Raw raw) noexcept : bits_(raw) {}
  constexpr BitFlags(Enum bit) noexcept : bits_(std::to_underlying(bit)) {}

  constexpr Raw raw() const noexcept { return bits_; }
  constexpr explicit operator bool() const noexcept { return bits_ != 0; }
  constexpr bool has(BitFlags mask) const noexcept { return (bits_ & mask.bits_) == mask.bits_; }
  constexpr void set(Enum bit) noexcept { bits_ |= std::to_underlying(bit); }
  constexpr void toggle(Enum bit) noexcept { bits_ ^= std::to_underlying(bit); }

  constexpr BitFlags operator|(BitFlags o) const noexcept { return BitFlags(bits_ | o.bits_); }
  constexpr BitFlags operator&(BitFlags o) const noexcept { return BitFlags(bits_ & o.bits_); }
  constexpr BitFlags operator~() const noexcept { return BitFlags(static_cast<Raw>(~bits_)); }
  constexpr BitFlags& operator|=(BitFlags o) noexcept {
    bits_ |= o.bits_;
    return *this;
  }
  constexpr BitFlags& operator&=(BitFlags o) noexcept {
    bits_ &= o.bits_;
    return *this;
  }
  constexpr bool operator==(const BitFlags&) const noexcept = default;

 private:
  Raw bits_ = 0;
};

}  // namespace gz
