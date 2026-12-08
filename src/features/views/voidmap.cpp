#include "features/views/voidmap.hpp"
#include "features/views/airwall_geom.hpp"

#include <algorithm>
#include <optional>

#include "app/remote.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "game/env.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "game/phive.hpp"
#include "render/overlay3d.hpp"

namespace gz::features {

namespace {

constinit VoidMapFeature g_voidmap{};

constexpr u32 kActorComps = 0x270u;
constexpr u32 kProbeComp = 0x460u;
constexpr u32 kProbeCPoint = 0xBA0u;
constexpr u32 kProbeCHit = 0xBBCu;
constexpr u32 kProbeFlags = 0xA8u;
constexpr u32 kProbeOutside = 0x40000u;  // Link is > kBoxMargin outside the box: he voids
constexpr u32 kProbeAabbMax = 0xECu;     // 3 x f32: the ground map's box (VolumeStats)
constexpr u32 kProbeAabbMin = 0xF8u;
constexpr f32 kBoxMargin = 5.0f;  // main+0x38CE24: past min x/y/z or max x/z by this voids
constexpr f32 kBoundsShowRange = 28.0f;
constexpr f32 kBoundsPatchHalf = 12.0f;
constexpr f32 kBoundsWallHalf = 4.0f;

// Link's ground-map probe (FINDINGS 9.8), if mapped.
std::optional<uptr> link_probe(const game::GameEnv& env) noexcept {
  const uptr link = game::link_actor();
  if (!link)
    return std::nullopt;
  const auto comps = env.mem->read_ptr(link + kActorComps);
  if (!comps || (*comps & 7u) != 0)
    return std::nullopt;
  const auto probe = env.mem->read_ptr(*comps + kProbeComp);
  if (!probe || (*probe & 7u) != 0 || !env.mem->is_mapped(*probe, 0xBC0u, platform::MemPerm::Read))
    return std::nullopt;
  return *probe;
}

// One patch of a box side: corner c, edges u and v; outlined with a cross through its middle.
void bounds_patch(render::Overlay3D& ov, Vec3 c, Vec3 u, Vec3 v, u32 rgba, bool xray) noexcept {
  const Vec3 p1 = c + u, p2 = c + u + v, p3 = c + v;
  ov.quad(c, p1, p2, p3, (rgba & 0x00FFFFFFu) | 0x30000000u, !xray, xray);
  ov.line(c, p1, rgba, !xray, 1.5f, xray);
  ov.line(p1, p2, rgba, !xray, 1.5f, xray);
  ov.line(p2, p3, rgba, !xray, 1.5f, xray);
  ov.line(p3, c, rgba, !xray, 1.5f, xray);
  ov.line(c + u * 0.5f, p3 + u * 0.5f, rgba, !xray, 1.5f, xray);
  ov.line(c + v * 0.5f, p1 + v * 0.5f, rgba, !xray, 1.5f, xray);
}

// The sides (and floor) of the ground map's box, grown by kBoxMargin, that are near Link: leaving
// it voids. Red once Link is outside.
void draw_outer_bounds(render::Overlay3D& ov, const game::GameEnv& env, uptr probe, Vec3 pos,
                       bool xray) noexcept {
  const auto mx = env.mem->read<Vec3>(probe + kProbeAabbMax);
  const auto mn = env.mem->read<Vec3>(probe + kProbeAabbMin);
  if (!mx || !mn)
    return;
  const auto sane = [](Vec3 v) noexcept {
    return abs_f(v.x) < 1e6f && abs_f(v.y) < 1e6f && abs_f(v.z) < 1e6f;
  };
  if (!(mn->x < mx->x && mn->z < mx->z) || !sane(*mn) || !sane(*mx))
    return;
  const bool outside = (env.mem->read<u32>(probe + kProbeFlags).value_or(0) & kProbeOutside) != 0;
  const u32 col = outside ? 0xFFFF2420u : 0xFF29E0FFu;
  const f32 x0 = mn->x - kBoxMargin, x1 = mx->x + kBoxMargin;
  const f32 y0 = mn->y - kBoxMargin;
  const f32 z0 = mn->z - kBoxMargin, z1 = mx->z + kBoxMargin;
  const f32 y_lo = std::max(pos.y - kBoundsWallHalf, y0);
  const f32 y_hi = std::max(pos.y + kBoundsWallHalf, y_lo + 1.0f);
  const Vec3 up{0.0f, y_hi - y_lo, 0.0f};

  const f32 z_lo = std::max(pos.z - kBoundsPatchHalf, z0);
  const f32 z_hi = std::min(pos.z + kBoundsPatchHalf, z1);
  const f32 x_lo = std::max(pos.x - kBoundsPatchHalf, x0);
  const f32 x_hi = std::min(pos.x + kBoundsPatchHalf, x1);
  if (z_hi > z_lo) {
    for (const f32 x : {x0, x1}) {
      if (abs_f(pos.x - x) <= kBoundsShowRange)
        bounds_patch(ov, {x, y_lo, z_lo}, {0.0f, 0.0f, z_hi - z_lo}, up, col, xray);
    }
  }
  if (x_hi > x_lo) {
    for (const f32 z : {z0, z1}) {
      if (abs_f(pos.z - z) <= kBoundsShowRange)
        bounds_patch(ov, {x_lo, y_lo, z}, {x_hi - x_lo, 0.0f, 0.0f}, up, col, xray);
    }
  }
  if (x_hi > x_lo && z_hi > z_lo && abs_f(pos.y - y0) <= kBoundsShowRange)
    bounds_patch(ov, {x_lo, y0, z_lo}, {x_hi - x_lo, 0.0f, 0.0f}, {0.0f, 0.0f, z_hi - z_lo}, col,
                 xray);
}

}  // namespace

VoidMapFeature& voidmap_feature() noexcept { return g_voidmap; }

void VoidMapFeature::on_overlay(render::Overlay3D& ov) noexcept {
  if (!shown)
    return;
  const auto env = game::active_env();
  auto link_pos = game::link_drawn_pos();
  if (!env.valid() || !link_pos.has_value())
    return;

  // Void areas: the generated air walls of kind 3 (FINDINGS 9.8), red when Link is inside one.
  if (show_areas) {
    if (const airmap_t* am = find_airmap(wall_maps(), game::current_map().view())) {
      for (int i = 0; i < am->n; ++i) {
        const airwall_t& w = data_airwalls[am->first + i];
        if (w.kind != 3)
          continue;
        const bool inside = wall_penetration(w, data_airshapes, *link_pos) > 0.0f;
        draw_wall(ov, w, data_airshapes, inside ? 0xFFFF3030u : 0xCCB357FFu, xray);
      }
    }
  }

  const auto probe = link_probe(env);
  if (probe.has_value() && show_bounds)
    draw_outer_bounds(ov, env, *probe, *link_pos, xray);

  // Draw Probe C 8-unit void fence ring when active.
  if (probe.has_value() && show_ring &&
      (env.mem->read<u8>(*probe + kProbeCHit).value_or(0) & 1u) != 0) {
    if (const auto pt = env.mem->read<Vec3>(*probe + kProbeCPoint); pt.has_value()) {
      const Vec3 anchor{pt->x, pt->y + 0.08f, pt->z};
      ov.ring(anchor, 8.0f, 32, 0xFFFF3838u, !xray, 2.0f, xray);
      ov.ring(anchor, 0.35f, 12, 0xFFFFFF40u, !xray, 2.0f, xray);
    }
  }

  // Draw local ground-cast shift grid around Link using game::phive_ground_cast.
  if (show_shift || show_ground) {
    constexpr f32 kStep = 2.0f;
    for (int gx = -2; gx <= 2; ++gx) {
      for (int gz = -2; gz <= 2; ++gz) {
        const f32 cx = link_pos->x + static_cast<f32>(gx) * kStep;
        const f32 cz = link_pos->z + static_cast<f32>(gz) * kStep;
        auto hit = game::phive_ground_cast({cx, link_pos->y + 4.0f, cz},
                                           {cx, link_pos->y - 12.0f, cz});
        if (!hit.has_value() && show_deadly) {
          const Vec3 c0{cx - 0.8f, link_pos->y, cz - 0.8f};
          const Vec3 c1{cx + 0.8f, link_pos->y, cz - 0.8f};
          const Vec3 c2{cx + 0.8f, link_pos->y, cz + 0.8f};
          const Vec3 c3{cx - 0.8f, link_pos->y, cz + 0.8f};
          ov.quad(c0, c1, c2, c3, 0x60FF2020u, !xray, xray);
        } else if (hit.has_value() && show_ground) {
          const f32 hit_y = hit->pos.y;
          const Vec3 c0{cx - 0.8f, hit_y + 0.04f, cz - 0.8f};
          const Vec3 c1{cx + 0.8f, hit_y + 0.04f, cz - 0.8f};
          const Vec3 c2{cx + 0.8f, hit_y + 0.04f, cz + 0.8f};
          const Vec3 c3{cx - 0.8f, hit_y + 0.04f, cz + 0.8f};
          ov.quad(c0, c1, c2, c3, 0x4040E060u, !xray, xray);
        }
      }
    }
  }
}

void VoidMapFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("scene", [this](app::MenuBuilder& v) {
    v.submenu("void out", [this](app::MenuBuilder& m) {
      m.setting_toggle("show", shown)
          .hint("draw void-out boundaries in the current scene")
          .setting_toggle("edge of the ground map", show_ground)
          .indent(2)
          .setting_toggle("deadly cells", show_deadly)
          .indent(2)
          .setting_toggle("8 unit fence", show_ring)
          .indent(2)
          .setting_toggle("where the fence moves", show_shift)
          .indent(2)
          .setting_toggle("void areas", show_areas)
          .indent(2)
          .setting_toggle("map's outer box", show_bounds)
          .indent(2)
          .setting_toggle("through the scenery", xray)
          .indent(2);
    }).indent(1);
  });
}

void VoidMapFeature::on_settings(app::SettingsVisitor& s) noexcept {
  s.visit("voidmap_shown", shown);
  s.visit("voidmap_ground", show_ground);
  s.visit("voidmap_deadly", show_deadly);
  s.visit("voidmap_ring", show_ring);
  s.visit("voidmap_shift", show_shift);
  s.visit("voidmap_areas", show_areas);
  s.visit("voidmap_bounds", show_bounds);
  s.visit("voidmap_xray", xray);
}

bool VoidMapFeature::on_remote(std::string_view cmd, std::string_view args,
                               StringSink& out) noexcept {
  if (cmd != "voidmap")
    return false;
  (void)app::remote_toggle_flag("voidmap", args, shown, out);
  return true;
}

}  // namespace gz::features
