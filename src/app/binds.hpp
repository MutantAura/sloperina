#pragma once

#include <array>
#include <optional>
#include <string_view>

#include "core/containers.hpp"
#include "core/string.hpp"
#include "core/types.hpp"

namespace gz::app {

// Nintendo Switch NpadButton bit positions (matching nn::hid::NpadButton & master input.h).
enum class Button : u32 {
  A = 1u << 0,
  B = 1u << 1,
  X = 1u << 2,
  Y = 1u << 3,
  L3 = 1u << 4,
  R3 = 1u << 5,
  L = 1u << 6,
  R = 1u << 7,
  ZL = 1u << 8,
  ZR = 1u << 9,
  Plus = 1u << 10,
  Minus = 1u << 11,
  DLeft = 1u << 12,
  DUp = 1u << 13,
  DRight = 1u << 14,
  DDown = 1u << 15,
  LsLeft = 1u << 16,
  LsUp = 1u << 17,
  LsRight = 1u << 18,
  LsDown = 1u << 19,
  RsLeft = 1u << 20,
  RsUp = 1u << 21,
  RsRight = 1u << 22,
  RsDown = 1u << 23,
  SL = 1u << 24,
  SR = 1u << 25,
};

using Buttons = BitFlags<Button>;

constexpr Buttons operator|(Button a, Button b) noexcept {
  return Buttons(a) | Buttons(b);
}

namespace btn {
inline constexpr u32 A = std::to_underlying(Button::A);
inline constexpr u32 B = std::to_underlying(Button::B);
inline constexpr u32 X = std::to_underlying(Button::X);
inline constexpr u32 Y = std::to_underlying(Button::Y);
inline constexpr u32 L3 = std::to_underlying(Button::L3);
inline constexpr u32 R3 = std::to_underlying(Button::R3);
inline constexpr u32 L = std::to_underlying(Button::L);
inline constexpr u32 R = std::to_underlying(Button::R);
inline constexpr u32 ZL = std::to_underlying(Button::ZL);
inline constexpr u32 ZR = std::to_underlying(Button::ZR);
inline constexpr u32 Plus = std::to_underlying(Button::Plus);
inline constexpr u32 Minus = std::to_underlying(Button::Minus);
inline constexpr u32 DLeft = std::to_underlying(Button::DLeft);
inline constexpr u32 DUp = std::to_underlying(Button::DUp);
inline constexpr u32 DRight = std::to_underlying(Button::DRight);
inline constexpr u32 DDown = std::to_underlying(Button::DDown);
inline constexpr u32 LsLeft = std::to_underlying(Button::LsLeft);
inline constexpr u32 LsUp = std::to_underlying(Button::LsUp);
inline constexpr u32 LsRight = std::to_underlying(Button::LsRight);
inline constexpr u32 LsDown = std::to_underlying(Button::LsDown);
inline constexpr u32 RsLeft = std::to_underlying(Button::RsLeft);
inline constexpr u32 RsUp = std::to_underlying(Button::RsUp);
inline constexpr u32 RsRight = std::to_underlying(Button::RsRight);
inline constexpr u32 RsDown = std::to_underlying(Button::RsDown);
inline constexpr u32 SL = std::to_underlying(Button::SL);
inline constexpr u32 SR = std::to_underlying(Button::SR);
}  // namespace btn

namespace btn_idx {
inline constexpr u8 A = 0, B = 1, X = 2, Y = 3, L3 = 4, R3 = 5, L = 6, R = 7, ZL = 8, ZR = 9;
inline constexpr u8 Plus = 10, Minus = 11, DLeft = 12, DUp = 13, DRight = 14, DDown = 15;
inline constexpr u8 LsLeft = 16, LsUp = 17, LsRight = 18, LsDown = 19;
inline constexpr u8 RsLeft = 20, RsUp = 21, RsRight = 22, RsDown = 23;
inline constexpr u8 SL = 24, SR = 25;
inline constexpr usize kCount = 26;
}  // namespace btn_idx

inline constexpr usize kBindMax = 4;
inline constexpr u8 kBindEnd = 0xFFu;
inline constexpr u32 kBindNone = 0xFFFFFFFFu;

constexpr u32 pack_bind(u8 b0) noexcept { return static_cast<u32>(b0) | 0xFFFFFF00u; }
constexpr u32 pack_bind(u8 b0, u8 b1) noexcept {
  return static_cast<u32>(b0) | (static_cast<u32>(b1) << 8) | 0xFFFF0000u;
}
constexpr u32 pack_bind(u8 b0, u8 b1, u8 b2) noexcept {
  return static_cast<u32>(b0) | (static_cast<u32>(b1) << 8) | (static_cast<u32>(b2) << 16) |
         0xFF000000u;
}

constexpr int bind_button(u32 bind, int i) noexcept {
  return static_cast<int>((bind >> (8 * i)) & 0xFFu);
}

constexpr int bind_length(u32 bind) noexcept {
  int n = 0;
  while (n < static_cast<int>(kBindMax) &&
         bind_button(bind, n) < static_cast<int>(btn_idx::kCount)) {
    ++n;
  }
  return n;
}

constexpr u32 bind_to_mask(u32 bind) noexcept {
  u32 mask = 0;
  for (int i = 0, n = bind_length(bind); i < n; ++i)
    mask |= 1u << bind_button(bind, i);
  return mask;
}

constexpr u32 mask_to_bind(u32 mask) noexcept {
  u32 bind = kBindNone;
  int n = 0;
  for (int b = 0; b < static_cast<int>(btn_idx::kCount) && n < static_cast<int>(kBindMax); ++b) {
    if ((mask & (1u << b)) != 0) {
      bind = (bind & ~(0xFFu << (8 * n))) | (static_cast<u32>(b) << (8 * n));
      ++n;
    }
  }
  return bind;
}

enum class CommandGroup : u8 {
  Menu = 0,
  FrameAdvance,
  Link,
  Scene,
  Memfiles,
  Watches,
  Debug,
  Count,
};

inline constexpr usize kCommandGroupCount = static_cast<usize>(CommandGroup::Count);

inline constexpr std::array<std::string_view, kCommandGroupCount> kCommandGroupNames = {{
    "menu",
    "frame advance",
    "link",
    "scene",
    "memfiles",
    "watches and timer",
    "debug",
}};

enum class Command : u8 {
  MenuOpen = 0,
  MenuReturn,
  MenuBack,
  MenuUp,
  MenuDown,
  MenuLeft,
  MenuRight,
  MenuSelect,
  FrameAdvance,
  FrameRun,
  SavePos,
  LoadPos,
  Ragdoll,
  Levitate,
  Rise,
  Sink,
  Hover,
  ReloadMap,
  EndCutscene,
  MemfileSave,
  MemfileLoad,
  MemfileNext,
  MemfilePrev,
  Watches,
  Timer,
  ResetTimer,
  ResetLag,
  ResetJs,
  Title,
  Freecam,
  Count,
};

inline constexpr usize kCommandCount = static_cast<usize>(Command::Count);

struct CommandMeta {
  Command id;
  std::string_view key;
  std::string_view label;
  CommandGroup group;
  bool required;
  bool any_order;
  u32 default_bind;
};

inline constexpr std::array<CommandMeta, kCommandCount> kCommandMeta = {{
    {Command::MenuOpen, "bind_menu", "show/hide menu", CommandGroup::Menu, true, false,
     pack_bind(btn_idx::R, btn_idx::RsDown)},
    {Command::MenuReturn, "bind_return", "return from menu", CommandGroup::Menu, true, false,
     pack_bind(btn_idx::R, btn_idx::DLeft)},
    {Command::MenuBack, "bind_back", "back", CommandGroup::Menu, false, false,
     pack_bind(btn_idx::B)},
    {Command::MenuUp, "bind_up", "menu up", CommandGroup::Menu, true, false,
     pack_bind(btn_idx::DUp)},
    {Command::MenuDown, "bind_down", "menu down", CommandGroup::Menu, true, false,
     pack_bind(btn_idx::DDown)},
    {Command::MenuLeft, "bind_left", "menu left", CommandGroup::Menu, true, false,
     pack_bind(btn_idx::DLeft)},
    {Command::MenuRight, "bind_right", "menu right", CommandGroup::Menu, true, false,
     pack_bind(btn_idx::DRight)},
    {Command::MenuSelect, "bind_select", "menu select", CommandGroup::Menu, true, false,
     pack_bind(btn_idx::L)},
    {Command::FrameAdvance, "bind_advance", "frame advance", CommandGroup::FrameAdvance, false,
     false, pack_bind(btn_idx::L)},
    {Command::FrameRun, "bind_run", "run again", CommandGroup::FrameAdvance, false, true,
     pack_bind(btn_idx::L, btn_idx::L3)},
    {Command::SavePos, "bind_save_pos", "save position", CommandGroup::Link, false, false,
     pack_bind(btn_idx::R, btn_idx::DUp)},
    {Command::LoadPos, "bind_load_pos", "load position", CommandGroup::Link, false, false,
     pack_bind(btn_idx::R, btn_idx::DDown)},
    {Command::Ragdoll, "bind_ragdoll", "ragdoll", CommandGroup::Link, false, false,
     pack_bind(btn_idx::R3)},
    {Command::Levitate, "bind_levitate", "levitate on/off", CommandGroup::Link, false, false,
     pack_bind(btn_idx::L3)},
    {Command::Rise, "bind_rise", "levitate up", CommandGroup::Link, false, false,
     pack_bind(btn_idx::X)},
    {Command::Sink, "bind_sink", "levitate down", CommandGroup::Link, false, false,
     pack_bind(btn_idx::B)},
    {Command::Hover, "bind_hover", "levitate hold height", CommandGroup::Link, false, false,
     pack_bind(btn_idx::R3)},
    {Command::ReloadMap, "bind_reload_map", "reload map", CommandGroup::Scene, false, false,
     kBindNone},
    {Command::EndCutscene, "bind_end_cutscene", "end cutscene", CommandGroup::Scene, false, false,
     kBindNone},
    {Command::MemfileSave, "bind_memfile_save", "save memfile", CommandGroup::Memfiles, false,
     false, kBindNone},
    {Command::MemfileLoad, "bind_memfile_load", "load memfile", CommandGroup::Memfiles, false,
     false, kBindNone},
    {Command::MemfileNext, "bind_memfile_next", "next memfile slot", CommandGroup::Memfiles, false,
     false, kBindNone},
    {Command::MemfilePrev, "bind_memfile_prev", "previous memfile slot", CommandGroup::Memfiles,
     false, false, kBindNone},
    {Command::Watches, "bind_watches", "show/hide watches", CommandGroup::Watches, false, false,
     pack_bind(btn_idx::R, btn_idx::DRight)},
    {Command::Timer, "bind_timer", "start/stop timer", CommandGroup::Watches, false, false,
     pack_bind(btn_idx::R, btn_idx::A, btn_idx::DLeft)},
    {Command::ResetTimer, "bind_reset_timer", "reset timer", CommandGroup::Watches, false, false,
     pack_bind(btn_idx::R, btn_idx::B, btn_idx::DLeft)},
    {Command::ResetLag, "bind_reset_lag", "reset lag counter", CommandGroup::Watches, false, false,
     pack_bind(btn_idx::R, btn_idx::B, btn_idx::DRight)},
    {Command::ResetJs, "bind_reset_jump", "reset jump counter", CommandGroup::Watches, false, false,
     pack_bind(btn_idx::R, btn_idx::A, btn_idx::DRight)},
    {Command::Title, "bind_title", "return to title screen", CommandGroup::Debug, false, false,
     kBindNone},
    {Command::Freecam, "bind_freecam", "free camera on/off", CommandGroup::Debug, false, false,
     pack_bind(btn_idx::R, btn_idx::RsUp)},
}};

std::string_view button_name(int button_index) noexcept;
FixedString<64> format_bind(u32 bind) noexcept;
std::optional<u32> parse_bind(std::string_view text) noexcept;

class BindManager {
 public:
  constexpr BindManager() noexcept { reset_defaults(); }

  constexpr void reset_defaults() noexcept {
    for (usize i = 0; i < kCommandCount; ++i) {
      binds_[i] = kCommandMeta[i].default_bind;
      disabled_[i] = false;
      component_state_[i] = 0;
      active_frames_[i] = 0;
      pressed_now_[i] = false;
      repeat_now_[i] = false;
    }
    prev_held_ = 0;
    held_now_ = 0;
    binds_enabled_ = true;
    recording_ = -1;
    record_state_ = 0;
    record_frames_ = 0;
    record_bind_ = kBindNone;
    record_chooser_ = 0;
  }

  void update(u32 held_buttons) noexcept;
  void update(u32 held_buttons, u32 pressed_buttons, u32 released_buttons) noexcept;

  void set_enabled(Command cmd, bool enabled) noexcept {
    disabled_[static_cast<usize>(cmd)] = !enabled;
  }

  u32 bind(Command cmd) const noexcept { return binds_[static_cast<usize>(cmd)]; }
  void set_bind(Command cmd, u32 b) noexcept { binds_[static_cast<usize>(cmd)] = b; }

  u32 mask(Command cmd) const noexcept { return bind_to_mask(bind(cmd)); }
  void set_mask(Command cmd, u32 m) noexcept { set_bind(cmd, mask_to_bind(m)); }

  bool triggered(Command cmd) const noexcept { return pressed_now_[static_cast<usize>(cmd)]; }
  bool repeated(Command cmd) const noexcept { return repeat_now_[static_cast<usize>(cmd)]; }
  bool active(Command cmd) const noexcept { return active_frames_[static_cast<usize>(cmd)] > 0; }
  bool held(Command cmd, u32 cur_held) const noexcept {
    const u32 m = mask(cmd);
    return binds_enabled_ && !disabled_[static_cast<usize>(cmd)] && m != 0 && (cur_held & m) == m;
  }

  // Programmatically triggers/cancels a command (for remote "fire" and context cancellation).
  void fire(Command cmd, u32 hold_frames = 1) noexcept {
    const auto idx = static_cast<usize>(cmd);
    if (idx >= kCommandCount)
      return;
    pressed_now_[idx] = true;
    repeat_now_[idx] = true;
    if (active_frames_[idx] < static_cast<i32>(hold_frames))
      active_frames_[idx] = static_cast<i32>(hold_frames);
  }
  void cancel(Command cmd) noexcept {
    const auto idx = static_cast<usize>(cmd);
    if (idx >= kCommandCount)
      return;
    pressed_now_[idx] = false;
    repeat_now_[idx] = false;
    active_frames_[idx] = 0;
  }

  // Expands "{key}" command placeholders in hints/guides using the current bind labels.
  void expand(std::string_view text, StringSink& out) const noexcept;

  // Interactive bind recorder for `settings > rebind commands`.
  void start_record(Command cmd) noexcept;
  bool is_recording() const noexcept { return recording_ >= 0; }
  bool is_recording(Command cmd) const noexcept { return recording_ == static_cast<int>(cmd); }
  bool record_frame(u32 held_buttons, u32 pressed_buttons) noexcept;
  FixedString<64> record_text() const noexcept;
  std::string_view record_hint() const noexcept;

 private:
  bool raw_press(Command cmd, u32 held_buttons, u32 pressed_buttons) const noexcept;

  std::array<u32, kCommandCount> binds_{};
  std::array<bool, kCommandCount> disabled_{};
  std::array<u8, kCommandCount> component_state_{};
  std::array<i32, kCommandCount> active_frames_{};
  std::array<bool, kCommandCount> pressed_now_{};
  std::array<bool, kCommandCount> repeat_now_{};
  u32 prev_held_ = 0;
  u32 held_now_ = 0;
  bool binds_enabled_ = true;

  int recording_ = -1;
  int record_state_ = 0;
  int record_frames_ = 0;
  u32 record_bind_ = kBindNone;
  u32 record_chooser_ = 0;
};

BindManager& binds() noexcept;

}  // namespace gz::app
