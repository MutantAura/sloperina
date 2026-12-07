#include "features/views/hitview.hpp"

#include <array>

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/containers.hpp"
#include "game/actors.hpp"
#include "game/link.hpp"
#include "render/overlay3d.hpp"

namespace gz::features {

namespace {

constinit HitViewFeature g_hitview{};

constexpr std::array<std::string_view, 3> kHitModes = {{"off", "outline", "fill"}};

u32 classify_actor_color(std::string_view name, bool invincible) noexcept {
  if (invincible)
    return 0xCC9090FFu;  // HV_INVINCIBLE
  if (name.size() >= 6 && name.substr(0, 6) == "Enemy_")
    return 0xCCFF3838u;  // HV_ATTACK / enemy
  if (name.size() >= 5 && name.substr(0, 5) == "Item_")
    return 0xCC40FF80u;  // HV_PICKUP
  return 0xCC40C0FFu;    // HV_HURT / bump
}

}  // namespace

HitViewFeature& hitview_feature() noexcept { return g_hitview; }

void HitViewFeature::on_overlay(render::Overlay3D& ov) noexcept {
  if (mode <= 0)
    return;

  FixedVec<game::ActorInfo, 128> actors{};
  (void)game::collect_actors(actors);
  const uptr link = game::link_actor();

  for (usize i = 0; i < actors.size(); ++i) {
    const auto& a = actors[i];
    if (link_only && a.ptr != link)
      continue;
    const u32 col = classify_actor_color(a.name.view(), a.invincible);
    const f32 r = (a.ptr == link) ? 0.45f : 0.65f;
    const f32 h = (a.ptr == link) ? 1.55f : 1.4f;
    const Vec3 lo{a.pos.x - r, a.pos.y, a.pos.z - r};
    const Vec3 hi{a.pos.x + r, a.pos.y + h, a.pos.z + r};
    ov.box(lo, hi, col, !xray, 1.5f, xray);
    if (mode == 2) {
      // Fill top & bottom caps when fill mode is selected.
      const u32 fill = (col & 0x00FFFFFFu) | 0x40000000u;
      ov.quad({lo.x, hi.y, lo.z}, {hi.x, hi.y, lo.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z},
              fill, !xray, xray);
    }
  }
}

void HitViewFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("scene", [this](app::MenuBuilder& v) {
    v.submenu("environment", [this](app::MenuBuilder& env) {
      env.submenu("hitboxes", [this](app::MenuBuilder& m) {
        m.choice("show", mode, kHitModes, {})
            .hint("draw actor collision and attack hitboxes")
            .toggle("only link's", link_only)
            .indent(2)
            .toggle("through walls", xray)
            .indent(2);
      });
    });
  });
}

void HitViewFeature::on_settings(app::SettingsVisitor& s) noexcept {
  s.visit("hitview_mode", mode);
  s.visit("hitview_link_only", link_only);
  s.visit("hitview_xray", xray);
}

bool HitViewFeature::on_remote(std::string_view cmd, std::string_view args,
                               StringSink& out) noexcept {
  if (cmd == "hitview") {
    if (args == "off" || args == "0")
      mode = 0;
    else if (args == "outline" || args == "1")
      mode = 1;
    else if (args == "fill" || args == "2")
      mode = 2;
    out.append(kHitModes[static_cast<usize>(mode >= 0 && mode < 3 ? mode : 0)]);
    return true;
  }
  if (cmd == "hitlist" || cmd == "hitparts") {
    FixedVec<game::ActorInfo, 128> actors{};
    (void)game::collect_actors(actors);
    out.append_int(static_cast<i64>(actors.size()));
    return true;
  }
  return false;
}

}  // namespace gz::features
