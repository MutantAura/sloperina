#pragma once

#include <optional>

#include "app/feature.hpp"
#include "core/math.hpp"
#include "core/types.hpp"

namespace gz::features {

struct DrownTelemetry {
  bool active = false;
  f32 drown_timer = 0.0f;
  f32 fade_out_timer = 0.0f;
  f32 respawn_timer = 0.0f;
  u32 state = 0;
  Vec3 respawn_pos{};
  bool has_respawn_pos = false;
};

class DrownViewFeature final : public app::Feature {
 public:
  constexpr DrownViewFeature() noexcept = default;

  std::string_view name() const noexcept override { return "drownview"; }
  void on_frame(bool menu_open) noexcept override;
  void on_overlay(render::Overlay3D& ov) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& s) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  const DrownTelemetry& telemetry() const noexcept { return telem_; }
  bool is_locked() const noexcept { return locked_; }
  void set_locked(bool on) noexcept { locked_ = on; }

  bool shown = false;
  bool xray = false;

 private:
  DrownTelemetry telem_{};
  bool locked_ = false;
};

DrownViewFeature& drownview_feature() noexcept;

}  // namespace gz::features
