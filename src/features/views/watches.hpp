#pragma once

#include "app/feature.hpp"
#include "core/math.hpp"
#include "core/string.hpp"

namespace gz::features {

class WatchesFeature final : public app::Feature {
 public:
  constexpr WatchesFeature() noexcept = default;

  std::string_view name() const noexcept override { return "watches"; }
  void on_frame(bool menu_open) noexcept override;
  void on_hud(render::TextPanel& hud) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  bool show_hud = true;

 private:
  FixedString<64> map_name_{"?"};
  Vec3 pos_{};
  bool has_pos_ = false;
  i32 hp_cur_ = 0;
  i32 hp_max_ = 0;
  bool has_hp_ = false;
  u32 game_frame_ = 0;
};

WatchesFeature& watches_feature() noexcept;

}  // namespace gz::features
