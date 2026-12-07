#pragma once

#include "app/feature.hpp"

namespace gz::features {

class DebugToolsFeature final : public app::Feature {
 public:
  constexpr DebugToolsFeature() noexcept = default;

  std::string_view name() const noexcept override { return "debug"; }
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  bool freecam_enabled = false;
  bool flag_log_enabled = false;
};

DebugToolsFeature& debug_tools_feature() noexcept;

}  // namespace gz::features
