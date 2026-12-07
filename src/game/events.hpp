#pragma once

#include <string_view>

namespace gz::game {

bool event_running() noexcept;

// Submits Dm_SY_BancChangeGo to EventMgr with the exact exit parameters.
bool request_banc_change(std::string_view map_name, std::string_view spawn_name,
                         std::string_view arrival_event) noexcept;

}  // namespace gz::game
