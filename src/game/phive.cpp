#include "game/phive.hpp"

// TODO(PORT_TODO PT-09): L2->L4 layer violation — accept game::GameEnv instead of app::runtime_state().
// TODO(PORT_TODO PT-11): Use GamePtr<T> for Actor->Components->Physics traversal.
// TODO(PORT_TODO PT-15): Replace ad-hoc reinterpret_cast calls with call_game<Sig>().
#include "app/runtime.hpp"
#include "game/link.hpp"
#include "platform/memory.hpp"

namespace gz::game {

namespace {
constexpr u32 kActorComponents = 0x270;
constexpr u32 kComponentsPhysics = 0x50;
}  // namespace

std::optional<CctHandles> link_cct() noexcept {
  const auto& rt = app::runtime_state();
  const uptr actor = link_actor();
  if (!actor || !rt.build || !rt.build->vt_cct_property || !rt.build->vt_cct_body)
    return std::nullopt;

  auto& mem = platform::safe_mem();
  auto comps = mem.read_ptr(actor + kActorComponents);
  if (!comps.has_value() || *comps < 0x1000u)
    return std::nullopt;
  auto phys = mem.read_ptr(*comps + kComponentsPhysics);
  if (!phys.has_value() || *phys < 0x1000u)
    return std::nullopt;

  const uptr vt_prop = rt.main_base + rt.build->vt_cct_property;
  const uptr vt_body = rt.main_base + rt.build->vt_cct_body;
  CctHandles out{};
  // Scan PhysicsComponent's leading pointer slots for CCT property/body vtables.
  for (u32 off = 0; off < 0x200; off += 8) {
    auto p = mem.read_ptr(*phys + off);
    if (!p.has_value() || *p < 0x1000u)
      continue;
    auto vt = mem.read_ptr(*p);
    if (!vt.has_value())
      continue;
    if (*vt == vt_prop && !out.property)
      out.property = *p;
    else if (*vt == vt_body && !out.body)
      out.body = *p;
  }
  if (!out.property && !out.body)
    return std::nullopt;
  return out;
}

bool cct_set_position(const CctHandles& cct, Vec3 pos) noexcept {
  const auto& rt = app::runtime_state();
  if (!cct.property || !rt.build || !rt.build->cct_set_position)
    return false;
  using SetPosFn = void (*)(uptr, const Vec3*);
  reinterpret_cast<SetPosFn>(rt.main_base + rt.build->cct_set_position)(cct.property, &pos);
  return true;
}

bool cct_set_velocity(const CctHandles& cct, Vec3 vel) noexcept {
  const auto& rt = app::runtime_state();
  if (!cct.body || !rt.build || !rt.build->cct_set_velocity)
    return false;
  using SetVelFn = void (*)(uptr, const Vec3*);
  reinterpret_cast<SetVelFn>(rt.main_base + rt.build->cct_set_velocity)(cct.body, &vel);
  return true;
}

bool cct_force_no_hit(const CctHandles& cct, bool enable) noexcept {
  const auto& rt = app::runtime_state();
  if (!cct.body || !rt.build || !rt.build->cct_force_no_hit)
    return false;
  using NoHitFn = void (*)(uptr, bool);
  reinterpret_cast<NoHitFn>(rt.main_base + rt.build->cct_force_no_hit)(cct.body, enable);
  return true;
}

}  // namespace gz::game
