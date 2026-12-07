#pragma once

#include <optional>

#include "core/types.hpp"
#include "game/build_info.hpp"
#include "platform/memory.hpp"

namespace gz::game {

struct SafetyState {
  uptr manager = 0;
  u32 setting_hash = 0;
  u32 flags_lo = 0;
  u32 flags_hi = 0;
};

// Finds GameSafetyMgr in SceneMgr's component array by vtable (host-testable via IMemory).
std::optional<SafetyState> read_safety_state(platform::IMemory& mem, uptr main_base,
                                             const BuildOffsets& build) noexcept;

}  // namespace gz::game
