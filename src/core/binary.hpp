#pragma once

#include <bit>
#include <concepts>
#include <cstring>
#include <span>
#include <string_view>
#include <type_traits>

#include "core/types.hpp"

namespace gz {

enum class BinaryError : u8 {
  EndOfBuffer,
  Overflow,
};

// Unchecked little-endian load of a T at `p` (the caller has bounds-checked).
template <typename T>
  requires std::is_trivially_copyable_v<T>
inline T load_le(const u8* p) noexcept {
  static_assert(std::endian::native == std::endian::little);
  T v;
  std::memcpy(&v, p, sizeof(T));
  return v;
}

// Unchecked little-endian store of `v` at `p` (the caller has bounds-checked).
template <typename T>
  requires std::is_trivially_copyable_v<T>
inline void store_le(u8* p, const T& v) noexcept {
  static_assert(std::endian::native == std::endian::little);
  std::memcpy(p, &v, sizeof(T));
}

// The object representation of `v` as bytes; const when `v` is const.
template <typename T>
  requires std::is_trivially_copyable_v<std::remove_const_t<T>>
inline auto bytes_of(T& v) noexcept {
  using B = std::conditional_t<std::is_const_v<T>, const u8, u8>;
  return std::span<B, sizeof(T)>(reinterpret_cast<B*>(&v), sizeof(T));
}

// The first `n` bytes starting at `p` as bytes; const when `*p` is const.
template <typename T>
  requires std::is_trivially_copyable_v<std::remove_const_t<T>>
inline auto bytes_of(T* p, usize n) noexcept {
  using B = std::conditional_t<std::is_const_v<T>, const u8, u8>;
  return std::span<B>(reinterpret_cast<B*>(p), n);
}

inline std::span<const u8> bytes_of(std::string_view sv) noexcept {
  return {reinterpret_cast<const u8*>(sv.data()), sv.size()};
}

template <typename T>
  requires std::is_trivially_copyable_v<std::remove_const_t<T>>
inline auto bytes_of(std::span<T> s) noexcept {
  using B = std::conditional_t<std::is_const_v<T>, const u8, u8>;
  return std::span<B>(reinterpret_cast<B*>(s.data()), s.size_bytes());
}

// Bounds-checked little-endian binary reader.
class BinaryReader {
 public:
  constexpr explicit BinaryReader(std::span<const u8> buf) noexcept : buf_(buf), pos_(0) {}

  constexpr usize pos() const noexcept { return pos_; }
  constexpr usize remaining() const noexcept { return buf_.size() - pos_; }
  constexpr bool eof() const noexcept { return pos_ >= buf_.size(); }

  template <typename T>
    requires std::is_trivially_copyable_v<T>
  [[nodiscard]] Result<T, BinaryError> read_le() noexcept {
    if (remaining() < sizeof(T))
      return Err(BinaryError::EndOfBuffer);
    const T val = load_le<T>(buf_.data() + pos_);
    pos_ += sizeof(T);
    return val;
  }

  [[nodiscard]] Result<std::span<const u8>, BinaryError> read_bytes(usize n) noexcept {
    if (remaining() < n)
      return Err(BinaryError::EndOfBuffer);
    auto out = buf_.subspan(pos_, n);
    pos_ += n;
    return out;
  }

  // The unread remainder, without consuming it.
  constexpr std::span<const u8> peek_rest() const noexcept { return buf_.subspan(pos_); }

  [[nodiscard]] Result<void, BinaryError> skip(usize n) noexcept {
    if (remaining() < n)
      return Err(BinaryError::EndOfBuffer);
    pos_ += n;
    return {};
  }

 private:
  std::span<const u8> buf_;
  usize pos_;
};

// Bounds-checked little-endian / big-endian binary writer.
class BinaryWriter {
 public:
  constexpr explicit BinaryWriter(std::span<u8> buf) noexcept : buf_(buf), pos_(0) {}

  constexpr usize pos() const noexcept { return pos_; }
  constexpr std::span<const u8> written() const noexcept { return buf_.first(pos_); }

  template <typename T>
    requires std::is_trivially_copyable_v<T>
  [[nodiscard]] Result<void, BinaryError> write_le(const T& val) noexcept {
    if (buf_.size() - pos_ < sizeof(T))
      return Err(BinaryError::Overflow);
    store_le(buf_.data() + pos_, val);
    pos_ += sizeof(T);
    return {};
  }

  template <std::integral T>
  [[nodiscard]] Result<void, BinaryError> write_be(T val) noexcept {
    return write_le(std::byteswap(val));
  }

  [[nodiscard]] Result<void, BinaryError> write_bytes(std::span<const u8> src) noexcept {
    if (buf_.size() - pos_ < src.size())
      return Err(BinaryError::Overflow);
    if (!src.empty())
      std::memcpy(buf_.data() + pos_, src.data(), src.size());
    pos_ += src.size();
    return {};
  }

 private:
  std::span<u8> buf_;
  usize pos_;
};

}  // namespace gz
