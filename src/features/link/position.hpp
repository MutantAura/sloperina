#pragma once

#include <string_view>

#include "app/feature.hpp"
#include "core/math.hpp"
#include "core/string.hpp"
#include "game/patch_abi.hpp"

namespace gz::features {

class PositionFeature final : public app::Feature {
 public:
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  bool remote_place(std::string_view args, StringSink& out) noexcept;
  bool remote_pos(std::string_view args, StringSink& out) noexcept;
  bool remote_lock(std::string_view args, StringSink& out) noexcept;

  // Temporary XYZ lock while a position load settles; cleared when done.
  void hold_set(bool on) noexcept;
  bool lock_available() const noexcept;
  bool no_void_available() const noexcept;
  constexpr u64 compute_mask() const noexcept {
    u64 bits = 0;
    const bool lx = lock_x || hold_;
    const bool ly = lock_y || hold_;
    const bool lz = lock_z || hold_;
    if (lx) bits |= (1ull << game::kLockBitX);
    if (ly) bits |= (1ull << game::kLockBitY);
    if (lz) bits |= (1ull << game::kLockBitZ);
    if (lx || ly || lz) bits |= (1ull << game::kLockBitCollision);
    if (no_void_outs) bits |= (1ull << game::kPatchBitNoVoid);
    return bits;
  }

  bool lock_x = false;
  bool lock_y = false;
  bool lock_z = false;
  bool no_void_outs = false;

  bool save_now() noexcept;  // false: Link not found
  bool load_now() noexcept;
  void set_saved(f64 x, f64 y, f64 z, f64 facing_degrees) noexcept;
  bool goto_pos(f64 x, f64 y, f64 z, bool quiet = false) noexcept;
  bool goto_pos_quiet(f64 x, f64 y, f64 z) noexcept { return goto_pos(x, y, z, true); }

  bool busy() const noexcept { return pending_ || settle_ > 0; }

  struct Slot {
    f64 x = 0.0;
    f64 y = 0.0;
    f64 z = 0.0;
    f64 fx = 0.0;
    f64 fz = 0.0;
    FixedString<64> map{};
  };
  struct SlotCopy {
    Slot slot{};
    bool saved = false;
  };
  // The save slot as it is, and puts it back (a load in progress keeps its own target).
  SlotCopy copy_slot() const noexcept { return {slot_, saved_}; }
  void restore_slot(const SlotCopy& c) noexcept {
    slot_ = c.slot;
    saved_ = c.saved;
  }

 private:

  bool in_saved_map() const noexcept;
  bool write_saved() noexcept;
  bool link_there() const noexcept;
  void face_saved() noexcept;
  void settle_done() noexcept;
  void settle_step() noexcept;
  void lock_frame() noexcept;
  void sync_slot() noexcept;

  Slot slot_{};
  Slot active_{};
  bool saved_ = false;
  bool pending_ = false;
  bool quiet_ = false;
  i32 settle_ = 0;
  i32 writes_ = 0;
  bool hold_ = false;
  FixedString<64> lock_map_{};  // the map the first axis lock was set in
  bool lock_map_set_ = false;
};

extern constinit PositionFeature g_position;
inline PositionFeature& position_feature() noexcept { return g_position; }

}  // namespace gz::features
