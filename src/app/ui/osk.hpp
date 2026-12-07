#pragma once

#include <string_view>

#include "app/ui/menu.hpp"
#include "core/string.hpp"
#include "core/types.hpp"
#include "render/cpu_ui.hpp"

namespace gz::app::ui {

enum class OskResult : u8 {
  Active = 0,
  Confirmed = 1,
  Cancelled = 2,
};

// Pure in-menu on-screen keyboard state machine with cursor movement & swkbd bridge.
class OskState {
 public:
  constexpr OskState() noexcept = default;

  void open(std::string_view title, std::string_view initial, usize max_len = 63,
            SmallAction<24> on_commit = {}) noexcept;
  void close() noexcept { active_ = false; }
  constexpr bool active() const noexcept { return active_; }

  OskResult update(u32 fired_buttons) noexcept;
  void render(render::TextPanel& panel) const noexcept;

  constexpr std::string_view text() const noexcept { return text_.view(); }
  constexpr usize cursor() const noexcept { return cursor_; }

 private:
  static constexpr i32 kRows = 4;
  static constexpr i32 kCols = 10;

  void insert_char(char ch) noexcept;
  void erase_before_cursor() noexcept;

  bool active_ = false;
  bool shift_ = false;
  i32 row_ = 0;
  i32 col_ = 0;
  usize cursor_ = 0;
  usize max_len_ = 63;
  FixedString<32> title_{};
  FixedString<64> text_{};
  SmallAction<24> on_commit_{};
};

OskState& osk() noexcept;

// Unified text input entry point: tries platform::show_swkbd() when `use_system_keyboard` is true,
// falling back cleanly to the in-menu OskState modal.
void open_text_input(std::string_view title, std::string_view initial, usize max_len,
                     bool use_system_keyboard, SmallAction<24> on_commit) noexcept;

}  // namespace gz::app::ui
