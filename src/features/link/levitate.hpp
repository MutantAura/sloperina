#pragma once

#include "app/feature.hpp"
#include "core/math.hpp"

namespace gz::features {

class LevitateFeature final : public app::Feature {
 public:
  constexpr LevitateFeature() noexcept = default;

  std::string_view name() const noexcept override { return "levitate"; }
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  // Pure step function (host-testable without game process).
  Vec3 step_position(Vec3 cur, u32 held_buttons) noexcept;

  bool enabled = false;
  bool active = false;
  bool no_collision = false;
  i32 speed = 3;

 private:
  f32 hold_y_ = 0.0f;
  bool holding_ = false;
};

LevitateFeature& levitate_feature() noexcept;

}  // namespace gz::features
