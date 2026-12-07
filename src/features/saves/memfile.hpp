#pragma once

#include <array>
#include <span>
#include <variant>

#include "app/feature.hpp"
#include "core/alloc.hpp"
#include "core/binary.hpp"
#include "core/math.hpp"
#include "core/state_machine.hpp"
#include "core/string.hpp"
#include "core/types.hpp"
#include "platform/fs.hpp"

namespace gz::features {

inline constexpr usize kMemfileSlots = 4;
inline constexpr u32 kSzmMagic = 0x314D5A53u;  // "SZM1"
inline constexpr u16 kSzmVersion = 1;

struct MemfileSlot {
  bool occupied = false;
  FixedString<64> map{};
  Vec3 pos{};
  i32 hp_cur = 0;
  i32 hp_max = 0;
  u32 time_sec = 0;
  bool is_child = true;
  u8* gd_blob = nullptr;
  usize gd_blob_size = 0;
};

// Bounds-checked .szm binary format codec (implemented in memfile_szm.cpp).
Result<usize, BinaryError> encode_szm(const MemfileSlot& slot, std::span<u8> out) noexcept;
Result<void, BinaryError> decode_szm(std::span<const u8> in, MemfileSlot& out_slot,
                                     FixedPool<4u << 20>& pool) noexcept;

class MemfileFeature final : public app::Feature {
 public:
  constexpr MemfileFeature() noexcept = default;

  std::string_view name() const noexcept override { return "memfiles"; }
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  bool save_slot(usize idx) noexcept;
  bool load_slot(usize idx) noexcept;
  void clear_slot(usize idx) noexcept;
  bool export_slot(usize idx, platform::IFileSystem& fs, std::string_view path) noexcept;
  bool import_slot(usize idx, platform::IFileSystem& fs, std::string_view path) noexcept;

  const MemfileSlot& slot(usize idx) const noexcept { return slots_[idx % kMemfileSlots]; }
  FixedPool<4u << 20>& pool() noexcept { return pool_; }

 private:
  struct Idle {};
  struct SavingGd {
    usize slot_idx = 0;
    u8* staging = nullptr;
    usize staging_cap = 0;
    FrameTimer timeout;
  };
  struct LoadingGd {
    usize slot_idx = 0;
    bool fast_reload = false;
    FrameTimer timeout;
  };
  struct Settling {
    usize slot_idx = 0;
    FrameTimer settle;
  };

  std::array<MemfileSlot, kMemfileSlots> slots_{};
  FixedPool<4u << 20> pool_{};
  std::variant<Idle, SavingGd, LoadingGd, Settling> state_{Idle{}};
};

MemfileFeature& memfile_feature() noexcept;

}  // namespace gz::features
