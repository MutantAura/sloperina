#pragma once

#include "core/types.hpp"

// Object-relative (struct member) offsets that are identical in every supported game build.
// Main-binary addresses stay per-build in builds.hpp.
namespace gz::game::off {

// Actor -> component table pointer; components are pointers at these offsets in that table.
inline constexpr u32 kActorComponents = 0x270;
inline constexpr u32 kCompBase = 0x2B8;    // life / hit / fall (FINDINGS: "Life")
inline constexpr u32 kCompPlayer = 0x358;  // player: restart point, JS height, Nayru, ground flags
inline constexpr u32 kCompProbe = 0x460;   // ground-map probe

// Actor starter-actor -> handle entry pointer.
inline constexpr u32 kActorHandleEntry = 0x1B0;
// Offset of the starter request mutex inside the event request object.
inline constexpr u32 kEventReqStarterMtx = 0x1918;
// Event manager -> flow list.
inline constexpr u32 kEventFlows = 0xEB8;
// Camera component slot inside the player camera holder.
inline constexpr u32 kPlayerCameraComponent = 0x360;
// Camera state block inside the camera component.
inline constexpr u32 kPlayerCameraState = 0x5B8;
// UI screen -> name string pointer.
inline constexpr u32 kUiScreenName = 0x178;
// UI screen -> phase value.
inline constexpr u32 kUiScreenPhase = 0x1A4;

}  // namespace gz::game::off
