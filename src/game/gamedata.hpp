#pragma once

#include <optional>
#include <string_view>
#include <type_traits>

#include "core/hash.hpp"
#include "core/math.hpp"
#include "core/string.hpp"
#include "core/types.hpp"
#include "game/build_info.hpp"
#include "platform/memory.hpp"

namespace gz::game {

inline constexpr u32 kGdVec3Type = 0x3C8u;
inline constexpr u32 kGdVec3Stride = 0x40u;
inline constexpr u32 kGdVec3ValOff = 0x24u;

enum class GdKind : u8 {
  Int = 0,
  Bool = 1,
  Float = 2,
  Enum = 3,
  String64 = 4,
  Vec3 = 5,
};

// Compile-time GameData field hashes (zero runtime cost).
// Note: FieldHash shim preserves `.hash` compatibility for callers in src/features/ until that layer
// is updated to use bare u32 directly.
namespace field {
struct FieldHash {
  u32 hash;
  constexpr explicit FieldHash(u32 h) noexcept : hash(h) {}
  consteval explicit FieldHash(std::string_view name) noexcept : hash(murmur3(name)) {}
  constexpr operator u32() const noexcept { return hash; }
};
inline constexpr FieldHash kRupees{"PlayerStatus.CurrentRupee"};
inline constexpr FieldHash kWalletCap{0xE0010A50u};
inline constexpr FieldHash kMagic{"PlayerStatus.MP"};
inline constexpr FieldHash kMagicCap{0x12D63A97u};
inline constexpr FieldHash kCurrentMap{"Sequence_CurrentBanc"};
inline constexpr FieldHash kReservedEvent{0xA242CCC2u};
inline constexpr FieldHash kReservedStarter{0x3AD1FD51u};
inline constexpr FieldHash kReservedNextMap{0xEE27BF71u};
inline constexpr FieldHash kReservedSpawn{0x0B570AB2u};
inline constexpr FieldHash kIsLoadingBanc{"Sequence_IsLoadingBanc"};
inline constexpr FieldHash kIsChildhood{"Sequence_IsChildhood"};
inline constexpr FieldHash kEquipWeapon{0xA95A3521u};
inline constexpr FieldHash kEquipShield{0xEE463235u};
inline constexpr FieldHash kEquipTunic{0x008D7F0Cu};
inline constexpr FieldHash kEquipBoots{0xD107A85Du};
}  // namespace field

struct GdTypeEntry {
  uptr vtable;
  u32 count;
  u32 pad_0c;
  uptr objects;
  uptr table;
  u32 pad_20;
  u32 table_size;
};

// Typed, safe-memory facade over OoT Switch 2's GameDataMgr (host-testable via IMemory).
class GameData {
 public:
  constexpr GameData(platform::IMemory& mem, uptr main_base, const BuildOffsets& build) noexcept
      : mem_(mem), main_(main_base), build_(build) {}

  uptr manager() const noexcept;
  bool ready() const noexcept;

  std::optional<i32> get_int(u32 hash) const noexcept;
  bool poke_int(u32 hash, i32 value) const noexcept;
  void set_int(u32 hash, i32 value) const noexcept;

  std::optional<bool> get_bool(u32 hash) const noexcept;
  bool set_bool(u32 hash, bool value) const noexcept;

  std::optional<f32> get_float(u32 hash) const noexcept;
  bool set_float(u32 hash, f32 value) const noexcept;

  std::optional<u32> get_enum(u32 hash) const noexcept;
  bool set_enum(u32 hash, u32 value) const noexcept;

  std::optional<FixedString<64>> get_str(u32 hash) const noexcept;
  // Where a String64 field's text is (for a memory watch on it).
  std::optional<uptr> str_addr(u32 hash) const noexcept;
  bool set_str(u32 hash, std::string_view value) const noexcept;
  // Sets a 16-byte string field through the game's own setter (NUL-terminated `value`).
  bool set_str16(u32 hash, const char* value) const noexcept;

  std::optional<Vec3> get_vec3(u32 hash) const noexcept;
  bool set_vec3(u32 hash, const Vec3& value) const noexcept;

  // A kind's objects: their size, and where the value is in each.
  struct Layout {
    u32 stride;
    u32 value_off;
  };
  static Layout layout(GdKind kind) noexcept;
  // The text of String64 object `index` of `strings` (the String64 type).
  std::optional<FixedString<64>> get_str_index(const GdTypeEntry& strings, u32 index) const noexcept;

  std::optional<GdTypeEntry> read_type(GdKind kind) const noexcept;
  std::optional<GdTypeEntry> read_type_at(u32 mgr_offset) const noexcept;
  std::optional<u32> lookup_index(const GdTypeEntry& t, u32 hash) const noexcept;

  // Game pause & menu screen state queries.
  bool game_paused(bool* is_pause = nullptr, i32* pause_requests = nullptr) const noexcept;
  // The pause screen opening (Sequence_IsPreGamePause, or Sequence_PreGamePauseRequestCount > 0).
  bool game_pausing() const noexcept;
  bool game_menu_screen() const noexcept;
  std::string_view menu_screen_name() const noexcept;

 private:
  std::optional<uptr> value_addr(GdKind kind, u32 hash) const noexcept;
  template <typename T>
  std::optional<T> read_value(GdKind kind, u32 hash) const noexcept;
  // Writes `value` and the shadow copy the game keeps right after it (at + sizeof(T)).
  template <typename T>
  bool write_shadowed(GdKind kind, u32 hash, const T& value) const noexcept;
  std::optional<uptr> string_text(uptr field) const noexcept;
  std::optional<FixedString<64>> read_string_at(uptr field) const noexcept;
  struct GameEnv env() const noexcept;

  platform::IMemory& mem_;
  uptr main_;
  const BuildOffsets& build_;
};

// Convenience accessor for the active runtime GameData on Switch 2.
std::optional<GameData> active_gamedata() noexcept;

template <typename T>
inline std::optional<T> gd_get(u32 hash) noexcept {
  const auto gd = active_gamedata();
  if (!gd)
    return std::nullopt;
  if constexpr (std::is_same_v<T, i32>)
    return gd->get_int(hash);
  else if constexpr (std::is_same_v<T, bool>)
    return gd->get_bool(hash);
  else if constexpr (std::is_same_v<T, f32>)
    return gd->get_float(hash);
  else if constexpr (std::is_same_v<T, u32>)
    return gd->get_enum(hash);
  else if constexpr (std::is_same_v<T, FixedString<64>>)
    return gd->get_str(hash);
  else if constexpr (std::is_same_v<T, Vec3>)
    return gd->get_vec3(hash);
}

template <typename T>
inline bool gd_set(u32 hash, const T& val) noexcept {
  const auto gd = active_gamedata();
  if (!gd)
    return false;
  if constexpr (std::is_same_v<T, i32>) {
    gd->set_int(hash, val);
    return true;
  } else if constexpr (std::is_same_v<T, bool>) {
    return gd->set_bool(hash, val);
  } else if constexpr (std::is_same_v<T, f32>) {
    return gd->set_float(hash, val);
  } else if constexpr (std::is_same_v<T, u32>) {
    return gd->set_enum(hash, val);
  } else if constexpr (std::is_same_v<T, FixedString<64>>) {
    return gd->set_str(hash, val.view());
  } else if constexpr (std::is_same_v<T, Vec3>) {
    return gd->set_vec3(hash, val);
  }
}

inline bool gd_set_str(u32 hash, std::string_view val) noexcept {
  const auto gd = active_gamedata();
  return gd.has_value() && gd->set_str(hash, val);
}

// Sequence_CurrentBanc: the loaded map's name ("" while unknown).
FixedString<64> current_map() noexcept;

}  // namespace gz::game
