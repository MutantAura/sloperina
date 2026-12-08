#include "features/views/trail.hpp"

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "game/actors.hpp"
#include "game/link.hpp"
#include "game/phive.hpp"
#include "render/overlay3d.hpp"

namespace gz::features {

namespace {

constinit TrailFeature g_trail{};
// Kept outside TrailFeature (which has a vptr) so the 40 KB ring buffer stays in .bss.
constinit RingBuf<TrailSample, 1440> g_trail_samples{};
constexpr f32 kBounceDvSq = 20.0f * 20.0f;

}  // namespace

TrailFeature& trail_feature() noexcept { return g_trail; }

void TrailFeature::clear() noexcept {
  g_trail_samples.clear();
  has_prev_ = false;
}

usize TrailFeature::sample_count() const noexcept { return g_trail_samples.size(); }

void TrailFeature::record_sample(Vec3 pos, Vec3 vel) noexcept {
  bool bounce = false;
  if (has_prev_) {
    const f32 dvx = vel.x - prev_vel_.x;
    const f32 dvy = vel.y - prev_vel_.y;
    const f32 dvz = vel.z - prev_vel_.z;
    if (dvx * dvx + dvy * dvy + dvz * dvz >= kBounceDvSq)
      bounce = true;
  }
  prev_vel_ = vel;
  has_prev_ = true;
  g_trail_samples.push(TrailSample{pos, vel, bounce});
}

void TrailFeature::on_frame(bool /*menu_open*/) noexcept {
  if (!shown)
    return;

  // Prefer tracked Cucco instance if present, else track Link.
  if (tracked_instance_id != 0) {
    if (uptr a = game::actor_find_instance(tracked_instance_id)) {
      game::ActorInfo info{};
      if (game::actor_read(a, info)) {
        const Vec3 vel = game::cct_velocity(a).value_or(Vec3{});
        record_sample(info.pos, vel);
        return;
      }
    }
  }
  if (auto p = game::link_drawn_pos(); p.has_value()) {
    const uptr link = game::link_actor();
    const Vec3 vel = link ? game::cct_velocity(link).value_or(Vec3{}) : Vec3{};
    record_sample(*p, vel);
  }
}

void TrailFeature::on_overlay(render::Overlay3D& ov) noexcept {
  if (!shown || g_trail_samples.size() < 2)
    return;

  for (usize i = 1; i < g_trail_samples.size(); ++i) {
    const auto& a = g_trail_samples[i - 1];
    const auto& b = g_trail_samples[i];
    ov.line(a.pos, b.pos, 0xFFFFD040u, !xray, 2.0f, xray);
    if (b.bounce) {
      ov.ring(b.pos, 0.35f, 12, 0xFFFF4040u, !xray, 2.0f, xray);
    }
  }
}

void TrailFeature::on_menu(app::MenuBuilder& /*root*/) noexcept {
  // Master keeps cucco trail per-actor in the actor browser rather than in the scene menu.
}

void TrailFeature::on_settings(app::SettingsVisitor& s) noexcept {
  s.visit("trail_shown", shown);
  s.visit("trail_xray", xray);
}

bool TrailFeature::on_remote(std::string_view cmd, std::string_view args,
                             StringSink& out) noexcept {
  if (cmd != "trail")
    return false;
  if (args == "on" || args == "1")
    shown = true;
  else if (args == "off" || args == "0")
    shown = false;
  else if (args == "clear")
    clear();
  out.append(shown ? "on" : "off");
  return true;
}

}  // namespace gz::features
