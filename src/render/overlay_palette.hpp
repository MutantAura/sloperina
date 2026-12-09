#pragma once

#include "core/types.hpp"

// World overlay colours (0xAARRGGBB) and fill alphas shared by the 3D views.
namespace gz::render::palette {

// Packs an opaque colour with alpha `a` (0..1).
constexpr u32 with_alpha(u32 rgb, f32 a) noexcept {
  const u32 a8 = static_cast<u32>(a * 255.0f + 0.5f);
  return (a8 << 24) | (rgb & 0x00FFFFFFu);
}

// Void out (voidmap).
inline constexpr u32 kVoidGround = 0xFFEBF5FFu;     // white: edge of the mapped ground
inline constexpr u32 kVoidDeadly = 0xFFFF2924u;     // red: a deadly cell, or the fence once Link is past it
inline constexpr u32 kVoidRing = 0xFFFF8F1Fu;       // orange: the 8 unit fence
inline constexpr u32 kVoidShiftOk = 0xFF2EEB52u;    // green: the fence moves here
inline constexpr u32 kVoidShiftFail = 0xFFF52E29u;  // red: the fence stays put here
inline constexpr u32 kVoidArea = 0xFFB85CFFu;       // purple: a placed void area
inline constexpr u32 kVoidBounds = 0xFF29E0FFu;     // cyan: the ground map's outer box
inline constexpr u32 kInside = 0xFFFF524Du;         // red: Link is inside it

// Interaction ranges (interactview).
inline constexpr u32 kTalk = 0xFF47DBFFu;
inline constexpr u32 kTalkIn = 0xFFC7FFFFu;
inline constexpr u32 kTalkLock = 0xFF2E8FB8u;
inline constexpr u32 kAct = 0xFFD18FFFu;
inline constexpr u32 kActIn = 0xFFF5DBFFu;
inline constexpr u32 kActLock = 0xFF8A61B8u;
inline constexpr u32 kDoor = 0xFFFFA333u;
inline constexpr u32 kDoorIn = 0xFFFFDB8Fu;
inline constexpr u32 kGuardCaught = 0xFFFF2E29u;

// Fill alphas.
inline constexpr f32 kFaceAlpha = 0.16f;        // void columns', fence's and outer box's sides
inline constexpr f32 kGroundFaceAlpha = 0.24f;  // fence-shift ground tiles
inline constexpr f32 kRangeFaceAlpha = 0.24f;   // interaction range fills

}  // namespace gz::render::palette
