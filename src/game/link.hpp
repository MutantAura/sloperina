#pragma once

#include <optional>

#include "core/math.hpp"
#include "core/types.hpp"
#include "platform/memory.hpp"

namespace gz::game {

struct HealthPair {
  platform::GamePtr<i32> cur{};
  platform::GamePtr<i32> max{};
};

uptr link_actor() noexcept;
std::optional<HealthPair> link_health() noexcept;
std::optional<Vec3> link_drawn_pos() noexcept;
platform::GamePtr<i32> link_magic_meter() noexcept;
u32 frame_counter() noexcept;

}  // namespace gz::game
