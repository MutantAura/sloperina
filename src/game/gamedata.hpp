#pragma once

#include <optional>
#include <string_view>

#include "core/hash.hpp"
#include "core/string.hpp"
#include "core/types.hpp"
#include "game/build_info.hpp"
#include "platform/memory.hpp"

namespace gz::game {

// Compile-time GameData field hashes (zero runtime cost, impossible to mistype).
// TODO(PORT_TODO PT-14): Wrap field hashes in strongly typed GdField<T> (with GdTraits<T>)
// and collapse get_int/get_bool/get_float/get_enum/get_str into generic gd.get(field) / gd.set(field, v).
namespace field {
inline constexpr u32 kRupees = murmur3("PlayerStatus.Rupee");
inline constexpr u32 kWalletCap = 0xE0010A50u;
inline constexpr u32 kMagic = murmur3("PlayerStatus.MP");
inline constexpr u32 kMagicCap = 0x12D63A97u;
inline constexpr u32 kCurrentMap = murmur3("Sequence_CurrentBanc");
inline constexpr u32 kReservedEvent = 0xA242CCC2u;
inline constexpr u32 kReservedStarter = 0x3AD1FD51u;
inline constexpr u32 kReservedNextMap = 0xEE27BF71u;
inline constexpr u32 kReservedSpawn = 0x0B570AB2u;
inline constexpr u32 kIsLoadingBanc = murmur3("Sequence_IsLoadingBanc");
inline constexpr u32 kIsChildhood = murmur3("Sequence_IsChildhood");
}  // namespace field

enum class GdKind : u8 {
  Int = 0,
  Bool = 1,
  Float = 2,
  Enum = 3,
  String64 = 4,
};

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
  bool set_str(u32 hash, std::string_view value) const noexcept;

 private:
  std::optional<GdTypeEntry> read_type(GdKind kind) const noexcept;
  std::optional<u32> lookup_index(const GdTypeEntry& t, u32 hash) const noexcept;
  std::optional<uptr> value_addr(GdKind kind, u32 hash) const noexcept;

  platform::IMemory& mem_;
  uptr main_;
  const BuildOffsets& build_;
};

// Convenience accessor for the active runtime GameData on Switch 2.
std::optional<GameData> active_gamedata() noexcept;

}  // namespace gz::game
