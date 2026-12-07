#pragma once

#include "app/feature.hpp"
#include "core/math.hpp"
#include "core/string.hpp"
#include "core/types.hpp"

namespace gz::features {

enum class PlacerMode : u8 {
  Off = 0,
  Place,
  Look,
  Explore,
};

class PlacerFeature final : public app::Feature {
 public:
  constexpr PlacerFeature() noexcept = default;

  std::string_view name() const noexcept override { return "placer"; }
  void on_frame(bool menu_open) noexcept override;
  void on_input(platform::InputArbitrator& arb) noexcept override;
  void on_overlay(render::Overlay3D& ov) noexcept override;
  bool wants_world_freeze() const noexcept override { return mode != PlacerMode::Off; }
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& s) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  void start(PlacerMode m, std::string_view actor_name = {}) noexcept;
  void stop() noexcept;

  PlacerMode mode = PlacerMode::Off;
  bool take_link = false;
  bool hide_ui = false;
  Vec3 cursor{};
  f32 yaw_deg = 0.0f;
  FixedString<64> spawn_actor{};

 private:
  u32 prev_buttons_ = 0;
  i32 place_idx_ = 0;
};

PlacerFeature& placer_feature() noexcept;

}  // namespace gz::features
