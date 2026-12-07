#pragma once

#include "app/feature.hpp"
#include "core/math.hpp"

namespace gz::features {

class DebugToolsFeature final : public app::Feature {
 public:
  constexpr DebugToolsFeature() noexcept = default;

  std::string_view name() const noexcept override { return "debug"; }
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  bool freecam_enabled = false;
  bool flag_log_enabled = false;
  bool frametrace_enabled = false;

  // Exposed for testing/inspection.
  Vec3 freecam_pos{};
  f32 freecam_yaw = 0.0f;
  f32 freecam_pitch = 0.0f;
  bool freecam_seeded = false;
};

DebugToolsFeature& debug_tools_feature() noexcept;

}  // namespace gz::features
