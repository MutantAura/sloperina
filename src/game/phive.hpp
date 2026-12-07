#pragma once

#include <optional>

#include "core/math.hpp"
#include "core/types.hpp"

namespace gz::game {

struct CctHandles {
  uptr property = 0;
  uptr body = 0;
};

// Resolves Link's active character controller property & body pointers via Phive/actor components.
std::optional<CctHandles> link_cct() noexcept;

bool cct_set_position(const CctHandles& cct, Vec3 pos) noexcept;
bool cct_set_velocity(const CctHandles& cct, Vec3 vel) noexcept;
bool cct_force_no_hit(const CctHandles& cct, bool enable) noexcept;

}  // namespace gz::game
