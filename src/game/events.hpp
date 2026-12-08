#pragma once

#include <optional>
#include <string_view>

#include "core/math.hpp"
#include "core/string.hpp"
#include "core/types.hpp"

namespace gz::game {

// Whether an event (talking, a chest, a cutscene, a loading zone) is running: the event manager's
// +0x68 (FINDINGS "The event manager"); nullopt when it can't be read.
std::optional<bool> read_event_running() noexcept;
inline bool event_running() noexcept { return read_event_running().value_or(false); }

// Whether the event manager has an event or is still busy winding one down.
bool event_active_or_busy() noexcept;

// Name of the running event's current flow, or empty.
FixedString<64> current_event_flow_name() noexcept;

enum class EventSkip : u8 {
  None,      // no event / flow to skip
  Timeline,  // asked a timeline player to skip; it may need asking again
  Ended,     // stopped the current flow and requested the event end
};
// Skips the running event: timeline players first, else the current flow (FINDINGS "event skip").
EventSkip skip_current_event() noexcept;

// Submits Dm_SY_BancChangeGo to EventMgr with the exact exit parameters.
bool request_banc_change(std::string_view map_name, std::string_view spawn_name,
                         std::string_view arrival_event) noexcept;

// Submits a named event to EventMgr without extra parameters.
bool request_event(std::string_view event_name) noexcept;

// Submits a named event with a starter Mat34 transform and optional starter actor handle.
bool request_event_from(std::string_view event_name, const Mat34& starter_mtx,
                        uptr starter_actor = 0) noexcept;

}  // namespace gz::game
