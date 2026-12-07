#pragma once

#include <optional>

#include "core/math.hpp"
#include "core/types.hpp"

namespace gz::game {

struct HealthPair {
  i32* cur = nullptr;
  i32* max = nullptr;
};

uptr link_actor() noexcept;
std::optional<HealthPair> link_health() noexcept;
std::optional<Vec3> link_drawn_pos() noexcept;
i32* link_magic_meter() noexcept;
u32 frame_counter() noexcept;

}  // namespace gz::game
