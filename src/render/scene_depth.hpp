#pragma once

#include "core/types.hpp"
#include "render/nvn_types.hpp"

namespace gz::render {

// Tracks the game's scene depth copy so 3D overlays can depth-test against world geometry.
struct SceneDepthState {
  const NvnTexture* depth_tex = nullptr;
  i32 width = 0;
  i32 height = 0;
  bool valid = false;
};

const SceneDepthState& scene_depth_state() noexcept;
void scene_depth_reset() noexcept;

}  // namespace gz::render
