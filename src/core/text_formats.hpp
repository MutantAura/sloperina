#pragma once

#include <optional>
#include <string_view>

#include "core/string.hpp"
#include "core/types.hpp"

namespace gz {

// Splits text into lines without allocating.
// TODO(PORT_TODO PT-02): Replace .substr() calls in LineTokenizer & parse_ini_line with
// non-throwing sv_slice / remove_prefix so std::__throw_out_of_range_fmt is not pulled in.
class LineTokenizer {
 public:
  constexpr explicit LineTokenizer(std::string_view text) noexcept : rest_(text) {}

  constexpr std::optional<std::string_view> next() noexcept {
    if (done_)
      return std::nullopt;
    const usize nl = rest_.find('\n');
    if (nl == std::string_view::npos) {
      done_ = true;
      auto out = rest_;
      if (!out.empty() && out.back() == '\r')
        out.remove_suffix(1);
      rest_ = {};
      return out;
    }
    auto line = rest_.substr(0, nl);
    if (!line.empty() && line.back() == '\r')
      line.remove_suffix(1);
    rest_.remove_prefix(nl + 1);
    return line;
  }

 private:
  std::string_view rest_;
  bool done_ = false;
};

struct IniEntry {
  std::string_view key;
  std::string_view value;
};

// Parses a single INI line ("key = value"), ignoring blank lines and '#' / ';' comments.
constexpr std::optional<IniEntry> parse_ini_line(std::string_view raw) noexcept {
  const auto line = trim_ascii(raw);
  if (line.empty() || line.front() == '#' || line.front() == ';' || line.front() == '[')
    return std::nullopt;
  const usize eq = line.find('=');
  if (eq == std::string_view::npos)
    return std::nullopt;
  const auto key = trim_ascii(line.substr(0, eq));
  if (key.empty())
    return std::nullopt;
  const auto val = trim_ascii(line.substr(eq + 1));
  return IniEntry{key, val};
}

}  // namespace gz
