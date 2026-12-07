#pragma once

#include <array>
#include <optional>
#include <string_view>

#include "core/types.hpp"

namespace gz {

// Fixed-capacity, null-terminated, freestanding string (zero heap allocations).
template <usize Capacity>
class FixedString {
  static_assert(Capacity >= 1);

 public:
  constexpr FixedString() noexcept { buf_[0] = '\0'; }

  constexpr explicit FixedString(std::string_view sv) noexcept { assign(sv); }

  constexpr void clear() noexcept {
    len_ = 0;
    buf_[0] = '\0';
  }

  // TODO(PORT_TODO PT-05): Fix self-aliasing when sv slices buf_ (use if consteval loop / memmove).
  // TODO(PORT_TODO PT-08): Add freestanding <charconv> append_int/append_hex (or a StringSink
  // view over std::span<char>) to replace duplicated formatters in menu/settings/remote.
  constexpr void assign(std::string_view sv) noexcept {
    clear();
    append(sv);
  }

  constexpr bool push_back(char c) noexcept {
    if (len_ + 1 >= Capacity)
      return false;
    buf_[len_++] = c;
    buf_[len_] = '\0';
    return true;
  }

  constexpr void pop_back() noexcept {
    if (len_ > 0)
      buf_[--len_] = '\0';
  }

  constexpr usize append(std::string_view sv) noexcept {
    const usize avail = (Capacity - 1) - len_;
    const usize n = sv.size() < avail ? sv.size() : avail;
    for (usize i = 0; i < n; ++i)
      buf_[len_ + i] = sv[i];
    len_ += n;
    buf_[len_] = '\0';
    return n;
  }

  constexpr const char* c_str() const noexcept { return buf_.data(); }
  constexpr char* data() noexcept { return buf_.data(); }
  constexpr usize size() const noexcept { return len_; }
  constexpr bool empty() const noexcept { return len_ == 0; }
  constexpr usize capacity() const noexcept { return Capacity - 1; }
  constexpr std::string_view view() const noexcept { return {buf_.data(), len_}; }
  constexpr operator std::string_view() const noexcept { return view(); }

  constexpr bool operator==(std::string_view other) const noexcept { return view() == other; }

 private:
  std::array<char, Capacity> buf_{};
  usize len_ = 0;
};

// TODO(PORT_TODO PT-02): Add non-throwing sv_slice(sv, pos, len) here so callers stop using
// std::string_view::substr() and pulling in std::__throw_out_of_range_fmt.
constexpr char ascii_lower(char c) noexcept {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

constexpr bool ascii_space(char c) noexcept {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

constexpr std::string_view trim_ascii(std::string_view s) noexcept {
  while (!s.empty() && ascii_space(s.front()))
    s.remove_prefix(1);
  while (!s.empty() && ascii_space(s.back()))
    s.remove_suffix(1);
  return s;
}

constexpr bool iequals(std::string_view a, std::string_view b) noexcept {
  if (a.size() != b.size())
    return false;
  for (usize i = 0; i < a.size(); ++i) {
    if (ascii_lower(a[i]) != ascii_lower(b[i]))
      return false;
  }
  return true;
}

constexpr std::optional<u64> parse_u64(std::string_view s, u32 base = 10) noexcept {
  s = trim_ascii(s);
  if (s.empty())
    return std::nullopt;
  if (base == 0) {
    if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
      base = 16;
      s.remove_prefix(2);
    } else {
      base = 10;
    }
  } else if (base == 16 && s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
    s.remove_prefix(2);
  }
  if (s.empty() || base < 2 || base > 16)
    return std::nullopt;

  u64 acc = 0;
  for (char c : s) {
    u32 d = 0;
    if (c >= '0' && c <= '9')
      d = static_cast<u32>(c - '0');
    else if (c >= 'a' && c <= 'f')
      d = static_cast<u32>(c - 'a' + 10);
    else if (c >= 'A' && c <= 'F')
      d = static_cast<u32>(c - 'A' + 10);
    else
      return std::nullopt;
    if (d >= base)
      return std::nullopt;
    if (acc > (UINT64_MAX - d) / base)
      return std::nullopt;
    acc = acc * base + d;
  }
  return acc;
}

// TODO(PORT_TODO PT-05): Calling parse_u64() re-trims whitespace after '-'/'+', so "-   5"
// currently parses as -5. Factor out an untrimmed parse_u64_core().
constexpr std::optional<i64> parse_i64(std::string_view s, u32 base = 10) noexcept {
  s = trim_ascii(s);
  if (s.empty())
    return std::nullopt;
  bool neg = false;
  if (s.front() == '-') {
    neg = true;
    s.remove_prefix(1);
  } else if (s.front() == '+') {
    s.remove_prefix(1);
  }
  auto mag = parse_u64(s, base);
  if (!mag.has_value())
    return std::nullopt;
  if (!neg) {
    if (*mag > static_cast<u64>(INT64_MAX))
      return std::nullopt;
    return static_cast<i64>(*mag);
  }
  if (*mag > static_cast<u64>(INT64_MAX) + 1ull)
    return std::nullopt;
  if (*mag == static_cast<u64>(INT64_MAX) + 1ull)
    return INT64_MIN;
  return -static_cast<i64>(*mag);
}

}  // namespace gz
