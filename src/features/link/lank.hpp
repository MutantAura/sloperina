#pragma once

#include <span>

#include "app/feature.hpp"
#include "core/math.hpp"
#include "core/string.hpp"
#include "core/types.hpp"

namespace gz::features {

inline constexpr int kLankChild = 0;
inline constexpr int kLankAdult = 1;

inline constexpr int kLankModeOff = 0;
inline constexpr int kLankModeLank = 1;
inline constexpr int kLankModeLonk = 2;

// Pure BYML string-table patcher for Player_{Child,Adult} AnimationParam.
// Returns count of prefixes changed (>= 0), or -1 if `data` is not the expected table.
i32 lank_swap_names(std::span<u8> data, int age, bool on) noexcept;

class LankFeature final : public app::Feature {
 public:
  const char* on_module_init(uptr main_base) noexcept override;
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  bool remote_lank(std::string_view args, StringSink& out) noexcept;

  // Derived from the two flags (not saved: off at each start).
  int mode_chosen() const noexcept {
    return lank_enabled ? kLankModeLank : (lonk_enabled ? kLankModeLonk : kLankModeOff);
  }
  void mode_choose(int mode) noexcept;
  int mode_applied() const noexcept { return applied_; }
  bool apply() noexcept;
  bool remake_pending() const noexcept { return remake_phase_ != RemakePhase::Idle; }
  bool remake_start(int target_age) noexcept;

  bool lank_enabled = false;
  bool lonk_enabled = false;

 private:
  enum class RemakePhase : u8 { Idle, Starting, ThroughOther, ToTarget, PutBack };

  void remake_start_load(int age, bool to_target) noexcept;
  void remake_finish() noexcept;

  int applied_ = kLankModeOff;
  bool set_override_ = false;
  RemakePhase remake_phase_ = RemakePhase::Idle;
  u32 remake_start_frame_ = 0;
  u32 remake_found_frame_ = 0;
  bool remake_lost_ = false;
  int remake_target_age_ = 0;
  bool remake_restore_clothes_ = false;
  FixedString<64> remake_saved_tunic_{};
  FixedString<64> remake_saved_boots_{};
  bool remake_have_spot_ = false;
  Vec3 remake_spot_{};
};

extern constinit LankFeature g_lank;

}  // namespace gz::features
