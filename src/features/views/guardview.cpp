#include "features/views/guardview.hpp"

#include <cmath>
#include <cstring>

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/containers.hpp"
#include "game/actors.hpp"
#include "game/env.hpp"
#include "game/gamedata.hpp"
#include "game/phive.hpp"
#include "render/overlay3d.hpp"

extern "C" {
#include "game/generated/data.h"
}

namespace gz::features {

namespace {

constinit GuardViewFeature g_guardview{};

bool is_guard_actor(std::string_view name) noexcept {
  return (name.size() >= 18 && name.substr(0, 18) == "Npc_Hylia_Soldier_") ||
         (name.size() >= 11 && name.substr(0, 11) == "Npc_Gerudo_") ||
         (name.size() >= 14 && name.substr(0, 14) == "Enemy_Gerudo_");
}

}  // namespace

GuardViewFeature& guardview_feature() noexcept { return g_guardview; }

void GuardViewFeature::on_overlay(render::Overlay3D& ov) noexcept {
  if (!shown)
    return;

  const auto env = game::active_env();
  FixedVec<game::ActorInfo, 128> actors{};
  (void)game::collect_actors(actors);

  constexpr int kRays = 25;
  constexpr f32 kDefaultRange = 12.0f;
  constexpr f32 kHalfAngle = 0.65f;

  for (usize i = 0; i < actors.size(); ++i) {
    const auto& a = actors[i];
    if (!is_guard_actor(a.name.view()))
      continue;

    // Read guard forward vector from actor rotation matrix (+0x328, row 2 = forward).
    f32 fx = 0.0f;
    f32 fz = 1.0f;
    if (env.valid()) {
      f32 rot[9]{};
      if (env.mem->read_bytes(a.ptr + 0x328u, {reinterpret_cast<u8*>(rot), sizeof(rot)})) {
        fx = rot[2];
        fz = rot[8];
      }
    }
    const f32 base_yaw = std::atan2(fx, fz);
    const Vec3 eye{a.pos.x, a.pos.y + 1.5f, a.pos.z};
    const u32 fill = 0x48FF3030u;
    const u32 edge = 0xCCFF5050u;

    Vec3 prev{};
    for (int r = 0; r < kRays; ++r) {
      const f32 t = static_cast<f32>(r) / static_cast<f32>(kRays - 1);
      const f32 ang = base_yaw - kHalfAngle + t * (2.0f * kHalfAngle);
      const Vec3 tip{eye.x + std::sin(ang) * kDefaultRange, eye.y,
                     eye.z + std::cos(ang) * kDefaultRange};
      if (r > 0) {
        ov.tri(eye, prev, tip, fill, !xray, xray);
        ov.line(prev, tip, edge, !xray, 1.5f, xray);
      } else {
        ov.line(eye, tip, edge, !xray, 1.5f, xray);
      }
      if (r == kRays - 1)
        ov.line(eye, tip, edge, !xray, 1.5f, xray);
      prev = tip;
    }
  }

  // Draw patrol rails for current map if enabled.
  if (show_rails) {
    if (auto gd = game::active_gamedata(); gd.has_value()) {
      if (auto map = gd->get_str(game::field::kCurrentMap); map.has_value()) {
        for (int i = 0; i < data_n_railmaps; ++i) {
          if (std::string_view(data_railmaps[i].map) != map->view())
            continue;
          const auto& rm = data_railmaps[i];
          for (int k = 0; k < rm.n; ++k) {
            const auto& rail = data_rails[rm.first + k];
            for (int p = 0; p + 1 < rail.n; ++p) {
              const auto& a = data_rail_points[rail.first + p];
              const auto& b = data_rail_points[rail.first + p + 1];
              ov.line({a.t[0], a.t[1] + 0.1f, a.t[2]}, {b.t[0], b.t[1] + 0.1f, b.t[2]},
                      0xCCFFD040u, !xray, 1.5f, xray);
            }
          }
          break;
        }
      }
    }
  }
}

void GuardViewFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("scene", [this](app::MenuBuilder& v) {
    v.submenu("environment", [this](app::MenuBuilder& env) {
      env.submenu("guards", [this](app::MenuBuilder& m) {
        m.toggle("guard vision", shown)
            .hint("draw guard vision cones")
            .toggle("patrol paths", show_rails)
            .indent(2);
      });
    });
  });
}

void GuardViewFeature::on_settings(app::SettingsVisitor& s) noexcept {
  s.visit("guardview_shown", shown);
  s.visit("guardview_rails", show_rails);
  s.visit("guardview_xray", xray);
}

bool GuardViewFeature::on_remote(std::string_view cmd, std::string_view args,
                                 StringSink& out) noexcept {
  if (cmd != "guardview")
    return false;
  if (args == "on" || args == "1")
    shown = true;
  else if (args == "off" || args == "0")
    shown = false;
  out.append(shown ? "on" : "off");
  return true;
}

}  // namespace gz::features
