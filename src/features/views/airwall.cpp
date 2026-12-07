#include "features/views/airwall.hpp"

#include <cmath>
#include <cstring>

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "render/overlay3d.hpp"

extern "C" {
#include "game/generated/data.h"
}

namespace gz::features {

namespace {

constinit AirwallFeature g_airwall{};

const airmap_t* find_airmap(std::string_view map) noexcept {
  if (map.empty())
    return nullptr;
  for (int i = 0; i < data_n_airmaps; ++i) {
    if (std::string_view(data_airmaps[i].map) == map)
      return &data_airmaps[i];
  }
  return nullptr;
}

// Transform local point by wall's R = Rz * Ry * Rx, scale s, translation t.
Vec3 wall_to_world(const airwall_t& w, Vec3 lp) noexcept {
  const f32 sx = lp.x * w.s[0];
  const f32 sy = lp.y * w.s[1];
  const f32 sz = lp.z * w.s[2];
  const f32 cx = std::cos(w.r[0]), sxr = std::sin(w.r[0]);
  const f32 cy = std::cos(w.r[1]), syr = std::sin(w.r[1]);
  const f32 cz = std::cos(w.r[2]), szr = std::sin(w.r[2]);
  // Rx
  const f32 y1 = sy * cx - sz * sxr;
  const f32 z1 = sy * sxr + sz * cx;
  // Ry
  const f32 x2 = sx * cy + z1 * syr;
  const f32 z2 = -sx * syr + z1 * cy;
  // Rz
  const f32 x3 = x2 * cz - y1 * szr;
  const f32 y3 = x2 * szr + y1 * cz;
  return {w.t[0] + x3, w.t[1] + y3, w.t[2] + z2};
}

// Inverse transform world point into wall's unscaled local space (approx for penetration).
Vec3 world_to_wall_local(const airwall_t& w, Vec3 wp) noexcept {
  const f32 dx = wp.x - w.t[0];
  const f32 dy = wp.y - w.t[1];
  const f32 dz = wp.z - w.t[2];
  const f32 cx = std::cos(-w.r[0]), sxr = std::sin(-w.r[0]);
  const f32 cy = std::cos(-w.r[1]), syr = std::sin(-w.r[1]);
  const f32 cz = std::cos(-w.r[2]), szr = std::sin(-w.r[2]);
  // Rz^-1
  const f32 x1 = dx * cz - dy * szr;
  const f32 y1 = dx * szr + dy * cz;
  // Ry^-1
  const f32 x2 = x1 * cy + dz * syr;
  const f32 z2 = -x1 * syr + dz * cy;
  // Rx^-1
  const f32 y3 = y1 * cx - z2 * sxr;
  const f32 z3 = y1 * sxr + z2 * cx;
  const f32 ix = (std::fabs(w.s[0]) > 1e-5f) ? (x2 / w.s[0]) : 0.0f;
  const f32 iy = (std::fabs(w.s[1]) > 1e-5f) ? (y3 / w.s[1]) : 0.0f;
  const f32 iz = (std::fabs(w.s[2]) > 1e-5f) ? (z3 / w.s[2]) : 0.0f;
  return {ix, iy, iz};
}

f32 shape_penetration(const airwall_t& w, const airshape_t& sh, Vec3 wp) noexcept {
  const Vec3 lp = world_to_wall_local(w, wp);
  if (sh.type == SHAPE_BOX) {
    const f32 px = (sh.b[0] - std::fabs(lp.x - sh.a[0])) * std::fabs(w.s[0]);
    const f32 py = (sh.b[1] - std::fabs(lp.y - sh.a[1])) * std::fabs(w.s[1]);
    const f32 pz = (sh.b[2] - std::fabs(lp.z - sh.a[2])) * std::fabs(w.s[2]);
    if (px <= 0.0f || py <= 0.0f || pz <= 0.0f)
      return 0.0f;
    f32 m = px < py ? px : py;
    return pz < m ? pz : m;
  }
  const f32 mid_y = (sh.a[1] + sh.b[1]) * 0.5f;
  const f32 half_y = std::fabs(sh.b[1] - sh.a[1]) * 0.5f;
  const f32 py = (half_y - std::fabs(lp.y - mid_y)) * std::fabs(w.s[1]);
  const f32 dx = (lp.x - sh.a[0]) * w.s[0];
  const f32 dz = (lp.z - sh.a[2]) * w.s[2];
  const f32 r = sh.radius * std::fabs(w.s[0]);
  const f32 pr = r - __builtin_sqrtf(dx * dx + dz * dz);
  if (py <= 0.0f || pr <= 0.0f)
    return 0.0f;
  return pr < py ? pr : py;
}

f32 wall_penetration(const airwall_t& w, Vec3 wp) noexcept {
  f32 best = 0.0f;
  for (u8 k = 0; k < w.n_shapes; ++k) {
    const f32 p = shape_penetration(w, data_airshapes[w.first_shape + k], wp);
    if (p > best)
      best = p;
  }
  return best;
}

void draw_shape(render::Overlay3D& ov, const airwall_t& w, const airshape_t& sh, u32 rgba,
                bool xray) noexcept {
  if (sh.type == SHAPE_BOX) {
    const f32 cx = sh.a[0], cy = sh.a[1], cz = sh.a[2];
    const f32 hx = sh.b[0], hy = sh.b[1], hz = sh.b[2];
    const Vec3 v[8] = {
        wall_to_world(w, {cx - hx, cy - hy, cz - hz}),
        wall_to_world(w, {cx + hx, cy - hy, cz - hz}),
        wall_to_world(w, {cx + hx, cy - hy, cz + hz}),
        wall_to_world(w, {cx - hx, cy - hy, cz + hz}),
        wall_to_world(w, {cx - hx, cy + hy, cz - hz}),
        wall_to_world(w, {cx + hx, cy + hy, cz - hz}),
        wall_to_world(w, {cx + hx, cy + hy, cz + hz}),
        wall_to_world(w, {cx - hx, cy + hy, cz + hz}),
    };
    static constexpr int kEdges[12][2] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
        {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7},
    };
    for (const auto& e : kEdges)
      ov.line(v[e[0]], v[e[1]], rgba, !xray, 1.5f, xray);
  } else {
    const Vec3 pa = wall_to_world(w, {sh.a[0], sh.a[1], sh.a[2]});
    const Vec3 pb = wall_to_world(w, {sh.b[0], sh.b[1], sh.b[2]});
    const f32 r = sh.radius * std::fabs(w.s[0]);
    ov.ring(pa, r, 16, rgba, !xray, 1.5f, xray);
    ov.ring(pb, r, 16, rgba, !xray, 1.5f, xray);
  }
}

}  // namespace

AirwallFeature& airwall_feature() noexcept { return g_airwall; }

std::optional<AirwallQuery> AirwallFeature::query_at(std::string_view map_name,
                                                     Vec3 pos) const noexcept {
  const auto* am = find_airmap(map_name);
  if (!am)
    return std::nullopt;
  AirwallQuery q{};
  for (int i = 0; i < am->n; ++i) {
    const auto& w = data_airwalls[am->first + i];
    const f32 pen = wall_penetration(w, pos);
    if (pen > q.penetration) {
      q.penetration = pen;
      q.inside = true;
    }
  }
  return q;
}

std::optional<AirwallQuery> AirwallFeature::query_link() const noexcept {
  auto gd = game::active_gamedata();
  auto pos = game::link_drawn_pos();
  if (!gd.has_value() || !pos.has_value())
    return std::nullopt;
  auto map = gd->get_str(game::field::kCurrentMap);
  if (!map.has_value())
    return std::nullopt;
  return query_at(map->view(), *pos);
}

void AirwallFeature::on_overlay(render::Overlay3D& ov) noexcept {
  if (!shown)
    return;
  auto gd = game::active_gamedata();
  auto link_pos = game::link_drawn_pos();
  if (!gd.has_value())
    return;
  auto map = gd->get_str(game::field::kCurrentMap);
  if (!map.has_value())
    return;

  if (link_pos.has_value() && !xray) {
    ov.occluder({link_pos->x, link_pos->y + 0.8f, link_pos->z}, {0.35f, 0.8f, 0.35f});
  }

  const auto* am = find_airmap(map->view());
  if (!am)
    return;

  for (int i = 0; i < am->n; ++i) {
    const auto& w = data_airwalls[am->first + i];
    if (w.kind == 3)
      continue;  // void area (drawn by voidmap)
    const bool is_push = (w.kind == 2);
    const bool is_block = (w.kind == 0);
    if (!show_all) {
      if (is_push && !show_push)
        continue;
      if (is_block && !show_block)
        continue;
      if (w.kind == 1)
        continue;
    }
    const bool inside = link_pos.has_value() && wall_penetration(w, *link_pos) > 0.0f;
    const u32 col = inside ? 0xFFFF3030u : (is_push ? 0xCCFF9020u : 0xCC40C0FFu);
    for (u8 k = 0; k < w.n_shapes; ++k)
      draw_shape(ov, w, data_airshapes[w.first_shape + k], col, xray);
  }
}

void AirwallFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("scene", [this](app::MenuBuilder& v) {
    v.heading("collision")
        .submenu("environment", [this](app::MenuBuilder& env) {
          env.submenu("air walls", [this](app::MenuBuilder& m) {
            m.toggle("show", shown)
                .hint("draw invisible walls in the current scene")
                .toggle("that push link back", show_push)
                .indent(2)
                .toggle("that stop link", show_block)
                .indent(2)
                .toggle("other kinds", show_all)
                .indent(2)
                .toggle("through link", xray)
                .indent(2);
          });
        })
        .end_group();
  });
}

void AirwallFeature::on_settings(app::SettingsVisitor& s) noexcept {
  s.visit("airwalls_shown", shown);
  s.visit("airwalls_push", show_push);
  s.visit("airwalls_block", show_block);
  s.visit("airwalls_all", show_all);
  s.visit("airwalls_xray", xray);
}

bool AirwallFeature::on_remote(std::string_view cmd, std::string_view args,
                               StringSink& out) noexcept {
  if (cmd != "airwalls")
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
