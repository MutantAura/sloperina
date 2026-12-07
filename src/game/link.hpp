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

struct LinkFacing {
  f64 fx = 0.0;
  f64 fz = 0.0;
};

uptr link_actor() noexcept;
std::optional<HealthPair> link_health() noexcept;
std::optional<Vec3> link_drawn_pos() noexcept;
std::optional<LinkFacing> link_facing() noexcept;
platform::GamePtr<i32> link_magic_meter() noexcept;
platform::GamePtr<f32> link_js_height_ptr() noexcept;
uptr link_equip_owner() noexcept;
uptr link_equip_component() noexcept;
u32 frame_counter() noexcept;

}  // namespace gz::game
