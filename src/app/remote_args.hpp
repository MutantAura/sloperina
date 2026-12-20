#pragma once

#include <optional>
#include <span>
#include <string_view>

#include "core/string.hpp"
#include "core/types.hpp"

namespace gz::app {

// Reads a remote command's space-separated arguments in turn.
class ArgReader {
 public:
  constexpr explicit ArgReader(std::string_view args) noexcept : rest_(args) {}

  // The next word; empty when there are no more.
  constexpr std::string_view word() noexcept { return next_token(rest_); }

  // The next word as a decimal, hex or real number; nullopt when it is missing or not a number.
  constexpr std::optional<i64> dec() noexcept { return parse_i64(word()); }
  constexpr std::optional<u64> hex() noexcept { return parse_u64(word(), 16); }
  constexpr std::optional<f64> real() noexcept { return parse_f64(word()); }
  constexpr std::optional<i32> opt_i32() noexcept;
  constexpr std::optional<f64> opt_f64() noexcept { return real(); }
  constexpr std::optional<u64> opt_hex() noexcept { return hex(); }
  // Consumes the next token if it matches `name` (case-insensitive).
  constexpr bool flag(std::string_view name) noexcept {
    std::string_view probe = rest_;
    if (!iequals(next_token(probe), name))
      return false;
    rest_ = probe;
    return true;
  }

  // What is left after the words read so far.
  constexpr std::string_view rest() const noexcept { return rest_; }

 private:
  std::string_view rest_;
};

// "12", "-3", "+4", "0x1f": a whole number up to 2^32 - 1 in size (wrapping to i32 as the scripts'
// numbers always have); nullopt for anything else (including surrounding whitespace).
constexpr std::optional<i32> parse_int(std::string_view s) noexcept {
  if (s.empty() || ascii_space(s.front()) || ascii_space(s.back()))
    return std::nullopt;
  const bool negative = s.front() == '-';
  if (s.front() == '-' || s.front() == '+')
    s.remove_prefix(1);
  constexpr u64 kMax = 0xFFFFFFFFull;
  const auto value = parse_u64_core(s, 0);
  if (!value || *value > kMax)
    return std::nullopt;
  const u32 bits = static_cast<u32>(negative ? 0u - static_cast<u32>(*value) : static_cast<u32>(*value));
  return static_cast<i32>(bits);
}

constexpr std::optional<i32> ArgReader::opt_i32() noexcept { return parse_int(word()); }

// Alias for gz::parse_f64 (rejects surrounding whitespace; retained for src/features/ callers).
constexpr std::optional<f64> parse_decimal(std::string_view s) noexcept {
  if (s.empty() || ascii_space(s.front()) || ascii_space(s.back()))
    return std::nullopt;
  return parse_f64(s);
}

// The hex digits at the start of `s` (after an optional "0x"), up to the first that isn't one.
constexpr u64 parse_hex_prefix(std::string_view s) noexcept {
  if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
    s.remove_prefix(2);
  u64 v = 0;
  for (const char c : s) {
    const int d = ascii_hex_digit(c);
    if (d < 0)
      break;
    v = v * 16 + static_cast<u64>(d);
  }
  return v;
}

// Calls `fn(line)` for each '\n'-separated line of `text`.
template <typename Fn>
constexpr void for_each_line(std::string_view text, Fn&& fn) noexcept {
  while (!text.empty()) {
    const usize nl = text.find('\n');
    fn(sv_slice(text, 0, nl));
    text = nl == std::string_view::npos ? std::string_view{} : sv_slice(text, nl + 1);
  }
}

// A remote verb's reply is lines of text. Each becomes a result line of the script, "<line> ok
// <text>"; the last one is "err" when the verb returns false. A line written as "err: <text>" is
// an error wherever it is, "ok: <text>" is ok whatever it says, and "| <text>" is a row of a list
// that comes before its result ("<line> | <text>").

// Writes "err: ", the parts and a newline to out. Returns false.
template <typename... Parts>
bool reply_err(StringSink& out, const Parts&... parts) noexcept {
  out.cat("err: ", parts..., '\n');
  return false;
}

// Formats a reply line as printf does, with a newline ("err: " first when not `ok`). Returns `ok`.
bool reply_printf(StringSink& out, bool ok, const char* fmt, ...) noexcept
    __attribute__((format(printf, 3, 4)));

// A string_view's length for printf's "%.*s".
constexpr int pf_len(std::string_view s) noexcept { return static_cast<int>(s.size()); }

// A remote script verb answered by a free function, which returns false when the verb failed.
struct RemoteVerb {
  std::string_view name;
  bool (*run)(std::string_view args, StringSink& out) noexcept;
};

// The verb in `verbs` named `cmd` (in any case); nullptr when there is none.
template <typename Verb>
const Verb* find_verb(std::span<const Verb> verbs, std::string_view cmd) noexcept {
  for (const Verb& v : verbs)
    if (iequals(v.name, cmd))
      return &v;
  return nullptr;
}

// Runs the verb in `verbs` named `cmd`: nullopt when there is none, otherwise whether it worked.
inline std::optional<bool> run_verb(std::span<const RemoteVerb> verbs, std::string_view cmd,
                                    std::string_view args, StringSink& out) noexcept {
  if (const RemoteVerb* v = find_verb(verbs, cmd))
    return v->run(args, out);
  return std::nullopt;
}

}  // namespace gz::app
