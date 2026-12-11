#pragma once

// Actor, component and Blackboard accessors shared by the memfile actor, held-actor and Cucco code
// (offsets are the same on 1.0.0 and 1.1.1).

#include <array>
#include <string_view>

#include "features/saves/memfile/memfile.hpp"
#include "game/env.hpp"

namespace gz::features::memfile_detail {

inline constexpr u32 kActorHomePos = 0x2ECu;
inline constexpr u32 kActorPos = 0x31Cu;
inline constexpr u32 kActorRot = 0x328u;
inline constexpr u32 kActorForcePos = 0x358u;
inline constexpr u32 kActorPreActor = 0x3D8u;
inline constexpr u32 kActorFlags = 0x4A8u;
inline constexpr u32 kActorHomeFlags = 0x519u;

inline constexpr u32 kCompOwnBb = 0x00u;
inline constexpr u32 kCompVis = 0x10u;
inline constexpr u32 kCompAi = 0x48u;
inline constexpr u32 kCompPhysics = 0x50u;
inline constexpr u32 kCompBsa = 0x188u;
inline constexpr u32 kCompModel = 0x260u;
inline constexpr u32 kCompLife = 0x2B8u;
inline constexpr u32 kCompLiftable = 0x2C0u;
inline constexpr u32 kCompLifter = 0x2C8u;
inline constexpr u32 kCompPlayer = 0x358u;

inline constexpr u32 kBsaCurVerb = 0x54u;
inline constexpr u32 kBsaActionHolder = 0x1B0u;
inline constexpr u32 kBsaActionSlots = 0x1C0u;
inline constexpr u32 kBsaSlotFlags = 0x7Cu;
inline constexpr u32 kActionVerbLift = 0x2Bu;
inline constexpr u32 kActionVerbDrown = 0x9Du;

inline constexpr usize kBbStructLen = 0x5A0u;
inline constexpr u32 kBbTableMax = 256u;
inline constexpr u32 kMainVtableMax = 0x6000000u;

inline constexpr int kBbS32 = 0;
inline constexpr int kBbBool = 2;

using platform::MemPerm;

// The 8-aligned pointer at `addr` when `len` bytes there are mapped with `perm`, else 0.
inline uptr ptr_to(platform::IMemory& mem, uptr addr, usize len, MemPerm perm) noexcept {
  return mapped_ptr(mem, addr, len, perm);
}

// The component at `comp_off` of `actor`'s component table, when `len` bytes of it are mapped.
uptr comp_at(platform::IMemory& mem, uptr actor, u32 comp_off, usize len, MemPerm perm) noexcept;

// The actor's header is readable through its PreActor pointer.
bool actor_mapped(platform::IMemory& mem, uptr actor) noexcept;
// The actor's state (+0x2C); game::kActorStateDead when unreadable.
u32 actor_state(platform::IMemory& mem, uptr actor) noexcept;
// FNV-1a of the actor's name (at most 64 characters); false when the name isn't readable.
bool actor_name(platform::IMemory& mem, uptr actor, FixedString<64>& out) noexcept;
u32 fnv1a_str(std::string_view s) noexcept;
bool starts_ci(std::string_view s, std::string_view prefix) noexcept;

bool finite_vec3(const std::array<f32, 3>& v) noexcept;
bool finite_mat33(const std::array<f32, 9>& m) noexcept;

uptr actor_own_blackboard(platform::IMemory& mem, uptr actor) noexcept;
uptr actor_ai_blackboard(platform::IMemory& mem, uptr actor) noexcept;
// The AI controller's Blackboard, else the actor's own.
uptr actor_blackboard(platform::IMemory& mem, uptr actor) noexcept;
uptr actor_bsa_comp(platform::IMemory& mem, uptr actor) noexcept;
uptr actor_physics_comp(platform::IMemory& mem, uptr actor) noexcept;

// Finds `name` in Blackboard table `table_idx` (kBbS32, kBbBool, ...): its value's address.
bool bb_find_named(platform::IMemory& mem, uptr bb, int table_idx, std::string_view name,
                   uptr& val_addr, bool write) noexcept;
bool bb_read_s32(platform::IMemory& mem, uptr bb, std::string_view name, i32& out) noexcept;
bool bb_write_s32(platform::IMemory& mem, uptr bb, std::string_view name, i32 val) noexcept;
bool bb_read_bool(platform::IMemory& mem, uptr bb, std::string_view name, u8& out) noexcept;
bool bb_write_bool(platform::IMemory& mem, uptr bb, std::string_view name, u8 val) noexcept;

// Sends a 0x60-byte BSAComponent::setActionVerb request; 0 on success, -1 when it can't be sent.
int bsa_request_verb(const game::GameEnv& env, uptr bsa, u32 verb, u32 slot, u16 flags) noexcept;

// Moves an actor: its physics body (forceSetPosAndRot), else its force-position, and always the
// actor's own position/rotation (distance-paused actors otherwise stay where they were).
void actor_apply_transform(const game::GameEnv& env, uptr actor, const std::array<f32, 3>& pos,
                           const std::array<f32, 9>& rot) noexcept;

// --- Cucco state (memfile_cucco.cpp) ---

bool is_cucco_name(std::string_view name) noexcept;
bool capture_cucco_state(const game::GameEnv& env, uptr actor, u64 instance_id, u32 name_hash,
                         MemfileCucco& out) noexcept;
bool write_home_pos(platform::IMemory& mem, uptr actor, const std::array<f32, 3>& pos) noexcept;
void restore_water_contact(platform::IMemory& mem, uptr actor, const MemfileCucco& c) noexcept;
void restore_model_fade(platform::IMemory& mem, uptr actor, const MemfileCucco& c) noexcept;
bool cucco_fade_active(const MemfileCucco& c) noexcept;
// Queues the drowning restore for `actor` (stepped by step_drown_jobs every frame).
void queue_drown_job(const game::GameEnv& env, uptr actor, const MemfileCucco& c) noexcept;
void step_drown_jobs(const game::GameEnv& env) noexcept;
// Clears the drown jobs and the Cucco watches.
void clear_drown_jobs() noexcept;
u32 actor_cur_verb(platform::IMemory& mem, uptr actor) noexcept;
u32 bsa_slot0_verb(platform::IMemory& mem, uptr bsa) noexcept;
f32 actor_model_alpha(platform::IMemory& mem, uptr actor) noexcept;
// Logs state, verb, alpha, DoForceReturnHome and position changes of a Cucco within 15 units of
// `origin` for the next 240 frames (stepped by step_cucco_watches).
void watch_nearby_cucco(platform::IMemory& mem, uptr actor, const std::array<f32, 3>& origin) noexcept;
void step_cucco_watches(platform::IMemory& mem) noexcept;

}  // namespace gz::features::memfile_detail
