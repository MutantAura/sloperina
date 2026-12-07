#include "features/views/voidmap.hpp"

#include <array>

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "game/env.hpp"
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

}  // namespace

VoidMapFeature& voidmap_feature() noexcept { return g_voidmap; }

void VoidMapFeature::on_overlay(render::Overlay3D& ov) noexcept {
  if (!shown)
    return;
  const auto env = game::active_env();
  auto link_pos = game::link_drawn_pos();
  if (!env.valid() || !link_pos.has_value())
    return;

  // Draw Probe C 8-unit void fence ring when active.
  if (show_ring) {
    const uptr link = game::link_actor();
    if (link) {
      if (auto comps = env.mem->read_ptr(link + kActorComps); comps && (*comps & 7u) == 0) {
        if (auto probe = env.mem->read_ptr(*comps + kProbeComp);
            probe && (*probe & 7u) == 0 &&
            env.mem->is_mapped(*probe, 0xBC0u, platform::MemPerm::Read)) {
          const u8 hit = env.mem->read<u8>(*probe + kProbeCHit).value_or(0);
          if ((hit & 1u) != 0) {
            std::array<f32, 3> pt{};
            if (env.mem->read_bytes(*probe + kProbeCPoint, {reinterpret_cast<u8*>(pt.data()), 12})) {
              const Vec3 anchor{pt[0], pt[1] + 0.08f, pt[2]};
              ov.ring(anchor, 8.0f, 32, 0xFFFF3838u, !xray, 2.0f, xray);
              ov.ring(anchor, 0.35f, 12, 0xFFFFFF40u, !xray, 2.0f, xray);
            }
          }
        }
      }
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
      m.toggle("show", shown)
          .hint("draw void-out boundaries in the current scene")
          .toggle("edge of the ground map", show_ground)
          .indent(2)
          .toggle("deadly cells", show_deadly)
          .indent(2)
          .toggle("8 unit fence", show_ring)
          .indent(2)
          .toggle("where the fence moves", show_shift)
          .indent(2)
          .toggle("void areas", show_areas)
          .indent(2)
          .toggle("map's outer box", show_bounds)
          .indent(2)
          .toggle("through the scenery", xray)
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
  if (args == "on" || args == "1")
    shown = true;
  else if (args == "off" || args == "0")
    shown = false;
  out.append(shown ? "on" : "off");
  return true;
}

}  // namespace gz::features
