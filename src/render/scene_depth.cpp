#include "render/scene_depth.hpp"

namespace gz::render {

namespace {
constinit SceneDepthState g_depth{};
}

const SceneDepthState& scene_depth_state() noexcept { return g_depth; }

void scene_depth_reset() noexcept { g_depth = {}; }

}  // namespace gz::render
