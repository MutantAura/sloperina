#pragma once

#include "core/types.hpp"
#include "render/nvn_types.hpp"

namespace gz::render {

// Optional decoupled trace callbacks registered by Layer 5 frametrace (zero L3 -> L5 coupling).
struct NvnTraceHooks {
  void (*on_set_render_targets)(NvnCommandBuffer* cmd, int num_colors,
                                NvnTexture* const* colors, const NvnTexture* depth) noexcept = nullptr;
  void (*on_draw)(NvnCommandBuffer* cmd, u32 kind, u32 count) noexcept = nullptr;
  void (*on_end_recording)(NvnCommandBuffer* cmd) noexcept = nullptr;
  void (*on_queue_submit)(NvnQueue* queue, int num_cmds) noexcept = nullptr;
};

// Installs the GOT hook on nvnBootstrapLoader so we intercept NVN device/swapchain/present.
const char* nvn_hook_game(uptr main_base) noexcept;

u32 nvn_present_count() noexcept;

// Clean-frame freeze/hold for frame advance & camera tools.
void nvn_freeze(bool enable) noexcept;
bool nvn_is_frozen() noexcept;
void nvn_present_held() noexcept;

// Registers optional NVN command tracing hooks (nullptr disables).
void nvn_set_trace_hooks(const NvnTraceHooks* hooks) noexcept;

// Requests a one-shot swapchain texture dump on the next present.
void nvn_request_texdump() noexcept;

}  // namespace gz::render
