#include "app/lang.hpp"

#include <array>

#include "core/text_formats.hpp"

namespace gz::app {

namespace {

constinit LangTable g_lang{};

// Folds common Latin-1 accented codepoints into ASCII so they render cleanly in both fonts.
char fold_latin1(u32 cp) noexcept {
  if (cp >= 0x20u && cp < 0x7Fu)
    return static_cast<char>(cp);
  switch (cp) {
    case 0xC0: case 0xC1: case 0xC2: case 0xC3: case 0xC4: case 0xC5: return 'A';
    case 0xC7: return 'C';
    case 0xC8: case 0xC9: case 0xCA: case 0xCB: return 'E';
    case 0xCC: case 0xCD: case 0xCE: case 0xCF: return 'I';
    case 0xD1: return 'N';
    case 0xD2: case 0xD3: case 0xD4: case 0xD5: case 0xD6: return 'O';
    case 0xD9: case 0xDA: case 0xDB: case 0xDC: return 'U';
    case 0xDF: return 's';
    case 0xE0: case 0xE1: case 0xE2: case 0xE3: case 0xE4: case 0xE5: return 'a';
    case 0xE7: return 'c';
    case 0xE8: case 0xE9: case 0xEA: case 0xEB: return 'e';
    case 0xEC: case 0xED: case 0xEE: case 0xEF: return 'i';
    case 0xF1: return 'n';
    case 0xF2: case 0xF3: case 0xF4: case 0xF5: case 0xF6: return 'o';
    case 0xF9: case 0xFA: case 0xFB: case 0xFC: return 'u';
    case 0xFD: case 0xFF: return 'y';
    default: return '?';
  }
}

void unescape_json_str(std::string_view raw, FixedString<48>& out) noexcept {
  out.clear();
  for (usize i = 0; i < raw.size() && out.size() + 1 < 48; ++i) {
    if (raw[i] == '\\' && i + 1 < raw.size()) {
      const char esc = raw[++i];
      if (esc == 'u' && i + 4 < raw.size()) {
        auto cp = parse_u64(sv_slice(raw, i + 1, 4), 16);
        i += 4;
        if (cp.has_value())
          out.push_back(fold_latin1(static_cast<u32>(*cp)));
      } else if (esc == 'n') {
        out.push_back(' ');
      } else {
        out.push_back(esc);
      }
    } else if ((static_cast<u8>(raw[i]) & 0xE0u) == 0xC0u && i + 1 < raw.size()) {
      const u32 cp = ((static_cast<u32>(raw[i]) & 0x1Fu) << 6) |
                     (static_cast<u32>(raw[i + 1]) & 0x3Fu);
      ++i;
      out.push_back(fold_latin1(cp));
    } else {
      out.push_back(raw[i]);
    }
  }
}

void extract_format_specs(std::string_view fmt, FixedString<32>& out) noexcept {
  out.clear();
  for (usize i = 0; i < fmt.size(); ++i) {
    if (fmt[i] != '%')
      continue;
    if (i + 1 < fmt.size() && fmt[i + 1] == '%') {
      ++i;
      continue;
    }
    ++i;
    while (i < fmt.size() && (fmt[i] == '-' || fmt[i] == '+' || fmt[i] == ' ' || fmt[i] == '#' ||
                              fmt[i] == '0' || (fmt[i] >= '0' && fmt[i] <= '9') || fmt[i] == '.')) {
      ++i;
    }
    while (i < fmt.size() && (fmt[i] == 'l' || fmt[i] == 'h' || fmt[i] == 'z')) {
      out.push_back(fmt[i]);
      ++i;
    }
    if (i < fmt.size())
      out.push_back(fmt[i]);
    out.push_back(',');
  }
}

}  // namespace

bool format_specs_compatible(std::string_view en, std::string_view translated) noexcept {
  FixedString<32> a, b;
  extract_format_specs(en, a);
  extract_format_specs(translated, b);
  return a.view() == b.view();
}

LangTable& lang_table() noexcept { return g_lang; }

bool LangTable::add(std::string_view en, std::string_view translated) noexcept {
  if (en.empty() || translated.empty())
    return false;
  for (auto& e : entries_) {
    if (e.key.view() == en) {
      e.val.assign(translated);
      return true;
    }
  }
  Entry e{};
  e.key.assign(en);
  e.val.assign(translated);
  return entries_.push_back(e);
}

bool LangTable::load_json(std::string_view json_text) noexcept {
  clear();
  usize i = 0;
  auto skip_ws = [&]() {
    while (i < json_text.size() &&
           (json_text[i] == ' ' || json_text[i] == '\t' || json_text[i] == '\r' ||
            json_text[i] == '\n' || json_text[i] == ',' || json_text[i] == ':')) {
      ++i;
    }
  };
  auto read_str = [&]() -> std::string_view {
    skip_ws();
    if (i >= json_text.size() || json_text[i] != '"')
      return {};
    const usize start = ++i;
    while (i < json_text.size()) {
      if (json_text[i] == '\\' && i + 1 < json_text.size()) {
        i += 2;
        continue;
      }
      if (json_text[i] == '"') {
        const usize end = i++;
        return sv_slice(json_text, start, end - start);
      }
      ++i;
    }
    return {};
  };

  while (i < json_text.size() && json_text[i] != '{')
    ++i;
  if (i >= json_text.size())
    return false;
  ++i;

  while (i < json_text.size()) {
    skip_ws();
    if (i >= json_text.size() || json_text[i] == '}')
      break;
    const std::string_view raw_k = read_str();
    const std::string_view raw_v = read_str();
    if (raw_k.empty())
      break;
    FixedString<48> k, v;
    unescape_json_str(raw_k, k);
    unescape_json_str(raw_v, v);
    if (!k.empty() && !v.empty())
      (void)add(k.view(), v.view());
  }
  return true;
}

bool LangTable::load_from_fs(platform::IFileSystem& fs, std::string_view lang_code) noexcept {
  clear();
  if (lang_code.empty() || lang_code == "en")
    return true;
  FixedString<128> path(platform::kSdDir);
  path.append("/lang/");
  path.append(lang_code);
  path.append(".json");
  std::array<u8, 8192> buf{};
  auto n = fs.read_file(path.view(), buf);
  if (!n.has_value() || *n == 0)
    return false;
  return load_json(std::string_view(reinterpret_cast<const char*>(buf.data()), *n));
}

std::string_view LangTable::translate(std::string_view en) const noexcept {
  for (const auto& e : entries_) {
    if (e.key.view() == en)
      return e.val.view();
  }
  return en;
}

std::string_view LangTable::translate_fmt(std::string_view en) const noexcept {
  const std::string_view t = translate(en);
  return format_specs_compatible(en, t) ? t : en;
}

}  // namespace gz::app
