#pragma once

#include <string_view>

#include "core/types.hpp"

namespace gz::game {

// Direct calls into the game's PouchMgr (must be called on the game thread).
bool pouch_add_now(std::string_view item, bool equip_direct = false) noexcept;
bool pouch_remove_now(std::string_view item) noexcept;
i32 pouch_stock(std::string_view item) noexcept;

// Refreshes the game's HUD / D-pad / map screens via UIMgr vtable slot 98.
void pouch_refresh_ui() noexcept;

}  // namespace gz::game
