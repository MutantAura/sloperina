#pragma once

#include <array>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>

#include "core/containers.hpp"
#include "core/fn_ref.hpp"
#include "core/math.hpp"
#include "core/string.hpp"
#include "core/types.hpp"

namespace gz::platform {
class IMemory;
}

namespace gz::game {

// The component at `comp_off` in `actor`'s component table ([[actor+0x270]+comp_off], offsets in
// game/offsets.hpp); 0 unless the actor, table and component pointers are 8-aligned and readable.
uptr actor_component(platform::IMemory& mem, uptr actor, u32 comp_off) noexcept;

// ActorInfo::state values: an actor between kActorStateRunning and kActorStateRunningLast is
// spawned and updating.
inline constexpr u32 kActorStateRunning = 4;
inline constexpr u32 kActorStateRunningLast = 5;

struct ActorInfo {
  uptr ptr = 0;
  u32 id = 0;
  u32 state = 0;
  Vec3 pos{};
  FixedString<48> name{};
  i32 hp = 0;
  i32 max_hp = 0;
  bool has_life = false;
  bool invincible = false;
  bool killable = false;
};

struct ActorNear {
  uptr ptr = 0;
  Vec3 pos{};
  f32 distance = 0.0f;
  FixedString<48> name{};
  i32 hp = 0;
  i32 max_hp = 0;
  bool has_life = false;
};

enum class ActorKillResult : u8 {
  Unknown = 0,
  Gone,
  NotAllowed,
  Death,
  DeathRefused,
  Deleted,
  DeleteRefused,
};

enum class SpawnPollResult : u8 {
  Waiting = 0,
  Made,
  Failed,
};

// Calls `fn` with each readable actor in ActorMgr's red-black tree as it's walked (no list copied
// onto the stack); `fn` returns false to stop early. Returns how many actors `fn` saw.
usize for_each_actor(FnRef<bool(const ActorInfo&)> fn) noexcept;
// The same for a `fn` that never stops early.
template <typename Fn>
  requires std::is_void_v<std::invoke_result_t<Fn&, const ActorInfo&>>
usize for_each_actor(Fn&& fn) noexcept {
  return for_each_actor(FnRef<bool(const ActorInfo&)>([&fn](const ActorInfo& a) noexcept {
    fn(a);
    return true;
  }));
}

// Calls `fn` with the address of each actor in ActorMgr's tree (duplicate-key chains included)
// whose header is readable, without reading anything else; `fn` returns false to stop early.
usize walk_actors(FnRef<bool(uptr)> fn) noexcept;
template <typename Fn>
  requires std::is_void_v<std::invoke_result_t<Fn&, uptr>>
usize walk_actors(Fn&& fn) noexcept {
  return walk_actors(FnRef<bool(uptr)>([&fn](uptr a) noexcept {
    fn(a);
    return true;
  }));
}

// The actor an ActorLink/handle at `handle` names (entry at +0x08, generation at +0x10 matched
// against the entry's +0x48, actor at entry+0x40); 0 when stale or unreadable.
uptr actor_from_handle(uptr handle) noexcept;

// Actor header offsets.
inline constexpr u32 kActorNamePtr = 0x20;  // const char*
inline constexpr u32 kActorStateOff = 0x2C;  // u32; >= kActorStateDead: dead or being deleted
inline constexpr u32 kActorStateDead = 7;

// Finds running actors whose name matches `name` (exact).
usize actors_named(std::string_view name, std::span<uptr> out) noexcept;

// Finds running actors within `radius` of Link or an explicit world point, sorted by distance.
usize actors_near(f32 radius, std::span<ActorNear> out) noexcept;
usize actors_near_point(Vec3 center, f32 radius, std::span<ActorNear> out) noexcept;

// Reads a single actor if it is still live in ActorMgr's tree.
bool actor_read(uptr actor, ActorInfo& out) noexcept;

// Whether an actor read by actor_read() is spawned and updating.
constexpr bool actor_alive(const ActorInfo& a) noexcept {
  return a.state >= kActorStateRunning && a.state <= kActorStateRunningLast;
}

// A placed actor's InstanceId, 0 for one without (spawned at run time).
u64 actor_placed_id(uptr actor) noexcept;
uptr actor_find_instance(u64 instance_id) noexcept;

// Up to N entries keyed by their `actor` member, oldest first. Adding to a full set drops the
// oldest entry. Each entry also carries `u64 instance` (its actor's InstanceId) and `i32 rebind`
// (keep() passes left to find it again); an entry waiting to be found again has actor 0.
template <typename Entry, usize N>
class PerActorSet {
 public:
  // keep() passes an entry waits for its actor after a memfile load.
  static constexpr i32 kRebindPasses = 4;

  Entry* find(uptr actor) noexcept {
    return actor ? entries_.find([actor](const Entry& e) { return e.actor == actor; }) : nullptr;
  }
  const Entry* find(uptr actor) const noexcept {
    return actor ? entries_.find([actor](const Entry& e) { return e.actor == actor; }) : nullptr;
  }
  // The entry for fresh.actor, adding fresh (with its actor's InstanceId) when there is none.
  Entry& find_or_add(const Entry& fresh) noexcept {
    if (Entry* e = find(fresh.actor))
      return *e;
    Entry& e = entries_.insert_evict_front(fresh);
    e.instance = actor_placed_id(fresh.actor);
    e.rebind = 0;
    return e;
  }
  void remove(uptr actor) noexcept {
    entries_.erase_if([actor](const Entry& e) { return e.actor == actor; });
  }
  // Drops the entries whose actor is gone or no longer running. While a memfile loads, or once
  // `loads_done` has moved on, a placed actor's entry waits instead and is bound to the actor
  // with its InstanceId again; one whose pointer now holds another actor is treated as gone.
  void keep(bool loading, u32 loads_done) noexcept {
    const bool loaded = loads_done != loads_seen_;
    loads_seen_ = loads_done;
    for (Entry& e : entries_) {
      if (e.actor) {
        ActorInfo a{};
        bool gone = !actor_read(e.actor, a) || !actor_alive(a);
        if (!gone && loaded && e.instance)
          gone = actor_placed_id(e.actor) != e.instance;
        if (!gone)
          continue;
        e.actor = 0;
        if (!e.instance || !(loading || loaded)) {
          e.rebind = 0;
          continue;
        }
        e.rebind = kRebindPasses;
      }
      if (loading)
        continue;
      if (const uptr found = actor_find_instance(e.instance)) {
        e.actor = found;
        e.rebind = 0;
      } else if (e.rebind > 0) {
        --e.rebind;
      }
    }
    entries_.erase_if([](const Entry& e) { return !e.actor && e.rebind <= 0; });
  }

  bool empty() const noexcept { return entries_.empty(); }
  usize size() const noexcept { return entries_.size(); }
  Entry* begin() noexcept { return entries_.begin(); }
  Entry* end() noexcept { return entries_.end(); }
  const Entry* begin() const noexcept { return entries_.begin(); }
  const Entry* end() const noexcept { return entries_.end(); }

 private:
  FixedVec<Entry, N> entries_{};
  u32 loads_seen_ = 0;
};

// Reads an actor's pack name (Gyaml name at +0x260).
bool actor_pack_name(uptr actor, FixedString<64>& out) noexcept;

// Reads a placed actor's Banc PreActor InstanceId ([actor+0x3D8]+0x88).
std::optional<u64> actor_instance_id(uptr actor) noexcept;

// Bone `bone`'s world matrix (3 rows of 4) on `actor`'s model, as QueryModelGetBoneMatrix34f
// gets it; nullopt when it has no bone by that name.
std::optional<std::array<f32, 12>> actor_bone_matrix(uptr actor, const char* bone) noexcept;

// Finds a running actor by its Banc PreActor InstanceId.
uptr actor_find_instance(u64 instance_id) noexcept;

// Reads a string property from a placed actor's Banc Dynamic BYML dictionary.
bool actor_layout_string(uptr actor, std::string_view key, FixedString<64>& out) noexcept;

// Combat & lifecycle operations.
ActorKillResult actor_kill(uptr actor) noexcept;
ActorKillResult actor_despawn(uptr actor) noexcept;
bool actor_remove(uptr actor) noexcept;
// Whether `actor` is in the actor tree and in the running state band.
bool actor_running(uptr actor) noexcept;

// Spawning (fire-and-forget or tracked async handle).
bool actor_spawn(std::string_view name, Vec3 pos, f32 yaw_degrees, u32* result = nullptr) noexcept;
bool actor_spawn_handle(std::string_view name, Vec3 pos, f32 yaw_degrees, uptr& handle,
                        u32* result = nullptr) noexcept;
SpawnPollResult actor_spawn_poll(uptr& handle, uptr& actor_out) noexcept;
void actor_spawn_cancel(uptr& handle) noexcept;

// Horse helpers (for debug > actors quick spawn Epona).
bool actor_own_horse(uptr horse) noexcept;
bool actor_calm_horse(uptr horse) noexcept;

}  // namespace gz::game
