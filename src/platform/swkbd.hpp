#pragma once

#include <string_view>

#include "core/string.hpp"

namespace gz::platform {

// Attempts to open the Switch OS software keyboard applet (if exported by the loaded SDK).
// Returns true if the user confirmed text into `out`, or false if unavailable/cancelled.
bool show_swkbd(std::string_view title, std::string_view initial,
                FixedString<64>& out) noexcept;

}  // namespace gz::platform
