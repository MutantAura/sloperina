#include "features/views/airwall.hpp"
#include "features/views/airwall_geom.hpp"

#include <algorithm>
#include <cmath>

#include "app/remote.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "render/overlay3d.hpp"

namespace gz::features {

namespace {

constinit AirwallFeature g_airwall{};

}  // namespace

WallFrame WallFrame::of(const airwall_t& w) noexcept {
  const f32 sx = std::sin(w.r[0]), cx = std::cos(w.r[0]);
  const f32 sy = std::sin(w.r[1]), cy = std::cos(w.r[1]);
  const f32 sz = std::sin(w.r[2]), cz = std::cos(w.r[2]);
  return WallFrame{
      .R = {cy * cz, sx * sy * cz - cx * sz, cx * sy * cz + sx * sz,  //
            cy * sz, sx * sy * sz + cx * cz, cx * sy * sz - sx * cz,  //
            -sy, sx * cy, cx * cy},
      .t = {w.t[0], w.t[1], w.t[2]},
      .s = {w.s[0], w.s[1], w.s[2]},
  };
}

Vec3 WallFrame::to_world(Vec3 local) const noexcept {
  const Vec3 p{local.x * s.x, local.y * s.y, local.z * s.z};
  return t + Vec3{R[0] * p.x + R[1] * p.y + R[2] * p.z, R[3] * p.x + R[4] * p.y + R[5] * p.z,
                  R[6] * p.x + R[7] * p.y + R[8] * p.z};
}

Vec3 WallFrame::to_local(Vec3 world) const noexcept {
  const Vec3 d = world - t;
  const auto unscale = [](f32 v, f32 k) noexcept { return k != 0.0f ? v / k : 0.0f; };
  return {unscale(R[0] * d.x + R[3] * d.y + R[6] * d.z, s.x),
          unscale(R[1] * d.x + R[4] * d.y + R[7] * d.z, s.y),
          unscale(R[2] * d.x + R[5] * d.y + R[8] * d.z, s.z)};
}

const airmap_t* find_airmap(std::span<const airmap_t> maps, std::string_view map) noexcept {
  if (map.empty())
    return nullptr;
  for (const airmap_t& m : maps) {
    if (std::string_view(m.map) == map)
      return &m;
  }
  return nullptr;
}

f32 shape_penetration(const WallFrame& f, const airshape_t& sh, Vec3 lp, f32 margin) noexcept {
  const f32 ax = abs_f(f.s.x), ay = abs_f(f.s.y), az = abs_f(f.s.z);
  if (sh.type == SHAPE_BOX) {
    const f32 px = (sh.b[0] - abs_f(lp.x - sh.a[0])) * ax + margin;
    const f32 py = (sh.b[1] - abs_f(lp.y - sh.a[1])) * ay + margin;
    const f32 pz = (sh.b[2] - abs_f(lp.z - sh.a[2])) * az + margin;
    if (px <= 0.0f || py <= 0.0f || pz <= 0.0f)
      return 0.0f;
    return std::min({px, py, pz});
  }
  // Cylinder: a and b are the centres of its end faces (local space).
  const f32 mid_y = (sh.a[1] + sh.b[1]) * 0.5f;
  const f32 half_y = abs_f(sh.b[1] - sh.a[1]) * 0.5f;
  const f32 py = (half_y - abs_f(lp.y - mid_y)) * ay + margin;
  const f32 dx = (lp.x - sh.a[0]) * ax;
  const f32 dz = (lp.z - sh.a[2]) * az;
  const f32 pr = sh.radius * ax + margin - __builtin_sqrtf(dx * dx + dz * dz);
  if (py <= 0.0f || pr <= 0.0f)
    return 0.0f;
  return std::min(pr, py);
}

f32 wall_penetration(const airwall_t& w, const airshape_t* shapes, Vec3 world,
                     f32 margin) noexcept {
  const WallFrame f = WallFrame::of(w);
  const Vec3 lp = f.to_local(world);
  f32 best = 0.0f;
  for (u8 k = 0; k < w.n_shapes; ++k)
    best = std::max(best, shape_penetration(f, shapes[w.first_shape + k], lp, margin));
  return best;
}

void draw_wall(render::Overlay3D& ov, const airwall_t& w, const airshape_t* shapes, u32 rgba,
               bool xray) noexcept {
  const WallFrame f = WallFrame::of(w);
  for (u8 k = 0; k < w.n_shapes; ++k) {
    const airshape_t& sh = shapes[w.first_shape + k];
    if (sh.type == SHAPE_BOX) {
      const Vec3 c{sh.a[0], sh.a[1], sh.a[2]};
      const Vec3 h{sh.b[0], sh.b[1], sh.b[2]};
      std::array<Vec3, 8> v{};
      for (usize i = 0; i < v.size(); ++i) {
        // Bits 0/1 walk the bottom face's corners in order, bit 2 picks the top face.
        const f32 sxn = (i & 3u) == 1u || (i & 3u) == 2u ? 1.0f : -1.0f;
        const f32 szn = (i & 3u) >= 2u ? 1.0f : -1.0f;
        const f32 syn = (i & 4u) ? 1.0f : -1.0f;
        v[i] = f.to_world({c.x + sxn * h.x, c.y + syn * h.y, c.z + szn * h.z});
      }
      static constexpr std::array<std::array<u8, 2>, 12> kEdges = {{
          {0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
          {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7},
      }};
      for (const auto& e : kEdges)
        ov.line(v[e[0]], v[e[1]], rgba, !xray, 1.5f, xray);
    } else {
      const f32 r = sh.radius * abs_f(w.s[0]);
      ov.ring(f.to_world({sh.a[0], sh.a[1], sh.a[2]}), r, 16, rgba, !xray, 1.5f, xray);
      ov.ring(f.to_world({sh.b[0], sh.b[1], sh.b[2]}), r, 16, rgba, !xray, 1.5f, xray);
    }
  }
}

AirwallFeature& airwall_feature() noexcept { return g_airwall; }

std::optional<AirwallQuery> AirwallFeature::query_at(std::string_view map_name,
                                                     Vec3 pos) const noexcept {
  const auto* am = find_airmap(wall_maps(), map_name);
  if (!am)
    return std::nullopt;
  AirwallQuery q{};
  for (int i = 0; i < am->n; ++i) {
    const auto& w = data_airwalls[am->first + i];
    const f32 pen = wall_penetration(w, data_airshapes, pos);
    if (pen > q.penetration) {
      q.penetration = pen;
      q.inside = true;
    }
  }
  return q;
}

std::optional<AirwallQuery> AirwallFeature::query_link() const noexcept {
  const auto pos = game::link_drawn_pos();
  if (!pos.has_value())
    return std::nullopt;
  return query_at(game::current_map().view(), *pos);
}

void AirwallFeature::on_overlay(render::Overlay3D& ov) noexcept {
  if (!shown)
    return;
  const auto link_pos = game::link_drawn_pos();
  const auto map = game::current_map();

  const auto* am = find_airmap(wall_maps(), map.view());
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
    const bool inside =
        link_pos.has_value() && wall_penetration(w, data_airshapes, *link_pos) > 0.0f;
    const u32 col = inside ? 0xFFFF3030u : (is_push ? 0xCCFF9020u : 0xCC40C0FFu);
    draw_wall(ov, w, data_airshapes, col, xray);
  }
}

void AirwallFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("scene", [this](app::MenuBuilder& v) {
    v.heading("collision")
        .submenu("environment", [this](app::MenuBuilder& env) {
          env.submenu("air walls", [this](app::MenuBuilder& m) {
            m.setting_toggle("show", shown)
                .hint("draw invisible walls in the current scene")
                .setting_toggle("that push link back", show_push)
                .indent(2)
                .setting_toggle("that stop link", show_block)
                .indent(2)
                .setting_toggle("other kinds", show_all)
                .indent(2)
                .setting_toggle("through link", xray)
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
  if (args == "xray") {
    xray = !xray;
    out.append(xray ? "xray=on" : "xray=off");
  } else {
    (void)app::remote_toggle_flag("airwalls", args, shown, out);
  }
  return true;
}

}  // namespace gz::features
