#include "game/gamedata.hpp"

#include <array>

#include "game/env.hpp"
#include "game/patch_abi.hpp"
#include "platform/memory.hpp"

namespace gz::game {

namespace {

constexpr u32 kMaxFieldCount = 0x10000u;
constexpr u32 kMaxTableSize = 0x100000u;

struct TypeLayout {
  u32 mgr_offset;
  u32 stride;
  u32 value_off;
};

constexpr TypeLayout layout_for(GdKind k) noexcept {
  switch (k) {
    case GdKind::Int: return {kGdIntType, 0x28, 0x1C};
    case GdKind::Bool: return {kGdBoolType, 0x18, 0x16};
    case GdKind::Float: return {kGdFloatType, 0x28, 0x1C};
    case GdKind::Enum: return {kGdEnumType, 0x38, 0x1C};
    case GdKind::String64: return {kGdStringType, kStrStride, kStrValue};
    case GdKind::Vec3: return {kGdVec3Type, kGdVec3Stride, kGdVec3ValOff};
  }
  return {0, 0, 0};
}

}  // namespace

uptr GameData::manager() const noexcept {
  auto mgr = platform::GamePtr<void>(&mem_, main_ + build_.gd_mgr_ptr)
                 .follow()
                 .and_then([](auto holder) { return holder.follow(); });
  return mgr.has_value() ? mgr->addr() : 0;
}

std::optional<GdTypeEntry> GameData::read_type_at(u32 mgr_offset) const noexcept {
  const uptr mgr = manager();
  if (!mgr)
    return std::nullopt;
  auto entry = mem_.read<GdTypeEntry>(mgr + mgr_offset);
  if (!entry.has_value())
    return std::nullopt;
  if (entry->count == 0 || entry->count >= kMaxFieldCount || entry->table_size == 0 ||
      entry->table_size >= kMaxTableSize) {
    return std::nullopt;
  }
  if (!mem_.is_mapped(entry->table, static_cast<usize>(entry->table_size) * 8u,
                      platform::MemPerm::Read) ||
      !mem_.is_mapped(entry->objects, 8u, platform::MemPerm::ReadWrite)) {
    return std::nullopt;
  }
  return *entry;
}

std::optional<GdTypeEntry> GameData::read_type(GdKind kind) const noexcept {
  const auto lay = layout_for(kind);
  auto entry = read_type_at(lay.mgr_offset);
  if (!entry.has_value())
    return std::nullopt;
  if (kind == GdKind::Bool && entry->vtable != main_ + build_.vt_bool_type)
    return std::nullopt;
  if (kind == GdKind::Float && entry->vtable != main_ + build_.vt_float_type)
    return std::nullopt;
  if (kind == GdKind::Enum && entry->vtable != main_ + build_.vt_enum_type)
    return std::nullopt;
  return *entry;
}

std::optional<u32> GameData::lookup_index(const GdTypeEntry& t, u32 hash) const noexcept {
  if (hash == 0 || t.table_size == 0)
    return std::nullopt;
  const u32 start = hash % t.table_size;
  u32 slot = start;
  do {
    auto pair = mem_.read<std::array<u32, 2>>(t.table + static_cast<usize>(slot) * 8u);
    if (!pair.has_value())
      return std::nullopt;
    if ((*pair)[0] == hash) {
      return (*pair)[1] < t.count ? std::optional<u32>((*pair)[1]) : std::nullopt;
    }
    if ((*pair)[0] == 0)
      return std::nullopt;
    slot = (slot + 1u >= t.table_size) ? 0u : (slot + 1u);
  } while (slot != start);
  return std::nullopt;
}

std::optional<uptr> GameData::value_addr(GdKind kind, u32 hash) const noexcept {
  auto t = read_type(kind);
  if (!t.has_value())
    return std::nullopt;
  auto idx = lookup_index(*t, hash);
  if (!idx.has_value())
    return std::nullopt;
  const auto lay = layout_for(kind);
  return t->objects + static_cast<usize>(*idx) * lay.stride + lay.value_off;
}

bool GameData::ready() const noexcept { return read_type(GdKind::Int).has_value(); }

std::optional<i32> GameData::get_int(u32 hash) const noexcept {
  auto addr = value_addr(GdKind::Int, hash);
  if (!addr.has_value())
    return std::nullopt;
  auto v = mem_.read<i32>(*addr);
  return v.has_value() ? std::optional<i32>(*v) : std::nullopt;
}

bool GameData::poke_int(u32 hash, i32 value) const noexcept {
  auto addr = value_addr(GdKind::Int, hash);
  if (!addr.has_value())
    return false;
  // Write both live value and its shadow copy (+4).
  return mem_.write<i32>(*addr, value).has_value() &&
         mem_.write<i32>(*addr + 4u, value).has_value();
}

void GameData::set_int(u32 hash, i32 value) const noexcept {
  const uptr mgr = manager();
  if (!mgr || !build_.gd_setint) {
    (void)poke_int(hash, value);
    return;
  }
  using SetIntFn = void (*)(void*, i32, u32);
  auto fn = reinterpret_cast<SetIntFn>(main_ + build_.gd_setint);
  fn(reinterpret_cast<void*>(mgr), value, hash);
}

std::optional<bool> GameData::get_bool(u32 hash) const noexcept {
  auto addr = value_addr(GdKind::Bool, hash);
  if (!addr.has_value())
    return std::nullopt;
  auto v = mem_.read<u8>(*addr);
  return v.has_value() ? std::optional<bool>(*v != 0) : std::nullopt;
}

bool GameData::set_bool(u32 hash, bool value) const noexcept {
  auto addr = value_addr(GdKind::Bool, hash);
  if (!addr.has_value())
    return false;
  const u8 b = value ? 1u : 0u;
  return mem_.write<u8>(*addr, b).has_value() && mem_.write<u8>(*addr + 1u, b).has_value();
}

std::optional<f32> GameData::get_float(u32 hash) const noexcept {
  auto addr = value_addr(GdKind::Float, hash);
  if (!addr.has_value())
    return std::nullopt;
  auto v = mem_.read<f32>(*addr);
  return v.has_value() ? std::optional<f32>(*v) : std::nullopt;
}

bool GameData::set_float(u32 hash, f32 value) const noexcept {
  auto addr = value_addr(GdKind::Float, hash);
  if (!addr.has_value())
    return false;
  return mem_.write<f32>(*addr, value).has_value() &&
         mem_.write<f32>(*addr + 4u, value).has_value();
}

std::optional<u32> GameData::get_enum(u32 hash) const noexcept {
  auto addr = value_addr(GdKind::Enum, hash);
  if (!addr.has_value())
    return std::nullopt;
  auto v = mem_.read<u32>(*addr);
  return v.has_value() ? std::optional<u32>(*v) : std::nullopt;
}

bool GameData::set_enum(u32 hash, u32 value) const noexcept {
  auto addr = value_addr(GdKind::Enum, hash);
  if (!addr.has_value())
    return false;
  return mem_.write<u32>(*addr, value).has_value() &&
         mem_.write<u32>(*addr + 4u, value).has_value();
}

std::optional<FixedString<64>> GameData::get_str(u32 hash) const noexcept {
  auto field_ptr_addr = value_addr(GdKind::String64, hash);
  if (!field_ptr_addr.has_value())
    return std::nullopt;
  auto str_ptr = mem_.read_ptr(*field_ptr_addr);
  if (!str_ptr.has_value() || *str_ptr < 0x1000u)
    return std::nullopt;

  std::array<u8, 64> raw{};
  if (!mem_.read_bytes(*str_ptr, raw).has_value())
    return std::nullopt;
  usize len = 0;
  while (len < 63 && raw[len] != 0)
    ++len;
  return FixedString<64>(std::string_view(reinterpret_cast<const char*>(raw.data()), len));
}

bool GameData::set_str(u32 hash, std::string_view value) const noexcept {
  auto field_ptr_addr = value_addr(GdKind::String64, hash);
  if (!field_ptr_addr.has_value())
    return false;
  auto str_ptr = mem_.read_ptr(*field_ptr_addr);
  if (!str_ptr.has_value() || *str_ptr < 0x1000u)
    return false;

  std::array<u8, 64> raw{};
  const usize n = value.size() < 63 ? value.size() : 63;
  for (usize i = 0; i < n; ++i)
    raw[i] = static_cast<u8>(value[i]);
  raw[n] = 0;
  return mem_.write_bytes(*str_ptr, std::span<const u8>(raw.data(), n + 1)).has_value();
}

std::optional<FixedString<64>> GameData::str_index(u32 index) const noexcept {
  auto t = read_type(GdKind::String64);
  if (!t.has_value() || index >= t->count)
    return std::nullopt;
  const uptr field = t->objects + static_cast<usize>(index) * kStrStride + kStrValue;
  auto str_ptr = mem_.read_ptr(field);
  auto cap = mem_.read<u32>(field + sizeof(uptr));
  if (!str_ptr.has_value() || *str_ptr < 0x1000u || !cap.has_value() || *cap < 64u)
    return std::nullopt;

  std::array<u8, 64> raw{};
  if (!mem_.read_bytes(*str_ptr, raw).has_value())
    return std::nullopt;
  usize len = 0;
  while (len < 63 && raw[len] != 0)
    ++len;
  return FixedString<64>(std::string_view(reinterpret_cast<const char*>(raw.data()), len));
}

std::optional<Vec3> GameData::get_vec3(u32 hash) const noexcept {
  auto addr = value_addr(GdKind::Vec3, hash);
  if (!addr.has_value())
    return std::nullopt;
  auto v = mem_.read<Vec3>(*addr);
  return v.has_value() ? std::optional<Vec3>(*v) : std::nullopt;
}

bool GameData::set_vec3(u32 hash, const Vec3& value) const noexcept {
  auto addr = value_addr(GdKind::Vec3, hash);
  if (!addr.has_value())
    return false;
  return mem_.write<Vec3>(*addr, value).has_value() &&
         mem_.write<Vec3>(*addr + 12u, value).has_value();
}

bool GameData::game_paused(bool* is_pause, i32* pause_requests) const noexcept {
  constexpr u32 kSeqIsPause = 0x604AEBE1u;
  constexpr u32 kSeqGamePauseReq = 0x64A61098u;
  const bool pause = get_bool(kSeqIsPause).value_or(false);
  const i32 reqs = get_int(kSeqGamePauseReq).value_or(0);
  if (is_pause)
    *is_pause = pause;
  if (pause_requests)
    *pause_requests = reqs;
  return pause || reqs > 0;
}

bool GameData::game_pausing() const noexcept {
  constexpr u32 kSeqIsPrePause = 0xBF5BF25Fu;
  constexpr u32 kSeqPrePauseReq = 0xEF935C2Du;
  const bool pre = get_bool(kSeqIsPrePause).value_or(false);
  const i32 reqs = get_int(kSeqPrePauseReq).value_or(0);
  return pre || reqs > 0;
}

std::string_view GameData::menu_screen_name() const noexcept {
  constexpr u32 kMenuScreen = 0x578D41E1u;
  constexpr std::array<std::string_view, 21> kNames = {
      "None", "ItemMenu", "EquipmentMenu", "CollectMenu", "SystemMenu", "Save",
      "Load", "Option", "ActionGuide", "ToTitle", "WorldMap", "DungeonMap",
      "FieldMap", "UnopenMap", "ChallengeMenu", "ChallengeMenuFullScreen",
      "ImportantMenu", "Ocarina", "Title", "Loading", "GameOver",
  };
  auto screen = get_enum(kMenuScreen);
  if (!screen.has_value())
    return {};
  for (std::string_view name : kNames) {
    if (murmur3(name) == *screen)
      return name;
  }
  return "?";
}

bool GameData::game_menu_screen() const noexcept {
  constexpr u32 kMenuScreen = 0x578D41E1u;
  constexpr u32 kMenuScreenNone = 0xB6EEDE09u;
  auto screen = get_enum(kMenuScreen);
  return !screen.has_value() || *screen != kMenuScreenNone;
}

std::optional<GameData> active_gamedata() noexcept {
  const auto& env = active_env();
  if (!env)
    return std::nullopt;
  return GameData(*env.mem, env.main_base, *env.build);
}

}  // namespace gz::game
