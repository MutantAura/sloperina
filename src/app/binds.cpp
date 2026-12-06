#include "app/binds.hpp"

namespace gz::app {

namespace {
constinit BindManager g_binds{};
}

BindManager& binds() noexcept { return g_binds; }

void BindManager::update(u32 held_buttons) noexcept {
  for (usize i = 0; i < kCommandCount; ++i) {
    triggered_[i] = false;
    const u32 m = masks_[i];
    if (m == 0) {
      states_[i] = State::Idle;
      continue;
    }

    const bool all_down = (held_buttons & m) == m;
    const bool any_down = (held_buttons & m) != 0;

    switch (states_[i]) {
      case State::Idle:
        if (all_down) {
          triggered_[i] = true;
          states_[i] = State::Fired;
        } else if (any_down) {
          states_[i] = State::Armed;
        }
        break;
      case State::Armed:
        if (all_down) {
          triggered_[i] = true;
          states_[i] = State::Fired;
        } else if (!any_down) {
          states_[i] = State::Idle;
        }
        break;
      case State::Fired:
        if (!all_down)
          states_[i] = any_down ? State::Armed : State::Idle;
        break;
    }
  }
}

}  // namespace gz::app
