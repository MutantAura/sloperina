#pragma once

#include <array>
#include <optional>

#include "core/math.hpp"
#include "core/string.hpp"
#include "core/types.hpp"

namespace gz::game {

inline constexpr usize kSavePosSlots = 2;
inline constexpr usize kSavePosSlotA = 0;
inline constexpr usize kSavePosSlotB = 1;

struct SavePosSlot {
  f32 yaw = 0.0f;  // radians, 0 = +z (atan2(x, z))
  Vec3 pos{};      // Link's feet position
  bool valid = false;
};

struct OcarinaSavePosInfo {
  bool shown = false;
  bool no_valid_ground = false;  // bit 24; else bit 20 (marked not to keep)
  SavePosSlot slot{};
};

// Reads AutoSaveMgr's two restart-position slots (A and B).
bool save_pos_slots(std::array<SavePosSlot, kSavePosSlots>& out) noexcept;

// Reads AutoSaveMgr's short Link state name ("Move", "Wait", "EvtTalk", ...) at +0x1DC.
bool save_pos_link_state(FixedString<32>& out) noexcept;

// Updates ocarina-keep diagnostic state (read-only; call once per frame on game thread).
void save_pos_frame() noexcept;

const OcarinaSavePosInfo& save_pos_ocarina_info() noexcept;

// Returns the AutoSaveMgr object address for the current scene (or 0 if unavailable).
uptr autosave_mgr_addr() noexcept;

}  // namespace gz::game
