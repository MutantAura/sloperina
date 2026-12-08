#include "features/link/ragdoll.hpp"

#include "app/binds.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "features/link/levitate.hpp"
#include "game/offsets.hpp"
#include "game/actors.hpp"
#include "game/env.hpp"
#include "game/link.hpp"
#include "game/phive.hpp"
#include "platform/log.hpp"

namespace gz::features {

namespace {

constexpr u8 kHugeHit = 4;

constinit RagdollFeature g_ragdoll{};

void on_trigger_action() noexcept { (void)g_ragdoll.trigger(); }

}  // namespace

RagdollFeature& ragdoll_feature() noexcept { return g_ragdoll; }

bool RagdollFeature::trigger() noexcept {
  const uptr actor = game::link_actor();
  if (!actor)
    return false;
  // Capture vertical velocity before ragdoll transition so momentum transfers cleanly.
  saved_vy_ = game::cct_velocity(actor).transform([](Vec3 v) { return v.y; }).value_or(0.0f);
  if (!game::link_set_hit_level(kHugeHit))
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
    (void)game::link_set_hit_level(pending_frames_ > 0 ? kHugeHit : u8{0}, false);
    if (pending_frames_ == 0 && saved_vy_ != 0.0f) {
      const auto env = game::active_env();
      if (const uptr rag = game::actor_component(*env.mem, game::link_actor(), game::off::kCompRagdoll))
        (void)game::cct_body_add_vertical_velocity(rag, saved_vy_);
      saved_vy_ = 0.0f;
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
