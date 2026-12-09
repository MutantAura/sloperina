#pragma once

#include <array>

#include "app/feature.hpp"
#include "core/types.hpp"

namespace gz::features {

// The parts of the hitboxes view, each drawn off, outlined or filled.
enum HitPart : usize {
  kHitAttack = 0,
  kHitBump,
  kHitInvincible,
  kHitHurt,
  kHitPickup,
  kHitParts,
};

enum HitStyle : i32 {
  kHitOff = 0,
  kHitOutline = 1,
  kHitFill = 2,
};

class HitViewFeature final : public app::Feature {
 public:
  constexpr HitViewFeature() noexcept = default;

  std::string_view name() const noexcept override { return "hitview"; }
  void on_overlay(render::Overlay3D& ov) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& s) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  bool active() const noexcept;
  void status_text(StringSink& out) const noexcept;

  bool shown = false;
  std::array<i32, kHitParts> style{kHitFill, kHitFill, kHitFill, kHitFill, kHitFill};
  bool guard = true;
  bool link_only = false;
  bool xray = false;
};

HitViewFeature& hitview_feature() noexcept;

}  // namespace gz::features
