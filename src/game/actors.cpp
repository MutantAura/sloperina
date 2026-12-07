#include "game/actors.hpp"

#include "app/runtime.hpp"
#include "platform/memory.hpp"

namespace gz::game {

namespace {
constexpr u32 kActorMgrRoot = 0x38;
constexpr u32 kNodeLeft = 0x00;
constexpr u32 kNodeRight = 0x08;
constexpr u32 kNodeActor = 0x20;
constexpr u32 kActorId = 0x18;
constexpr u32 kActorPos = 0x354;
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

  // Iterative DFS over ActorMgr's tree (bounded stack, zero recursion).
  FixedVec<uptr, 64> stack{};
  stack.push_back(*root);
  usize visited = 0;
  while (!stack.empty() && !out.full() && visited < 512) {
    const uptr node = stack[stack.size() - 1];
    // pop
    FixedVec<uptr, 64> next_stack{};
    for (usize i = 0; i + 1 < stack.size(); ++i)
      next_stack.push_back(stack[i]);
    stack = next_stack;
    ++visited;

    auto right = mem.read_ptr(node + kNodeRight);
    auto left = mem.read_ptr(node + kNodeLeft);
    if (right.has_value() && *right >= 0x1000u)
      (void)stack.push_back(*right);
    if (left.has_value() && *left >= 0x1000u)
      (void)stack.push_back(*left);

    auto actor = mem.read_ptr(node + kNodeActor);
    if (!actor.has_value() || *actor < 0x1000u)
      continue;

    ActorInfo info{};
    info.ptr = *actor;
    if (auto id = mem.read<u32>(*actor + kActorId); id.has_value())
      info.id = *id;
    if (auto pos = mem.read<Vec3>(*actor + kActorPos); pos.has_value())
      info.pos = *pos;
    (void)out.push_back(info);
  }
  return out.size();
}

}  // namespace gz::game
