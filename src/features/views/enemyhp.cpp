#include "features/views/enemyhp.hpp"

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/containers.hpp"
#include "game/actors.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "platform/log.hpp"
#include "render/overlay3d.hpp"
#include "render/scene_depth.hpp"

namespace gz::features {

namespace {

constinit EnemyHpFeature g_enemyhp{};

bool is_enemy_actor(std::string_view name) noexcept {
  return name.size() >= 6 && name.substr(0, 6) == "Enemy_";
}

}  // namespace

EnemyHpFeature& enemyhp_feature() noexcept { return g_enemyhp; }

void EnemyHpFeature::on_frame(bool /*menu_open*/) noexcept {
  for (auto& t : tracked_) {
    if (t.actor != 0 && ++t.stale > 120u)
      t = TrackedEnemy{};
  }
}

void EnemyHpFeature::on_overlay(render::Overlay3D& ov) noexcept {
  if (!shown)
    return;
  if (auto gd = game::active_gamedata();
      gd.has_value() && (gd->game_paused() || gd->game_menu_screen())) {
    return;
  }

  FixedVec<game::ActorInfo, 128> actors{};
  (void)game::collect_actors(actors);
  const uptr link = game::link_actor();
  const auto link_pos = game::link_drawn_pos();
  constexpr f32 kRangeSq = 30.0f * 30.0f;

  i32 probe_slot = 0;
  for (usize i = 0; i < actors.size(); ++i) {
    const auto& a = actors[i];
    if (a.ptr == link || !a.has_life || a.max_hp <= 0 || a.hp <= 0)
      continue;
    if (!is_enemy_actor(a.name.view()))
      continue;
    if (link_pos.has_value()) {
      const f32 dx = a.pos.x - link_pos->x;
      const f32 dy = a.pos.y - link_pos->y;
      const f32 dz = a.pos.z - link_pos->z;
      if (dx * dx + dy * dy + dz * dz > kRangeSq)
        continue;
    }

    const f32 frac =
        a.hp >= a.max_hp ? 1.0f : (a.hp <= 0 ? 0.0f : static_cast<f32>(a.hp) / static_cast<f32>(a.max_hp));

    // Find or allocate drain-trail tracker for this enemy.
    TrackedEnemy* tr = nullptr;
    for (auto& t : tracked_) {
      if (t.actor == a.ptr) {
        tr = &t;
        break;
      }
    }
    if (!tr) {
      for (auto& t : tracked_) {
        if (t.actor == 0) {
          t.actor = a.ptr;
          t.last_hp = a.hp;
          t.trail_frac = frac;
          t.stale = 0;
          tr = &t;
          break;
        }
      }
    }

    f32 trail_frac = frac;
    if (tr) {
      tr->stale = 0;
      if (a.hp < tr->last_hp) {
        platform::log_printf("enemyhp: %s %d -> %d / %d", a.name.c_str(), tr->last_hp, a.hp,
                             a.max_hp);
      }
      tr->last_hp = a.hp;
      if (tr->trail_frac > frac)
        tr->trail_frac -= (tr->trail_frac - frac) * 0.08f;
      else
        tr->trail_frac = frac;
      trail_frac = tr->trail_frac;
    }

    render::OverlayBar bar{};
    bar.id = a.ptr;
    bar.base_pos = a.pos;
    bar.world_pos = {a.pos.x, a.pos.y + 2.0f, a.pos.z};
    bar.hp = a.hp;
    bar.max_hp = a.max_hp;
    bar.hp_frac = frac;
    bar.trail_frac = trail_frac;
    bar.fill_rgba = 0xD02B21FFu;
    bar.trail_rgba = 0xF5DB9EFFu;
    bar.probe_slot = xray ? -1 : (probe_slot < 32 ? probe_slot++ : -1);
    bar.xray = xray;
    bar.label.append_int(a.hp);
    bar.label.push_back('/');
    bar.label.append_int(a.max_hp);
    ov.bar(bar);
  }
}

void EnemyHpFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("scene", [this](app::MenuBuilder& v) {
    v.heading("enemies")
        .toggle("display enemy health", shown)
        .hint("show health bars above nearby enemies")
        .toggle("display through walls", xray)
        .indent(2)
        .hint("draw enemy health bars even when behind walls");
  });
}

void EnemyHpFeature::on_settings(app::SettingsVisitor& s) noexcept {
  s.visit("enemy_hp_shown", shown);
  s.visit("enemy_hp_xray", xray);
}

bool EnemyHpFeature::on_remote(std::string_view cmd, std::string_view args,
                               StringSink& out) noexcept {
  if (cmd != "enemyhp")
    return false;
  if (args == "on" || args == "1")
    shown = true;
  else if (args == "off" || args == "0")
    shown = false;
  else if (args == "xray")
    xray = !xray;
  out.append(shown ? "on" : "off");
  return true;
}

}  // namespace gz::features
