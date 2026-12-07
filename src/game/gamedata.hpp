#pragma once

#include <optional>
#include <string_view>
#include <type_traits>

#include "core/hash.hpp"
#include "core/string.hpp"
#include "core/types.hpp"
#include "game/build_info.hpp"
#include "platform/memory.hpp"

namespace gz::game {

enum class GdKind : u8 {
  Int = 0,
  Bool = 1,
  Float = 2,
  Enum = 3,
  String64 = 4,
};

template <typename T>
struct GdTraits;

template <>
struct GdTraits<i32> {
  static constexpr GdKind kind = GdKind::Int;
};
template <>
struct GdTraits<bool> {
  static constexpr GdKind kind = GdKind::Bool;
};
template <>
struct GdTraits<f32> {
  static constexpr GdKind kind = GdKind::Float;
};
template <>
struct GdTraits<u32> {
  static constexpr GdKind kind = GdKind::Enum;
};
template <>
struct GdTraits<FixedString<64>> {
  static constexpr GdKind kind = GdKind::String64;
};

// Strongly typed GameData field handle: prevents type/hash mismatches at compile time.
template <typename T>
  requires requires { GdTraits<T>::kind; }
struct GdField {
  using ValueType = T;
  u32 hash;

  constexpr explicit GdField(u32 h) noexcept : hash(h) {}
  consteval explicit GdField(std::string_view name) noexcept : hash(murmur3(name)) {}
  constexpr operator u32() const noexcept { return hash; }
};

// Compile-time GameData field hashes (zero runtime cost, impossible to mistype).
namespace field {
inline constexpr GdField<i32> kRupees{"PlayerStatus.Rupee"};
inline constexpr GdField<i32> kWalletCap{0xE0010A50u};
inline constexpr GdField<i32> kMagic{"PlayerStatus.MP"};
inline constexpr GdField<i32> kMagicCap{0x12D63A97u};
inline constexpr GdField<FixedString<64>> kCurrentMap{"Sequence_CurrentBanc"};
inline constexpr GdField<FixedString<64>> kReservedEvent{0xA242CCC2u};
inline constexpr GdField<bool> kReservedStarter{0x3AD1FD51u};
inline constexpr GdField<FixedString<64>> kReservedNextMap{0xEE27BF71u};
inline constexpr GdField<FixedString<64>> kReservedSpawn{0x0B570AB2u};
inline constexpr GdField<bool> kIsLoadingBanc{"Sequence_IsLoadingBanc"};
inline constexpr GdField<bool> kIsChildhood{"Sequence_IsChildhood"};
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

  // Strongly typed generic accessors using GdField<T>.
  template <typename T>
  std::optional<T> get(GdField<T> f) const noexcept {
    if constexpr (std::is_same_v<T, i32>)
      return get_int(f.hash);
    else if constexpr (std::is_same_v<T, bool>)
      return get_bool(f.hash);
    else if constexpr (std::is_same_v<T, f32>)
      return get_float(f.hash);
    else if constexpr (std::is_same_v<T, u32>)
      return get_enum(f.hash);
    else if constexpr (std::is_same_v<T, FixedString<64>>)
      return get_str(f.hash);
  }

  template <typename T>
  bool set(GdField<T> f, const T& value) const noexcept {
    if constexpr (std::is_same_v<T, i32>) {
      set_int(f.hash, value);
      return true;
    } else if constexpr (std::is_same_v<T, bool>) {
      return set_bool(f.hash, value);
    } else if constexpr (std::is_same_v<T, f32>) {
      return set_float(f.hash, value);
    } else if constexpr (std::is_same_v<T, u32>) {
      return set_enum(f.hash, value);
    } else if constexpr (std::is_same_v<T, FixedString<64>>) {
      return set_str(f.hash, value.view());
    }
  }

  bool set(GdField<FixedString<64>> f, std::string_view value) const noexcept {
    return set_str(f.hash, value);
  }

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
