#pragma once

#include <array>
#include <string_view>

#include "core/containers.hpp"
#include "core/string.hpp"
#include "core/types.hpp"
#include "platform/fs.hpp"

namespace gz::app {

inline constexpr std::array<std::string_view, 15> kLangCodes = {
    "en", "de", "es", "fr", "it", "ja", "ko", "nl", "pt", "ru", "zh-Hans", "zh-Hant", "pl", "sv",
    "tr",
};

// Checks that two printf-style format strings have identical conversion specifier sequences.
bool format_specs_compatible(std::string_view en, std::string_view translated) noexcept;

// Lightweight translation table (ootgz:/sloperinaGZ/lang/<code>.json).
class LangTable {
 public:
  constexpr LangTable() noexcept = default;

  void clear() noexcept { entries_.clear(); }
  bool add(std::string_view en, std::string_view translated) noexcept;
  bool load_json(std::string_view json_text) noexcept;
  bool load_from_fs(platform::IFileSystem& fs, std::string_view lang_code) noexcept;
  std::string_view translate(std::string_view en) const noexcept;
  std::string_view translate_fmt(std::string_view en) const noexcept;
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
inline std::string_view trf(std::string_view en) noexcept { return lang_table().translate_fmt(en); }

}  // namespace gz::app
