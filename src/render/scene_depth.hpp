#pragma once

#include <span>
#include <string_view>

#include "core/math.hpp"
#include "core/types.hpp"
#include "render/nvn_types.hpp"

namespace gz::render {

struct DepthBarProbe {
  uptr id = 0;
  Vec2 screen_pos{};  // in 1920x1080 or target pixel space
  f32 ref_depth = 1.0f;
};

struct SceneDepthState {
  const NvnTexture* depth_tex = nullptr;
  i32 width = 0;
  i32 height = 0;
  bool valid = false;
  bool primed = false;
};

// Called from nvn_hook's GetProcAddress wrapper: returns our wrapper for
// nvnCommandBufferCopyTextureToTexture, or nullptr for all other procs.
void* scene_depth_wrap(std::string_view name, void* proc) noexcept;

// Called on the NVN render thread once per present (fences & reads back completed point probes).
void scene_depth_present(NvnGetProcFn get_proc, NvnDevice* device, NvnQueue* queue) noexcept;

// Submits enemy HP bar probe positions for the next depth copy.
void scene_depth_ask_bars(std::span<const DepthBarProbe> bars) noexcept;

// Returns smoothed occlusion alpha [0..1] for enemy bar `id` (1.0 when depth unavailable).
f32 scene_depth_bar_alpha(uptr id, u64 now_ticks) noexcept;

// Keeps the last captured depth copy valid while the game is paused (e.g. item wheel open).
void scene_depth_set_keep_last(bool keep) noexcept;

// Returns the captured depth texture for depth-tested world lines/tris (or nullptr if unavailable).
const NvnTexture* scene_depth_lines(i32 area_w, i32 area_h, i32& out_w, i32& out_h,
                                    bool& out_prime) noexcept;
void scene_depth_mark_primed() noexcept;
void scene_depth_lines_give_up() noexcept;

const SceneDepthState& scene_depth_state() noexcept;
void scene_depth_reset() noexcept;

}  // namespace gz::render
