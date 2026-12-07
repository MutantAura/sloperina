#include "game/save_pos.hpp"

#include "game/env.hpp"
#include "game/link.hpp"

extern "C" float atan2f(float y, float x);

namespace gz::game {

namespace {

constexpr u32 kSceneCurrentOff = 0x1F0;
constexpr u32 kSceneCountOff = 0x50;
constexpr u32 kSceneComponentsOff = 0x58;
constexpr u32 kSceneComponentsMax = 64;
constexpr u32 kAutoSaveEntry = 12;

constexpr std::array<u32, kSavePosSlots> kSlotOffsets = {0x198u, 0x178u};
constexpr u32 kSlotValidOff = 0x10;
constexpr u32 kLinkStateOff = 0x1DC;
constexpr usize kLinkStateMax = 32;

constexpr u32 kActorComponentsOff = 0x270;
constexpr u32 kComponentsPlayerOff = 0x358;
constexpr u32 kComponentsBodyOff = 0x3A8;
constexpr u32 kActorPosOff = 0x31C;
constexpr u32 kActorFacingXOff = 0x330;
constexpr u32 kActorFacingZOff = 0x348;
constexpr u32 kPlayerGroundOff = 0x13D0;
constexpr u32 kPlayerForcedOff = 0x1948;
constexpr u32 kNanBits = 0x7FC00000u;
constexpr u32 kEventRunningOff = 0x68;

constexpr u32 kGroundStanding = 1u << 2;
constexpr u32 kGroundNoValidNear = 1u << 24;
constexpr u32 kGroundMarkedNotKept = 1u << 20;
constexpr u32 kGroundHoldsOtherwise = 0x0082A02u;

constinit uptr g_cached_scene = 0;
constinit uptr g_cached_mgr = 0;
constinit OcarinaSavePosInfo g_ocarina{};

i32 read_link_state(platform::GamePtr<void> components) noexcept {
  auto state = components.follow<void>(0x188).and_then(
      [](auto holder) { return holder.template follow<void>(0x1C0); });
  if (!state.has_value())
    return -1;
  auto id = state->read_at<u32>(0x28);
  if (!id.has_value())
    return -1;
  if (*id == 0x11Au) {
    auto sub = state->read_at<u32>(0x4C);
    if (!sub.has_value())
      return -1;
    return static_cast<i32>(*sub);
  }
  return static_cast<i32>(*id);
}

bool standing_on_body(platform::GamePtr<void> components) noexcept {
  auto kind = components.follow<void>(kComponentsBodyOff).and_then(
      [](auto body) { return body.template read_at<u32>(0x38); });
  return kind.has_value() && *kind == 1u;
}

bool event_running() noexcept {
  const auto& env = active_env();
  auto ev = env.main_ptr<void>(env.build->event_state_ptr).follow<void>(0);
  if (!ev.has_value())
    return true;
  auto running = ev->read_at<uptr>(kEventRunningOff);
  return !running.has_value() || *running != 0;
}

bool state_holds_point(i32 state) noexcept {
  return state < 0 || state == 0x22 || state == 0x23 || state == 0x24 || state == 0x56 ||
         state == 0x9C || state == 0xFF;
}

}  // namespace

uptr autosave_mgr_addr() noexcept {
  const auto& env = active_env();
  if (!env)
    return 0;
  auto scene = env.main_ptr<void>(env.build->scene_mgr_ptr)
                   .follow<void>(0)
                   .and_then([](auto sm) { return sm.template follow<void>(kSceneCurrentOff); });
  if (!scene.has_value())
    return 0;

  const uptr want_vt = env.main_base + env.build->vt_autosave;
  if (scene->addr() == g_cached_scene && g_cached_mgr != 0) {
    auto vt = env.ptr<uptr>(g_cached_mgr).read();
    if (vt.has_value() && *vt == want_vt)
      return g_cached_mgr;
  }

  g_cached_scene = scene->addr();
  g_cached_mgr = 0;

  auto count = scene->read_at<u32>(kSceneCountOff);
  auto comps = scene->follow<void>(kSceneComponentsOff);
  if (!count.has_value() || !comps.has_value() || *count <= kAutoSaveEntry ||
      *count > kSceneComponentsMax) {
    return 0;
  }
  auto comp = comps->follow<void>(kAutoSaveEntry * sizeof(uptr));
  if (!comp.has_value())
    return 0;
  auto vt = comp->read_at<uptr>(0);
  if (vt.has_value() && *vt == want_vt)
    g_cached_mgr = comp->addr();
  return g_cached_mgr;
}

bool save_pos_link_state(FixedString<32>& out) noexcept {
  out.clear();
  const uptr mgr_addr = autosave_mgr_addr();
  if (!mgr_addr)
    return false;
  const auto& env = active_env();
  auto p = env.ptr<char>(mgr_addr + kLinkStateOff);
  for (usize i = 0; i < kLinkStateMax; ++i) {
    auto ch = p.read_at<char>(static_cast<u32>(i));
    if (!ch.has_value())
      return false;
    if (*ch == '\0')
      return !out.empty();
    if (*ch < 0x21 || *ch > 0x7E) {
      out.clear();
      return false;
    }
    out.push_back(*ch);
  }
  out.clear();
  return false;
}

bool save_pos_slots(std::array<SavePosSlot, kSavePosSlots>& out) noexcept {
  const uptr mgr_addr = autosave_mgr_addr();
  if (!mgr_addr)
    return false;
  const auto& env = active_env();
  auto mgr = env.ptr<void>(mgr_addr);
  for (usize i = 0; i < kSavePosSlots; ++i) {
    const u32 off = kSlotOffsets[i];
    auto yaw = mgr.read_at<f32>(off);
    auto pos = mgr.read_at<Vec3>(off + 4u);
    auto valid = mgr.read_at<u8>(off + kSlotValidOff);
    if (!yaw.has_value() || !pos.has_value() || !valid.has_value())
      return false;
    out[i] = SavePosSlot{.yaw = *yaw, .pos = *pos, .valid = (*valid != 0)};
  }
  return true;
}

void save_pos_frame() noexcept {
  g_ocarina.shown = false;
  const auto& env = active_env();
  if (!env)
    return;
  const uptr actor_addr = link_actor();
  if (!actor_addr)
    return;
  auto actor = env.ptr<void>(actor_addr);
  auto components = actor.follow<void>(kActorComponentsOff);
  if (!components.has_value())
    return;
  auto player = components->follow<void>(kComponentsPlayerOff);
  if (!player.has_value())
    return;

  auto ground = player->read_at<u32>(kPlayerGroundOff);
  auto forced = player->read_at<u32>(kPlayerForcedOff);
  if (!ground.has_value() || !forced.has_value())
    return;

  if ((*ground & (kGroundNoValidNear | kGroundMarkedNotKept)) == 0)
    return;
  if ((*ground & kGroundStanding) == 0 || (*ground & kGroundHoldsOtherwise) != 0)
    return;
  if (*forced != kNanBits)
    return;
  if (event_running() || standing_on_body(*components) ||
      state_holds_point(read_link_state(*components))) {
    return;
  }

  auto pos = actor.read_at<Vec3>(kActorPosOff);
  auto fx = actor.read_at<f32>(kActorFacingXOff);
  auto fz = actor.read_at<f32>(kActorFacingZOff);
  if (!pos.has_value() || !fx.has_value() || !fz.has_value())
    return;

  g_ocarina.shown = true;
  g_ocarina.no_valid_ground = (*ground & kGroundNoValidNear) != 0;
  g_ocarina.slot = SavePosSlot{
      .yaw = atan2f(*fx, *fz),
      .pos = *pos,
      .valid = true,
  };
}

const OcarinaSavePosInfo& save_pos_ocarina_info() noexcept { return g_ocarina; }

}  // namespace gz::game
