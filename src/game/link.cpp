#include "game/link.hpp"

#include <cmath>

#include "game/actors.hpp"
#include "game/offsets.hpp"

#include "game/env.hpp"
#include "game/gamedata.hpp"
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

uptr link_player_component() noexcept {
  const auto& env = active_env();
  const uptr actor_addr = link_actor();
  if (!actor_addr || !env)
    return 0;

  auto player = env.ptr(actor_addr)
                    .follow(off::kActorComponents)
                    .and_then([](auto comps) { return comps.follow(off::kCompPlayer); });
  if (!player.has_value() || (player->addr() & 7u) != 0)
    return 0;

  auto owner = player->read_at<uptr>(kPlayerActor);
  if (!owner.has_value() || *owner != actor_addr)
    return 0;
  return player->addr();
}

}  // namespace

uptr link_actor() noexcept {
  const auto& env = active_env();
  if (!env)
    return 0;
  const uptr expected_vt = env.main_base + env.build->vt_linkobj;

  for (const auto& lp : env.build->link_paths) {
    if (!lp.global)
      break;
    auto actor = env.main_ptr(lp.global)
                     .follow()
                     .and_then([&](auto holder) { return holder.follow(lp.member); });
    if (!actor.has_value())
      continue;
    auto vt = actor->read_at<uptr>(0);
    if (vt.has_value() && *vt == expected_vt)
      return actor->addr();
  }
  return 0;
}

std::optional<HealthPair> link_health() noexcept {
  const auto& env = active_env();
  const uptr actor_addr = link_actor();
  if (!actor_addr || !env)
    return std::nullopt;
  const uptr expected_vt = env.main_base + env.build->vt_param;

  auto params = env.ptr(actor_addr)
                    .follow(kActorStatePtr)
                    .and_then([](auto state) { return state.follow(kStateParamsPtr); });
  if (!params.has_value())
    return std::nullopt;

  auto cur_p = params->follow(kParamsHealthCur);
  auto max_p = params->follow(kParamsHealthMax);
  if (!cur_p.has_value() || !max_p.has_value())
    return std::nullopt;

  auto vt_cur = cur_p->read_at<uptr>(0);
  auto vt_max = max_p->read_at<uptr>(0);
  if (!vt_cur.has_value() || !vt_max.has_value() || *vt_cur != expected_vt ||
      *vt_max != expected_vt) {
    return std::nullopt;
  }

  return HealthPair{
      cur_p->at_offset<i32>(kParamValue),
      max_p->at_offset<i32>(kParamValue),
  };
}

std::optional<Vec3> link_drawn_pos() noexcept {
  const auto& env = active_env();
  if (!env)
    return std::nullopt;
  return to_optional(env.singleton(env.build->disp_ptr)
                         .and_then([](auto disp) { return disp.template read_at<Vec3>(kDispPosition); }));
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

bool link_set_hit_level(u8 level, bool reset_flag) noexcept {
  const auto& env = active_env();
  const uptr hit = env ? actor_component(*env.mem, link_actor(), off::kCompBase) : 0;
  if (!hit)
    return false;
  if (reset_flag)
    (void)env.mem->write<u32>(hit + off::kBaseHitFlag, 0u);
  return env.mem->write<u8>(hit + off::kBaseHitLevel, level).has_value();
}

LinkState read_link_state() noexcept {
  LinkState s{};
  if (auto f = link_facing(); f.has_value()) {
    s.facing = std::atan2(static_cast<f32>(f->fx), static_cast<f32>(f->fz)) * (180.0f / 3.14159265f);
    if (s.facing < 0.0f)
      s.facing += 360.0f;
  }
  const auto& env = active_env();
  const uptr actor_addr = link_actor();
  if (!actor_addr || !env)
    return s;
  if (auto v = env.ptr(actor_addr).read_at<Vec3>(off::kLinkVelocity); v.has_value()) {
    s.has_velocity = true;
    s.velocity = *v;
  }
  const uptr player = link_player_component();
  if (!player)
    return s;
  auto p = env.ptr(player);
  auto read_i32 = [](auto ptr, u32 offset) noexcept {
    return ptr.template read_at<u32>(offset)
        .transform([](u32 v) { return static_cast<i32>(v); })
        .value_or(-1);
  };
  s.zr = read_i32(p, off::kPlayerZrItem);
  s.hand = read_i32(p, off::kPlayerHeldKind);
  s.lock = read_i32(p, off::kPlayerLockState);
  s.ground = read_i32(p, off::kPlayerOnGround);
  if (s.ground != -1)
    s.ground &= 1;
  auto actions = env.ptr(actor_addr)
                     .follow(off::kActorComponents)
                     .and_then([](auto comps) { return comps.follow(off::kCompActions); });
  if (!actions.has_value())
    return s;
  if (auto main = actions->follow(off::kActionMainSlot); main.has_value())
    s.action = read_i32(*main, off::kActionId);
  if (auto weapon = actions->follow(off::kActionWeaponSlot); weapon.has_value())
    s.weapon = read_i32(*weapon, off::kActionId);
  return s;
}

u32 frame_counter() noexcept {
  const auto& env = active_env();
  if (!env)
    return 0;
  return env.main_ptr<u32>(env.build->frame_counter).read().value_or(0u);
}

}  // namespace gz::game
