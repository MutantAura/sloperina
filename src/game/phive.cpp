#include "game/phive.hpp"

#include "game/env.hpp"
#include "game/link.hpp"
#include "platform/memory.hpp"

namespace gz::game {

namespace {
constexpr u32 kActorComponents = 0x270;
constexpr u32 kComponentsPhysics = 0x50;
}  // namespace

std::optional<CctHandles> link_cct() noexcept {
  const auto& env = active_env();
  const uptr actor = link_actor();
  if (!actor || !env || !env.build->vt_cct_property || !env.build->vt_cct_body)
    return std::nullopt;

  auto phys = env.ptr(actor)
                  .follow(kActorComponents)
                  .and_then([](auto comps) { return comps.follow(kComponentsPhysics); });
  if (!phys.has_value())
    return std::nullopt;

  const uptr vt_prop = env.main_base + env.build->vt_cct_property;
  const uptr vt_body = env.main_base + env.build->vt_cct_body;
  CctHandles out{};
  // Scan PhysicsComponent's leading pointer slots for CCT property/body vtables.
  for (u32 off = 0; off < 0x200; off += 8) {
    auto p = phys->follow(off);
    if (!p.has_value())
      continue;
    auto vt = p->read_at<uptr>(0);
    if (!vt.has_value())
      continue;
    if (*vt == vt_prop && !out.property)
      out.property = p->addr();
    else if (*vt == vt_body && !out.body)
      out.body = p->addr();
  }
  if (!out.property && !out.body)
    return std::nullopt;
  return out;
}

bool cct_set_position(const CctHandles& cct, Vec3 pos) noexcept {
  const auto& env = active_env();
  if (!cct.property || !env || !env.build->cct_set_position)
    return false;
  call_game<void(uptr, const Vec3*)>(env.main_base, env.build->cct_set_position, cct.property,
                                     &pos);
  return true;
}

bool cct_set_velocity(const CctHandles& cct, Vec3 vel) noexcept {
  const auto& env = active_env();
  if (!cct.body || !env || !env.build->cct_set_velocity)
    return false;
  call_game<void(uptr, const Vec3*)>(env.main_base, env.build->cct_set_velocity, cct.body, &vel);
  return true;
}

bool cct_force_no_hit(const CctHandles& cct, bool enable) noexcept {
  const auto& env = active_env();
  if (!cct.body || !env || !env.build->cct_force_no_hit)
    return false;
  call_game<void(uptr, bool)>(env.main_base, env.build->cct_force_no_hit, cct.body, enable);
  return true;
}

}  // namespace gz::game
