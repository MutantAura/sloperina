#pragma once

#include <bit>
#include <concepts>
#include <cstring>
#include <span>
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
    static_assert(std::endian::native == std::endian::little,
                  "BinaryReader assumes little-endian platform");
    if (remaining() < sizeof(T))
      return Err(BinaryError::EndOfBuffer);
    T val{};
    std::memcpy(&val, buf_.data() + pos_, sizeof(T));
    pos_ += sizeof(T);
    return val;
  }

  template <std::integral T>
  [[nodiscard]] Result<T, BinaryError> read_be() noexcept {
    return read_le<T>().transform([](T v) { return std::byteswap(v); });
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
  constexpr usize remaining() const noexcept { return buf_.size() - pos_; }
  constexpr std::span<const u8> written() const noexcept { return buf_.first(pos_); }

  template <typename T>
    requires std::is_trivially_copyable_v<T>
  [[nodiscard]] Result<void, BinaryError> write_le(const T& val) noexcept {
    static_assert(std::endian::native == std::endian::little,
                  "BinaryWriter assumes little-endian platform");
    if (remaining() < sizeof(T))
      return Err(BinaryError::Overflow);
    std::memcpy(buf_.data() + pos_, &val, sizeof(T));
    pos_ += sizeof(T);
    return {};
  }

  template <std::integral T>
  [[nodiscard]] Result<void, BinaryError> write_be(T val) noexcept {
    const T be = std::byteswap(val);
    return write_le(be);
  }

  [[nodiscard]] Result<void, BinaryError> write_be16(u16 val) noexcept { return write_be<u16>(val); }
  [[nodiscard]] Result<void, BinaryError> write_be32(u32 val) noexcept { return write_be<u32>(val); }

  [[nodiscard]] Result<void, BinaryError> write_bytes(std::span<const u8> src) noexcept {
    if (remaining() < src.size())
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
