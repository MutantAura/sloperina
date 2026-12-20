#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <concepts>
#include <cstdarg>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>

#include "core/types.hpp"

namespace gz {

// Formatting tags for StringSink::cat.
// Hex digits of `v`, zero-padded to `width`.
struct Hex {
  u64 v = 0;
  usize width = 0;
  bool upper = true;
  template <std::unsigned_integral T>
  constexpr Hex(T val, usize w = 0, bool up = true) noexcept : v(val), width(w), upper(up) {}
};
// `v` with exactly `decimals` digits after the point (0..9), as printf's "%.*f".
struct Fixed {
  f64 v;
  int decimals;
};
// Decimal `v` right-aligned in `width` columns; fill '0' zero-pads after any '-' sign.
struct Pad {
  u64 mag = 0;
  bool neg = false;
  usize width = 0;
  char fill = ' ';
  template <std::integral T>
    requires(!std::same_as<T, bool>)
  constexpr Pad(T val, usize w, char f = ' ') noexcept
      : mag(std::signed_integral<T> && val < 0
                ? u64{0} - static_cast<u64>(static_cast<i64>(val))
                : static_cast<u64>(static_cast<std::make_unsigned_t<T>>(val))),
        neg(std::signed_integral<T> && val < 0),
        width(w),
        fill(f) {}
};

// Non-owning, fixed-capacity, null-terminated string builder view over any char buffer.
class StringSink {
 public:
  constexpr explicit StringSink(std::span<char> buf) noexcept
      : data_(buf.data()), cap_(buf.size()), len_(&local_len_) {
    if (cap_ > 0)
      data_[0] = '\0';
  }

  constexpr StringSink(char* buf, usize cap, usize* external_len) noexcept
      : data_(buf), cap_(cap), len_(external_len) {}

  constexpr bool push_back(char c) noexcept {
    if (cap_ == 0 || *len_ + 1 >= cap_)
      return false;
    data_[(*len_)++] = c;
    data_[*len_] = '\0';
    return true;
  }

  constexpr usize append(std::string_view sv) noexcept {
    if consteval {
      if (cap_ == 0)
        return 0;
      const usize n = std::min(sv.size(), (cap_ - 1) - *len_);
      for (usize i = 0; i < n; ++i)
        data_[*len_ + i] = sv[i];
      *len_ += n;
      data_[*len_] = '\0';
      return n;
    } else {
      return append_bytes(sv.data(), sv.size());
    }
  }

  // Appends `val` in `base` (2..36).
  template <std::integral T>
    requires(!std::same_as<T, bool>)
  constexpr usize append_int(T val, int base = 10) noexcept {
    const bool neg = std::signed_integral<T> && val < 0;
    const u64 wide = static_cast<u64>(static_cast<std::make_unsigned_t<T>>(val));
    const u64 mag = neg ? u64{0} - static_cast<u64>(static_cast<i64>(val)) : wide;
    return append_number(mag, neg, static_cast<u32>(base), 0, ' ', false);
  }

  GZ_OUTLINE usize append_vprintf(const char* fmt, std::va_list ap) noexcept {
    if (cap_ == 0 || *len_ + 1 >= cap_)
      return 0;
    const usize avail = cap_ - *len_;
    const int n = __builtin_vsnprintf(data_ + *len_, avail, fmt, ap);
    if (n <= 0) {
      data_[*len_] = '\0';
      return 0;
    }
    const usize wrote = std::min(static_cast<usize>(n), avail - 1);
    *len_ += wrote;
    data_[*len_] = '\0';
    return wrote;
  }

  usize printf(const char* fmt, ...) noexcept __attribute__((format(printf, 2, 3))) {
    std::va_list ap;
    va_start(ap, fmt);
    const usize wrote = append_vprintf(fmt, ap);
    va_end(ap);
    return wrote;
  }

  // printf's "%.<decimals>f".
  usize append_fixed(f64 val, int decimals) noexcept {
    return printf("%.*f", std::clamp(decimals, 0, 9), val);
  }

  // Appends each argument in order; returns the total chars written. Accepts strings (anything
  // convertible to std::string_view), char, integers (decimal; bool is rejected), Hex, Fixed and
  // Pad. Floating-point values must be wrapped in Fixed so the decimals are chosen at the call site.
  template <typename... Args>
  constexpr usize cat(const Args&... args) noexcept {
    usize n = 0;
    ((n += put(args)), ...);
    return n;
  }

  constexpr const char* c_str() const noexcept { return cap_ > 0 ? data_ : ""; }
  constexpr usize size() const noexcept { return *len_; }
  constexpr bool empty() const noexcept { return *len_ == 0; }
  constexpr usize capacity() const noexcept { return cap_ > 0 ? cap_ - 1 : 0; }
  constexpr std::string_view view() const noexcept { return {data_, *len_}; }
  constexpr operator std::string_view() const noexcept { return view(); }

 private:
  template <typename T>
  constexpr usize put(const T& v) noexcept {
    if constexpr (std::is_same_v<T, char>) {
      return put_char(v);
    } else if constexpr (std::is_same_v<T, bool>) {
      static_assert(!std::is_same_v<T, bool>, "spell bools out explicitly");
      return 0;
    } else if constexpr (std::is_floating_point_v<T>) {
      static_assert(!std::is_floating_point_v<T>, "wrap floating-point values in Fixed");
      return 0;
    } else if constexpr (std::signed_integral<T>) {
      return put_signed(v);
    } else if constexpr (std::integral<T>) {
      return put_unsigned(v);
    } else if constexpr (std::is_same_v<T, Fixed>) {
      return append_fixed(v.v, v.decimals);
    } else if constexpr (std::is_same_v<T, Hex>) {
      return append_number(v.v, false, 16, v.width, '0', v.upper);
    } else if constexpr (std::is_same_v<T, Pad>) {
      return append_number(v.mag, v.neg, 10, v.width, v.fill, false);
    } else {
      return append(std::string_view(v));
    }
  }

  // cat()'s commonest arguments, each a call with one value.
  GZ_OUTLINE constexpr usize put_char(char c) noexcept { return push_back(c) ? 1u : 0u; }
  GZ_OUTLINE constexpr usize put_signed(i64 v) noexcept { return append_int(v); }
  GZ_OUTLINE constexpr usize put_unsigned(u64 v) noexcept { return append_int(v); }

  // The run-time body of append(): one copy shared by every caller.
  GZ_OUTLINE usize append_bytes(const char* src, usize size) noexcept {
    if (cap_ == 0)
      return 0;
    const usize n = std::min(size, (cap_ - 1) - *len_);
    if (n > 0)
      std::memcpy(data_ + *len_, src, n);
    *len_ += n;
    data_[*len_] = '\0';
    return n;
  }

  // `mag` in `base`, with a '-' when `neg`, right-aligned in `width` columns of `fill`; fill '0'
  // goes between the sign and the digits.
  GZ_OUTLINE constexpr usize append_number(u64 mag, bool neg, u32 base, usize width, char fill,
                                           bool upper) noexcept {
    const char ten = upper ? 'A' : 'a';
    std::array<char, 65> tmp{};
    usize at = tmp.size();
    do {
      const u32 digit = static_cast<u32>(mag % base);
      tmp[--at] = static_cast<char>(digit < 10 ? '0' + digit : ten + (digit - 10));
      mag /= base;
    } while (mag != 0);
    usize written = 0;
    if (neg && fill == '0') {
      written += push_back('-') ? 1u : 0u;
      width = width > 0 ? width - 1 : 0;
    } else if (neg) {
      tmp[--at] = '-';
    }
    const usize n = tmp.size() - at;
    for (usize i = n; i < width && push_back(fill); ++i)
      ++written;
    return written + append(std::string_view(tmp.data() + at, n));
  }

  char* data_ = nullptr;
  usize cap_ = 0;
  usize* len_ = &local_len_;
  usize local_len_ = 0;
};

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

  constexpr void assign(std::string_view sv) noexcept {
    const usize n = std::min(sv.size(), Capacity - 1);
    if (n > 0) {
      if consteval {
        std::array<char, Capacity> tmp{};
        for (usize i = 0; i < n; ++i)
          tmp[i] = sv[i];
        for (usize i = 0; i < n; ++i)
          buf_[i] = tmp[i];
      } else {
        std::memmove(buf_.data(), sv.data(), n);
      }
    }
    len_ = n;
    buf_[len_] = '\0';
  }

  constexpr bool push_back(char c) noexcept { return sink().push_back(c); }

  constexpr void pop_back() noexcept {
    if (len_ > 0)
      buf_[--len_] = '\0';
  }

  constexpr usize append(std::string_view sv) noexcept { return sink().append(sv); }

  // Formatting appender forwarding to the sink view (see StringSink::cat).
  template <typename... Args>
  constexpr usize cat(const Args&... args) noexcept { return sink().cat(args...); }

  constexpr StringSink sink() noexcept { return StringSink(buf_.data(), Capacity, &len_); }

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

// Non-throwing replacement for std::string_view::substr() (avoids std::__throw_out_of_range_fmt).
constexpr std::string_view sv_slice(std::string_view s, usize pos,
                                    usize len = std::string_view::npos) noexcept {
  if (pos >= s.size())
    return {};
  return {s.data() + pos, std::min(len, s.size() - pos)};
}

// Copies `src` into fixed null-terminated char array `dst`, truncating cleanly.
template <usize N>
constexpr void copy_to_array(std::array<char, N>& dst, std::string_view src) noexcept {
  static_assert(N >= 1);
  const usize n = std::min(src.size(), N - 1);
  std::copy_n(src.begin(), n, dst.begin());
  dst[n] = '\0';
}

// View of a fixed-capacity, possibly non-null-terminated C string buffer.
constexpr std::string_view cstr_view(const char* s, usize cap) noexcept {
  if (!s)
    return {};
  usize n = 0;
  while (n < cap && s[n] != '\0')
    ++n;
  return {s, n};
}

constexpr int ascii_hex_digit(char c) noexcept {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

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

constexpr bool istarts_with(std::string_view s, std::string_view prefix) noexcept {
  return s.size() >= prefix.size() && iequals(sv_slice(s, 0, prefix.size()), prefix);
}

// True when `needle` occurs anywhere in `hay`, ignoring ASCII case; "" occurs in every string.
constexpr bool icontains(std::string_view hay, std::string_view needle) noexcept {
  return std::ranges::contains_subrange(hay, needle, {}, ascii_lower, ascii_lower);
}

constexpr std::optional<u64> parse_u64_core(std::string_view s, u32 base = 10) noexcept {
  if (s.empty())
    return std::nullopt;
  const bool has_hex_prefix = s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
  if (base == 0) {
    base = has_hex_prefix ? 16u : 10u;
    if (has_hex_prefix)
      s.remove_prefix(2);
  } else if (base == 16 && has_hex_prefix) {
    s.remove_prefix(2);
  }
  if (s.empty() || base < 2 || base > 16)
    return std::nullopt;

  u64 acc = 0;
  for (char c : s) {
    const int d_signed = ascii_hex_digit(c);
    if (d_signed < 0)
      return std::nullopt;
    const u32 d = static_cast<u32>(d_signed);
    if (d >= base)
      return std::nullopt;
    if (acc > (UINT64_MAX - d) / base)
      return std::nullopt;
    acc = acc * base + d;
  }
  return acc;
}

constexpr std::optional<u64> parse_u64(std::string_view s, u32 base = 10) noexcept {
  return parse_u64_core(trim_ascii(s), base);
}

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
  auto mag = parse_u64_core(s, base);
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

// Consumes a plain decimal real ("-12", "3.5", "+.25") from the front of `s`; no exponents, inf
// or nan. Exact-mantissa division avoids binary 0.1 accumulation drift.
constexpr std::optional<f64> consume_f64(std::string_view& s) noexcept {
  std::string_view t = s;
  bool neg = false;
  if (!t.empty() && (t.front() == '-' || t.front() == '+')) {
    neg = t.front() == '-';
    t.remove_prefix(1);
  }
  u64 mant = 0;
  u32 mant_digits = 0;
  u32 frac_digits = 0;
  u32 extra_frac = 0;
  bool seen_dot = false;
  bool any_digit = false;
  f64 extra_int = 1.0;
  while (!t.empty()) {
    const char c = t.front();
    if (c == '.' && !seen_dot) {
      seen_dot = true;
      t.remove_prefix(1);
    } else if (c >= '0' && c <= '9') {
      any_digit = true;
      const u32 d = static_cast<u32>(c - '0');
      if (mant_digits < 18) {
        mant = mant * 10 + d;
        if (mant_digits > 0 || d != 0)
          ++mant_digits;
        if (seen_dot) {
          if (frac_digits < 15)
            ++frac_digits;
          else
            ++extra_frac;
        }
      } else if (!seen_dot) {
        extra_int *= 10.0;
      }
      t.remove_prefix(1);
    } else {
      break;
    }
  }
  if (!any_digit)
    return std::nullopt;
  constexpr std::array<f64, 16> kTens = {
      1.0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15,
  };
  f64 val = (static_cast<f64>(mant) * extra_int) / kTens[frac_digits];
  for (u32 i = 0; i < extra_frac; ++i)
    val /= 10.0;
  s = t;
  return neg ? -val : val;
}

// Parses a plain decimal real ("-12", "3.5", "+.25"); no exponents, inf or nan. Whitespace around
// the number is ignored; anything else fails.
constexpr std::optional<f64> parse_f64(std::string_view s) noexcept {
  s = trim_ascii(s);
  const auto val = consume_f64(s);
  return (val.has_value() && s.empty()) ? val : std::nullopt;
}

// Pops the next whitespace-separated token off the front of `rest` (empty when none remain).
constexpr std::string_view next_token(std::string_view& rest) noexcept {
  rest = trim_ascii(rest);
  usize n = 0;
  while (n < rest.size() && !ascii_space(rest[n]))
    ++n;
  const std::string_view tok = sv_slice(rest, 0, n);
  rest = trim_ascii(sv_slice(rest, n));
  return tok;
}

}  // namespace gz
