#include "features/link/ragdoll.hpp"

#include "app/binds.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "features/link/levitate.hpp"
#include "game/env.hpp"
#include "game/link.hpp"
#include "game/phive.hpp"
#include "platform/log.hpp"

namespace gz::features {

namespace {

constexpr u32 kActorComponents = 0x270;
constexpr u32 kComponentsHit = 0x2B8;
constexpr u32 kComponentsRagdoll = 0x17C;
constexpr u32 kHitFlag = 0xF4;
constexpr u32 kHitLevel = 0x2D1;

constinit RagdollFeature g_ragdoll{};
void on_trigger_action() noexcept { (void)g_ragdoll.trigger(); }

}  // namespace

RagdollFeature& ragdoll_feature() noexcept { return g_ragdoll; }

bool RagdollFeature::trigger() noexcept {
  const auto env = game::active_env();
  const uptr actor = game::link_actor();
  if (!env.mem || !actor)
    return false;
  auto& mem = *env.mem;
  auto hit = env.ptr(actor).follow(kActorComponents).and_then([](auto comps) {
    return comps.follow(kComponentsHit);
  });
  if (!hit)
    return false;

  // Capture vertical velocity before ragdoll transition so momentum transfers cleanly.
  saved_vy_ = 0.0f;
  if (auto vel = game::cct_velocity(actor); vel.has_value())
    saved_vy_ = vel->y;

  (void)mem.write<u32>(hit->addr() + kHitFlag, 0u);
  if (!mem.write<u8>(hit->addr() + kHitLevel, 4u).has_value())
    return false;
  pending_frames_ = 3u;
  platform::log_raw("ragdoll: triggered HugeHit");
  return true;
}

void RagdollFeature::on_frame(bool menu_open) noexcept {
  if (r3_shortcut && !menu_open && !levitate_feature().active &&
      app::binds().triggered(app::Command::Ragdoll)) {
    (void)trigger();
  }

  if (pending_frames_ > 0) {
    --pending_frames_;
    const auto env = game::active_env();
    const uptr actor = game::link_actor();
    if (const auto comps = env.ptr(actor).follow(kActorComponents)) {
      if (const auto hit = comps->follow(kComponentsHit))
        (void)hit->at_offset<u8>(kHitLevel).write(pending_frames_ > 0 ? u8{4} : u8{0});
      if (pending_frames_ == 0 && saved_vy_ != 0.0f) {
        if (const auto rag = comps->follow(kComponentsRagdoll))
          (void)game::cct_body_add_vertical_velocity(rag->addr(), saved_vy_);
        saved_vy_ = 0.0f;
      }
    }
  }
}

void RagdollFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("link", [&](app::MenuBuilder& link) {
    link.submenu("actions", [&](app::MenuBuilder& sub) {
      sub.action("ragdoll ({bind_ragdoll})", on_trigger_action)
          .hint("{bind_ragdoll}: trigger ragdoll while in play");
    });
  });
}

void RagdollFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit("ragdoll_r3", r3_shortcut);
}

bool RagdollFeature::on_remote(std::string_view cmd, std::string_view /*args*/,
                               StringSink& out) noexcept {
  if (!iequals(cmd, "ragdoll"))
    return false;
  out.append(trigger() ? "ragdoll=ok\n" : "err: link not loaded\n");
  return true;
}

}  // namespace gz::features
