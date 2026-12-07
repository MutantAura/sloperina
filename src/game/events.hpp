#pragma once

#include <string_view>

#include "core/math.hpp"
#include "core/types.hpp"

namespace gz::game {

bool event_running() noexcept;

// Submits Dm_SY_BancChangeGo to EventMgr with the exact exit parameters.
bool request_banc_change(std::string_view map_name, std::string_view spawn_name,
                         std::string_view arrival_event) noexcept;

// Submits a named event to EventMgr without extra parameters.
bool request_event(std::string_view event_name) noexcept;

// Submits a named event with a starter Mat34 transform and optional starter actor handle.
bool request_event_from(std::string_view event_name, const Mat34& starter_mtx,
                        uptr starter_actor = 0) noexcept;

}  // namespace gz::game
