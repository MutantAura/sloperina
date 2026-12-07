#pragma once

#include <string_view>

#include "core/string.hpp"
#include "core/types.hpp"
#include "platform/fs.hpp"

namespace gz::app {

// Bidirectional INI visitor: features declare their settings keys once in on_settings()
// and automatically get both load and save without drift.
class SettingsVisitor {
 public:
  // TODO(PORT_TODO PT-01): Make destructor protected & non-virtual.
  // TODO(PORT_TODO PT-06): Unify visit_bool/visit_i32/visit_u32 into overloaded visit(key, T&).
  virtual ~SettingsVisitor() = default;
  virtual bool is_loading() const noexcept = 0;
  virtual void visit_bool(std::string_view key, bool& value) noexcept = 0;
  virtual void visit_i32(std::string_view key, i32& value) noexcept = 0;
  virtual void visit_u32(std::string_view key, u32& value) noexcept = 0;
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

// Load settings from INI text or IFileSystem using any callable `visit_all(SettingsVisitor&)`.
// TODO(PORT_TODO PT-06): Remove unimplemented load_settings_text / save_settings_text declarations.
template <typename VisitAllFn>
bool load_settings_text(std::string_view text, VisitAllFn&& visit_all) noexcept;

template <typename VisitAllFn>
usize save_settings_text(char* out_buf, usize cap, VisitAllFn&& visit_all) noexcept;

Result<void, platform::FsError> load_settings(platform::IFileSystem& fs) noexcept;
Result<void, platform::FsError> save_settings(platform::IFileSystem& fs) noexcept;

}  // namespace gz::app
