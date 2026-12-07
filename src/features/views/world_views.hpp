#pragma once

#include "app/feature.hpp"
#include "core/containers.hpp"
#include "core/math.hpp"

namespace gz::features {

// Unified bolt-on controller for 3D world-space debug overlays (all emit via render::Overlay3D).
class WorldViewsFeature final : public app::Feature {
 public:
  constexpr WorldViewsFeature() noexcept = default;

  std::string_view name() const noexcept override { return "views"; }
  void on_init() noexcept override;
  void on_overlay(render::Overlay3D& ov) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  bool enemy_hp = false;
  bool airwalls = false;
  bool voidmap = false;
  bool hitboxes = false;
  bool interact_ranges = false;
  bool guard_vision = false;
  bool drown_view = false;
  bool cucco_trail = false;

  void record_trail_sample(Vec3 pos) noexcept;

 private:
  RingBuf<Vec3, 128> trail_{};
};

WorldViewsFeature& world_views_feature() noexcept;

}  // namespace gz::features
