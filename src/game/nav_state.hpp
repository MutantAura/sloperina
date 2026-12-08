#pragma once

#include <string_view>

#include "core/string.hpp"
#include "core/types.hpp"

namespace gz::game {

// Item wheel (ShortCut_00) phase: 0 = closed, 1 = opening, 2 = open, -1 = unknown.
i32 wheel_phase() noexcept;

}  // namespace gz::game
