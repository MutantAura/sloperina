#pragma once

#include <array>
#include <string_view>

#include "core/types.hpp"

namespace gz::app {

// Nintendo Switch NpadButton bit positions.
// TODO(PORT_TODO PT-07): Convert to a scoped enum + BitFlags<Button> instead of raw u32 masks.
namespace btn {
inline constexpr u32 A = 1u << 0;
inline constexpr u32 B = 1u << 1;
inline constexpr u32 X = 1u << 2;
inline constexpr u32 Y = 1u << 3;
inline constexpr u32 L3 = 1u << 4;
inline constexpr u32 R3 = 1u << 5;
inline constexpr u32 L = 1u << 6;
inline constexpr u32 R = 1u << 7;
inline constexpr u32 ZL = 1u << 8;
inline constexpr u32 ZR = 1u << 9;
inline constexpr u32 Plus = 1u << 10;
inline constexpr u32 Minus = 1u << 11;
inline constexpr u32 DLeft = 1u << 12;
inline constexpr u32 DUp = 1u << 13;
inline constexpr u32 DRight = 1u << 14;
inline constexpr u32 DDown = 1u << 15;
}  // namespace btn

enum class Command : u8 {
  MenuOpen = 0,
  MenuSelect,
  MenuBack,
  FrameAdvance,
  FrameRun,
  SavePos,
  LoadPos,
  Levitate,
  Count,
};

inline constexpr usize kCommandCount = static_cast<usize>(Command::Count);

struct CommandMeta {
  Command id;
  std::string_view key;
  std::string_view label;
  u32 default_mask;
};

inline constexpr std::array<CommandMeta, kCommandCount> kCommandMeta = {{
    {Command::MenuOpen, "bind_menu", "open menu", btn::R | btn::R3},
    {Command::MenuSelect, "bind_select", "select", btn::L},
    {Command::MenuBack, "bind_back", "back", btn::R | btn::DLeft},
    {Command::FrameAdvance, "bind_advance", "frame advance", btn::L},
    {Command::FrameRun, "bind_run", "frame run", btn::L | btn::L3},
    {Command::SavePos, "bind_save_pos", "save position", btn::R | btn::DUp},
    {Command::LoadPos, "bind_load_pos", "load position", btn::R | btn::DDown},
    {Command::Levitate, "bind_levitate", "levitate", btn::L3},
}};

class BindManager {
 public:
  constexpr BindManager() noexcept { reset_defaults(); }

  constexpr void reset_defaults() noexcept {
    for (usize i = 0; i < kCommandCount; ++i) {
      masks_[i] = kCommandMeta[i].default_mask;
      states_[i] = State::Idle;
      triggered_[i] = false;
    }
  }

  void update(u32 held) noexcept;

  u32 mask(Command cmd) const noexcept { return masks_[static_cast<usize>(cmd)]; }
  void set_mask(Command cmd, u32 m) noexcept { masks_[static_cast<usize>(cmd)] = m; }
  bool triggered(Command cmd) const noexcept { return triggered_[static_cast<usize>(cmd)]; }
  bool held(Command cmd, u32 cur_held) const noexcept {
    const u32 m = mask(cmd);
    return m != 0 && (cur_held & m) == m;
  }

 private:
  enum class State : u8 { Idle, Armed, Fired };

  std::array<u32, kCommandCount> masks_{};
  std::array<State, kCommandCount> states_{};
  std::array<bool, kCommandCount> triggered_{};
};

BindManager& binds() noexcept;

}  // namespace gz::app
