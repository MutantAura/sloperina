#pragma once

#include "app/feature.hpp"
#include "core/types.hpp"

namespace gz::features {

// Where the security guards see Link, on the ground round each, coloured by what each is doing,
// and the paths they patrol.
class GuardViewFeature final : public app::Feature {
 public:
  constexpr GuardViewFeature() noexcept = default;

  std::string_view name() const noexcept override { return "guardview"; }
  void on_frame(bool menu_open) noexcept override;
  void on_overlay(render::Overlay3D& ov) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& s) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  // The menu's line: how many guards are near and what they're doing.
  void status_text(StringSink& out) const noexcept;

  bool shown = false;
  bool show_rails = true;
};

GuardViewFeature& guardview_feature() noexcept;

}  // namespace gz::features
