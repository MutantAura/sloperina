#include "features/views/world_views.hpp"

#include "app/runtime.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/actors.hpp"
#include "game/link.hpp"
#include "render/overlay3d.hpp"

namespace gz::features {

namespace {
constinit WorldViewsFeature g_world_views{};
void mark_dirty(void*) noexcept { app::core_settings().dirty = true; }
}  // namespace

WorldViewsFeature& world_views_feature() noexcept { return g_world_views; }

void WorldViewsFeature::on_init() noexcept { trail_.clear(); }

void WorldViewsFeature::record_trail_sample(Vec3 pos) noexcept {
  if (cucco_trail)
    trail_.push(pos);
}

void WorldViewsFeature::on_overlay(render::Overlay3D& ov) noexcept {
  if (cucco_trail && trail_.size() >= 2) {
    for (usize i = 1; i < trail_.size(); ++i)
      ov.line(trail_[i - 1], trail_[i], 0xFF38BDF8u, true);
  }

  if (enemy_hp || interact_ranges || hitboxes) {
    FixedVec<game::ActorInfo, 128> actors{};
    game::collect_actors(actors);
    for (const auto& a : actors) {
      if (hitboxes) {
        ov.box({a.pos.x - 0.5f, a.pos.y, a.pos.z - 0.5f},
               {a.pos.x + 0.5f, a.pos.y + 1.5f, a.pos.z + 0.5f}, 0xFFEF4444u, true);
      }
      if (interact_ranges)
        ov.ring(a.pos, 2.0f, 16, 0xFF22C55Eu, true);
    }
  }
}

void WorldViewsFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("world views", [&](app::MenuBuilder& sub) {
    sub.toggle("enemy hp", enemy_hp, mark_dirty)
        .toggle("air walls", airwalls, mark_dirty)
        .toggle("void map", voidmap, mark_dirty)
        .toggle("hitboxes", hitboxes, mark_dirty)
        .toggle("interact ranges", interact_ranges, mark_dirty)
        .toggle("guard vision", guard_vision, mark_dirty)
        .toggle("drown view", drown_view, mark_dirty)
        .toggle("cucco trail", cucco_trail, mark_dirty);
  });
}

void WorldViewsFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit_bool("view_enemy_hp", enemy_hp);
  v.visit_bool("view_airwalls", airwalls);
  v.visit_bool("view_voidmap", voidmap);
  v.visit_bool("view_hitboxes", hitboxes);
  v.visit_bool("view_interact", interact_ranges);
  v.visit_bool("view_guard", guard_vision);
  v.visit_bool("view_drown", drown_view);
  v.visit_bool("view_trail", cucco_trail);
}

bool WorldViewsFeature::on_remote(std::string_view cmd, std::string_view args,
                                  FixedString<512>& out) noexcept {
  if (!iequals(cmd, "view"))
    return false;
  bool* t = nullptr;
  if (iequals(args, "hitboxes")) t = &hitboxes;
  else if (iequals(args, "airwalls")) t = &airwalls;
  else if (iequals(args, "voidmap")) t = &voidmap;
  else if (iequals(args, "trail")) t = &cucco_trail;
  else if (iequals(args, "enemyhp")) t = &enemy_hp;
  if (!t) {
    out.append("err: view <hitboxes|airwalls|voidmap|trail|enemyhp>\n");
    return true;
  }
  *t = !(*t);
  out.append("view ");
  out.append(args);
  out.append(*t ? "=on\n" : "=off\n");
  return true;
}

}  // namespace gz::features
