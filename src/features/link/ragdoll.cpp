#include "features/link/ragdoll.hpp"

#include "app/binds.hpp"
#include "app/runtime.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "features/link/levitate.hpp"
#include "game/link.hpp"
#include "platform/input.hpp"
#include "platform/log.hpp"
#include "platform/memory.hpp"

namespace gz::features {

namespace {

constexpr u32 kActorComponents = 0x270;
constexpr u32 kComponentsHit = 0x2B8;
constexpr u32 kHitFlag = 0xF4;
constexpr u32 kHitLevel = 0x2D1;

constinit RagdollFeature g_ragdoll{};
void mark_dirty(void*) noexcept { app::core_settings().dirty = true; }

void on_trigger_action(void*) noexcept { (void)g_ragdoll.trigger(); }

}  // namespace

RagdollFeature& ragdoll_feature() noexcept { return g_ragdoll; }

bool RagdollFeature::trigger() noexcept {
  const uptr actor = game::link_actor();
  if (!actor)
    return false;
  auto& mem = platform::safe_mem();
  auto comps = mem.read_ptr(actor + kActorComponents);
  if (!comps.has_value() || *comps < 0x1000u)
    return false;
  auto hit = mem.read_ptr(*comps + kComponentsHit);
  if (!hit.has_value() || *hit < 0x1000u)
    return false;

  // Set H+0xF4 = 0 and H+0x2D1 = 4 (HugeHit) for a few frames so Link's scheduler triggers ragdoll.
  (void)mem.write<u32>(*hit + kHitFlag, 0u);
  if (!mem.write<u8>(*hit + kHitLevel, 4u).has_value())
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
    const uptr actor = game::link_actor();
    if (actor) {
      auto& mem = platform::safe_mem();
      if (auto comps = mem.read_ptr(actor + kActorComponents);
          comps.has_value() && *comps >= 0x1000u) {
        if (auto hit = mem.read_ptr(*comps + kComponentsHit); hit.has_value() && *hit >= 0x1000u) {
          (void)mem.write<u8>(*hit + kHitLevel, pending_frames_ > 0 ? 4u : 0u);
        }
      }
    }
  }
}

void RagdollFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("link", [&](app::MenuBuilder& link) {
    link.submenu("actions", [&](app::MenuBuilder& sub) {
      sub.action("ragdoll now", on_trigger_action)
          .toggle("ragdoll on R3", r3_shortcut, mark_dirty)
          .hint("R3: trigger ragdoll while in play");
    });
  });
}

void RagdollFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit_bool("ragdoll_r3", r3_shortcut);
}

bool RagdollFeature::on_remote(std::string_view cmd, std::string_view /*args*/,
                               FixedString<512>& out) noexcept {
  if (!iequals(cmd, "ragdoll"))
    return false;
  out.append(trigger() ? "ragdoll=ok\n" : "err: link not loaded\n");
  return true;
}

}  // namespace gz::features
