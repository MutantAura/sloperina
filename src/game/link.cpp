#include "game/link.hpp"

#include <cmath>

#include "game/env.hpp"
#include "game/gamedata.hpp"
#include "game/offsets.hpp"
#include "platform/memory.hpp"

namespace gz::game {

namespace {

constexpr u32 kActorStatePtr = 0x8;
constexpr u32 kStateParamsPtr = 0x6A0;
constexpr u32 kParamsHealthCur = 0x1C10;
constexpr u32 kParamsHealthMax = 0x1C18;
constexpr u32 kParamValue = 0x8;
constexpr u32 kDispPosition = 0x29C;
constexpr u32 kActorFacingXOff = 0x330;
constexpr u32 kPlayerActor = 0x18;
constexpr u32 kPlayerMagicObj = 0x1B78;
constexpr u32 kMagicObjHashes = 0x38;
constexpr u32 kMagicObjValue = 0x44;
constexpr u32 kMagicObjSize = 0x48;

uptr link_player_component(const GameEnv& env, uptr actor_addr) noexcept {
  if (!actor_addr || !env)
    return 0;
  const auto player = env.follow(actor_addr, {off::kActorComponents, off::kCompPlayer});
  if (!player || (*player & 7u) != 0 || env.read_ptr(*player + kPlayerActor) != actor_addr)
    return 0;
  return *player;
}

uptr link_player_component() noexcept {
  const auto& env = active_env();
  return link_player_component(env, link_actor());
}

}  // namespace

uptr link_actor() noexcept {
  const auto& env = active_env();
  if (!env)
    return 0;
  for (const auto& lp : env.build->link_paths) {
    if (!lp.global)
      break;
    const auto actor = env.follow_main(lp.global, {0, lp.member});
    if (actor && env.has_vtable(*actor, env.build->vt_linkobj))
      return *actor;
  }
  return 0;
}

std::optional<HealthPair> link_health() noexcept {
  const auto& env = active_env();
  const uptr actor_addr = link_actor();
  if (!actor_addr || !env)
    return std::nullopt;
  const auto params = env.follow(actor_addr, {kActorStatePtr, kStateParamsPtr});
  if (!params)
    return std::nullopt;
  const auto cur = env.follow(*params, {kParamsHealthCur});
  const auto max = env.follow(*params, {kParamsHealthMax});
  if (!cur || !max || !env.has_vtable(*cur, env.build->vt_param) ||
      !env.has_vtable(*max, env.build->vt_param)) {
    return std::nullopt;
  }
  return HealthPair{env.ptr<i32>(*cur + kParamValue), env.ptr<i32>(*max + kParamValue)};
}

std::optional<Vec3> link_drawn_pos() noexcept {
  const auto& env = active_env();
  if (!env)
    return std::nullopt;
  const auto disp = env.follow_main(env.build->disp_ptr, {0, 0});
  return disp ? env.read_opt<Vec3>(*disp + kDispPosition) : std::nullopt;
}

std::optional<LinkFacing> link_facing() noexcept {
  const auto& env = active_env();
  const uptr actor_addr = link_actor();
  if (!actor_addr || !env)
    return std::nullopt;
  auto actor = env.ptr(actor_addr);
  auto fz = actor.read_at<f32>(off::kActorRot);
  auto fx = actor.read_at<f32>(kActorFacingXOff);
  if (!fz.has_value() || !fx.has_value())
    return std::nullopt;
  return LinkFacing{static_cast<f64>(*fx), static_cast<f64>(*fz)};
}

platform::GamePtr<i32> link_magic_meter() noexcept {
  const auto& env = active_env();
  const uptr player = link_player_component();
  if (!player || !env)
    return {};

  const uptr obj = player + kPlayerMagicObj;
  if (!env.mem->is_mapped(obj, kMagicObjSize, platform::MemPerm::ReadWrite))
    return {};
  const u64 expected_hashes = (static_cast<u64>(field::kMagicCap) << 32) | field::kMagic;
  auto hashes = env.ptr(obj).read_at<u64>(kMagicObjHashes);
  if (!hashes.has_value() || *hashes != expected_hashes)
    return {};
  return env.ptr<i32>(obj + kMagicObjValue);
}

platform::GamePtr<f32> link_js_height_ptr() noexcept {
  const auto& env = active_env();
  const uptr player = link_player_component();
  if (!player || !env)
    return {};
  const uptr addr = player + off::kPlayerJsHeight;
  if (!env.mem->is_mapped(addr, sizeof(f32), platform::MemPerm::Read))
    return {};
  return env.ptr<f32>(addr);
}

LinkState read_link_state() noexcept {
  LinkState s{};
  const auto& env = active_env();
  const uptr actor_addr = link_actor();
  if (!actor_addr || !env)
    return s;
  const auto fz = env.read_opt<f32>(actor_addr + off::kActorRot);
  const auto fx = env.read_opt<f32>(actor_addr + kActorFacingXOff);
  if (fz && fx) {
    s.facing = std::atan2(*fx, *fz) * kRadToDeg;
    if (s.facing < 0.0f)
      s.facing += 360.0f;
  }
  if (auto v = env.read_opt<Vec3>(actor_addr + off::kLinkVelocity); v.has_value()) {
    s.has_velocity = true;
    s.velocity = *v;
  }
  const uptr player = link_player_component(env, actor_addr);
  if (!player)
    return s;
  s.zr = env.read_or<i32>(player + off::kPlayerZrItem, -1);
  s.hand = env.read_or<i32>(player + off::kPlayerHeldKind, -1);
  s.lock = env.read_or<i32>(player + off::kPlayerLockState, -1);
  s.ground = env.read_or<i32>(player + off::kPlayerOnGround, -1);
  if (s.ground != -1)
    s.ground &= 1;
  const auto actions = env.follow(actor_addr, {off::kActorComponents, off::kCompActions});
  if (!actions)
    return s;
  s.action = env.read_at<i32>(*actions, {off::kActionMainSlot}, off::kActionId).value_or(-1);
  s.weapon = env.read_at<i32>(*actions, {off::kActionWeaponSlot}, off::kActionId).value_or(-1);
  return s;
}

u32 frame_counter() noexcept {
  const auto& env = active_env();
  if (!env)
    return 0;
  return env.main_ptr<u32>(env.build->frame_counter).read().value_or(0u);
}

u32 frame_counter_direct() noexcept {
  const auto& env = active_env();
  if (!env)
    return 0;
  return *reinterpret_cast<const volatile u32*>(env.main_base + env.build->frame_counter);
}

}  // namespace gz::game
