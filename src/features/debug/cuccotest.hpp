#pragma once

#include <variant>

#include "app/feature.hpp"
#include "core/state_machine.hpp"
#include "core/types.hpp"

namespace gz::features {

class CuccoTestFeature final : public app::Feature {
 public:
  constexpr CuccoTestFeature() noexcept = default;

  std::string_view name() const noexcept override { return "cuccotest"; }
  void on_frame(bool menu_open) noexcept override;
  void on_input(platform::InputArbitrator& arb) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;

  void start() noexcept;
  void stop() noexcept { state_ = Idle{}; }
  bool active() const noexcept { return !std::holds_alternative<Idle>(state_); }

 private:
  struct Idle {};
  struct Setup {
    u32 tries_left = 3;
    FrameTimer wait;
  };
  struct WaitGrab {
    u32 tries_left = 3;
    FrameTimer timeout;
  };
  struct PollDrown {
    u32 tries_left = 3;
    FrameTimer timeout;
  };

  bool inject_a_ = false;
  std::variant<Idle, Setup, WaitGrab, PollDrown> state_{Idle{}};
};

CuccoTestFeature& cuccotest_feature() noexcept;

}  // namespace gz::features
