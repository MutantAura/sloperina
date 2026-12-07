#pragma once

#include "core/containers.hpp"
#include "core/math.hpp"
#include "core/string.hpp"
#include "core/types.hpp"

namespace gz::game {

struct ActorInfo {
  uptr ptr = 0;
  u32 id = 0;
  u32 state = 0;
  Vec3 pos{};
  FixedString<48> name{};
  i32 hp = 0;
  i32 max_hp = 0;
  bool has_life = false;
  bool invincible = false;
};

// Collects up to `out.capacity()` active actors from ActorMgr's red-black tree.
usize collect_actors(FixedVec<ActorInfo, 128>& out) noexcept;

}  // namespace gz::game
