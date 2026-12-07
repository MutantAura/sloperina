#pragma once

#include "app/feature.hpp"
#include "core/types.hpp"

namespace gz::features {

class GuardViewFeature final : public app::Feature {
 public:
  constexpr GuardViewFeature() noexcept = default;

  std::string_view name() const noexcept override { return "guardview"; }
  void on_overlay(render::Overlay3D& ov) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& s) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  bool shown = false;
  bool show_rails = true;
  bool xray = false;
};

GuardViewFeature& guardview_feature() noexcept;

}  // namespace gz::features
