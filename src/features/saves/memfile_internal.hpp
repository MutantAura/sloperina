#pragma once

#include <array>
#include <cstring>
#include <initializer_list>
#include <span>
#include <utility>

#include "features/saves/memfile.hpp"
#include "game/env.hpp"
#include "game/offsets.hpp"
#include "platform/memory.hpp"

namespace gz::features {

inline constexpr std::array<u8, std::to_underlying(SessionKind::Count)> kKindWidth = {
    4, 1, 4, 4, static_cast<u8>(kGdStrLen), 4, 12};

inline constexpr uptr kMainVtableMax = 0x6000000u;

// MemfileFeature's large buffers, kept in a separate all-zero global so they stay in .bss (the
// feature has a vptr, which puts its whole object in .data).
struct MemfileStore {
  std::array<MemfileSlot, kMemfileSlots> slots{};
  MemfileSlot staging{};
  std::array<FixedString<kMemfileNameMax + 1>, kMemfileFilesMax> file_names{};
};

inline platform::IMemory& memfile_mem() noexcept { return *game::active_env().mem; }

inline bool memfile_aligned(uptr p) noexcept { return p && !(p & 7u); }

inline bool memfile_mapped(uptr addr, usize n, bool write = false) noexcept {
  return addr >= 0x1000u &&
         memfile_mem().is_mapped(addr, n,
                                 write ? platform::MemPerms{platform::MemPerm::ReadWrite}
                                       : platform::MemPerm::Read);
}

inline uptr memfile_ptr(uptr addr) noexcept {
  if ((addr & 7u) || !memfile_mapped(addr, 8))
    return 0;
  return memfile_mem().read_ptr(addr).value_or(0);
}

inline bool in_main_vtable(uptr main_base, uptr vt) noexcept {
  return vt >= main_base && vt - main_base < kMainVtableMax;
}

inline uptr memfile_follow_aligned(uptr base, std::initializer_list<u32> offs,
                                   usize tail_bytes = 0, bool write = false) noexcept {
  uptr p = base;
  for (const u32 off : offs) {
    if (!memfile_aligned(p) || !memfile_mapped(p + off, 8))
      return 0;
    p = memfile_mem().read_ptr(p + off).value_or(0);
  }
  if (!memfile_aligned(p))
    return 0;
  return (!tail_bytes || memfile_mapped(p, tail_bytes, write)) ? p : 0;
}

// Walks actor's AIControllerSet (comps+0x48 -> +0x28 -> entry+0x18) for controllers owned by actor.
// Callback returns false to stop early.
template <typename Fn>
void for_each_ai_ctrl(uptr actor, Fn&& fn) noexcept {
  const uptr ctrl_set = memfile_follow_aligned(actor, {game::off::kActorComponents, 0x48u, 0x28u}, 0x10u);
  if (!ctrl_set)
    return;
  const u32 set_cnt = memfile_mem().read<u32>(ctrl_set).value_or(0);
  if (!set_cnt || set_cnt > 32u)
    return;
  const uptr set_arr = memfile_ptr(ctrl_set + 0x08u);
  if (!memfile_aligned(set_arr) || !memfile_mapped(set_arr, static_cast<usize>(set_cnt) * 8u))
    return;
  for (u32 i = 0; i < set_cnt; ++i) {
    const uptr entry = memfile_ptr(set_arr + static_cast<usize>(i) * 8u);
    const uptr ctrl = memfile_aligned(entry) ? memfile_ptr(entry + 0x18u) : 0;
    if (!memfile_aligned(ctrl) || !memfile_mapped(ctrl, 0x200u) || memfile_ptr(ctrl + 0x1F0u) != actor)
      continue;
    if (!fn(ctrl))
      return;
  }
}

template <typename T>
bool alloc_copy_pool(MemfilePool& pool, MemfileBuf& dst, std::span<const T> src) noexcept {
  if (src.empty())
    return true;
  dst = MemfileBuf::alloc_array<T>(pool, src.size());
  if (!dst)
    return false;
  std::memcpy(dst.data(), src.data(), src.size_bytes());
  return true;
}

// Implemented in memfile_camera.cpp; returns the player camera's actor (or link_fallback if valid).
uptr memfile_camera_actor(uptr link_fallback) noexcept;

}  // namespace gz::features
