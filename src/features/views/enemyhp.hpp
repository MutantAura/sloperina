#pragma once

#include "app/feature.hpp"
#include "core/types.hpp"

namespace gz::features {

class EnemyHpFeature final : public app::Feature {
 public:
  constexpr EnemyHpFeature() noexcept = default;

  void on_frame(bool menu_open) noexcept override;
  void on_overlay(render::Overlay3D& ov) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& s) noexcept override;
  bool remote_enemyhp(std::string_view args, StringSink& out) noexcept;

  bool shown = false;
  bool xray = false;

};

extern constinit EnemyHpFeature g_enemyhp;
inline EnemyHpFeature& enemyhp_feature() noexcept { return g_enemyhp; }

}  // namespace gz::features
