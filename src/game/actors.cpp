#include "game/actors.hpp"

#include "game/env.hpp"
#include "platform/memory.hpp"

namespace gz::game {

namespace {

constexpr u32 kActorMgrRoot = 0x38;
constexpr u32 kNodeLeft = 0x00;
constexpr u32 kNodeRight = 0x08;
constexpr u32 kNodeActor = 0x20;    // entry+0x28 where node is at entry+0x08
constexpr u32 kNodeNextDup = 0x30;  // entry+0x38 duplicate-key chain
constexpr u32 kEntryActor = 0x28;
constexpr u32 kEntryNextDup = 0x38;

constexpr u32 kActorId = 0x18;
constexpr u32 kActorName = 0x20;
constexpr u32 kActorState = 0x2C;
constexpr u32 kActorComponents = 0x270;
constexpr u32 kActorPos = 0x31C;

constexpr u32 kComponentsLife = 0x2B8;
constexpr u32 kLifeCurrent = 0x1C10;
constexpr u32 kLifeMax = 0x1C18;
constexpr u32 kParamValue = 0x08;
constexpr u32 kLifeInvRing0 = 0x1C28;
constexpr u32 kLifeInvRing1 = 0x1C60;
constexpr u32 kRingCount = 0x10;

bool read_actor_info(const GameEnv& env, platform::GamePtr<void> actor, ActorInfo& info) noexcept {
  info = {};
  info.ptr = actor.addr();
  if (auto id = actor.read_at<u32>(kActorId); id.has_value())
    info.id = *id;
  if (auto st = actor.read_at<u32>(kActorState); st.has_value())
    info.state = *st;
  if (auto pos = actor.read_at<Vec3>(kActorPos); pos.has_value())
    info.pos = *pos;

  if (auto name_ptr = actor.follow(kActorName); name_ptr.has_value()) {
    u8 raw[48]{};
    if (env.mem->read_bytes(name_ptr->addr(), std::span<u8>{raw, sizeof(raw) - 1}).has_value()) {
      raw[sizeof(raw) - 1] = 0;
      info.name.assign(reinterpret_cast<const char*>(raw));
    }
  }

  // Read Life component [[actor + 0x270] + 0x2B8].
  auto life = actor.follow(kActorComponents)
                  .and_then([](auto comps) { return comps.follow(kComponentsLife); });
  if (life.has_value()) {
    bool vt_ok = true;
    if (env.build->vt_life) {
      auto vt = life->read_at<uptr>(0);
      vt_ok = vt.has_value() && *vt == env.main_base + env.build->vt_life;
    }
    if (vt_ok) {
      auto cur = life->follow(kLifeCurrent)
                     .and_then([](auto p) { return p.template read_at<i32>(kParamValue); });
      auto mx = life->follow(kLifeMax)
                    .and_then([](auto p) { return p.template read_at<i32>(kParamValue); });
      if (cur.has_value() && mx.has_value()) {
        info.hp = *cur;
        info.max_hp = *mx;
        info.has_life = true;
      }
      auto c0 = life->read_at<u32>(kLifeInvRing0 + kRingCount);
      auto c1 = life->read_at<u32>(kLifeInvRing1 + kRingCount);
      info.invincible = (c0.has_value() && *c0 > 0) || (c1.has_value() && *c1 > 0);
    }
  }
  return true;
}

}  // namespace

usize collect_actors(FixedVec<ActorInfo, 128>& out) noexcept {
  out.clear();
  const auto& env = active_env();
  if (!env || !env.build->actor_mgr_ptr)
    return 0;

  auto root = env.main_ptr(env.build->actor_mgr_ptr)
                  .follow()
                  .and_then([](auto mgr) { return mgr.follow(kActorMgrRoot); });
  if (!root.has_value())
    return 0;

  // Iterative DFS over ActorMgr's red-black tree + duplicate-key chain.
  FixedVec<platform::GamePtr<void>, 64> stack{};
  (void)stack.push_back(*root);
  usize visited = 0;
  while (!stack.empty() && !out.full() && visited < 512) {
    const auto node = stack.back();
    stack.pop_back();
    ++visited;

    if (auto right = node.follow(kNodeRight); right.has_value())
      (void)stack.push_back(*right);
    if (auto left = node.follow(kNodeLeft); left.has_value())
      (void)stack.push_back(*left);

    if (auto actor = node.follow(kNodeActor); actor.has_value()) {
      ActorInfo info{};
      if (read_actor_info(env, *actor, info))
        (void)out.push_back(info);
    }

    // Walk duplicate-key linked list (entry+0x38, where entry+0x28 is actor).
    auto dup = node.follow(kNodeNextDup);
    for (int d = 0; d < 16 && !out.full() && dup.has_value(); ++d) {
      if (auto da = dup->follow(kEntryActor); da.has_value()) {
        ActorInfo info{};
        if (read_actor_info(env, *da, info))
          (void)out.push_back(info);
      }
      dup = dup->follow(kEntryNextDup);
    }
  }
  return out.size();
}

}  // namespace gz::game
