#pragma once

#include <array>

#include "core/types.hpp"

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

class IInput {
 public:
  // TODO(PORT_TODO PT-01): Make destructor protected & non-virtual (never deleted via IInput*).
  virtual ~IInput() = default;
  virtual void update() noexcept = 0;
  virtual u32 held() const noexcept = 0;
  virtual u32 pressed() const noexcept = 0;
  virtual u32 fired() const noexcept = 0;
  virtual StickState sticks() const noexcept = 0;
  virtual ControllerKind controller() const noexcept = 0;
  virtual void set_block_game(bool block) noexcept = 0;
  virtual void set_hide_from_game(u32 mask) noexcept = 0;
};

class NpadInput final : public IInput {
 public:
  constexpr NpadInput() noexcept = default;

  const char* hook_game(uptr main_base) noexcept;

  void update() noexcept override;
  u32 held() const noexcept override { return held_; }
  u32 pressed() const noexcept override { return pressed_; }
  u32 fired() const noexcept override { return fired_; }
  StickState sticks() const noexcept override { return sticks_; }
  ControllerKind controller() const noexcept override { return controller_; }
  void set_block_game(bool block) noexcept override { block_game_ = block; }
  void set_hide_from_game(u32 mask) noexcept override { hide_from_game_ = mask; }

  void filter_game_states(void* states, int count) const noexcept;

 private:
  u32 held_ = 0;
  u32 pressed_ = 0;
  u32 repeat_ = 0;
  u32 fired_ = 0;
  i32 repeat_countdown_ = 0;
  StickState sticks_{};
  ControllerKind controller_ = ControllerKind::Pro;
  bool block_game_ = false;
  u32 hide_from_game_ = 0;
};

NpadInput& npad_input() noexcept;

}  // namespace gz::platform
