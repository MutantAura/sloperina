#include "app/settings.hpp"

#include <array>

#include "app/binds.hpp"
#include "app/feature.hpp"
#include "core/text_formats.hpp"

namespace gz::app {

namespace {

constinit CoreSettings g_core_settings{};

class LoadVisitor final : public SettingsVisitor {
 public:
  constexpr LoadVisitor(std::string_view k, std::string_view v) noexcept : key_(k), val_(v) {}

  bool is_loading() const noexcept override { return true; }

  void visit_bool(std::string_view key, bool& value) noexcept override {
    if (key != key_)
      return;
    if (val_ == "1" || iequals(val_, "true") || iequals(val_, "on"))
      value = true;
    else if (val_ == "0" || iequals(val_, "false") || iequals(val_, "off"))
      value = false;
  }

  void visit_i32(std::string_view key, i32& value) noexcept override {
    if (key != key_)
      return;
    if (auto parsed = parse_i64(val_, 0); parsed.has_value())
      value = static_cast<i32>(*parsed);
  }

  void visit_u32(std::string_view key, u32& value) noexcept override {
    if (key != key_)
      return;
    if (auto parsed = parse_u64(val_, 0); parsed.has_value())
      value = static_cast<u32>(*parsed);
  }

  void visit_bind(std::string_view key, u32& bind_value) noexcept override {
    if (key != key_)
      return;
    if (auto parsed = parse_bind(val_); parsed.has_value())
      bind_value = *parsed;
  }

 private:
  std::string_view key_;
  std::string_view val_;
};

class SaveVisitor final : public SettingsVisitor {
 public:
  constexpr SaveVisitor(char* buf, usize cap) noexcept : buf_(buf), cap_(cap) {}

  bool is_loading() const noexcept override { return false; }

  void visit_bool(std::string_view key, bool& value) noexcept override {
    append(key);
    append("=");
    append(value ? "1\n" : "0\n");
  }

  void visit_i32(std::string_view key, i32& value) noexcept override {
    append(key);
    append("=");
    append_i64(value);
    append("\n");
  }

  void visit_u32(std::string_view key, u32& value) noexcept override {
    append(key);
    append("=0x");
    append_hex32(value);
    append("\n");
  }

  void visit_bind(std::string_view key, u32& bind_value) noexcept override {
    append(key);
    append("=");
    const auto formatted = format_bind(bind_value);
    append(formatted.view());
    append("\n");
  }

  usize written() const noexcept { return pos_; }

 private:
  void append(std::string_view s) noexcept {
    for (char c : s) {
      if (pos_ + 1 < cap_)
        buf_[pos_++] = c;
    }
    if (cap_ > 0)
      buf_[pos_] = '\0';
  }

  // TODO(PORT_TODO PT-08): Replace hand-rolled append_i64/append_hex32 with freestanding
  // <charconv> std::to_chars in core/string.hpp.
  void append_i64(i64 v) noexcept {
    std::array<char, 24> tmp{};
    usize n = 0;
    u64 mag = 0;
    if (v < 0) {
      append("-");
      mag = static_cast<u64>(-(v + 1)) + 1ull;
    } else {
      mag = static_cast<u64>(v);
    }
    do {
      tmp[n++] = static_cast<char>('0' + (mag % 10u));
      mag /= 10u;
    } while (mag > 0);
    while (n > 0) {
      const char ch = tmp[--n];
      append({&ch, 1});
    }
  }

  void append_hex32(u32 v) noexcept {
    constexpr std::string_view kHex = "0123456789ABCDEF";
    std::array<char, 8> tmp{};
    for (int i = 7; i >= 0; --i) {
      tmp[static_cast<usize>(i)] = kHex[v & 0xFu];
      v >>= 4;
    }
    append({tmp.data(), tmp.size()});
  }

  char* buf_;
  usize cap_;
  usize pos_ = 0;
};

void visit_all_settings(SettingsVisitor& v) noexcept {
  v.visit_i32("menu_scale", g_core_settings.menu_scale);
  v.visit_bool("frame_advance", g_core_settings.frame_advance);
  v.visit_bool("remote_control", g_core_settings.remote_control);
  for (usize i = 0; i < kCommandCount; ++i) {
    u32 b = binds().bind(kCommandMeta[i].id);
    v.visit_bind(kCommandMeta[i].key, b);
    if (v.is_loading())
      binds().set_bind(kCommandMeta[i].id, b);
  }
  for (Feature* f : feature_registry()) {
    if (f)
      f->on_settings(v);
  }
}

}  // namespace

CoreSettings& core_settings() noexcept { return g_core_settings; }

Result<void, platform::FsError> load_settings(platform::IFileSystem& fs) noexcept {
  std::array<u8, 8192> buf{};
  auto n = fs.read_file(kSettingsPath, buf);
  if (!n.has_value())
    return Err(n.error());

  const std::string_view text(reinterpret_cast<const char*>(buf.data()), *n);
  // TODO(PORT_TODO PT-06): Parse INI entries into a small table once and traverse features once
  // instead of O(lines * keys) virtual dispatch per load.
  LineTokenizer tok(text);
  while (auto line = tok.next()) {
    auto entry = parse_ini_line(*line);
    if (!entry.has_value())
      continue;
    LoadVisitor lv(entry->key, entry->value);
    visit_all_settings(lv);
  }
  g_core_settings.dirty = false;
  return {};
}

Result<void, platform::FsError> save_settings(platform::IFileSystem& fs) noexcept {
  auto dir = fs.create_dir(kSettingsDir);
  if (!dir.has_value())
    return Err(dir.error());

  std::array<char, 8192> buf{};
  SaveVisitor sv(buf.data(), buf.size());
  visit_all_settings(sv);

  auto wr = fs.write_file(
      kSettingsPath,
      std::span<const u8>(reinterpret_cast<const u8*>(buf.data()), sv.written()));
  if (!wr.has_value())
    return Err(wr.error());
  g_core_settings.dirty = false;
  return {};
}

}  // namespace gz::app
