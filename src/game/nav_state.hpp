#pragma once

#include <string_view>

#include "core/string.hpp"
#include "core/types.hpp"

namespace gz::game {

enum class DialogState : u8 {
  Unknown = 0,
  Closed,
  Typing,
  Waiting,
  Turning,
  ChoiceOpening,
  Choice,
  Other,
};

struct DialogInfo {
  DialogState state = DialogState::Unknown;
  i32 raw = -1;
  i32 cursor = -1;
  FixedString<96> msg{};
};

// Reads the MessageDialog_00 screen state from UIMgr.
bool dialog_read(DialogInfo& out) noexcept;

// Human-readable name ("closed", "typing", "waiting", "turning", "choices", "choice", "other").
std::string_view dialog_state_name(DialogState state) noexcept;

inline bool dialog_open(const DialogInfo& d) noexcept {
  return d.state != DialogState::Closed && d.state != DialogState::Unknown;
}

// Item wheel (ShortCut_00) phase: 0 = closed, 1 = opening, 2 = open, -1 = unknown.
i32 wheel_phase() noexcept;

}  // namespace gz::game
