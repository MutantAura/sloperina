#pragma once

#include <optional>

#include "core/math.hpp"
#include "core/types.hpp"

namespace gz::game {

uptr active_camera() noexcept;
std::optional<Mat44> camera_view_proj() noexcept;

}  // namespace gz::game
