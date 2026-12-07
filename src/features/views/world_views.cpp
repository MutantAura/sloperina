#include "features/views/world_views.hpp"

#include <cmath>
#include <cstdio>

#include "app/runtime.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/actors.hpp"
#include "game/gamedata.hpp"
#include "game/generated/data.h"
#include "game/link.hpp"
#include "game/phive.hpp"
#include "platform/memory.hpp"
#include "render/overlay3d.hpp"

namespace gz::features {

namespace {

// TODO(PORT_TODO PT-19): Audit parity with master's hitview, voidmap, airwall, guardview,
// interactview, drownview, and enemyhp (Havok shapes, voxel raycast voidmap, guard vision cones).
constinit WorldViewsFeature g_world_views{};
void mark_dirty(void*) noexcept { app::core_settings().dirty = true; }

// Transforms local shape point p by t + Rz(rz) * Ry(ry) * Rx(rx) * (s * p) (sead::makeR).
Vec3 xform_trs(const float t[3], const float r[3], const float s[3], Vec3 p) noexcept {
  const f32 sx = p.x * s[0];
  const f32 sy = p.y * s[1];
  const f32 sz = p.z * s[2];

  const f32 cx = std::cos(r[0]), sxr = std::sin(r[0]);
  const f32 cy = std::cos(r[1]), syr = std::sin(r[1]);
  const f32 cz = std::cos(r[2]), szr = std::sin(r[2]);

  const f32 y1 = sy * cx - sz * sxr;
  const f32 z1 = sy * sxr + sz * cx;
  const f32 x2 = sx * cy + z1 * syr;
  const f32 z2 = -sx * syr + z1 * cy;
  const f32 x3 = x2 * cz - y1 * szr;
  const f32 y3 = x2 * szr + y1 * cz;

  return {t[0] + x3, t[1] + y3, t[2] + z2};
}

void emit_obb(render::Overlay3D& ov, const float t[3], const float r[3], const float s[3], Vec3 c,
              Vec3 h, u32 col) noexcept {
  Vec3 v[8] = {
      xform_trs(t, r, s, {c.x - h.x, c.y - h.y, c.z - h.z}),
      xform_trs(t, r, s, {c.x + h.x, c.y - h.y, c.z - h.z}),
      xform_trs(t, r, s, {c.x + h.x, c.y - h.y, c.z + h.z}),
      xform_trs(t, r, s, {c.x - h.x, c.y - h.y, c.z + h.z}),
      xform_trs(t, r, s, {c.x - h.x, c.y + h.y, c.z - h.z}),
      xform_trs(t, r, s, {c.x + h.x, c.y + h.y, c.z - h.z}),
      xform_trs(t, r, s, {c.x + h.x, c.y + h.y, c.z + h.z}),
      xform_trs(t, r, s, {c.x - h.x, c.y + h.y, c.z + h.z}),
  };
  for (int e = 0; e < 4; ++e) {
    const int nx = (e + 1) & 3;
    ov.line(v[e], v[nx], col, true);
    ov.line(v[e + 4], v[nx + 4], col, true);
    ov.line(v[e], v[e + 4], col, true);
  }
}

u32 airwall_color(u8 kind) noexcept {
  switch (kind) {
    case 0: return 0xFF38BDF8u;  // cyan: stops Link
    case 1: return 0xFFFACC15u;  // yellow: enemies/NPCs
    case 2: return 0xFFFB923Cu;  // orange: push-off
    case 3: return 0xFFEF4444u;  // red: void volume
    default: return 0xFFFFFFFFu;
  }
}

void emit_airwalls_for_map(std::string_view map_name, render::Overlay3D& ov) noexcept {
  const airmap_t* found = nullptr;
  for (int i = 0; i < data_n_airmaps; ++i) {
    if (map_name == data_airmaps[i].map) {
      found = &data_airmaps[i];
      break;
    }
  }
  if (!found)
    return;

  for (u16 wi = 0; wi < found->n; ++wi) {
    const auto& wall = data_airwalls[found->first + wi];
    const u32 col = airwall_color(wall.kind);
    for (u8 si = 0; si < wall.n_shapes; ++si) {
      const auto& sh = data_airshapes[wall.first_shape + si];
      if (sh.type == SHAPE_BOX) {
        emit_obb(ov, wall.t, wall.r, wall.s, {sh.a[0], sh.a[1], sh.a[2]},
                 {sh.b[0], sh.b[1], sh.b[2]}, col);
      } else {
        const Vec3 a = xform_trs(wall.t, wall.r, wall.s, {sh.a[0], sh.a[1], sh.a[2]});
        const Vec3 b = xform_trs(wall.t, wall.r, wall.s, {sh.b[0], sh.b[1], sh.b[2]});
        ov.line(a, b, col, true);
        ov.ring(a, sh.radius * wall.s[0], 12, col, true);
        ov.ring(b, sh.radius * wall.s[0], 12, col, true);
      }
    }
  }
}

void emit_voidmap(std::string_view map_name, render::Overlay3D& ov) noexcept {
  // 1. Emit map exit trigger volumes from data_exitmaps/data_exits.
  for (int i = 0; i < data_n_exitmaps; ++i) {
    if (map_name == data_exitmaps[i].map) {
      const auto& em = data_exitmaps[i];
      for (u16 ei = 0; ei < em.n; ++ei) {
        const auto& ex = data_exits[em.first + ei];
        const u32 col = ex.kind == 0 ? 0xFFA855F7u : 0xFFEC4899u;
        emit_obb(ov, ex.t, ex.r, ex.s, {0.0f, 0.0f, 0.0f}, {0.5f, 0.5f, 0.5f}, col);
      }
      break;
    }
  }

  // 2. Floor-reference grid around Link (visualizes XZ void boundaries relative to exits).
  auto lp = game::link_drawn_pos();
  if (!lp.has_value())
    return;
  constexpr int kHalf = 2;
  constexpr f32 kStep = 4.0f;
  for (int gx = -kHalf; gx <= kHalf; ++gx) {
    for (int gz = -kHalf; gz <= kHalf; ++gz) {
      const Vec3 p{lp->x + static_cast<f32>(gx) * kStep, lp->y,
                   lp->z + static_cast<f32>(gz) * kStep};
      ov.line({p.x - 0.35f, p.y, p.z}, {p.x + 0.35f, p.y, p.z}, 0xFF22C55Eu, true);
      ov.line({p.x, p.y, p.z - 0.35f}, {p.x, p.y, p.z + 0.35f}, 0xFF22C55Eu, true);
    }
  }
}

const interact_actor_t* find_interact_actor(std::string_view name) noexcept {
  for (int i = 0; i < data_n_interact_actors; ++i) {
    if (name == data_interact_actors[i].actor)
      return &data_interact_actors[i];
  }
  return nullptr;
}

bool is_guard_actor(std::string_view name) noexcept {
  return name.find("Soldier") != std::string_view::npos ||
         name.find("Gerudo") != std::string_view::npos ||
         name.find("Guard") != std::string_view::npos;
}

extern "C" void ootgz_trail_hook(uptr /*motion*/, f64 x, f64 y, f64 z) {
  g_world_views.record_trail_sample(
      {static_cast<f32>(x), static_cast<f32>(y), static_cast<f32>(z)});
}

}  // namespace

WorldViewsFeature& world_views_feature() noexcept { return g_world_views; }

void WorldViewsFeature::on_init() noexcept { trail_.clear(); }

void WorldViewsFeature::record_trail_sample(Vec3 pos) noexcept {
  if (cucco_trail)
    trail_.push(pos);
}

void WorldViewsFeature::on_overlay(render::Overlay3D& ov) noexcept {
  // Arm or disarm the IPS trail stub slot in main's bss.
  const auto& rt = app::runtime_state();
  if (rt.build && rt.main_base && rt.build->trail_slot) {
    const uptr target = cucco_trail ? reinterpret_cast<uptr>(&ootgz_trail_hook) : 0u;
    (void)platform::safe_mem().write<uptr>(rt.main_base + rt.build->trail_slot, target);
  }

  FixedString<64> map_name{};
  if (airwalls || voidmap) {
    if (auto gd = game::active_gamedata(); gd.has_value()) {
      if (auto map = gd->get_str(game::field::kCurrentMap); map.has_value())
        map_name = *map;
    }
  }

  if (airwalls && !map_name.empty())
    emit_airwalls_for_map(map_name.view(), ov);

  if (voidmap)
    emit_voidmap(map_name.view(), ov);

  if (cucco_trail && trail_.size() >= 2) {
    for (usize i = 1; i < trail_.size(); ++i)
      ov.line(trail_[i - 1], trail_[i], 0xFF38BDF8u, true);
  }

  if (drown_view) {
    if (auto lp = game::link_drawn_pos(); lp.has_value()) {
      // Drown / water-surface reference rings around Link (feet + waist).
      ov.ring(*lp, 0.8f, 16, 0xFF38BDF8u, true);
      ov.ring({lp->x, lp->y + 1.0f, lp->z}, 0.8f, 16, 0xFF0EA5E9u, true);
    }
  }

  if (hitboxes) {
    if (auto lp = game::link_drawn_pos(); lp.has_value()) {
      ov.box({lp->x - 0.35f, lp->y, lp->z - 0.35f}, {lp->x + 0.35f, lp->y + 1.6f, lp->z + 0.35f},
             0xFF38BDF8u, true);
    }
  }

  if (enemy_hp || interact_ranges || hitboxes || guard_vision) {
    FixedVec<game::ActorInfo, 128> actors{};
    game::collect_actors(actors);
    const auto lp = game::link_drawn_pos();

    for (const auto& a : actors) {
      if (a.state == 6)
        continue;  // Not yet appeared.

      if (hitboxes) {
        ov.box({a.pos.x - 0.5f, a.pos.y, a.pos.z - 0.5f},
               {a.pos.x + 0.5f, a.pos.y + 1.5f, a.pos.z + 0.5f}, 0xFFEF4444u, true);
      }

      if (enemy_hp && a.has_life && a.hp > 0 && a.max_hp > 0 &&
          a.name.view() != "Player") {
        bool in_range = true;
        if (lp.has_value()) {
          const Vec3 d = a.pos - *lp;
          in_range = (d.x * d.x + d.y * d.y + d.z * d.z) <= (30.0f * 30.0f);
        }
        if (in_range) {
          const f32 frac = static_cast<f32>(a.hp) / static_cast<f32>(a.max_hp);
          const u32 col = a.invincible ? 0xFF94A3B8u : (frac < 0.25f ? 0xFFEF4444u : 0xFF22C55Eu);
          const Vec3 bar_l{a.pos.x - 0.6f, a.pos.y + 2.0f, a.pos.z};
          const Vec3 bar_r{a.pos.x - 0.6f + 1.2f * frac, a.pos.y + 2.0f, a.pos.z};
          ov.line(bar_l, bar_r, col, false);
          char lbl[24]{};
          std::snprintf(lbl, sizeof(lbl), "%d/%d", a.hp, a.max_hp);
          ov.label({a.pos.x, a.pos.y + 2.25f, a.pos.z}, lbl, col);
        }
      }

      if (interact_ranges) {
        if (const auto* ia = find_interact_actor(a.name.view()); ia != nullptr) {
          for (u8 ci = 0; ci < ia->n; ++ci) {
            const auto& cl = data_interact_clients[ia->first + ci];
            const u32 col = cl.lock_on ? 0xFFFACC15u : 0xFF22C55Eu;
            for (u8 ai = 0; ai < cl.n_areas; ++ai) {
              const auto& ar = data_interact_areas[cl.first_area + ai];
              if (ar.shape == 3) {
                ov.box({a.pos.x + ar.lo[0], a.pos.y + ar.lo[1], a.pos.z + ar.lo[2]},
                       {a.pos.x + ar.hi[0], a.pos.y + ar.hi[1], a.pos.z + ar.hi[2]}, col, true);
              } else {
                const f32 r = ar.radius > 0.0f ? ar.radius : 2.0f;
                ov.ring(a.pos, r, 16, col, true);
              }
            }
          }
          if (ia->door_radius > 0.0f)
            ov.ring(a.pos, ia->door_radius, 12, 0xFF38BDF8u, true);
        }
      }

      if (guard_vision && is_guard_actor(a.name.view())) {
        // Vision cone ring + forward sight lines around guard actor.
        ov.ring(a.pos, 8.0f, 16, 0xFFF97316u, true);
        ov.line(a.pos, {a.pos.x, a.pos.y + 2.0f, a.pos.z}, 0xFFF97316u, true);
      }
    }
  }
}

void WorldViewsFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("scene", [&](app::MenuBuilder& scene) {
    scene.heading("collision")
        .submenu("environment",
                 [&](app::MenuBuilder& env) {
                   env.toggle("air walls", airwalls, mark_dirty)
                       .toggle("guard vision", guard_vision, mark_dirty)
                       .toggle("actor ranges", interact_ranges, mark_dirty)
                       .toggle("hitboxes", hitboxes, mark_dirty)
                       .toggle("drown view", drown_view, mark_dirty)
                       .toggle("cucco trail", cucco_trail, mark_dirty);
                 })
        .submenu("void out",
                 [&](app::MenuBuilder& vo) { vo.toggle("void map", voidmap, mark_dirty); })
        .heading("enemies")
        .toggle("enemy health bars", enemy_hp, mark_dirty)
        .end_group();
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
  else if (iequals(args, "interact")) t = &interact_ranges;
  else if (iequals(args, "guard")) t = &guard_vision;
  else if (iequals(args, "drown")) t = &drown_view;
  if (!t) {
    out.append("err: view <hitboxes|airwalls|voidmap|trail|enemyhp|interact|guard|drown>\n");
    return true;
  }
  *t = !(*t);
  out.append("view ");
  out.append(args);
  out.append(*t ? "=on\n" : "=off\n");
  return true;
}

}  // namespace gz::features
