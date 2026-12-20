#pragma once

#include <array>
#include <cmath>
#include <optional>
#include <string_view>

#include "core/containers.hpp"
#include "core/math.hpp"
#include "core/string.hpp"
#include "core/types.hpp"
#include "game/actors.hpp"
#include "render/overlay3d.hpp"

namespace gz::features::view {

inline constexpr int kRebindFrames = 60;

// An actor remembered across memfile loads by its InstanceId and pack name.
struct RebindSlot {
  uptr actor = 0;  // 0 while waiting to rebind after a memfile load
  u64 id = 0;
  FixedString<64> pack{};
  int rebind = 0;

  void capture(uptr a) noexcept {
    *this = RebindSlot{};
    actor = a;
    id = game::actor_instance_id(a).value_or(0);
    (void)game::actor_pack_name(a, pack);
  }

  void clear() noexcept { *this = RebindSlot{}; }
};

// Fixed-capacity set of RebindSlots (used by trail, drownview).
template <usize N>
struct RebindSet {
  FixedVec<RebindSlot, N> items{};

  bool has(uptr actor) const noexcept {
    if (!actor)
      return false;
    for (const RebindSlot& s : items)
      if (s.actor == actor)
        return true;
    return false;
  }

  bool remove(uptr actor) noexcept {
    for (usize i = 0; i < items.size(); ++i) {
      if (items[i].actor == actor) {
        items.remove_at(i);
        return true;
      }
    }
    return false;
  }

  // Adds `actor`, evicting the oldest entry if full.
  void add(uptr actor, bool evict_oldest = false) noexcept {
    if (items.full()) {
      if (!evict_oldest)
        return;
      items.remove_at(0);
    }
    RebindSlot s{};
    s.capture(actor);
    (void)items.push_back(s);
  }

  // Keeps live slots, starts rebinding slots gone during a memfile load, and invokes
  // `on_rebound(actor, id)` or `valid(actor)` when searching.
  template <typename ValidFn, typename ReboundFn>
  void keep(bool loading, bool was_loading, ValidFn&& valid, ReboundFn&& on_rebound) noexcept {
    const bool in_load = loading || was_loading;
    for (usize i = 0; i < items.size(); ++i) {
      RebindSlot& s = items[i];
      if (s.actor) {
        game::ActorInfo a{};
        if (!game::actor_read(s.actor, a) || a.state >= 7u) {
          if (in_load && (s.id || !s.pack.empty())) {
            s.actor = 0;
            s.rebind = kRebindFrames;
          } else {
            items.remove_at(i--);
          }
        }
      } else if (!loading) {
        const uptr found = game::actor_find_by_id_or_pack(s.id, s.pack.view());
        if (found && valid(found)) {
          s.actor = found;
          s.rebind = 0;
          on_rebound(found, s.id);
        } else if (--s.rebind <= 0) {
          items.remove_at(i--);
        }
      }
    }
  }
};

// Per-actor bitmask table used by guardview, interactview, hitview.
template <usize N, typename Mask = u8>
struct PerActorFlags {
  struct Entry {
    uptr actor = 0;
    Mask bits = 0;
  };
  FixedVec<Entry, N> entries{};

  bool empty() const noexcept { return entries.empty(); }
  usize size() const noexcept { return entries.size(); }
  void clear() noexcept { entries.clear(); }

  Mask get(uptr actor) const noexcept {
    for (const Entry& e : entries)
      if (e.actor == actor)
        return e.bits;
    return 0;
  }

  bool has(uptr actor, usize bit) const noexcept {
    return actor && (get(actor) & static_cast<Mask>(Mask{1} << bit)) != 0;
  }

  bool toggle(uptr actor, usize bit) noexcept {
    if (!actor)
      return false;
    const Mask mask = static_cast<Mask>(Mask{1} << bit);
    for (usize i = 0; i < entries.size(); ++i) {
      if (entries[i].actor != actor)
        continue;
      entries[i].bits ^= mask;
      const bool on = (entries[i].bits & mask) != 0;
      if (!entries[i].bits)
        entries.remove_at(i);
      return on;
    }
    (void)entries.push_back(Entry{actor, mask});
    return true;
  }

  void prune() noexcept {
    for (usize i = 0; i < entries.size(); ++i) {
      game::ActorInfo a{};
      if (!game::actor_read(entries[i].actor, a) || a.state >= 7u)
        entries.remove_at(i--);
    }
  }
};

// Vertical prism wireframe beam (e.g., 3-sided respawn beam, 4-sided marker beam).
inline void prism_beam(render::Overlay3D& ov, Vec3 base, f32 radius, f32 height, u32 sides,
                       u32 rgba, bool depth_test = false, f32 width = 2.0f) noexcept {
  for (u32 i = 0; i < sides; ++i) {
    const f32 ang = static_cast<f32>(i) * (kTwoPi / static_cast<f32>(sides));
    const Vec3 b{base.x + std::sin(ang) * radius, base.y, base.z + std::cos(ang) * radius};
    ov.line(b, {b.x, base.y + height, b.z}, rgba, depth_test, width);
  }
}

}  // namespace gz::features::view
