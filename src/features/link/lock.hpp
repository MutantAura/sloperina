#pragma once

#include "app/feature.hpp"
#include "game/patch_abi.hpp"

namespace gz::features {

class LockFeature final : public app::Feature {
 public:
  constexpr LockFeature() noexcept = default;

  std::string_view name() const noexcept override { return "lock"; }
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  constexpr u64 compute_mask() const noexcept {
    u64 bits = 0;
    if (lock_x) bits |= (1ull << game::kLockBitX);
    if (lock_y) bits |= (1ull << game::kLockBitY);
    if (lock_z) bits |= (1ull << game::kLockBitZ);
    if (lock_x || lock_y || lock_z) bits |= (1ull << game::kLockBitCollision);
    if (no_void_outs) bits |= (1ull << game::kPatchBitNoVoid);
    return bits;
  }

  bool lock_x = false;
  bool lock_y = false;
  bool lock_z = false;
  bool no_void_outs = false;
};

LockFeature& lock_feature() noexcept;

}  // namespace gz::features
