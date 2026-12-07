#pragma once

#include <string_view>

#include "core/string.hpp"
#include "core/types.hpp"
#include "render/cpu_ui.hpp"

namespace gz::app::ui {

enum class OskResult : u8 {
  Active = 0,
  Confirmed = 1,
  Cancelled = 2,
};

// Pure in-menu on-screen keyboard state machine (used for naming memfiles/markers/watches).
class OskState {
 public:
  constexpr OskState() noexcept = default;

  void open(std::string_view title, std::string_view initial) noexcept;
  void close() noexcept { active_ = false; }
  constexpr bool active() const noexcept { return active_; }

  OskResult update(u32 fired_buttons) noexcept;
  void render(render::TextPanel& panel) const noexcept;

  constexpr std::string_view text() const noexcept { return text_.view(); }

 private:
  static constexpr i32 kRows = 4;
  static constexpr i32 kCols = 10;

  bool active_ = false;
  bool shift_ = false;
  i32 row_ = 0;
  i32 col_ = 0;
  FixedString<32> title_{};
  FixedString<64> text_{};
};

}  // namespace gz::app::ui
