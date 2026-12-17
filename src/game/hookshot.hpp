#pragma once

#include <array>
#include <optional>
#include <string_view>

#include "core/math.hpp"
#include "core/types.hpp"

namespace gz::game {

struct GameEnv;

inline constexpr u32 kLongshotKey = 0xAD28A0F2u;
inline constexpr u32 kHookshotKey = 0x9472DF51u;
inline constexpr usize kHookshotWeaponCount = 2;
inline constexpr usize kHookshotStates = 6;
inline constexpr usize kHookshotRecordSize = 0xF8;
inline constexpr usize kHookshotBoneMax = 64;
inline constexpr usize kHookshotRefNameMax = 96;
inline constexpr u32 kHookshotSnapshotVersion = 1u;

struct HookshotWeaponInfo {
  u32 key;
  const char* name;
};

inline constexpr std::array<HookshotWeaponInfo, kHookshotWeaponCount> kHookshotWeapons{{
    {kLongshotKey, "longshot"},
    {kHookshotKey, "hookshot"},
}};

namespace hsoff {
inline constexpr u32 kComponentsAi = 0x3D8;
inline constexpr u32 kAiBuckets = 0x20;
inline constexpr u32 kAiBucketCount = 0x2C;
inline constexpr usize kBucketSize = 0x38;
inline constexpr u32 kBucketRecords = 0x10;
inline constexpr u32 kBucketTail = 0x24;
inline constexpr usize kBucketTailSize = 0x14;
inline constexpr u32 kMaxBuckets = 64;

inline constexpr u32 kRecHookLink = 0x20;
inline constexpr u32 kRecAttachLink = 0x38;
inline constexpr u32 kRecBone = 0x50;
inline constexpr u32 kRecStart = 0xA0;
inline constexpr u32 kRecTarget = 0xAC;
inline constexpr u32 kRecActive = 0xD8;
inline constexpr u32 kRecFlags = 0xD9;
inline constexpr u32 kRecState = 0xDE;
inline constexpr u32 kRecRequest = 0xDF;
inline constexpr u32 kRecReady = 0xE0;

inline constexpr u8 kRecFlagStored = 0x20;
}  // namespace hsoff

enum class HookshotRefKind : u8 {
  Empty = 0,
  Link = 1,
  Hook = 2,
  Banc = 3,
  Session = 4,
};

struct HookshotActorRef {
  u64 instance_id = 0;
  u32 runtime_id = 0;
  u16 flags = 0;
  HookshotRefKind kind = HookshotRefKind::Empty;
  u8 reserved = 0;
  std::array<char, kHookshotRefNameMax> name{};
};

struct HookshotStateData {
  u32 vtable = 0;
  std::array<u8, kHookshotRecordSize> data{};
};

// Self-contained, all-zero default-constructible snapshot of one Shootable_Hook weapon record.
// Shared by synthetic marker HSS and future memfile capture/restore.
struct HookshotRecordSnapshot {
  u32 version = 0;
  u32 key = 0;
  u32 index = 0;
  u32 bucket_count = 0;
  std::array<u8, hsoff::kBucketTailSize> bucket{};
  std::array<u8, kHookshotRecordSize> record{};
  std::array<char, kHookshotBoneMax> bone{};
  u8 tracked_storage = 0;
  u8 have_hook = 0;
  std::array<u8, 2> reserved{};

  HookshotActorRef attachment{};
  HookshotActorRef hit{};

  u32 component_vtable = 0;
  u32 current_state = 0;
  std::array<u8, 0x0C> component_flags{};   // +0x20..0x2B
  std::array<u8, 4> component_tail{};       // +0x260..0x263
  std::array<f32, 3> pos{};
  std::array<f32, 9> rot{};
  std::array<HookshotStateData, kHookshotStates> states{};

  std::array<u8, kHookshotRecordSize> cached_record{};
  std::array<char, kHookshotBoneMax> cached_bone{};
  HookshotActorRef cached_hook{};
  HookshotActorRef cached_attachment{};
  std::array<u8, 48> component_vectors{};   // +0x100..0x117 and +0x12C..0x143
  std::array<u8, 64> component_motion{};    // +0x264..0x2A3

  u32 empty_query_vtable = 0;
  std::array<f32, 3> query_origin{};
  std::array<f32, 3> query_direction{};
  u32 query_reserved = 0;

  u32 bullet_vtable = 0;
  u32 body_vtable = 0;
  u32 bullet_mode = 0;
  u8 bullet_enabled = 0;
  u8 body_suppressed = 0;
  std::array<u8, 2> physics_reserved{};
  std::array<f32, 36> bullet_motion{};      // +0x4C..0xDB: current + previous pose/velocities
};

struct HookshotHandle {
  uptr link = 0;
  uptr bucket = 0;
  uptr rec = 0;
  uptr hook = 0;
  uptr comp = 0;
  std::array<uptr, kHookshotStates> states{};
  uptr bullet = 0;
  uptr body = 0;
  uptr query = 0;
  u32 key = 0;
  u32 index = 0;
  u32 bucket_count = 0;
};

enum class HookshotError : u8 {
  Unsupported = 0,
  NoLink,
  NoRecord,
  ActiveShot,
  InvalidSnapshot,
  InvalidHook,
  InvalidComponent,
  InvalidBullet,
  InvalidQuery,
  UnresolvedRef,
  BindFailed,
  MoveFailed,
  BulletFailed,
};

std::string_view hookshot_error_str(HookshotError e) noexcept;

// Looks up Link's Shootable manager record 0 for `key` (kLongshotKey / kHookshotKey).
uptr hookshot_weapon_record(const GameEnv& env, u32 key) noexcept;

// Whether the active build has all offsets required to apply hookshot storage state (1.0.0).
bool hookshot_apply_supported(const GameEnv& env) noexcept;

// Validates and resolves all live pointers for one weapon record without mutating game memory.
std::optional<HookshotHandle> resolve_hookshot(const GameEnv& env, u32 key, u32 index = 0) noexcept;

// Resolves the first available weapon record with a live Shootable_Hook (longshot, then hookshot).
std::optional<HookshotHandle> resolve_preferred_hookshot(const GameEnv& env) noexcept;

// Captures a live hookshot record into `HookshotRecordSnapshot` (for memfiles or synthetic base).
std::optional<HookshotRecordSnapshot> capture_hookshot(const GameEnv& env, const HookshotHandle& h,
                                                       bool tracked_storage = false) noexcept;

// Mutates a captured snapshot into a stored Flight (state 2) HSS state at world position `pos`.
void make_synthetic_hookshot(HookshotRecordSnapshot& snap, Vec3 pos, Vec3 link_pos) noexcept;

// Validates `snap` and atomically applies it to `h`.
Result<void, HookshotError> apply_hookshot(const GameEnv& env, const HookshotHandle& h,
                                           const HookshotRecordSnapshot& snap,
                                           bool allow_session_refs = false) noexcept;

// High-level helper: synthesizes and applies HSS at `pos` on the preferred live hookshot weapon.
// Returns the weapon key (kLongshotKey / kHookshotKey) on success.
Result<u32, HookshotError> set_hookshot_storage_at(const GameEnv& env, Vec3 pos) noexcept;

}  // namespace gz::game
