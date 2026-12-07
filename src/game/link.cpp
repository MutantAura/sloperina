#include "game/link.hpp"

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
constexpr u32 kActorComponents = 0x270;
constexpr u32 kComponentsPlayer = 0x358;
constexpr u32 kActorFacingZOff = 0x328;
constexpr u32 kActorFacingXOff = 0x330;
constexpr u32 kPlayerActor = 0x18;
constexpr u32 kPlayerJsHeight = 0x18E8;
constexpr u32 kPlayerMagicObj = 0x1B78;
constexpr u32 kMagicObjHashes = 0x38;
constexpr u32 kMagicObjValue = 0x44;
constexpr u32 kMagicObjSize = 0x48;

constexpr u32 kPouchMgrEquipOwner = 0x40;
constexpr u32 kEquipOwnerComponent = 0x18;
constexpr u32 kEquipComponentLink = 0x18;

uptr link_player_component() noexcept {
  const auto& env = active_env();
  const uptr actor_addr = link_actor();
  if (!actor_addr || !env)
    return 0;

  auto player = env.ptr(actor_addr)
                    .follow(kActorComponents)
                    .and_then([](auto comps) { return comps.follow(kComponentsPlayer); });
  if (!player.has_value() || (player->addr() & 7u) != 0)
    return 0;

  auto owner = player->read_at<uptr>(kPlayerActor);
  if (!owner.has_value() || *owner != actor_addr)
    return 0;
  return player->addr();
}

uptr find_pouch_equip_owner() noexcept {
  const auto& env = active_env();
  if (!env)
    return 0;
  auto owner = env.main_ptr(env.build->pouch_mgr_ptr)
                   .follow()
                   .and_then([](auto mgr) { return mgr.follow(kPouchMgrEquipOwner); });
  if (!owner.has_value())
    return 0;
  auto vt = owner->read_at<uptr>(0);
  if (!vt.has_value() || *vt != env.main_base + env.build->vt_equip_owner)
    return 0;
  return owner->addr();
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
  return to_optional(env.main_ptr(env.build->disp_ptr)
                         .follow()
                         .and_then([](auto holder) { return holder.follow(); })
                         .and_then([](auto disp) { return disp.template read_at<Vec3>(kDispPosition); }));
}

std::optional<LinkFacing> link_facing() noexcept {
  const auto& env = active_env();
  const uptr actor_addr = link_actor();
  if (!actor_addr || !env)
    return std::nullopt;
  auto actor = env.ptr(actor_addr);
  auto fz = actor.read_at<f32>(kActorFacingZOff);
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
  const uptr addr = player + kPlayerJsHeight;
  if (!env.mem->is_mapped(addr, sizeof(f32), platform::MemPerm::Read))
    return {};
  return env.ptr<f32>(addr);
}

uptr link_equip_component() noexcept {
  const auto& env = active_env();
  const uptr link = link_actor();
  if (!link || !env)
    return 0;
  const uptr owner = find_pouch_equip_owner();
  if (!owner)
    return 0;
  auto comp = env.ptr(owner).follow(kEquipOwnerComponent);
  if (!comp.has_value())
    return 0;
  auto vt = comp->read_at<uptr>(0);
  auto bound_link = comp->read_at<uptr>(kEquipComponentLink);
  if (!vt.has_value() || *vt != env.main_base + env.build->vt_equip || !bound_link.has_value() ||
      *bound_link != link) {
    return 0;
  }
  return comp->addr();
}

uptr link_equip_owner() noexcept {
  return link_equip_component() ? find_pouch_equip_owner() : 0;
}

u32 frame_counter() noexcept {
  const auto& env = active_env();
  if (!env)
    return 0;
  return env.main_ptr<u32>(env.build->frame_counter).read().value_or(0u);
}

}  // namespace gz::game
