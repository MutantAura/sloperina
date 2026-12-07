#pragma once

#include <string_view>

#include "core/containers.hpp"
#include "core/string.hpp"
#include "core/types.hpp"

namespace gz::app {

// Lightweight translation table (sd:/sloperinaGZ/lang/<name>.json or key=value fallback).
class LangTable {
 public:
  constexpr LangTable() noexcept = default;

  void clear() noexcept { entries_.clear(); }
  bool add(std::string_view en, std::string_view translated) noexcept;
  std::string_view translate(std::string_view en) const noexcept;
  usize count() const noexcept { return entries_.size(); }

 private:
  struct Entry {
    FixedString<48> key;
    FixedString<48> val;
  };
  FixedVec<Entry, 128> entries_{};
};

LangTable& lang_table() noexcept;

inline std::string_view tr(std::string_view en) noexcept { return lang_table().translate(en); }

}  // namespace gz::app
