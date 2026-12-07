#include "features/views/interactview.hpp"

#include <cmath>
#include <cstring>

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/containers.hpp"
#include "game/actors.hpp"
#include "game/env.hpp"
#include "render/overlay3d.hpp"

extern "C" {
#include "game/generated/data.h"
}

namespace gz::features {

namespace {

constinit InteractViewFeature g_interactview{};

const interact_actor_t* find_interact_actor(std::string_view name) noexcept {
  for (int i = 0; i < data_n_interact_actors; ++i) {
    if (std::string_view(data_interact_actors[i].actor) == name)
      return &data_interact_actors[i];
  }
  return nullptr;
}

}  // namespace

InteractViewFeature& interactview_feature() noexcept { return g_interactview; }

std::optional<uptr> InteractViewFeature::door_close_address() const noexcept {
  const auto env = game::active_env();
  if (!env.valid() || !env.build->door_close_node_vtable)
    return std::nullopt;
  return std::nullopt;
}

std::optional<f32> InteractViewFeature::door_close_timer() const noexcept {
  auto addr = door_close_address();
  if (!addr.has_value())
    return std::nullopt;
  const auto env = game::active_env();
  if (!env.valid())
    return std::nullopt;
  auto v = env.mem->read<f32>(*addr);
  return v.has_value() ? std::optional<f32>{*v} : std::nullopt;
}

void InteractViewFeature::on_overlay(render::Overlay3D& ov) noexcept {
  if (!shown)
    return;

  FixedVec<game::ActorInfo, 128> actors{};
  (void)game::collect_actors(actors);
  for (usize i = 0; i < actors.size(); ++i) {
    const auto& a = actors[i];
    const auto* def = find_interact_actor(a.name.view());
    if (!def)
      continue;
    for (int k = 0; k < def->n; ++k) {
      const auto& cl = data_interact_clients[def->first + k];
      for (int j = 0; j < cl.n_areas; ++j) {
        const auto& sh = data_interact_areas[cl.first_area + j];
        const f32 rad = sh.radius > 0.05f ? sh.radius : 1.5f;
        const u32 col = cl.lock_on ? 0xCC40E0FFu : 0xCC60FF80u;
        ov.ring({a.pos.x, a.pos.y + 0.08f, a.pos.z}, rad, 24, col, !xray, 1.5f, xray);
      }
    }
  }
}

void InteractViewFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("scene", [this](app::MenuBuilder& v) {
    v.submenu("environment", [this](app::MenuBuilder& env) {
      env.submenu("actors", [this](app::MenuBuilder& m) {
        m.toggle("interaction ranges", shown)
            .hint("draw actor talk and interaction radii");
      });
    });
  });
}

void InteractViewFeature::on_settings(app::SettingsVisitor& s) noexcept {
  s.visit("interactview_shown", shown);
  s.visit("interactview_xray", xray);
}

bool InteractViewFeature::on_remote(std::string_view cmd, std::string_view args,
                                    StringSink& out) noexcept {
  if (cmd != "interactview")
    return false;
  if (args == "on" || args == "1")
    shown = true;
  else if (args == "off" || args == "0")
    shown = false;
  out.append(shown ? "on" : "off");
  return true;
}

}  // namespace gz::features
