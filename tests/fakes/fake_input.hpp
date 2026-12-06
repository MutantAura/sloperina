#pragma once

#include "platform/input.hpp"

namespace gz::test {

class FakeInput final : public platform::IInput {
 public:
  void set_buttons(u32 next_held) noexcept { next_held_ = next_held; }

  void update() noexcept override {
    pressed_ = next_held_ & ~held_;
    held_ = next_held_;
    fired_ = pressed_;
  }

  u32 held() const noexcept override { return held_; }
  u32 pressed() const noexcept override { return pressed_; }
  u32 fired() const noexcept override { return fired_; }
  platform::StickState sticks() const noexcept override { return sticks_; }
  platform::ControllerKind controller() const noexcept override { return platform::ControllerKind::Pro; }
  void set_block_game(bool block) noexcept override { blocked_ = block; }
  void set_hide_from_game(u32 mask) noexcept override { hidden_ = mask; }

  bool blocked() const noexcept { return blocked_; }
  u32 hidden() const noexcept { return hidden_; }

 private:
  u32 next_held_ = 0;
  u32 held_ = 0;
  u32 pressed_ = 0;
  u32 fired_ = 0;
  platform::StickState sticks_{};
  bool blocked_ = false;
  u32 hidden_ = 0;
};

}  // namespace gz::test
