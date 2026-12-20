#pragma once

#include "core/types.hpp"
#include "platform/buttons.hpp"
#include "platform/nn_sdk.hpp"

namespace gz::platform {

enum class ControllerKind : u8 {
  Pro = 0,
  JoyCons = 1,
  Handheld = 2,
};

struct StickState {
  i32 lx = 0;
  i32 ly = 0;
  i32 rx = 0;
  i32 ry = 0;
};

struct StickOverride {
  bool left = false;
  bool right = false;
  StickState values{};
};

// Layered game-input arbitration applied inside the nn::hid::GetNpadStates hook.
// Precedence:
//   1. block_game / hold_game / freecam_game -> zeros sticks and sets buttons = title_buttons.
//   2. force_active (frame-advance input buffering) -> ORs buttons & overrides active sticks.
//   3. hide_from_game (context-masked binds, e.g. L while levitating) -> clears masked bits.
//   4. remote_active (remote script / automated test injection) -> applied AFTER hide_from_game.
//   5. test_buttons (a feature's own presses, such as the cucco test's) -> ORed after remote.
//   6. title_buttons -> ORed last (allows backing out of game menus while blocked).
struct InputArbitrator {
  bool block_game = false;
  bool hold_game = false;
  bool freecam_game = false;
  u32 hide_from_game = 0;

  bool force_active = false;
  u32 force_buttons = 0;
  StickOverride force_sticks{};

  bool remote_active = false;
  u32 remote_buttons = 0;
  StickOverride remote_sticks{};

  u32 test_buttons = 0;
  u32 title_buttons = 0;

  constexpr bool any_active() const noexcept {
    return block_game || hold_game || freecam_game || hide_from_game != 0 || force_active ||
           remote_active || test_buttons != 0 || title_buttons != 0;
  }

  constexpr void clear_force() noexcept {
    force_active = false;
    force_buttons = 0;
    force_sticks = {};
  }

  constexpr void clear_remote() noexcept {
    remote_active = false;
    remote_buttons = 0;
    remote_sticks = {};
  }
};

// Applies any driven left/right stick values from `ov` onto `dst`.
template <typename Dst>
constexpr void apply_sticks(Dst& dst, const StickOverride& ov) noexcept {
  if (ov.left) {
    dst.lx = ov.values.lx;
    dst.ly = ov.values.ly;
  }
  if (ov.right) {
    dst.rx = ov.values.rx;
    dst.ry = ov.values.ry;
  }
}

// ORs `buttons` into the state and overrides each stick the overlay drives.
constexpr void apply_overlay(nn::hid::NpadFullKeyState& st, u32 buttons,
                             const StickOverride& sticks) noexcept {
  st.buttons |= buttons;
  apply_sticks(st, sticks);
}

// Pure state-filtering function shared by NpadInput's hooks and host unit tests.
inline void filter_npad_states(const InputArbitrator& arb, void* states, int count) noexcept {
  if (!arb.any_active() || !states || count <= 0)
    return;
  constexpr usize kStride = 0x28;
  for (int i = 0; i < count; ++i) {
    auto* st = reinterpret_cast<nn::hid::NpadFullKeyState*>(static_cast<u8*>(states) +
                                                            static_cast<usize>(i) * kStride);
    if (arb.block_game || arb.hold_game || arb.freecam_game) {
      st->buttons = arb.title_buttons;
      st->lx = st->ly = st->rx = st->ry = 0;
      continue;
    }
    if (arb.force_active)
      apply_overlay(*st, arb.force_buttons, arb.force_sticks);
    st->buttons &= ~static_cast<u64>(arb.hide_from_game);
    if (arb.remote_active)
      apply_overlay(*st, arb.remote_buttons, arb.remote_sticks);
    st->buttons |= arb.test_buttons | arb.title_buttons;
  }
}

class NpadInput {
 public:
  constexpr NpadInput() noexcept = default;

  const char* hook_game(uptr main_base) noexcept;

  void update() noexcept;
  u32 held() const noexcept { return held_; }
  u32 pressed() const noexcept { return pressed_; }
  u32 fired() const noexcept { return fired_; }
  StickState sticks() const noexcept { return sticks_; }
  ControllerKind controller() const noexcept { return controller_; }
  InputArbitrator& arbitrator() noexcept { return arbitrator_; }
  const InputArbitrator& arbitrator() const noexcept { return arbitrator_; }

 private:
  u32 held_ = 0;
  u32 pressed_ = 0;
  u32 repeat_ = 0;
  u32 fired_ = 0;
  i32 repeat_countdown_ = 0;
  StickState sticks_{};
  ControllerKind controller_ = ControllerKind::Pro;
  InputArbitrator arbitrator_{};
};

// The sticks, with the ones a remote script drives in its values.
inline StickState sticks_with_remote(const NpadInput& inp) noexcept {
  StickState st = inp.sticks();
  const auto& arb = inp.arbitrator();
  if (arb.remote_active)
    apply_sticks(st, arb.remote_sticks);
  return st;
}

// The held buttons, and those a remote script holds.
inline u32 held_with_remote(const NpadInput& inp) noexcept {
  const auto& arb = inp.arbitrator();
  return inp.held() | (arb.remote_active ? arb.remote_buttons : 0u);
}

NpadInput& npad_input() noexcept;

}  // namespace gz::platform
