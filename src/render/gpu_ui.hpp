#pragma once

#include <string_view>

#include "core/types.hpp"
#include "render/cpu_ui.hpp"
#include "render/nvn_types.hpp"
#include "render/overlay3d.hpp"

namespace gz::render {

struct GpuColor {
  f32 r = 1.0f;
  f32 g = 1.0f;
  f32 b = 1.0f;
  f32 a = 1.0f;
};

// Initializes the NVN GPU UI pipeline using the game's MergeShader and ClarimoUDPE fonts.
// Must be called on the NVN render thread once `ui_shader_load()` and `game_font_load()` succeed.
bool gpu_ui_init(NvnDevice* device, NvnGetProcFn get_proc) noexcept;
bool gpu_ui_ready() noexcept;

// The part of a texture that is shown on screen, in texture pixels from its top left.
struct ScreenArea {
  i32 x = 0;
  i32 y = 0;
  i32 w = 0;
  i32 h = 0;
};

// Renders the active menu/watch/guide/notice panels and 3D overlay via NVN GPU shaders into `cmd`,
// laid out in `area` of the tex_w x tex_h target. Returns true if any GPU draw calls were recorded.
bool gpu_ui_render(NvnCommandBuffer* cmd, NvnTexture* target, i32 tex_w, i32 tex_h,
                   ScreenArea area, usize slot_idx, const CpuUiFrame& frame,
                   const Overlay3DList& ov) noexcept;

}  // namespace gz::render
