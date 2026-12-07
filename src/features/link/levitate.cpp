#include "features/link/levitate.hpp"

#include "app/binds.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/link.hpp"
#include "game/phive.hpp"
#include "platform/input.hpp"

namespace gz::features {

namespace {
constinit LevitateFeature g_levitate{};
}  // namespace

LevitateFeature& levitate_feature() noexcept { return g_levitate; }

Vec3 LevitateFeature::step_position(Vec3 cur, u32 held_buttons) noexcept {
  if (!holding_) {
    hold_y_ = cur.y;
    holding_ = true;
  }
  const f32 dy = 0.25f * static_cast<f32>(speed);
  if ((held_buttons & app::btn::X) != 0 && (held_buttons & app::btn::B) == 0)
    hold_y_ += dy;
  else if ((held_buttons & app::btn::B) != 0 && (held_buttons & app::btn::X) == 0)
    hold_y_ -= dy;
  return {cur.x, hold_y_, cur.z};
}

void LevitateFeature::on_frame(bool menu_open) noexcept {
  if (!enabled) {
    active = false;
    holding_ = false;
    return;
  }
  if (!menu_open && app::binds().triggered(app::Command::Levitate)) {
    active = !active;
    holding_ = false;
    if (!active) {
      if (auto cct = game::link_cct(); cct.has_value()) {
        (void)game::cct_set_velocity(*cct, {0.0f, 0.0f, 0.0f});
        if (no_collision)
          (void)game::cct_force_no_hit(*cct, false);
      }
    }
  }
  if (!active || menu_open)
    return;

  auto pos = game::link_drawn_pos();
  auto cct = game::link_cct();
  if (!pos.has_value() || !cct.has_value())
    return;

  if (no_collision)
    (void)game::cct_force_no_hit(*cct, true);
  const Vec3 next = step_position(*pos, platform::npad_input().held());
  (void)game::cct_set_velocity(*cct, {0.0f, 0.0f, 0.0f});
  (void)game::cct_set_position(*cct, next);
}

void LevitateFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("settings", [&](app::MenuBuilder& settings) {
    settings.submenu("levitate", [&](app::MenuBuilder& sub) {
      sub.heading("levitation options")
          .setting_toggle("enable levitate", enabled)
          .hint("L3: toggle levitate   X: up   B: down   R3: hold height")
          .setting_toggle("no collision", no_collision)
          .setting_int_range("vertical speed", speed, 1, 10, 1);
    });
  });
}

void LevitateFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit("levitate_enabled", enabled);
  v.visit("levitate_no_hit", no_collision);
  v.visit("levitate_speed", speed);
}

bool LevitateFeature::on_remote(std::string_view cmd, std::string_view args,
                                StringSink& out) noexcept {
  if (!iequals(cmd, "levitate"))
    return false;
  if (iequals(args, "on")) {
    enabled = true;
    active = true;
    holding_ = false;
  } else if (iequals(args, "off")) {
    active = false;
    holding_ = false;
  } else {
    enabled = true;
    active = !active;
    holding_ = false;
  }
  out.append(active ? "levitate=on\n" : "levitate=off\n");
  return true;
}

}  // namespace gz::features
