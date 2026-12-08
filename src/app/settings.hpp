#pragma once

#include <string_view>
#include <type_traits>
#include <utility>

#include "core/string.hpp"
#include "core/types.hpp"
#include "platform/fs.hpp"

namespace gz::app {

// Bidirectional INI visitor: features declare their settings keys once in on_settings()
// and automatically get both load and save without drift.
class SettingsVisitor {
 protected:
  ~SettingsVisitor() = default;

 public:
  virtual bool is_loading() const noexcept = 0;
  virtual void visit(std::string_view key, bool& value) noexcept = 0;
  virtual void visit(std::string_view key, i32& value) noexcept = 0;
  virtual void visit(std::string_view key, u32& value) noexcept = 0;

  template <typename Enum>
    requires std::is_enum_v<Enum>
  void visit(std::string_view key, Enum& value) noexcept {
    i32 raw = static_cast<i32>(std::to_underlying(value));
    visit(key, raw);
    if (is_loading())
      value = static_cast<Enum>(raw);
  }
  virtual void visit_bind(std::string_view key, u32& bind_value) noexcept = 0;
  virtual void visit_string(std::string_view key, FixedString<64>& value) noexcept {
    (void)key;
    (void)value;
  }
};

struct CoreSettings {
  i32 menu_scale = 0;  // 0 = auto, 32 = small (2x), 40 = medium (2.5x), 48 = large (3x)
  i32 menu_opacity = 60;  // 0..100 (default 60 -> 84% box density)
  i32 lang_index = 0;
  i32 settings_version = 1;
  bool frame_advance = false;
  bool frame_advance_in_pause = false;
  bool pause_display = true;
  bool fa_buffer_input = true;
  bool remote_control = false;
  bool system_keyboard = true;
  bool hide_in_game_menus = true;
  bool hide_over_item_wheel = true;
  bool hide_world_over_item_wheel = false;
  bool watches_while_exploring = true;
  bool input_display_while_exploring = true;
  bool watch_box_header = true;
  bool dirty = false;
};

CoreSettings& core_settings() noexcept;

inline constexpr std::string_view kSettingsDir = "sd:/sloperinaGZ";
inline constexpr std::string_view kSettingsPath = "sd:/sloperinaGZ/settings.ini";
inline constexpr std::string_view kLegacySettingsPath = "sd:/ootgz/settings.ini";
inline constexpr std::string_view kLogFilePath = "sd:/sloperinaGZ/log.txt";

Result<void, platform::FsError> load_settings(platform::IFileSystem& fs) noexcept;
Result<void, platform::FsError> save_settings(platform::IFileSystem& fs) noexcept;

// Periodically flushes platform::log_take_pending() to sd:/sloperinaGZ/log.txt.
void settings_log_frame(platform::IFileSystem& fs) noexcept;

}  // namespace gz::app
