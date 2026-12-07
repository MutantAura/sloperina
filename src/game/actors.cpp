#include "game/actors.hpp"

// TODO(PORT_TODO PT-09): L2->L4 layer violation — accept game::GameEnv instead of app::runtime_state().
// TODO(PORT_TODO PT-11): Use GamePtr<T> + C++23 std::expected::and_then() for actor/Life pointer walks.
#include "app/runtime.hpp"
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

bool read_actor_info(platform::IMemory& mem, uptr main_base, const BuildOffsets& b, uptr actor,
                     ActorInfo& info) noexcept {
  info = {};
  info.ptr = actor;
  if (auto id = mem.read<u32>(actor + kActorId); id.has_value())
    info.id = *id;
  if (auto st = mem.read<u32>(actor + kActorState); st.has_value())
    info.state = *st;
  if (auto pos = mem.read<Vec3>(actor + kActorPos); pos.has_value())
    info.pos = *pos;

  if (auto name_ptr = mem.read_ptr(actor + kActorName); name_ptr.has_value() && *name_ptr >= 0x1000u) {
    u8 raw[48]{};
    if (mem.read_bytes(*name_ptr, std::span<u8>{raw, sizeof(raw) - 1}).has_value()) {
      raw[sizeof(raw) - 1] = 0;
      info.name.assign(reinterpret_cast<const char*>(raw));
    }
  }

  // Read Life component [[actor + 0x270] + 0x2B8].
  if (auto comps = mem.read_ptr(actor + kActorComponents); comps.has_value() && *comps >= 0x1000u) {
    if (auto life = mem.read_ptr(*comps + kComponentsLife); life.has_value() && *life >= 0x1000u) {
      bool vt_ok = true;
      if (b.vt_life) {
        auto vt = mem.read_ptr(*life);
        vt_ok = vt.has_value() && *vt == main_base + b.vt_life;
      }
      if (vt_ok) {
        auto cur_p = mem.read_ptr(*life + kLifeCurrent);
        auto max_p = mem.read_ptr(*life + kLifeMax);
        if (cur_p.has_value() && *cur_p >= 0x1000u && max_p.has_value() && *max_p >= 0x1000u) {
          auto cur = mem.read<i32>(*cur_p + kParamValue);
          auto mx = mem.read<i32>(*max_p + kParamValue);
          if (cur.has_value() && mx.has_value()) {
            info.hp = *cur;
            info.max_hp = *mx;
            info.has_life = true;
          }
        }
        auto c0 = mem.read<u32>(*life + kLifeInvRing0 + kRingCount);
        auto c1 = mem.read<u32>(*life + kLifeInvRing1 + kRingCount);
        info.invincible = (c0.has_value() && *c0 > 0) || (c1.has_value() && *c1 > 0);
      }
    }
  }
  return true;
}

}  // namespace

usize collect_actors(FixedVec<ActorInfo, 128>& out) noexcept {
  out.clear();
  const auto& rt = app::runtime_state();
  if (!rt.build || !rt.main_base || !rt.build->actor_mgr_ptr)
    return 0;

  auto& mem = platform::safe_mem();
  auto mgr = mem.read_ptr(rt.main_base + rt.build->actor_mgr_ptr);
  if (!mgr.has_value() || *mgr < 0x1000u)
    return 0;
  auto root = mem.read_ptr(*mgr + kActorMgrRoot);
  if (!root.has_value() || *root < 0x1000u)
    return 0;

  // Iterative DFS over ActorMgr's red-black tree + duplicate-key chain.
  FixedVec<uptr, 64> stack{};
  stack.push_back(*root);
  usize visited = 0;
  while (!stack.empty() && !out.full() && visited < 512) {
    const uptr node = stack[stack.size() - 1];
    stack.pop_back();
    ++visited;

    auto right = mem.read_ptr(node + kNodeRight);
    auto left = mem.read_ptr(node + kNodeLeft);
    if (right.has_value() && *right >= 0x1000u)
      (void)stack.push_back(*right);
    if (left.has_value() && *left >= 0x1000u)
      (void)stack.push_back(*left);

    auto actor = mem.read_ptr(node + kNodeActor);
    if (actor.has_value() && *actor >= 0x1000u) {
      ActorInfo info{};
      if (read_actor_info(mem, rt.main_base, *rt.build, *actor, info))
        (void)out.push_back(info);
    }

    // Walk duplicate-key linked list (entry+0x38, where entry+0x28 is actor).
    auto dup = mem.read_ptr(node + kNodeNextDup);
    for (int d = 0; d < 16 && !out.full() && dup.has_value() && *dup >= 0x1000u; ++d) {
      auto da = mem.read_ptr(*dup + kEntryActor);
      if (da.has_value() && *da >= 0x1000u) {
        ActorInfo info{};
        if (read_actor_info(mem, rt.main_base, *rt.build, *da, info))
          (void)out.push_back(info);
      }
      dup = mem.read_ptr(*dup + kEntryNextDup);
    }
  }
  return out.size();
}

}  // namespace gz::game
