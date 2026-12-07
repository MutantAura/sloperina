#pragma once

#include <string_view>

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
  virtual void visit_bind(std::string_view key, u32& bind_value) noexcept = 0;
};

struct CoreSettings {
  i32 menu_scale = 2;
  bool frame_advance = false;
  bool remote_control = false;
  bool dirty = false;
};

CoreSettings& core_settings() noexcept;

inline constexpr std::string_view kSettingsDir = "sd:/sloperinaGZ";
inline constexpr std::string_view kSettingsPath = "sd:/sloperinaGZ/settings.ini";

Result<void, platform::FsError> load_settings(platform::IFileSystem& fs) noexcept;
Result<void, platform::FsError> save_settings(platform::IFileSystem& fs) noexcept;

}  // namespace gz::app
