#include "render/scene_depth.hpp"

#include <array>

#include "platform/time.hpp"

namespace gz::render {

namespace {

constexpr int kNvnFmtDepth32F = 0x35;
constexpr usize kMaxProbes = 32;

using CopyTexToTexFn = void (*)(NvnCommandBuffer*, const NvnTexture*, const void*, const void*,
                                const NvnTexture*, const void*, const void*, int);
using TexGetFormatFn = int (*)(const NvnTexture*);
using TexGetWidthFn = int (*)(const NvnTexture*);
using TexGetHeightFn = int (*)(const NvnTexture*);

struct ProbeTrack {
  uptr id = 0;
  f32 alpha = 1.0f;
  f32 target = 1.0f;
  u64 last_ticks = 0;
};

constinit SceneDepthState g_state{};
constinit CopyTexToTexFn g_orig_copy_tex = nullptr;
constinit TexGetFormatFn g_tex_get_format = nullptr;
constinit TexGetWidthFn g_tex_get_width = nullptr;
constinit TexGetHeightFn g_tex_get_height = nullptr;
constinit bool g_keep_last = false;
constinit bool g_lines_given_up = false;
constinit bool g_inited = false;

constinit std::array<DepthBarProbe, kMaxProbes> g_asked{};
constinit usize g_asked_count = 0;
constinit std::array<ProbeTrack, kMaxProbes> g_tracks{};
constinit usize g_track_count = 0;

void wrap_copy_tex_to_tex(NvnCommandBuffer* cmd, const NvnTexture* src, const void* src_view,
                          const void* src_reg, const NvnTexture* dst, const void* dst_view,
                          const void* dst_reg, int flags) {
  if (g_orig_copy_tex)
    g_orig_copy_tex(cmd, src, src_view, src_reg, dst, dst_view, dst_reg, flags);

  if (!src || !g_tex_get_format || !g_tex_get_width || !g_tex_get_height)
    return;
  if (g_tex_get_format(src) == kNvnFmtDepth32F) {
    const i32 w = g_tex_get_width(src);
    const i32 h = g_tex_get_height(src);
    if (w >= 640 && h >= 360) {
      g_state.depth_tex = src;
      g_state.width = w;
      g_state.height = h;
      g_state.valid = true;
    }
  }
}

}  // namespace

void* scene_depth_wrap(std::string_view name, void* proc) noexcept {
  if (name == "nvnCommandBufferCopyTextureToTexture" && proc) {
    g_orig_copy_tex = reinterpret_cast<CopyTexToTexFn>(proc);
    return reinterpret_cast<void*>(&wrap_copy_tex_to_tex);
  }
  return nullptr;
}

void scene_depth_present(NvnGetProcFn get_proc, NvnDevice* device, NvnQueue* /*queue*/) noexcept {
  if (!g_inited && get_proc && device) {
    g_tex_get_format = reinterpret_cast<TexGetFormatFn>(get_proc(device, "nvnTextureGetFormat"));
    g_tex_get_width = reinterpret_cast<TexGetWidthFn>(get_proc(device, "nvnTextureGetWidth"));
    g_tex_get_height = reinterpret_cast<TexGetHeightFn>(get_proc(device, "nvnTextureGetHeight"));
    g_inited = true;
  }
  if (!g_keep_last && !g_state.valid)
    g_state.depth_tex = nullptr;
}

void scene_depth_ask_bars(std::span<const DepthBarProbe> bars) noexcept {
  g_asked_count = bars.size() < kMaxProbes ? bars.size() : kMaxProbes;
  for (usize i = 0; i < g_asked_count; ++i)
    g_asked[i] = bars[i];
}

f32 scene_depth_bar_alpha(uptr id, u64 now_ticks) noexcept {
  for (usize i = 0; i < g_track_count; ++i) {
    if (g_tracks[i].id == id) {
      g_tracks[i].last_ticks = now_ticks;
      return g_tracks[i].alpha;
    }
  }
  if (g_track_count < kMaxProbes)
    g_tracks[g_track_count++] = ProbeTrack{id, 1.0f, 1.0f, now_ticks};
  return 1.0f;
}

void scene_depth_set_keep_last(bool keep) noexcept { g_keep_last = keep; }

const NvnTexture* scene_depth_lines(i32 /*area_w*/, i32 /*area_h*/, i32& out_w, i32& out_h,
                                    bool& out_prime) noexcept {
  if (g_lines_given_up || !g_state.valid || !g_state.depth_tex) {
    out_w = 0;
    out_h = 0;
    out_prime = false;
    return nullptr;
  }
  out_w = g_state.width;
  out_h = g_state.height;
  out_prime = !g_state.primed;
  return g_state.depth_tex;
}

void scene_depth_mark_primed() noexcept { g_state.primed = true; }
void scene_depth_lines_give_up() noexcept { g_lines_given_up = true; }

const SceneDepthState& scene_depth_state() noexcept { return g_state; }

void scene_depth_reset() noexcept {
  g_state = {};
  g_asked_count = 0;
  g_track_count = 0;
  g_lines_given_up = false;
}

}  // namespace gz::render
