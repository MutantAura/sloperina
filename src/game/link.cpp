#include "game/link.hpp"

// TODO(PORT_TODO PT-09): L2->L4 layer violation — take game::GameEnv instead of app::runtime_state().
#include "app/runtime.hpp"
#include "game/gamedata.hpp"
#include "platform/memory.hpp"
#include "platform/svc.hpp"

namespace gz::game {

namespace {
constexpr u32 kActorStatePtr = 0x8;
constexpr u32 kStateParamsPtr = 0x6A0;
constexpr u32 kParamsHealthCur = 0x1C10;
constexpr u32 kParamsHealthMax = 0x1C18;
constexpr u32 kParamValue = 0x8;
constexpr u32 kDispPosition = 0x29C;
constexpr u32 kActorComponents = 0x270;
constexpr u32 kComponentsPlayer = 0x358;
constexpr u32 kPlayerActor = 0x18;
constexpr u32 kPlayerMagicObj = 0x1B78;
constexpr u32 kMagicObjHashes = 0x38;
constexpr u32 kMagicObjValue = 0x44;
constexpr u32 kMagicObjSize = 0x48;
}  // namespace

// TODO(PORT_TODO PT-11): Replace manual read_ptr / < 0x1000u ladders in this file with
// GamePtr<T>::follow() + C++23 std::expected::and_then()/transform().
uptr link_actor() noexcept {
  const auto& rt = app::runtime_state();
  if (!rt.build || !rt.main_base)
    return 0;
  auto& mem = platform::safe_mem();
  const uptr expected_vt = rt.main_base + rt.build->vt_linkobj;

  for (const auto& lp : rt.build->link_paths) {
    if (!lp.global)
      break;
    auto holder = mem.read_ptr(rt.main_base + lp.global);
    if (!holder.has_value() || *holder < 0x1000u)
      continue;
    auto actor = mem.read_ptr(*holder + lp.member);
    if (!actor.has_value() || *actor < 0x1000u)
      continue;
    auto vt = mem.read_ptr(*actor);
    if (vt.has_value() && *vt == expected_vt)
      return *actor;
  }
  return 0;
}

std::optional<HealthPair> link_health() noexcept {
  const auto& rt = app::runtime_state();
  const uptr actor = link_actor();
  if (!actor || !rt.build)
    return std::nullopt;
  auto& mem = platform::safe_mem();
  const uptr expected_vt = rt.main_base + rt.build->vt_param;

  auto state = mem.read_ptr(actor + kActorStatePtr);
  if (!state.has_value() || *state < 0x1000u)
    return std::nullopt;
  auto params = mem.read_ptr(*state + kStateParamsPtr);
  if (!params.has_value() || *params < 0x1000u)
    return std::nullopt;

  auto cur_p = mem.read_ptr(*params + kParamsHealthCur);
  auto max_p = mem.read_ptr(*params + kParamsHealthMax);
  if (!cur_p.has_value() || !max_p.has_value())
    return std::nullopt;

  auto vt_cur = mem.read_ptr(*cur_p);
  auto vt_max = mem.read_ptr(*max_p);
  if (!vt_cur.has_value() || !vt_max.has_value() || *vt_cur != expected_vt || *vt_max != expected_vt)
    return std::nullopt;

  return HealthPair{
      reinterpret_cast<i32*>(*cur_p + kParamValue),
      reinterpret_cast<i32*>(*max_p + kParamValue),
  };
}

std::optional<Vec3> link_drawn_pos() noexcept {
  const auto& rt = app::runtime_state();
  if (!rt.build || !rt.main_base)
    return std::nullopt;
  auto& mem = platform::safe_mem();
  auto holder = mem.read_ptr(rt.main_base + rt.build->disp_ptr);
  if (!holder.has_value() || *holder < 0x1000u)
    return std::nullopt;
  auto disp = mem.read_ptr(*holder);
  if (!disp.has_value() || *disp < 0x1000u)
    return std::nullopt;
  auto pos = mem.read<Vec3>(*disp + kDispPosition);
  return pos.has_value() ? std::optional<Vec3>(*pos) : std::nullopt;
}

i32* link_magic_meter() noexcept {
  const uptr actor = link_actor();
  if (!actor)
    return nullptr;
  auto& mem = platform::safe_mem();
  auto comps = mem.read_ptr(actor + kActorComponents);
  if (!comps.has_value() || *comps < 0x1000u)
    return nullptr;
  auto player = mem.read_ptr(*comps + kComponentsPlayer);
  if (!player.has_value() || *player < 0x1000u || (*player & 7u) != 0)
    return nullptr;
  auto owner = mem.read_ptr(*player + kPlayerActor);
  if (!owner.has_value() || *owner != actor)
    return nullptr;

  const uptr obj = *player + kPlayerMagicObj;
  if (!mem.is_mapped(obj, kMagicObjSize, platform::svc::kPermR | platform::svc::kPermW))
    return nullptr;
  const u64 expected_hashes = (static_cast<u64>(field::kMagicCap) << 32) | field::kMagic;
  auto hashes = mem.read<u64>(obj + kMagicObjHashes);
  if (!hashes.has_value() || *hashes != expected_hashes)
    return nullptr;
  return reinterpret_cast<i32*>(obj + kMagicObjValue);
}

u32 frame_counter() noexcept {
  const auto& rt = app::runtime_state();
  if (!rt.build || !rt.main_base)
    return 0;
  auto v = platform::safe_mem().read<u32>(rt.main_base + rt.build->frame_counter);
  return v.has_value() ? *v : 0u;
}

}  // namespace gz::game
