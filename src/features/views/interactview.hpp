#pragma once

#include <optional>

#include "app/feature.hpp"
#include "core/types.hpp"

namespace gz::features {

class InteractViewFeature final : public app::Feature {
 public:
  constexpr InteractViewFeature() noexcept = default;

  std::string_view name() const noexcept override { return "interactview"; }
  void on_overlay(render::Overlay3D& ov) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& s) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  // Live swinging door close timer & address (used by W_DOOR_CLOSE watch).
  std::optional<f32> door_close_timer() const noexcept;
  std::optional<uptr> door_close_address() const noexcept;

  bool shown = false;
  bool xray = false;
};

InteractViewFeature& interactview_feature() noexcept;

}  // namespace gz::features
