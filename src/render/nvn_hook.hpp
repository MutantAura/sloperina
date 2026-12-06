#pragma once

#include "core/types.hpp"

namespace gz::render {

// Installs the GOT hook on nvnBootstrapLoader so we intercept NVN device/swapchain/present.
const char* nvn_hook_game(uptr main_base) noexcept;

u32 nvn_present_count() noexcept;

}  // namespace gz::render
