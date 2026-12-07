#include "render/gpu_ui.hpp"

#include <array>
#include <cstring>

#include "app/binds.hpp"
#include "core/alloc.hpp"
#include "core/string.hpp"
#include "platform/libc_imports.hpp"
#include "platform/log.hpp"
#include "render/game_font.hpp"
#include "render/game_image.hpp"
#include "render/native_ui.hpp"
#include "render/scene_depth.hpp"
#include "render/ui_shader.hpp"
#include "platform/time.hpp"

namespace gz::render {

namespace {

constexpr usize kPage = 0x1000;
constexpr usize kSlots = 2;
constexpr usize kMaxQuads = 2048;
constexpr usize kElementSize = 0x100;
constexpr usize kElementWords = 46;
constexpr usize kUniformSize = 0x100;
constexpr int kPoolEntries = 512;
constexpr i32 kAtlasW = 1024;
constexpr i32 kAtlasH = 1024;
constexpr usize kAtlasBpp = 2;  // RG8: luminance, alpha
constexpr usize kAtlasStride = static_cast<usize>(kAtlasW) * kAtlasBpp;
constexpr usize kCodeAlign = 0x100;
constexpr usize kCodePadding = 0x800;
constexpr usize kCmdReserve = 0x2000;

// Authentic master nativeui.c warm Zelda palette.
constexpr u32 kBandDarkRgb = 0x0A0908u;  // master nativeui.c band_dark (GPU box & bands)
constexpr u32 kBandLightRgb = 0xFFF4DCu;
constexpr u32 kTitleRgb = 0xF5D685u;
constexpr u32 kCrumbRgb = 0xC4B284u;
constexpr u32 kNormalRgb = 0xECE8DEu;
constexpr u32 kSelectedRgb = 0xFFFFFFu;
constexpr u32 kDimRgb = 0x969187u;
constexpr u32 kLogRgb = 0xCDC8BEu;
constexpr u32 kFaintRgb = 0x5A5752u;
constexpr u32 kCheckOnRgb = 0xF5D685u;
constexpr u32 kNoticeRgb = 0xFFE090u;
constexpr u32 kPauseRgb = 0xFAF5EBu;

enum : int {
  kPoolCpuUncached = 0x02,
  kPoolCpuCached = 0x04,
  kPoolGpuCached = 0x20,
  kPoolShaderCode = 0x40,
  kStageVertex = 0,
  kStageFragment = 1,
  kStagesGraphics = 0xFF,
  kBlendSrcAlpha = 5,
  kBlendOneMinusSrcAlpha = 6,
  kBlendAdd = 1,
  kFaceNone = 0,
  kPrimTriangleStrip = 5,
  kFmtRg8 = 0x0D,
  kFmtRg32f = 0x16,
  kFmtRgba8 = 0x25,
  kTarget2D = 1,
  kSwizzleR = 2,
  kSwizzleG = 3,
  kSwizzleB = 4,
  kSwizzleA = 5,
  kFilterLinear = 1,
  kWrapClampToEdge = 7,
  kBarrierOrderPrimitives = 1,
  kBarrierOrderFragments = 2,
  kBarrierInvalidateTexture = 0x10,
  kBarrierInvalidateTextureDescriptor = 0x40,
  kInfoTexDescSize = 0xF,
  kInfoSmpDescSize = 0x10,
  kInfoReservedTex = 0x11,
  kInfoReservedSmp = 0x12,
};

struct ShaderData {
  u64 data;
  const void* control;
};

struct GpuNvn {
  NvnPoolProcs pool{};
  void (*device_get_int)(const NvnDevice*, int, int*) = nullptr;
  int (*device_origin)(const NvnDevice*) = nullptr;
  bool (*program_init)(NvnProgram*, NvnDevice*) = nullptr;
  bool (*program_set_shaders)(NvnProgram*, int, const ShaderData*) = nullptr;
  void (*blend_defaults)(void*) = nullptr;
  void (*blend_target)(void*, int) = nullptr;
  void (*blend_func)(void*, int, int, int, int) = nullptr;
  void (*blend_equation)(void*, int, int) = nullptr;
  void (*colour_defaults)(void*) = nullptr;
  void (*colour_blend_enable)(void*, int, bool) = nullptr;
  void (*channel_defaults)(void*) = nullptr;
  void (*multisample_defaults)(void*) = nullptr;
  void (*polygon_defaults)(void*) = nullptr;
  void (*polygon_cull)(void*, int) = nullptr;
  void (*depth_defaults)(void*) = nullptr;
  void (*depth_test)(void*, bool) = nullptr;
  void (*depth_write)(void*, bool) = nullptr;
  void (*attrib_defaults)(NvnVertexAttribState*) = nullptr;
  void (*attrib_format)(NvnVertexAttribState*, int, isize) = nullptr;
  void (*attrib_stream)(NvnVertexAttribState*, int) = nullptr;
  void (*stream_defaults)(NvnVertexStreamState*) = nullptr;
  void (*stream_stride)(NvnVertexStreamState*, isize) = nullptr;
  void (*tb_device)(void*, NvnDevice*) = nullptr;
  void (*tb_defaults)(void*) = nullptr;
  void (*tb_target)(void*, int) = nullptr;
  void (*tb_format)(void*, int) = nullptr;
  void (*tb_size)(void*, int, int) = nullptr;
  void (*tb_levels)(void*, int) = nullptr;
  void (*tb_flags)(void*, int) = nullptr;
  void (*tb_swizzle)(void*, int, int, int, int) = nullptr;
  void (*tb_packaged_layout)(void*, const u8*) = nullptr;
  void (*pool_flush)(const NvnMemoryPool*, isize, usize) = nullptr;
  usize (*tb_storage_size)(const void*) = nullptr;
  usize (*tb_storage_align)(const void*) = nullptr;
  void (*tb_storage)(void*, const NvnMemoryPool*, isize) = nullptr;
  bool (*texture_init)(void*, const void*) = nullptr;
  void (*sb_device)(void*, NvnDevice*) = nullptr;
  void (*sb_defaults)(void*) = nullptr;
  void (*sb_filter)(void*, int, int) = nullptr;
  void (*sb_wrap)(void*, int, int, int) = nullptr;
  bool (*sampler_init)(void*, const void*) = nullptr;
  bool (*texture_pool_init)(void*, const NvnMemoryPool*, isize, int) = nullptr;
  bool (*sampler_pool_init)(void*, const NvnMemoryPool*, isize, int) = nullptr;
  void (*texture_pool_register)(const void*, int, const void*, const void*) = nullptr;
  void (*sampler_pool_register)(const void*, int, const void*) = nullptr;
  NvnHandle (*texture_handle)(const NvnDevice*, int, int) = nullptr;
  void (*cmd_render_enable)(NvnCommandBuffer*, bool) = nullptr;
  void (*cmd_targets)(NvnCommandBuffer*, int, NvnTexture* const*, const void* const*, const void*,
                      const void*) = nullptr;
  void (*cmd_viewport)(NvnCommandBuffer*, int, int, int, int) = nullptr;
  void (*cmd_scissor)(NvnCommandBuffer*, int, int, int, int) = nullptr;
  void (*cmd_program)(NvnCommandBuffer*, const NvnProgram*, int) = nullptr;
  void (*cmd_blend)(NvnCommandBuffer*, const void*) = nullptr;
  void (*cmd_colour)(NvnCommandBuffer*, const void*) = nullptr;
  void (*cmd_channels)(NvnCommandBuffer*, const void*) = nullptr;
  void (*cmd_multisample)(NvnCommandBuffer*, const void*) = nullptr;
  void (*cmd_polygon)(NvnCommandBuffer*, const void*) = nullptr;
  void (*cmd_depth)(NvnCommandBuffer*, const void*) = nullptr;
  void (*cmd_attribs)(NvnCommandBuffer*, int, const NvnVertexAttribState*) = nullptr;
  void (*cmd_streams)(NvnCommandBuffer*, int, const NvnVertexStreamState*) = nullptr;
  void (*cmd_vertex_buffer)(NvnCommandBuffer*, int, NvnAddr, usize) = nullptr;
  void (*cmd_uniform)(NvnCommandBuffer*, int, int, NvnAddr, usize) = nullptr;
  void (*cmd_storage)(NvnCommandBuffer*, int, int, NvnAddr, usize) = nullptr;
  void (*cmd_texture_pool)(NvnCommandBuffer*, const void*) = nullptr;
  void (*cmd_sampler_pool)(NvnCommandBuffer*, const void*) = nullptr;
  void (*cmd_texture)(NvnCommandBuffer*, int, int, NvnHandle) = nullptr;
  void (*cmd_draw)(NvnCommandBuffer*, int, int, int) = nullptr;
  void (*cmd_copy_to_texture)(NvnCommandBuffer*, NvnAddr, const void*, const void*,
                              const NvnRegion*, int) = nullptr;
  void (*cmd_barrier)(NvnCommandBuffer*, int) = nullptr;
  void (*cmd_copy_stride)(NvnCommandBuffer*, isize) = nullptr;
  usize (*cmd_free)(const NvnCommandBuffer*) = nullptr;
};

struct AtlasEntry {
  u32 key = 0;
  i32 x = 0;
  i32 y = 0;
  i32 w = 0;
  i32 h = 0;
};

struct Quad {
  f32 x = 0.0f;
  f32 y = 0.0f;
  f32 w = 0.0f;
  f32 h = 0.0f;
  f32 m00 = 1.0f;
  f32 m01 = 0.0f;
  f32 m10 = 0.0f;
  f32 m11 = 1.0f;
  GpuColor c[4]{};
  f32 u0 = 0.0f, v0 = 0.0f, u1 = 0.0f, v1 = 0.0f;
  bool textured = false;
  u8 tex_slot = 0;  // 0 = RG8 glyph/shape atlas, 1 = RGBA8 game icon atlas, 2..4 = controller pics
};

constinit GpuNvn g{};
constinit NvnDevice* g_dev = nullptr;
constinit bool g_ready = false;
constinit bool g_failed = false;

constinit NvnMemoryPool g_code_pool{};
constinit GameBuf g_code_mem{};
constinit NvnProgram g_programs[2]{};

constinit NvnMemoryPool g_data_pool{};
constinit GameBuf g_data_mem{};
constinit NvnAddr g_data_gpu = 0;

constinit usize g_off_vertices = 0;
constinit usize g_off_shadow = 0;
constinit usize g_off_material = 0;
constinit usize g_off_view = 0;
constinit usize g_off_textures = 0;
constinit usize g_off_samplers = 0;
constinit usize g_off_elements = 0;
constinit usize g_off_staging = 0;
constinit usize g_off_icon_staging = 0;
constinit usize g_off_atlas = 0;
constinit usize g_off_icon_atlas = 0;

constinit NvnObj g_atlas{};
constinit NvnObj g_icon_atlas{};
constinit NvnObj g_sampler{};
constinit NvnObj g_texture_pool{};
constinit NvnObj g_sampler_pool{};
constinit NvnHandle g_atlas_handle = 0;
constinit NvnHandle g_icon_handle = 0;
constinit int g_our_tex_id = 0;
constinit int g_our_smp_id = 0;
constinit NvnMemoryPool g_ctrl_pool{};
constinit NvnObj g_ctrl_tex[3]{};
constinit NvnHandle g_ctrl_handle[3]{};
constinit bool g_ctrl_ok[3]{};
constinit bool g_ctrl_init_tried = false;
constinit bool g_descriptors_dirty = true;
constinit std::array<bool, kIconAtlasSlots> g_icon_uploaded{};
constinit u32 g_last_icon_ver = 0;

constinit NvnObj g_blend{};
constinit NvnObj g_colour{};
constinit NvnObj g_channels{};
constinit NvnObj g_multisample{};
constinit NvnObj g_polygon{};
constinit NvnObj g_depth{};
constinit NvnVertexAttribState g_attribs[2]{};
constinit NvnVertexStreamState g_streams[1]{};

constinit std::array<AtlasEntry, 512> g_atlas_map{};
constinit usize g_atlas_count = 0;
constinit i32 g_atlas_cx = 1;
constinit i32 g_atlas_cy = 1;
constinit i32 g_atlas_row_h = 0;
constinit i32 g_dirty_y0 = kAtlasH;
constinit i32 g_dirty_y1 = 0;

constinit std::array<Quad, kMaxQuads> g_quads{};
constinit usize g_n_quads = 0;

constexpr usize round_up(usize v, usize a) noexcept { return (v + a - 1u) & ~(a - 1u); }
constexpr f32 smooth(f32 t) noexcept { return t * t * (3.0f - 2.0f * t); }

GpuColor rgb_to_gpu(u32 rgb, f32 alpha = 1.0f) noexcept {
  return {
      static_cast<f32>((rgb >> 16) & 0xFFu) / 255.0f,
      static_cast<f32>((rgb >> 8) & 0xFFu) / 255.0f,
      static_cast<f32>(rgb & 0xFFu) / 255.0f,
      alpha,
  };
}

bool load_procs(NvnDevice* dev, NvnGetProcFn get_proc) noexcept {
  auto L = [&]<typename Fn>(Fn& dst, const char* name) -> bool {
    dst = reinterpret_cast<Fn>(get_proc(dev, name));
    return dst != nullptr;
  };
  const bool ok =
      g.pool.load(dev, get_proc) &&
      L(g.program_init, "nvnProgramInitialize") &&
      L(g.program_set_shaders, "nvnProgramSetShaders") &&
      L(g.blend_defaults, "nvnBlendStateSetDefaults") &&
      L(g.blend_target, "nvnBlendStateSetBlendTarget") &&
      L(g.blend_func, "nvnBlendStateSetBlendFunc") &&
      L(g.blend_equation, "nvnBlendStateSetBlendEquation") &&
      L(g.colour_defaults, "nvnColorStateSetDefaults") &&
      L(g.colour_blend_enable, "nvnColorStateSetBlendEnable") &&
      L(g.channel_defaults, "nvnChannelMaskStateSetDefaults") &&
      L(g.multisample_defaults, "nvnMultisampleStateSetDefaults") &&
      L(g.polygon_defaults, "nvnPolygonStateSetDefaults") &&
      L(g.polygon_cull, "nvnPolygonStateSetCullFace") &&
      L(g.depth_defaults, "nvnDepthStencilStateSetDefaults") &&
      L(g.depth_test, "nvnDepthStencilStateSetDepthTestEnable") &&
      L(g.depth_write, "nvnDepthStencilStateSetDepthWriteEnable") &&
      L(g.attrib_defaults, "nvnVertexAttribStateSetDefaults") &&
      L(g.attrib_format, "nvnVertexAttribStateSetFormat") &&
      L(g.attrib_stream, "nvnVertexAttribStateSetStreamIndex") &&
      L(g.stream_defaults, "nvnVertexStreamStateSetDefaults") &&
      L(g.stream_stride, "nvnVertexStreamStateSetStride") &&
      L(g.tb_device, "nvnTextureBuilderSetDevice") &&
      L(g.tb_defaults, "nvnTextureBuilderSetDefaults") &&
      L(g.tb_target, "nvnTextureBuilderSetTarget") &&
      L(g.tb_format, "nvnTextureBuilderSetFormat") &&
      L(g.tb_size, "nvnTextureBuilderSetSize2D") &&
      L(g.tb_levels, "nvnTextureBuilderSetLevels") &&
      L(g.tb_flags, "nvnTextureBuilderSetFlags") &&
      L(g.tb_swizzle, "nvnTextureBuilderSetSwizzle") &&
      L(g.tb_storage_size, "nvnTextureBuilderGetStorageSize") &&
      L(g.tb_storage_align, "nvnTextureBuilderGetStorageAlignment") &&
      L(g.tb_storage, "nvnTextureBuilderSetStorage") &&
      L(g.texture_init, "nvnTextureInitialize") &&
      L(g.sb_device, "nvnSamplerBuilderSetDevice") &&
      L(g.sb_defaults, "nvnSamplerBuilderSetDefaults") &&
      L(g.sb_filter, "nvnSamplerBuilderSetMinMagFilter") &&
      L(g.sb_wrap, "nvnSamplerBuilderSetWrapMode") &&
      L(g.sampler_init, "nvnSamplerInitialize") &&
      L(g.texture_pool_init, "nvnTexturePoolInitialize") &&
      L(g.sampler_pool_init, "nvnSamplerPoolInitialize") &&
      L(g.texture_pool_register, "nvnTexturePoolRegisterTexture") &&
      L(g.sampler_pool_register, "nvnSamplerPoolRegisterSampler") &&
      L(g.texture_handle, "nvnDeviceGetTextureHandle") &&
      L(g.cmd_render_enable, "nvnCommandBufferSetRenderEnable") &&
      L(g.cmd_targets, "nvnCommandBufferSetRenderTargets") &&
      L(g.cmd_viewport, "nvnCommandBufferSetViewport") &&
      L(g.cmd_scissor, "nvnCommandBufferSetScissor") &&
      L(g.cmd_program, "nvnCommandBufferBindProgram") &&
      L(g.cmd_blend, "nvnCommandBufferBindBlendState") &&
      L(g.cmd_colour, "nvnCommandBufferBindColorState") &&
      L(g.cmd_channels, "nvnCommandBufferBindChannelMaskState") &&
      L(g.cmd_multisample, "nvnCommandBufferBindMultisampleState") &&
      L(g.cmd_polygon, "nvnCommandBufferBindPolygonState") &&
      L(g.cmd_depth, "nvnCommandBufferBindDepthStencilState") &&
      L(g.cmd_attribs, "nvnCommandBufferBindVertexAttribState") &&
      L(g.cmd_streams, "nvnCommandBufferBindVertexStreamState") &&
      L(g.cmd_vertex_buffer, "nvnCommandBufferBindVertexBuffer") &&
      L(g.cmd_uniform, "nvnCommandBufferBindUniformBuffer") &&
      L(g.cmd_storage, "nvnCommandBufferBindStorageBuffer") &&
      L(g.cmd_texture_pool, "nvnCommandBufferSetTexturePool") &&
      L(g.cmd_sampler_pool, "nvnCommandBufferSetSamplerPool") &&
      L(g.cmd_texture, "nvnCommandBufferBindTexture") &&
      L(g.cmd_draw, "nvnCommandBufferDrawArrays") &&
      L(g.cmd_copy_to_texture, "nvnCommandBufferCopyBufferToTexture") &&
      L(g.cmd_barrier, "nvnCommandBufferBarrier");
  if (ok) {
    (void)L(g.device_get_int, "nvnDeviceGetInteger");
    (void)L(g.device_origin, "nvnDeviceGetWindowOriginMode");
    (void)L(g.cmd_copy_stride, "nvnCommandBufferSetCopyRowStride");
    (void)L(g.cmd_free, "nvnCommandBufferGetCommandMemoryFree");
    (void)L(g.tb_packaged_layout, "nvnTextureBuilderSetPackagedTextureLayout");
    (void)L(g.pool_flush, "nvnMemoryPoolFlushMappedRange");
  }
  return ok;
}

int dev_info(int key, int fallback) noexcept {
  int val = fallback;
  if (g.device_get_int)
    g.device_get_int(g_dev, key, &val);
  return val > 0 ? val : fallback;
}

bool make_pool(NvnMemoryPool* pool, void* mem, usize size, int flags) noexcept {
  return g.pool.make_pool(g_dev, pool, mem, size, flags);
}

void push_rect_corners(f32 x, f32 y, f32 w, f32 h, const GpuColor c[4]) noexcept {
  if (w <= 0.0f || h <= 0.0f || g_n_quads >= kMaxQuads)
    return;
  Quad& q = g_quads[g_n_quads++];
  q = {};
  q.x = x;
  q.y = y;
  q.w = w;
  q.h = h;
  for (int i = 0; i < 4; ++i)
    q.c[i] = c[i];
  q.textured = false;
}

void push_rect(f32 x, f32 y, f32 w, f32 h, GpuColor c) noexcept {
  const GpuColor corners[4] = {c, c, c, c};
  push_rect_corners(x, y, w, h, corners);
}

// Soft-edged dark band matching master nativeui.c's draw_band() (smoothstep fade on all sides).
void draw_band(f32 x, f32 y, f32 w, f32 h, f32 fl, f32 fr, f32 ft, f32 fb, f32 alpha) noexcept {
  constexpr int kSteps = 3;
  constexpr int kN = 2 * (kSteps + 1);
  f32 xs[kN]{}, ax[kN]{}, ys[kN]{}, ay[kN]{};
  for (int i = 0; i <= kSteps; ++i) {
    const f32 t = static_cast<f32>(i) / static_cast<f32>(kSteps);
    const f32 s = smooth(t);
    xs[i] = x + fl * t;
    ax[i] = s;
    xs[kN - 1 - i] = x + w - fr * t;
    ax[kN - 1 - i] = s;
    ys[i] = y + ft * t;
    ay[i] = s;
    ys[kN - 1 - i] = y + h - fb * t;
    ay[kN - 1 - i] = s;
  }
  for (int j = 0; j + 1 < kN; ++j) {
    for (int i = 0; i + 1 < kN; ++i) {
      if (xs[i + 1] <= xs[i] || ys[j + 1] <= ys[j])
        continue;
      const GpuColor c[4] = {
          rgb_to_gpu(kBandDarkRgb, alpha * ax[i] * ay[j]),
          rgb_to_gpu(kBandDarkRgb, alpha * ax[i + 1] * ay[j]),
          rgb_to_gpu(kBandDarkRgb, alpha * ax[i] * ay[j + 1]),
          rgb_to_gpu(kBandDarkRgb, alpha * ax[i + 1] * ay[j + 1]),
      };
      if (c[0].a + c[1].a + c[2].a + c[3].a > 0.001f)
        push_rect_corners(xs[i], ys[j], xs[i + 1] - xs[i], ys[j + 1] - ys[j], c);
    }
  }
}

// Horizontal strip that fades smoothly to 0 at its left (`fl_frac`) and right (`fr_frac`) ends.
void draw_faded_strip(f32 x0, f32 x1, f32 y, f32 h, f32 fl_frac, f32 fr_frac, u32 rgb,
                      f32 alpha) noexcept {
  const f32 w = x1 - x0;
  if (w <= 0.0f || h <= 0.0f)
    return;
  const f32 fl = w * fl_frac;
  const f32 fr = w * fr_frac;
  constexpr int kSteps = 3;
  constexpr int kN = 2 * (kSteps + 1);
  f32 xs[kN]{}, ax[kN]{};
  for (int i = 0; i <= kSteps; ++i) {
    const f32 t = static_cast<f32>(i) / static_cast<f32>(kSteps);
    const f32 s = smooth(t);
    xs[i] = x0 + fl * t;
    ax[i] = s;
    xs[kN - 1 - i] = x1 - fr * t;
    ax[kN - 1 - i] = s;
  }
  for (int i = 0; i + 1 < kN; ++i) {
    if (xs[i + 1] <= xs[i])
      continue;
    const GpuColor c0 = rgb_to_gpu(rgb, alpha * ax[i]);
    const GpuColor c1 = rgb_to_gpu(rgb, alpha * ax[i + 1]);
    const GpuColor corners[4] = {c0, c1, c0, c1};
    push_rect_corners(xs[i], y, xs[i + 1] - xs[i], h, corners);
  }
}

f32 clampf(f32 v, f32 lo, f32 hi) noexcept { return v < lo ? lo : (v > hi ? hi : v); }

f32 fast_sqrt(f32 v) noexcept {
  if (v <= 0.0f)
    return 0.0f;
#if defined(__aarch64__)
  f32 r;
  __asm__("fsqrt %s0, %s1" : "=w"(r) : "w"(v));
  return r;
#else
  return __builtin_sqrtf(v);
#endif
}

// Master nativeui.c Hermite cubic curve between keys at 0 and n.
f32 hermite(f32 f, f32 n, f32 v0, f32 s0, f32 v1, f32 s1) noexcept {
  const f32 t = clampf(f / n, 0.0f, 1.0f);
  const f32 t2 = t * t;
  const f32 t3 = t2 * t;
  return (2.0f * t3 - 3.0f * t2 + 1.0f) * v0 + (t3 - 2.0f * t2 + t) * s0 * n +
         (-2.0f * t3 + 3.0f * t2) * v1 + (t3 - t2) * s1 * n;
}

// Master nativeui.c strong ease-out cubic-bezier(0.23, 1, 0.32, 1) approximation.
f32 ease_out_quint(f32 t) noexcept {
  t = clampf(t, 0.0f, 1.0f);
  const f32 u = 1.0f - t;
  return 1.0f - u * u * u * u * u;
}

// Distance from point (px, py) to segment (ax, ay)-(bx, by).
f32 dist_seg(f32 px, f32 py, f32 ax, f32 ay, f32 bx, f32 by) noexcept {
  const f32 abx = bx - ax, aby = by - ay;
  const f32 apx = px - ax, apy = py - ay;
  const f32 len2 = abx * abx + aby * aby;
  const f32 t = len2 > 1e-6f ? clampf((apx * abx + apy * aby) / len2, 0.0f, 1.0f) : 0.0f;
  const f32 dx = px - (ax + abx * t);
  const f32 dy = py - (ay + aby * t);
  return fast_sqrt(dx * dx + dy * dy);
}

// Allocates a WxH slot in the RG8 atlas and returns its AtlasEntry (or existing cached entry).
const AtlasEntry* get_or_paint_shape(u32 key, i32 w, i32 h,
                                     void (*paint)(u8* staging_base, i32 ax, i32 ay, i32 w,
                                                   i32 h) noexcept) noexcept {
  for (usize i = 0; i < g_atlas_count; ++i) {
    if (g_atlas_map[i].key == key)
      return &g_atlas_map[i];
  }
  if (w <= 0 || h <= 0 || w >= kAtlasW - 4 || h >= kAtlasH - 4)
    return nullptr;
  if (g_atlas_count >= g_atlas_map.size()) {
    g_atlas_count = 0;
    g_atlas_cx = 1;
    g_atlas_cy = 1;
    g_atlas_row_h = 0;
  }
  if (g_atlas_cx + w + 1 >= kAtlasW) {
    g_atlas_cx = 1;
    g_atlas_cy += g_atlas_row_h + 1;
    g_atlas_row_h = 0;
  }
  if (g_atlas_cy + h + 1 >= kAtlasH) {
    g_atlas_count = 0;
    g_atlas_cx = 1;
    g_atlas_cy = 1;
    g_atlas_row_h = 0;
  }
  const i32 ax = g_atlas_cx;
  const i32 ay = g_atlas_cy;
  g_atlas_cx += w + 1;
  if (h > g_atlas_row_h)
    g_atlas_row_h = h;

  paint(g_data_mem.data() + g_off_staging, ax, ay, w, h);
  if (ay < g_dirty_y0) g_dirty_y0 = ay;
  if (ay + h > g_dirty_y1) g_dirty_y1 = ay + h;

  AtlasEntry& e = g_atlas_map[g_atlas_count++];
  e = AtlasEntry{key, ax, ay, w, h};
  return &e;
}

const AtlasEntry* get_or_paint_shape_arg(
    u32 key, i32 w, i32 h,
    void (*paint)(u8* staging_base, i32 ax, i32 ay, i32 w, i32 h, const void* arg) noexcept,
    const void* arg) noexcept {
  for (usize i = 0; i < g_atlas_count; ++i) {
    if (g_atlas_map[i].key == key)
      return &g_atlas_map[i];
  }
  if (w <= 0 || h <= 0 || w >= kAtlasW - 4 || h >= kAtlasH - 4)
    return nullptr;
  if (g_atlas_count >= g_atlas_map.size()) {
    g_atlas_count = 0;
    g_atlas_cx = 1;
    g_atlas_cy = 1;
    g_atlas_row_h = 0;
  }
  if (g_atlas_cx + w + 1 >= kAtlasW) {
    g_atlas_cx = 1;
    g_atlas_cy += g_atlas_row_h + 1;
    g_atlas_row_h = 0;
  }
  if (g_atlas_cy + h + 1 >= kAtlasH) {
    g_atlas_count = 0;
    g_atlas_cx = 1;
    g_atlas_cy = 1;
    g_atlas_row_h = 0;
  }
  const i32 ax = g_atlas_cx;
  const i32 ay = g_atlas_cy;
  g_atlas_cx += w + 1;
  if (h > g_atlas_row_h)
    g_atlas_row_h = h;

  paint(g_data_mem.data() + g_off_staging, ax, ay, w, h, arg);
  if (ay < g_dirty_y0) g_dirty_y0 = ay;
  if (ay + h > g_dirty_y1) g_dirty_y1 = ay + h;

  AtlasEntry& e = g_atlas_map[g_atlas_count++];
  e = AtlasEntry{key, ax, ay, w, h};
  return &e;
}

void push_ctrl_image(int dev, f32 x, f32 y, f32 w, f32 h, const f32 st[4], GpuColor col) noexcept {
  if (dev < 0 || dev > 2 || !g_ctrl_ok[dev] || w <= 0.0f || h <= 0.0f || g_n_quads >= kMaxQuads)
    return;
  Quad& q = g_quads[g_n_quads++];
  q = {};
  q.x = x;
  q.y = y;
  q.w = w;
  q.h = h;
  q.u0 = st[0];
  q.v0 = st[1];
  q.u1 = st[2];
  q.v1 = st[3];
  for (int i = 0; i < 4; ++i)
    q.c[i] = col;
  q.textured = true;
  q.tex_slot = static_cast<u8>(2 + dev);
}

void push_atlas_entry(const AtlasEntry* ae, f32 x, f32 y, f32 w, f32 h, GpuColor c) noexcept {
  if (!ae || g_n_quads >= kMaxQuads)
    return;
  Quad& q = g_quads[g_n_quads++];
  q = {};
  q.x = x;
  q.y = y;
  q.w = w;
  q.h = h;
  for (int i = 0; i < 4; ++i)
    q.c[i] = c;
  q.u0 = static_cast<f32>(ae->x) / static_cast<f32>(kAtlasW);
  q.v0 = static_cast<f32>(ae->y) / static_cast<f32>(kAtlasH);
  q.u1 = static_cast<f32>(ae->x + ae->w) / static_cast<f32>(kAtlasW);
  q.v1 = static_cast<f32>(ae->y + ae->h) / static_cast<f32>(kAtlasH);
  q.textured = true;
}

// SDF rounded checkbox matching master nativeui.c: radius = 0.24*s, filled gold with dark tick when on.
void paint_check_off(u8* base, i32 ax, i32 ay, i32 w, i32 h) noexcept {
  const f32 s = static_cast<f32>(w);
  const f32 half = s * 0.5f;
  const f32 rad = s * 0.24f;
  const f32 stroke = s * 0.11f;
  const f32 box = half - 1.5f;
  for (i32 y = 0; y < h; ++y) {
    u8* row = base + static_cast<usize>(ay + y) * kAtlasStride + static_cast<usize>(ax) * 2u;
    for (i32 x = 0; x < w; ++x) {
      const f32 px = static_cast<f32>(x) + 0.5f - half;
      const f32 py = static_cast<f32>(y) + 0.5f - half;
      const f32 qx = (px < 0 ? -px : px) - (box - rad);
      const f32 qy = (py < 0 ? -py : py) - (box - rad);
      const f32 ox = qx > 0 ? qx : 0.0f;
      const f32 oy = qy > 0 ? qy : 0.0f;
      const f32 sd = fast_sqrt(ox * ox + oy * oy) + (qx > qy ? (qx < 0 ? qx : 0.0f) : (qy < 0 ? qy : 0.0f)) - rad;
      const f32 ring = (sd < 0 ? -sd : sd) - stroke * 0.5f;
      const f32 cov = clampf(0.5f - ring, 0.0f, 1.0f);
      row[static_cast<usize>(x) * 2u + 0u] = 255u;
      row[static_cast<usize>(x) * 2u + 1u] = static_cast<u8>(cov * 255.0f + 0.5f);
    }
  }
}

void paint_check_on(u8* base, i32 ax, i32 ay, i32 w, i32 h) noexcept {
  const f32 s = static_cast<f32>(w);
  const f32 half = s * 0.5f;
  const f32 rad = s * 0.24f;
  const f32 box = half - 1.5f;
  const f32 tick_r = s * 0.095f;
  for (i32 y = 0; y < h; ++y) {
    u8* row = base + static_cast<usize>(ay + y) * kAtlasStride + static_cast<usize>(ax) * 2u;
    for (i32 x = 0; x < w; ++x) {
      const f32 fx = static_cast<f32>(x) + 0.5f;
      const f32 fy = static_cast<f32>(y) + 0.5f;
      const f32 px = fx - half;
      const f32 py = fy - half;
      const f32 qx = (px < 0 ? -px : px) - (box - rad);
      const f32 qy = (py < 0 ? -py : py) - (box - rad);
      const f32 ox = qx > 0 ? qx : 0.0f;
      const f32 oy = qy > 0 ? qy : 0.0f;
      const f32 sd = fast_sqrt(ox * ox + oy * oy) + (qx > qy ? (qx < 0 ? qx : 0.0f) : (qy < 0 ? qy : 0.0f)) - rad;
      const f32 box_a = clampf(0.5f - sd, 0.0f, 1.0f);
      // Dark checkmark tick carved inside the gold box (luminance 0 where tick sits).
      const f32 d1 = dist_seg(fx, fy, s * 0.24f, s * 0.52f, s * 0.43f, s * 0.72f);
      const f32 d2 = dist_seg(fx, fy, s * 0.43f, s * 0.72f, s * 0.76f, s * 0.30f);
      const f32 dt = d1 < d2 ? d1 : d2;
      const f32 tick = clampf(0.5f - (dt - tick_r), 0.0f, 1.0f);
      const u8 lum = static_cast<u8>((1.0f - tick * 0.92f) * 255.0f + 0.5f);
      row[static_cast<usize>(x) * 2u + 0u] = lum;
      row[static_cast<usize>(x) * 2u + 1u] = static_cast<u8>(box_a * 255.0f + 0.5f);
    }
  }
}

void paint_chevron_r(u8* base, i32 ax, i32 ay, i32 w, i32 h) noexcept {
  const f32 fw = static_cast<f32>(w), fh = static_cast<f32>(h);
  const f32 thick = fh * 0.09f;
  for (i32 y = 0; y < h; ++y) {
    u8* row = base + static_cast<usize>(ay + y) * kAtlasStride + static_cast<usize>(ax) * 2u;
    for (i32 x = 0; x < w; ++x) {
      const f32 fx = static_cast<f32>(x) + 0.5f;
      const f32 fy = static_cast<f32>(y) + 0.5f;
      const f32 d1 = dist_seg(fx, fy, fw * 0.28f, fh * 0.20f, fw * 0.72f, fh * 0.50f);
      const f32 d2 = dist_seg(fx, fy, fw * 0.72f, fh * 0.50f, fw * 0.28f, fh * 0.80f);
      const f32 d = d1 < d2 ? d1 : d2;
      const f32 cov = clampf(0.5f - (d - thick), 0.0f, 1.0f);
      row[static_cast<usize>(x) * 2u + 0u] = 255u;
      row[static_cast<usize>(x) * 2u + 1u] = static_cast<u8>(cov * 255.0f + 0.5f);
    }
  }
}

void paint_chevron_l(u8* base, i32 ax, i32 ay, i32 w, i32 h) noexcept {
  const f32 fw = static_cast<f32>(w), fh = static_cast<f32>(h);
  const f32 thick = fh * 0.09f;
  for (i32 y = 0; y < h; ++y) {
    u8* row = base + static_cast<usize>(ay + y) * kAtlasStride + static_cast<usize>(ax) * 2u;
    for (i32 x = 0; x < w; ++x) {
      const f32 fx = static_cast<f32>(x) + 0.5f;
      const f32 fy = static_cast<f32>(y) + 0.5f;
      const f32 d1 = dist_seg(fx, fy, fw * 0.72f, fh * 0.20f, fw * 0.28f, fh * 0.50f);
      const f32 d2 = dist_seg(fx, fy, fw * 0.28f, fh * 0.50f, fw * 0.72f, fh * 0.80f);
      const f32 d = d1 < d2 ? d1 : d2;
      const f32 cov = clampf(0.5f - (d - thick), 0.0f, 1.0f);
      row[static_cast<usize>(x) * 2u + 0u] = 255u;
      row[static_cast<usize>(x) * 2u + 1u] = static_cast<u8>(cov * 255.0f + 0.5f);
    }
  }
}

void paint_disc(u8* base, i32 ax, i32 ay, i32 w, i32 h) noexcept {
  const f32 r = static_cast<f32>(w) * 0.5f;
  for (i32 y = 0; y < h; ++y) {
    u8* row = base + static_cast<usize>(ay + y) * kAtlasStride + static_cast<usize>(ax) * 2u;
    for (i32 x = 0; x < w; ++x) {
      const f32 dx = static_cast<f32>(x) + 0.5f - r;
      const f32 dy = static_cast<f32>(y) + 0.5f - r;
      const f32 d = fast_sqrt(dx * dx + dy * dy) - (r - 1.0f);
      const f32 cov = clampf(0.5f - d, 0.0f, 1.0f);
      row[static_cast<usize>(x) * 2u + 0u] = 255u;
      row[static_cast<usize>(x) * 2u + 1u] = static_cast<u8>(cov * 255.0f + 0.5f);
    }
  }
}

void draw_checkbox(f32 x, f32 y, f32 sz, bool on, u32 rgb, f32 alpha) noexcept {
  const i32 s = static_cast<i32>(sz + 0.5f);
  if (s < 6)
    return;
  const u32 key = (on ? 0xF1010000u : 0xF1020000u) | static_cast<u32>(s);
  const auto* ae = get_or_paint_shape(key, s, s, on ? paint_check_on : paint_check_off);
  const GpuColor col = on ? rgb_to_gpu(kCheckOnRgb, 0.96f * alpha) : rgb_to_gpu(rgb, 0.72f * alpha);
  push_atlas_entry(ae, x, y, sz, sz, col);
}

void draw_chevron(f32 x, f32 y, f32 h, bool right, GpuColor col) noexcept {
  const i32 ih = static_cast<i32>(h + 0.5f);
  const i32 iw = static_cast<i32>(h * 0.65f + 0.5f);
  if (ih < 6 || iw < 4)
    return;
  const u32 key = (right ? 0xF1030000u : 0xF1040000u) | static_cast<u32>(ih);
  const auto* ae = get_or_paint_shape(key, iw, ih, right ? paint_chevron_r : paint_chevron_l);
  push_atlas_entry(ae, x, y, static_cast<f32>(iw), h, col);
}

void draw_disc(f32 cx, f32 cy, f32 radius, GpuColor col) noexcept {
  const i32 d = static_cast<i32>(radius * 2.0f + 2.0f);
  if (d < 4)
    return;
  const u32 key = 0xF1050000u | static_cast<u32>(d);
  const auto* ae = get_or_paint_shape(key, d, d, paint_disc);
  push_atlas_entry(ae, cx - static_cast<f32>(d) * 0.5f, cy - static_cast<f32>(d) * 0.5f,
                   static_cast<f32>(d), static_cast<f32>(d), col);
}

const AtlasEntry* get_atlas_glyph(const RasterGlyph& rg) noexcept {
  for (usize i = 0; i < g_atlas_count; ++i) {
    if (g_atlas_map[i].key == rg.key)
      return &g_atlas_map[i];
  }
  if (!rg.bitmap || rg.w <= 0 || rg.h <= 0)
    return nullptr;

  const i32 pw = rg.w + 2;
  const i32 ph = rg.h + 2;
  if (g_atlas_count >= g_atlas_map.size()) {
    g_atlas_count = 0;
    g_atlas_cx = 1;
    g_atlas_cy = 1;
    g_atlas_row_h = 0;
  }
  if (g_atlas_cx + pw + 1 >= kAtlasW) {
    g_atlas_cx = 1;
    g_atlas_cy += g_atlas_row_h + 1;
    g_atlas_row_h = 0;
  }
  if (g_atlas_cy + ph + 1 >= kAtlasH) {
    g_atlas_count = 0;
    g_atlas_cx = 1;
    g_atlas_cy = 1;
    g_atlas_row_h = 0;
  }

  const i32 ax = g_atlas_cx;
  const i32 ay = g_atlas_cy;
  g_atlas_cx += pw + 1;
  if (ph > g_atlas_row_h)
    g_atlas_row_h = ph;

  // Bake glyph + 1px dark drop shadow into RG8 staging buffer (R = luminance, G = alpha).
  u8* staging = g_data_mem.data() + g_off_staging;
  for (i32 y = 0; y < ph; ++y) {
    u8* row = staging + static_cast<usize>(ay + y) * kAtlasStride + static_cast<usize>(ax) * 2u;
    for (i32 x = 0; x < pw; ++x) {
      const u8 fg = (x < rg.w && y < rg.h)
                        ? rg.bitmap[static_cast<usize>(y) * static_cast<usize>(rg.w) +
                                    static_cast<usize>(x)]
                        : 0u;
      const u8 sh = (x >= 1 && y >= 1 && (x - 1) < rg.w && (y - 1) < rg.h)
                        ? static_cast<u8>(
                              (rg.bitmap[static_cast<usize>(y - 1) * static_cast<usize>(rg.w) +
                                         static_cast<usize>(x - 1)] *
                               190u) /
                              255u)
                        : 0u;
      const u32 out_a = fg + ((sh * (255u - fg)) / 255u);
      const u8 lum = out_a > 0 ? static_cast<u8>((fg * 255u) / out_a) : 0u;
      row[static_cast<usize>(x) * 2u + 0u] = lum;
      row[static_cast<usize>(x) * 2u + 1u] = static_cast<u8>(out_a > 255u ? 255u : out_a);
    }
  }
  if (ay < g_dirty_y0) g_dirty_y0 = ay;
  if (ay + ph > g_dirty_y1) g_dirty_y1 = ay + ph;

  AtlasEntry& e = g_atlas_map[g_atlas_count++];
  e = AtlasEntry{rg.key, ax, ay, pw, ph};
  return &e;
}

f32 measure_text(std::string_view text, FontFace face, i32 px_h) noexcept {
  f32 w = 0.0f;
  u32 prev = 0;
  for (char ch : text) {
    const u32 cp = static_cast<u8>(ch);
    if (prev != 0)
      w += static_cast<f32>(game_font_kern(face, prev, cp, px_h));
    const auto* rg = game_font_glyph(face, cp, px_h);
    if (rg)
      w += static_cast<f32>(rg->advance);
    prev = cp;
  }
  return w;
}

void push_text_scaled(f32 x, f32 y, std::string_view text, FontFace face, i32 px_h, GpuColor c,
                      f32 scale_about_start = 1.0f) noexcept {
  const i32 asc = game_font_ascent(face, px_h);
  const f32 mid_y = y + static_cast<f32>(px_h) * 0.5f;
  f32 cx = 0.0f;
  u32 prev = 0;
  for (char ch : text) {
    const u32 cp = static_cast<u8>(ch);
    if (prev != 0)
      cx += static_cast<f32>(game_font_kern(face, prev, cp, px_h));
    const auto* rg = game_font_glyph(face, cp, px_h);
    if (!rg) {
      prev = cp;
      continue;
    }
    if (const auto* ae = get_atlas_glyph(*rg); ae && g_n_quads < kMaxQuads) {
      Quad& q = g_quads[g_n_quads++];
      q = {};
      const f32 gx = cx + static_cast<f32>(rg->xoff);
      const f32 gy = static_cast<f32>(asc + rg->yoff) - static_cast<f32>(px_h) * 0.5f;
      q.x = x + gx * scale_about_start;
      q.y = mid_y + gy * scale_about_start;
      q.w = static_cast<f32>(ae->w) * scale_about_start;
      q.h = static_cast<f32>(ae->h) * scale_about_start;
      for (int i = 0; i < 4; ++i)
        q.c[i] = c;
      q.u0 = static_cast<f32>(ae->x) / static_cast<f32>(kAtlasW);
      q.v0 = static_cast<f32>(ae->y) / static_cast<f32>(kAtlasH);
      q.u1 = static_cast<f32>(ae->x + ae->w) / static_cast<f32>(kAtlasW);
      q.v1 = static_cast<f32>(ae->y + ae->h) / static_cast<f32>(kAtlasH);
      q.textured = true;
    }
    cx += static_cast<f32>(rg->advance);
    prev = cp;
  }
}

void push_text(f32 x, f32 y, std::string_view text, FontFace face, i32 px_h, GpuColor c) noexcept {
  push_text_scaled(x, y, text, face, px_h, c, 1.0f);
}

f32 draw_or_measure_glyph(u32 cp, f32 x, f32 y, i32 px_h, GpuColor c, bool draw) noexcept {
  const i32 gem = static_cast<i32>(static_cast<f32>(px_h) * 1.15f + 0.5f);
  const auto* rg = game_font_glyph(FontFace::Glyphs, cp, gem);
  if (!rg || rg->w <= 0)
    return 0.0f;
  if (draw) {
    if (const auto* ae = get_atlas_glyph(*rg); ae && g_n_quads < kMaxQuads) {
      Quad& q = g_quads[g_n_quads++];
      q = {};
      q.x = x;
      q.y = y + (static_cast<f32>(px_h) - static_cast<f32>(ae->h)) * 0.5f;
      q.w = static_cast<f32>(ae->w);
      q.h = static_cast<f32>(ae->h);
      for (int i = 0; i < 4; ++i)
        q.c[i] = c;
      q.u0 = static_cast<f32>(ae->x) / static_cast<f32>(kAtlasW);
      q.v0 = static_cast<f32>(ae->y) / static_cast<f32>(kAtlasH);
      q.u1 = static_cast<f32>(ae->x + ae->w) / static_cast<f32>(kAtlasW);
      q.v1 = static_cast<f32>(ae->y + ae->h) / static_cast<f32>(kAtlasH);
      q.textured = true;
    }
  }
  return static_cast<f32>(rg->w) + 2.0f;
}

struct ButtonWord {
  std::string_view word;
  u32 glyph1;
  u32 glyph2;
};

constexpr std::array<ButtonWord, 29> kButtonWords = {{
    {"L/R", glyph::kBtnL, glyph::kBtnR},
    {"ZL/ZR", glyph::kBtnZL, glyph::kBtnZR},
    {"d-left/right", glyph::kDpadLeftRight, 0},
    {"d-l/r", glyph::kDpadLeftRight, 0},
    {"d-up/down", glyph::kDpadUpDown, 0},
    {"d-u/d", glyph::kDpadUpDown, 0},
    {"d-left", glyph::kDpadLeft, 0},
    {"d-right", glyph::kDpadRight, 0},
    {"d-up", glyph::kDpadUp, 0},
    {"d-down", glyph::kDpadDown, 0},
    {"d-pad", glyph::kDpad, 0},
    {"L3", glyph::kLStickPress, 0},
    {"R3", glyph::kRStickPress, 0},
    {"ZL", glyph::kBtnZL, 0},
    {"ZR", glyph::kBtnZR, 0},
    {"L", glyph::kBtnL, 0},
    {"R", glyph::kBtnR, 0},
    {"A", glyph::kBtnA, 0},
    {"B", glyph::kBtnB, 0},
    {"X", glyph::kBtnX, 0},
    {"Y", glyph::kBtnY, 0},
    {"plus", glyph::kPlus, 0},
    {"minus", glyph::kMinus, 0},
    {"rs-down", glyph::kRStickDown, 0},
    {"ls-down", glyph::kLStickDown, 0},
    {"rs-up", glyph::kRStick, 0},
    {"rs-left", glyph::kRStick, 0},
    {"rs-right", glyph::kRStick, 0},
    {"ls-up", glyph::kLStick, 0},
}};

// Draws or measures text where Switch button tokens (e.g. "L:", "R + rs-down", "d-left/right")
// are rendered as authentic External button glyphs, matching master nativeui.c.
f32 draw_or_measure_rich_text(f32 x, f32 y, std::string_view text, FontFace face, i32 px_h,
                              GpuColor text_col, GpuColor btn_col, bool draw) noexcept {
  f32 cx = x;
  usize pos = 0;
  const f32 sp_w = measure_text(" ", face, px_h);
  while (pos < text.size()) {
    if (text[pos] == ' ') {
      cx += sp_w;
      ++pos;
      continue;
    }
    const usize start = pos;
    while (pos < text.size() && text[pos] != ' ')
      ++pos;
    std::string_view tok = sv_slice(text, start, pos - start);

    // Strip leading '(' and trailing punctuation (':', ',', ')', '.').
    std::string_view pre{};
    std::string_view post{};
    if (!tok.empty() && tok.front() == '(') {
      pre = sv_slice(tok, 0, 1);
      tok.remove_prefix(1);
    }
    while (!tok.empty() &&
           (tok.back() == ':' || tok.back() == ',' || tok.back() == ')' || tok.back() == '.')) {
      post = sv_slice(text, start + pre.size() + tok.size() - 1,
                      pos - (start + pre.size() + tok.size() - 1));
      tok.remove_suffix(1);
    }

    u32 g1 = 0, g2 = 0;
    for (const auto& bw : kButtonWords) {
      if (tok == bw.word) {
        g1 = bw.glyph1;
        g2 = bw.glyph2;
        break;
      }
    }

    if (g1 != 0) {
      const f32 w1 = draw_or_measure_glyph(g1, cx, y, px_h, btn_col, false);
      if (w1 > 0.0f) {
        if (!pre.empty()) {
          if (draw) push_text(cx, y, pre, face, px_h, text_col);
          cx += measure_text(pre, face, px_h);
        }
        cx += draw_or_measure_glyph(g1, cx, y, px_h, btn_col, draw);
        if (g2 != 0) {
          cx += draw_or_measure_glyph(g2, cx, y, px_h, btn_col, draw);
        }
        if (!post.empty()) {
          if (draw) push_text(cx, y, post, face, px_h, text_col);
          cx += measure_text(post, face, px_h);
        }
        continue;
      }
    }

    const std::string_view full = sv_slice(text, start, pos - start);
    if (draw)
      push_text(cx, y, full, face, px_h, text_col);
    cx += measure_text(full, face, px_h);
  }
  return cx - x;
}

f32 draw_or_measure_bind_glyphs(f32 x, f32 y, u32 bind, i32 px_h, GpuColor dim_col,
                                GpuColor bright_col, bool draw) noexcept {
  const int n = app::bind_length(bind);
  if (n == 0) {
    if (draw)
      push_text(x, y, "unbound", FontFace::Regular, px_h, dim_col);
    return measure_text("unbound", FontFace::Regular, px_h);
  }
  f32 cx = x;
  const f32 gap = static_cast<f32>(px_h) * 0.25f;
  for (int b = 0; b < n; ++b) {
    if (b > 0) {
      cx += gap;
      if (draw)
        push_text(cx, y, "+", FontFace::Regular, px_h, dim_col);
      cx += measure_text("+", FontFace::Regular, px_h) + gap;
    }
    const int bi = app::bind_button(bind, b);
    const u32 cp = button_index_to_glyph(bi);
    const f32 gw = cp != 0 ? draw_or_measure_glyph(cp, cx, y, px_h, bright_col, false) : 0.0f;
    if (gw > 0.0f) {
      cx += draw_or_measure_glyph(cp, cx, y, px_h, bright_col, draw);
    } else {
      const std::string_view bname = app::button_name(bi);
      if (draw)
        push_text(cx, y, bname, FontFace::Regular, px_h, bright_col);
      cx += measure_text(bname, FontFace::Regular, px_h);
    }
  }
  return cx - x;
}

f32 draw_or_measure_controls(f32 x, f32 y, i32 px_h, const TextPanel& panel, bool draw) noexcept {
  struct Ctrl {
    std::string_view what;
    u32 bind;
  };
  const Ctrl ctrls[3] = {
      {"select", panel.bind_select},
      {"return", panel.bind_return},
      {"close", panel.bind_menu},
  };
  const GpuColor dim_col = rgb_to_gpu(kDimRgb, 1.0f);
  const GpuColor bright_col = rgb_to_gpu(kNormalRgb, 1.0f);
  const f32 gap = static_cast<f32>(px_h) * 0.30f;
  f32 cx = x;
  for (int i = 0; i < 3; ++i) {
    if (i > 0)
      cx += static_cast<f32>(px_h) * 1.25f;
    if (draw)
      push_text(cx, y, ctrls[i].what, FontFace::Regular, px_h, dim_col);
    cx += measure_text(ctrls[i].what, FontFace::Regular, px_h) + gap;
    cx += draw_or_measure_bind_glyphs(cx, y, ctrls[i].bind, px_h, dim_col, bright_col, draw);
  }
  return cx - x;
}

// --- Master nativeui.c scale, cursor animation & transition state -------------------------------

f32 compute_fp_px(i32 scale_units, i32 legacy_scale, i32 tex_h) noexcept {
  i32 sc = scale_units;
  if (sc <= 0) {
    // Master nvn.c auto_scale: clamp(height / 360, 1, 3) * 16
    i32 s = tex_h / 360;
    if (s < 1) s = 1;
    if (s > 3) s = 3;
    sc = s * 16;
  } else if (sc <= 3) {
    sc = sc * 16;
  }
  if (sc < 16) sc = (legacy_scale > 0 ? legacy_scale : 2) * 16;
  return static_cast<f32>(sc) / 16.0f;
}

f32 ticks_to_ms(u64 dt) noexcept {
  const u64 freq = platform::tick_frequency();
  return freq > 0 ? static_cast<f32>(dt) * 1000.0f / static_cast<f32>(freq) : 0.0f;
}

struct CursorAnim {
  bool on = false;
  i32 item_id = -1;
  f32 x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
  u64 since = 0;
};

struct BoxTransition {
  bool active = false;
  u16 last_page = 0xFFFFu;
  f32 from_w = 0.0f, from_h = 0.0f;
  f32 cur_w = 0.0f, cur_h = 0.0f;
  i8 slide_dir = 0;
  u64 since = 0;
};

constinit CursorAnim g_cursor_now{};
constinit CursorAnim g_cursor_was{};
constinit u64 g_cursor_seen = 0;
constinit BoxTransition g_box_trans{};

// Master PaOptionBtnL_00 cursor: crisp white outline + blue-white outer halo + breathing loop.
void draw_cursor_frame(f32 x0, f32 y0, f32 x1, f32 y1, f32 fp_px, f32 thin, f32 glow_thin,
                       f32 alpha, f32 glow) noexcept {
  if (alpha <= 0.005f || x1 <= x0 || y1 <= y0)
    return;
  const f32 line = 1.6f * fp_px * (1.0f - thin);
  const f32 half = line * 0.5f;
  const f32 ox0 = x0 - half, oy0 = y0 - half, ox1 = x1 + half, oy1 = y1 + half;

  // Soft blue-white halo (master OptionBtnThinCursorGlow_00: RGB {0.80, 0.87, 1.0}, 3.5*fp_px).
  const f32 gpx = 3.5f * fp_px * (1.0f - glow_thin);
  if (glow > 0.01f && gpx > 0.5f) {
    const GpuColor gcol{0.80f, 0.87f, 1.0f, 0.16f * glow * alpha};
    const GpuColor gzero{0.80f, 0.87f, 1.0f, 0.0f};
    // Subtle inner tint + 4-sided outer halo gradients.
    push_rect(ox0, oy0, ox1 - ox0, oy1 - oy0, GpuColor{0.80f, 0.87f, 1.0f, 0.09f * glow * alpha});
    const GpuColor top_c[4] = {gzero, gzero, gcol, gcol};
    const GpuColor bot_c[4] = {gcol, gcol, gzero, gzero};
    const GpuColor left_c[4] = {gzero, gcol, gzero, gcol};
    const GpuColor right_c[4] = {gcol, gzero, gcol, gzero};
    push_rect_corners(ox0, oy0 - gpx, ox1 - ox0, gpx, top_c);
    push_rect_corners(ox0, oy1, ox1 - ox0, gpx, bot_c);
    push_rect_corners(ox0 - gpx, oy0, gpx, oy1 - oy0, left_c);
    push_rect_corners(ox1, oy0, gpx, oy1 - oy0, right_c);
  }

  // Crisp 1.6fp white outline frame (master OptionBtnThinCursorLine_00).
  if (line >= 0.5f) {
    const GpuColor lcol{1.0f, 1.0f, 1.0f, 0.94f * alpha};
    push_rect(ox0, oy0, ox1 - ox0, line, lcol);
    push_rect(ox0, oy1 - line, ox1 - ox0, line, lcol);
    push_rect(ox0, oy0 + line, line, (oy1 - oy0) - line * 2.0f, lcol);
    push_rect(ox1 - line, oy0 + line, line, (oy1 - oy0) - line * 2.0f, lcol);
  }
}

// Master SystemLine_00 ornament: full-width tapered rule with curls at both ends.
void draw_ornament_line(f32 x0, f32 x1, f32 cy, f32 fp_px, f32 alpha) noexcept {
  const f32 w = x1 - x0;
  if (w <= 4.0f)
    return;
  const f32 h = 1.25f * fp_px;
  draw_faded_strip(x0, x1, cy - h * 0.5f, h, 0.06f, 0.06f, kDimRgb, 0.85f * alpha);
  // Subtle curl tips at both ends.
  const f32 curl = 2.6f * fp_px;
  draw_disc(x0 + curl * 0.6f, cy, curl * 0.42f, rgb_to_gpu(kDimRgb, 0.72f * alpha));
  draw_disc(x1 - curl * 0.6f, cy, curl * 0.42f, rgb_to_gpu(kDimRgb, 0.72f * alpha));
}

// Master ScrollBarBase_00 + ScrollBar_00 (gold gradient thumb inside dark track).
void draw_scrollbar(f32 x, f32 y, f32 track_h, i32 top, i32 visible, i32 total, f32 fp_px,
                    f32 alpha) noexcept {
  if (track_h <= 4.0f)
    return;
  const f32 track_w = 4.5f * fp_px;
  const f32 thumb_w = track_w * 0.55f;
  const f32 thumb_x = x + (track_w - thumb_w) * 0.5f;
  push_rect(x, y, track_w, track_h, rgb_to_gpu(kFaintRgb, 0.70f * alpha));

  f32 frac_h = 1.0f;
  f32 frac_y = 0.0f;
  if (total > visible && visible > 0) {
    frac_h = static_cast<f32>(visible) / static_cast<f32>(total);
    frac_y = static_cast<f32>(top) / static_cast<f32>(total);
  }
  const f32 pad = fp_px;
  const f32 inner_h = track_h - pad * 2.0f;
  const f32 min_thumb = 6.0f * fp_px;
  f32 thumb_h = inner_h * frac_h;
  if (thumb_h < min_thumb) thumb_h = min_thumb;
  if (thumb_h > inner_h) thumb_h = inner_h;
  const f32 denom = (1.0f - frac_h) > 0.0001f ? (1.0f - frac_h) : 1.0f;
  const f32 thumb_y = y + pad + (inner_h - thumb_h) * clampf(frac_y / denom, 0.0f, 1.0f);
  // Master gold gradient: {0.62, 0.48, 0.22} -> {1.0, 0.93, 0.70}.
  const GpuColor g_top{1.0f, 0.93f, 0.70f, 0.92f * alpha};
  const GpuColor g_bot{0.62f, 0.48f, 0.22f, 0.92f * alpha};
  const GpuColor tc[4] = {g_top, g_top, g_bot, g_bot};
  push_rect_corners(thumb_x, thumb_y, thumb_w, thumb_h, tc);
}

// Wraps hint text into up to 4 lines of width <= max_w, returning line count.
int wrap_and_draw_hint(f32 x, f32 y, f32 max_w, f32 line_h, std::string_view text, i32 px_h,
                       f32 alpha, bool draw) noexcept {
  if (text.empty())
    return 0;
  const GpuColor dim_col = rgb_to_gpu(kDimRgb, alpha);
  const GpuColor btn_col = rgb_to_gpu(kNormalRgb, alpha);
  int lines = 0;
  usize pos = 0;
  while (pos < text.size() && lines < 4) {
    while (pos < text.size() && text[pos] == ' ')
      ++pos;
    if (pos >= text.size())
      break;
    usize end = pos;
    usize last_good = pos;
    while (end < text.size()) {
      usize next = end;
      while (next < text.size() && text[next] != ' ')
        ++next;
      const std::string_view cand = sv_slice(text, pos, next - pos);
      const f32 cw = draw_or_measure_rich_text(0.0f, 0.0f, cand, FontFace::Regular, px_h, dim_col,
                                               btn_col, false);
      if (cw > max_w && last_good > pos)
        break;
      last_good = next;
      end = next;
      while (end < text.size() && text[end] == ' ')
        ++end;
    }
    if (last_good == pos) {
      while (last_good < text.size() && text[last_good] != ' ')
        ++last_good;
    }
    const std::string_view ln = sv_slice(text, pos, last_good - pos);
    if (draw) {
      (void)draw_or_measure_rich_text(x, y + static_cast<f32>(lines) * line_h, ln,
                                      FontFace::Regular, px_h, dim_col, btn_col, true);
    }
    ++lines;
    pos = last_good;
  }
  return lines;
}

void emit_menu_panel_gpu(const TextPanel& panel, i32 tex_w, i32 tex_h) noexcept {
  if (!panel.visible || panel.cols == 0 || panel.rows == 0) {
    g_box_trans.last_page = 0xFFFFu;
    return;
  }

  const f32 fp_px = compute_fp_px(panel.scale_units, panel.scale, tex_h);
  const i32 title_px = static_cast<i32>(11.0f * fp_px + 0.5f);
  const i32 item_px = static_cast<i32>(9.0f * fp_px + 0.5f);
  const i32 heading_px = static_cast<i32>(8.0f * fp_px + 0.5f);
  const i32 line_px = static_cast<i32>(8.5f * fp_px + 0.5f);

  const f32 title_row_h = 15.0f * fp_px;
  const f32 title_gap_h = 11.0f * fp_px;
  const f32 item_row_h = 13.0f * fp_px;
  const f32 heading_row_h = 13.0f * fp_px;
  const f32 line_row_h = 11.0f * fp_px;
  const f32 gap_row_h = 7.0f * fp_px;
  const f32 hint_row_h = 11.0f * fp_px;
  const f32 guide_row_h = 12.0f * fp_px;

  const f32 box_pad_x = 14.0f * fp_px;
  const f32 box_pad_y = 12.0f * fp_px;
  const f32 scroll_gutter = 10.0f * fp_px;
  const f32 indent_step = 10.0f * fp_px;
  const f32 check_size = 8.2f * fp_px;
  const f32 check_shift = panel.has_any_check ? (check_size + 5.0f * fp_px) : 0.0f;
  const f32 select_over = 4.5f * fp_px;

  bool any_icon = false;
  for (usize r = 2; r < panel.rows && r < kPanelRows; ++r) {
    if (panel.row_meta[r].icon != GamePic::None || panel.row_meta[r].gfx_icon != 0) {
      any_icon = true;
      break;
    }
  }
  const f32 icon_col_w = any_icon ? (12.5f * fp_px) : 0.0f;

  // Compute stable content width from widest_label, widest_value, crumb, and controls.
  f32 label_col_w = 130.0f * fp_px;
  const std::string_view wlbl(panel.widest_label.data());
  if (!wlbl.empty()) {
    const f32 w = measure_text(wlbl, FontFace::Bold, item_px) + check_shift + icon_col_w +
                  indent_step * 2.0f;
    if (w > label_col_w) label_col_w = w;
  }
  f32 val_col_w = 0.0f;
  const std::string_view wval(panel.widest_value.data());
  if (!wval.empty()) {
    val_col_w = measure_text(wval, FontFace::Bold, item_px) + 22.0f * fp_px;
  }
  for (usize r = 2; r < panel.rows && r < kPanelRows; ++r) {
    const auto& rm = panel.row_meta[r];
    if (rm.label[0] == '\0')
      continue;
    const f32 lw = measure_text(rm.label.data(), FontFace::Bold, item_px) + check_shift +
                   icon_col_w + static_cast<f32>(rm.indent) * indent_step;
    if (lw > label_col_w) label_col_w = lw;
    if (rm.value[0] != '\0') {
      const f32 vw = measure_text(rm.value.data(), FontFace::Bold, item_px) + 22.0f * fp_px;
      if (vw > val_col_w) val_col_w = vw;
    }
  }

  f32 inner_w = scroll_gutter + label_col_w + (val_col_w > 0.0f ? (14.0f * fp_px + val_col_w) : 14.0f * fp_px);
  const std::string_view crumb(panel.crumb.data());
  if (!crumb.empty()) {
    const f32 cw = measure_text(crumb, FontFace::Bold, title_px) + 12.0f * fp_px;
    if (cw > inner_w && cw <= static_cast<f32>(tex_w) * 0.55f)
      inner_w = cw;
  }
  if (panel.show_controls) {
    const f32 ctrl_w = draw_or_measure_controls(0.0f, 0.0f, line_px, panel, false) + 8.0f * fp_px;
    if (ctrl_w > inner_w)
      inner_w = ctrl_w;
  }
  const f32 max_inner_w = static_cast<f32>(tex_w) * 0.72f;
  if (inner_w > max_inner_w)
    inner_w = max_inner_w;

  // Measure list height from per-kind row heights.
  f32 list_h = 0.0f;
  usize list_rows = 0;
  if (!panel.edit_alone) {
    for (usize r = 2; r < panel.rows && r < kPanelRows; ++r) {
      const auto& rm = panel.row_meta[r];
      if (rm.kind == RowKind::Gap) {
        list_h += gap_row_h;
      } else if (rm.kind == RowKind::Heading) {
        list_h += heading_row_h;
      } else if (rm.kind == RowKind::Line || rm.kind == RowKind::Normal) {
        list_h += line_row_h;
      } else {
        list_h += item_row_h;
      }
      ++list_rows;
    }
  }

  const std::string_view hint(panel.hint.data());
  const std::string_view whint(panel.widest_hint.data());
  int hint_lines = 0;
  if (panel.has_any_hint) {
    const int wl = wrap_and_draw_hint(0.0f, 0.0f, inner_w, hint_row_h,
                                      !whint.empty() ? whint : hint, line_px, 1.0f, false);
    const int cl = wrap_and_draw_hint(0.0f, 0.0f, inner_w, hint_row_h, hint, line_px, 1.0f, false);
    hint_lines = wl > cl ? wl : cl;
    if (hint_lines < 1) hint_lines = 1;
  }
  const f32 hint_h = hint_lines > 0 ? (gap_row_h + static_cast<f32>(hint_lines) * hint_row_h) : 0.0f;
  const f32 ctrl_h = panel.show_controls ? (gap_row_h + guide_row_h) : 0.0f;

  const f32 target_w = inner_w + box_pad_x * 2.0f + select_over;
  const f32 target_h = box_pad_y * 2.0f + title_row_h + title_gap_h + list_h + hint_h + ctrl_h;

  // Master box resize + slide transition (SIZE_MS=180, IN_MS=170, SLIDE_FP=8).
  const u64 now = platform::monotonic_ticks();
  if (g_box_trans.last_page == 0xFFFFu) {
    g_box_trans = BoxTransition{false, panel.page_id, target_w, target_h, target_w, target_h, 0, now};
  } else if (g_box_trans.last_page != panel.page_id) {
    g_box_trans.from_w = g_box_trans.cur_w;
    g_box_trans.from_h = g_box_trans.cur_h;
    g_box_trans.last_page = panel.page_id;
    g_box_trans.slide_dir = panel.nav_dir;
    g_box_trans.since = now;
    g_box_trans.active = true;
    g_cursor_was.on = false;
  }

  f32 draw_w = target_w;
  f32 draw_h = target_h;
  f32 content_alpha = 1.0f;
  f32 slide_x = 0.0f;
  if (g_box_trans.active) {
    const f32 dt_ms = ticks_to_ms(now - g_box_trans.since);
    const f32 ts = ease_out_quint(dt_ms / 180.0f);
    draw_w = g_box_trans.from_w + (target_w - g_box_trans.from_w) * ts;
    draw_h = g_box_trans.from_h + (target_h - g_box_trans.from_h) * ts;
    const f32 ti = ease_out_quint(dt_ms / 170.0f);
    content_alpha = ti;
    slide_x = static_cast<f32>(g_box_trans.slide_dir) * (8.0f * fp_px) * (1.0f - ti);
    if (dt_ms >= 180.0f) {
      g_box_trans.active = false;
      draw_w = target_w;
      draw_h = target_h;
      content_alpha = 1.0f;
      slide_x = 0.0f;
    }
  }
  g_box_trans.cur_w = draw_w;
  g_box_trans.cur_h = draw_h;

  // Master position: (tex_w * 35 / 1000, tex_h * 345 / 1000), clamped to visible screen.
  f32 px = static_cast<f32>(tex_w * 35 / 1000);
  f32 py = static_cast<f32>(tex_h * 345 / 1000);
  if (py + draw_h > static_cast<f32>(tex_h) - 12.0f)
    py = static_cast<f32>(tex_h) - draw_h - 12.0f;
  if (py < 12.0f) py = 12.0f;
  if (px + draw_w > static_cast<f32>(tex_w) - 12.0f)
    px = static_cast<f32>(tex_w) - draw_w - 12.0f;
  if (px < 12.0f) px = 12.0f;

  // 1. Solid hard-edged near-black info box with nonlinear opacity curve 1 - (1 - o)^2.
  const f32 op = clampf(static_cast<f32>(panel.menu_opacity) / 100.0f, 0.0f, 1.0f);
  const f32 box_alpha = 1.0f - (1.0f - op) * (1.0f - op);
  push_rect(px, py, draw_w, draw_h, rgb_to_gpu(kBandDarkRgb, box_alpha));

  // 2. Breadcrumb title with SDF > chevrons + full-width ornament line below.
  const f32 cx0 = px + box_pad_x + slide_x;
  const f32 content_right = px + box_pad_x + inner_w;
  f32 cur_y = py + box_pad_y;
  {
    const std::string_view title_str = !crumb.empty() ? crumb : std::string_view(panel.row_meta[0].label.data());
    f32 tx = cx0;
    const f32 ty = cur_y + (title_row_h - static_cast<f32>(title_px)) * 0.5f;
    usize pos = 0;
    while (pos < title_str.size()) {
      const usize sep = title_str.find(" > ", pos);
      const bool is_last = (sep == std::string_view::npos);
      const std::string_view seg = is_last ? sv_slice(title_str, pos) : sv_slice(title_str, pos, sep - pos);
      const FontFace ff = is_last ? FontFace::Bold : FontFace::Regular;
      const u32 col = is_last ? kTitleRgb : kCrumbRgb;
      push_text(tx, ty, seg, ff, title_px, rgb_to_gpu(col, content_alpha));
      tx += measure_text(seg, ff, title_px);
      if (is_last)
        break;
      tx += 4.0f * fp_px;
      draw_chevron(tx, ty + static_cast<f32>(title_px) * 0.14f, static_cast<f32>(title_px) * 0.72f,
                   true, rgb_to_gpu(kCrumbRgb, 0.85f * content_alpha));
      tx += static_cast<f32>(title_px) * 0.48f + 4.0f * fp_px;
      pos = sep + 3;
    }
  }
  cur_y += title_row_h;
  draw_ornament_line(px + box_pad_x, content_right, cur_y + title_gap_h * 0.42f, fp_px, content_alpha);
  cur_y += title_gap_h;

  // 3. Left scrollbar (master draws it in every menu with list rows).
  const f32 list_top_y = cur_y;
  if (!panel.edit_alone && list_rows > 0) {
    draw_scrollbar(px + box_pad_x + 1.0f * fp_px, list_top_y + 1.0f * fp_px, list_h - 2.0f * fp_px,
                   panel.scroll_top, panel.scroll_visible, panel.scroll_total, fp_px, content_alpha);
  }

  // 4. Item rows with PaOptionBtnL_00 cursor animations, left checkboxes, and SDF chevrons.
  const f32 list_x = cx0 + scroll_gutter;
  const f32 val_right = content_right - 4.0f * fp_px;
  bool drew_cursor = false;

  if (!panel.edit_alone) {
    for (usize r = 2; r < panel.rows && r < kPanelRows; ++r) {
      const auto& rm = panel.row_meta[r];
      const f32 ry = cur_y;
      if (rm.kind == RowKind::Gap) {
        cur_y += gap_row_h;
        continue;
      }
      if (rm.kind == RowKind::Heading) {
        cur_y += heading_row_h;
        const std::string_view hlbl(rm.label.data());
        const f32 hy = ry + (heading_row_h - static_cast<f32>(heading_px)) * 0.65f;
        push_text(list_x, hy, hlbl, FontFace::Bold, heading_px, rgb_to_gpu(kCrumbRgb, 0.95f * content_alpha));
        const f32 hw = measure_text(hlbl, FontFace::Bold, heading_px);
        draw_faded_strip(list_x + hw + 6.0f * fp_px, content_right,
                         hy + static_cast<f32>(heading_px) * 0.55f, 1.0f * fp_px, 0.05f, 0.45f,
                         kDimRgb, 0.40f * content_alpha);
        continue;
      }
      if (rm.kind == RowKind::Line || rm.kind == RowKind::Normal) {
        cur_y += line_row_h;
        const f32 ly = ry + (line_row_h - static_cast<f32>(line_px)) * 0.5f;
        const u32 lcol = rm.plain ? kNormalRgb : kDimRgb;
        const f32 lx = list_x + static_cast<f32>(rm.indent) * indent_step;
        if (rm.label[0] != '\0')
          push_text(lx, ly, rm.label.data(), FontFace::Regular, line_px, rgb_to_gpu(lcol, content_alpha));
        if (rm.value[0] != '\0') {
          const f32 vw = measure_text(rm.value.data(), FontFace::Regular, line_px);
          push_text(val_right - vw, ly, rm.value.data(), FontFace::Regular, line_px,
                    rgb_to_gpu(lcol, content_alpha));
        }
        continue;
      }

      cur_y += item_row_h;
      const f32 text_y = ry + (item_row_h - static_cast<f32>(item_px)) * 0.5f;
      const bool is_toggle = (rm.kind == RowKind::ToggleOn || rm.kind == RowKind::ToggleOff);
      const f32 ind_x = list_x + static_cast<f32>(rm.indent) * indent_step;
      const f32 icon_x = ind_x + check_shift;
      const bool row_has_icon = (rm.icon != GamePic::None) || (rm.gfx_icon != 0);
      const f32 lbl_x = icon_x + (row_has_icon ? icon_col_w : 0.0f);

      // Cursor box & PaOptionBtnL_00 Hermite animation.
      f32 text_scale = 1.0f;
      if (rm.selected) {
        f32 cx_l = ind_x - 3.0f * fp_px;
        f32 cx_r = content_right + 2.0f * fp_px;
        if (rm.grid && rm.cursor_start >= 0 && rm.cursor_len > 0) {
          const std::string_view full(rm.label.data());
          const usize s = static_cast<usize>(rm.cursor_start) < full.size()
                              ? static_cast<usize>(rm.cursor_start)
                              : full.size();
          const usize e = (s + static_cast<usize>(rm.cursor_len) <= full.size())
                              ? (s + static_cast<usize>(rm.cursor_len))
                              : full.size();
          const f32 pre_w = measure_text(sv_slice(full, 0, s), FontFace::Bold, item_px);
          const f32 sel_w = measure_text(sv_slice(full, s, e - s), FontFace::Bold, item_px);
          cx_l = lbl_x + pre_w - 2.5f * fp_px;
          cx_r = lbl_x + pre_w + sel_w + 2.5f * fp_px;
        }
        const f32 cy_t = ry + 0.5f * fp_px;
        const f32 cy_b = ry + item_row_h - 0.5f * fp_px;

        const bool seen = g_cursor_seen != 0 && ticks_to_ms(now - g_cursor_seen) < 400.0f;
        const bool moved = !g_cursor_now.on || g_cursor_now.item_id != rm.item_id;
        if (moved) {
          if (seen && g_cursor_now.on && !g_box_trans.active) {
            g_cursor_was = g_cursor_now;
            g_cursor_was.since = now;
          } else {
            g_cursor_was.on = false;
          }
          g_cursor_now = CursorAnim{true, rm.item_id, cx_l, cy_t, cx_r, cy_b, now};
        } else {
          g_cursor_now.x0 = cx_l;
          g_cursor_now.y0 = cy_t;
          g_cursor_now.x1 = cx_r;
          g_cursor_now.y1 = cy_b;
        }
        g_cursor_seen = now;
        drew_cursor = true;

        const f32 f = ticks_to_ms(now - g_cursor_now.since) / (1000.0f / 60.0f);
        const f32 c_alpha = hermite(f, 4.0f, 0.0f, 0.0f, 1.0f, 0.0f) * content_alpha;
        const f32 c_thin = f < 8.0f ? hermite(f, 8.0f, 0.40f, 0.0f, 0.0f, 0.0f) : 0.0f;
        f32 c_gthin = f < 8.0f ? hermite(f, 8.0f, 0.60f, 0.0f, 0.0f, 0.0f) : 0.0f;
        f32 c_glow = f < 8.0f ? hermite(f, 8.0f, 0.74f, 0.0f, 1.0f, 0.0f) : 1.0f;
        if (f >= 8.0f) {
          // 40-frame breathing CursorLoop.
          f32 lf = f - 8.0f;
          while (lf >= 40.0f) lf -= 40.0f;
          const f32 wave = lf < 20.0f ? hermite(lf, 20.0f, 0.0f, 0.0f, 1.0f, 0.0f)
                                      : hermite(lf - 20.0f, 20.0f, 1.0f, 0.0f, 0.0f, 0.0f);
          c_glow = 1.0f - 0.12f * wave;
          c_gthin = -0.125f * wave;
        }
        if (!rm.grid)
          text_scale = 0.96f + 0.04f * hermite(f, 8.0f, 0.0f, 0.0f, 1.0f, 0.0f);
        draw_cursor_frame(cx_l, cy_t, cx_r, cy_b, fp_px, c_thin, c_gthin, c_alpha, c_glow);
      }

      // Draw UnSelect fading cursor on previous item once per frame.
      if (g_cursor_was.on && g_cursor_was.item_id == rm.item_id) {
        const f32 uf = ticks_to_ms(now - g_cursor_was.since) / (1000.0f / 60.0f);
        if (uf >= 14.0f) {
          g_cursor_was.on = false;
        } else {
          const f32 ua = hermite(uf, 8.0f, 1.0f, 0.0f, 0.0f, 0.0f) * content_alpha;
          const f32 ut = hermite(uf, 14.0f, 0.0f, 0.0f, 0.40f, 0.0f);
          const f32 ugt = hermite(uf, 14.0f, 0.0f, 0.0f, 0.60f, 0.0f);
          draw_cursor_frame(g_cursor_was.x0, g_cursor_was.y0, g_cursor_was.x1, g_cursor_was.y1,
                            fp_px, ut, ugt, ua, 1.0f);
        }
      }

      const FontFace face = rm.selected ? FontFace::Bold : FontFace::Regular;
      const u32 text_rgb = rm.selected ? kSelectedRgb : kNormalRgb;

      // Left-aligned SDF checkbox for toggles (matching master nativeui.c!).
      if (is_toggle) {
        const f32 cby = ry + (item_row_h - check_size) * 0.5f;
        draw_checkbox(ind_x + 1.0f * fp_px, cby, check_size, rm.kind == RowKind::ToggleOn,
                      text_rgb, content_alpha);
      }

      // Game item icon (fitted to its alpha bounding box inside the row, matching master!).
      if (rm.icon != GamePic::None) {
        const i32 slot = game_image_icon_slot(rm.icon);
        if (slot >= 0 && slot < kIconAtlasSlots && g_icon_uploaded[static_cast<usize>(slot)] &&
            g_n_quads < kMaxQuads) {
          const auto box = game_image_icon_box(rm.icon);
          const f32 bw = (box[2] - box[0]) > 0.05f ? (box[2] - box[0]) : 1.0f;
          const f32 bh = (box[3] - box[1]) > 0.05f ? (box[3] - box[1]) : 1.0f;
          const f32 fit = item_row_h - 2.0f * fp_px;
          const f32 max_dim = bw > bh ? bw : bh;
          const f32 dw = fit * (bw / max_dim);
          const f32 dh = fit * (bh / max_dim);
          const i32 sc = slot % kIconAtlasCols;
          const i32 sr = slot / kIconAtlasCols;
          const f32 su0 = (static_cast<f32>(sc) + box[0]) / static_cast<f32>(kIconAtlasCols);
          const f32 sv0 = (static_cast<f32>(sr) + box[1]) / static_cast<f32>(kIconAtlasRows);
          const f32 su1 = (static_cast<f32>(sc) + box[2]) / static_cast<f32>(kIconAtlasCols);
          const f32 sv1 = (static_cast<f32>(sr) + box[3]) / static_cast<f32>(kIconAtlasRows);
          Quad& q = g_quads[g_n_quads++];
          q = {};
          q.x = icon_x + (icon_col_w - 2.5f * fp_px - dw) * 0.5f;
          q.y = ry + (item_row_h - dh) * 0.5f;
          q.w = dw;
          q.h = dh;
          const GpuColor ic{1.0f, 1.0f, 1.0f, content_alpha};
          for (int ci = 0; ci < 4; ++ci)
            q.c[ci] = ic;
          q.u0 = su0;
          q.v0 = sv0;
          q.u1 = su1;
          q.v1 = sv1;
          q.textured = true;
          q.tex_slot = 1;
        }
      } else if (rm.gfx_icon != 0) {
        // Vector UI glyph (folder, folder+, folder-, folder-up, save, save+, remove, lock).
        const f32 sz = item_row_h * 0.72f;
        const f32 gx = icon_x + (icon_col_w - 2.5f * fp_px - sz) * 0.5f;
        const f32 gy = ry + (item_row_h - sz) * 0.5f;
        const f32 st = sz * 0.12f > 1.0f ? sz * 0.12f : 1.0f;
        const GpuColor ic = rgb_to_gpu(text_rgb, content_alpha * 0.92f);
        const GpuColor accent = rgb_to_gpu(kSelectedRgb, content_alpha);
        auto draw_folder_base = [&]() {
          // Folder tab (top-left) + outline body.
          push_rect(gx, gy + sz * 0.12f, sz * 0.42f, sz * 0.18f, ic);
          push_rect(gx, gy + sz * 0.26f, sz, st, ic);
          push_rect(gx, gy + sz * 0.86f - st, sz, st, ic);
          push_rect(gx, gy + sz * 0.26f, st, sz * 0.60f, ic);
          push_rect(gx + sz - st, gy + sz * 0.26f, st, sz * 0.60f, ic);
        };
        auto draw_save_base = [&]() {
          // Floppy / save card outline + shutter + label slot.
          push_rect(gx + sz * 0.08f, gy + sz * 0.08f, sz * 0.84f, st, ic);
          push_rect(gx + sz * 0.08f, gy + sz * 0.92f - st, sz * 0.84f, st, ic);
          push_rect(gx + sz * 0.08f, gy + sz * 0.08f, st, sz * 0.84f, ic);
          push_rect(gx + sz * 0.92f - st, gy + sz * 0.08f, st, sz * 0.84f, ic);
          push_rect(gx + sz * 0.26f, gy + sz * 0.14f, sz * 0.42f, sz * 0.24f, ic);
          push_rect(gx + sz * 0.24f, gy + sz * 0.58f, sz * 0.52f, sz * 0.24f,
                    rgb_to_gpu(text_rgb, content_alpha * 0.45f));
        };
        switch (rm.gfx_icon) {
          case gfx_icon::kFolder:
            draw_folder_base();
            break;
          case gfx_icon::kFolderAdd:
            draw_folder_base();
            push_rect(gx + sz * 0.34f, gy + sz * 0.52f, sz * 0.32f, st, accent);
            push_rect(gx + sz * 0.50f - st * 0.5f, gy + sz * 0.38f, st, sz * 0.32f, accent);
            break;
          case gfx_icon::kFolderRemove: {
            draw_folder_base();
            const GpuColor red = rgb_to_gpu(0xE86050u, content_alpha);
            push_rect(gx + sz * 0.32f, gy + sz * 0.52f, sz * 0.36f, st, red);
            break;
          }
          case gfx_icon::kFolderUp:
            draw_folder_base();
            push_rect(gx + sz * 0.50f - st * 0.5f, gy + sz * 0.42f, st, sz * 0.32f, accent);
            push_rect(gx + sz * 0.34f, gy + sz * 0.44f, sz * 0.32f, st, accent);
            break;
          case gfx_icon::kSave:
            draw_save_base();
            break;
          case gfx_icon::kSaveHere:
          case gfx_icon::kSaveAdd:
            draw_save_base();
            push_rect(gx + sz * 0.34f, gy + sz * 0.66f, sz * 0.32f, st, accent);
            push_rect(gx + sz * 0.50f - st * 0.5f, gy + sz * 0.52f, st, sz * 0.32f, accent);
            break;
          case gfx_icon::kRemove: {
            const GpuColor red = rgb_to_gpu(0xE86050u, content_alpha);
            push_rect(gx + sz * 0.18f, gy + sz * 0.46f, sz * 0.64f, st * 1.2f, red);
            break;
          }
          case gfx_icon::kLock:
          case gfx_icon::kUnlock:
            push_rect(gx + sz * 0.18f, gy + sz * 0.44f, sz * 0.64f, sz * 0.46f, ic);
            push_rect(gx + sz * 0.28f, gy + sz * 0.14f, sz * 0.44f, st, ic);
            push_rect(gx + sz * 0.28f, gy + sz * 0.14f, st, sz * 0.30f, ic);
            if (rm.gfx_icon == gfx_icon::kLock)
              push_rect(gx + sz * 0.72f - st, gy + sz * 0.14f, st, sz * 0.30f, ic);
            break;
          default:
            break;
        }
      }

      push_text_scaled(lbl_x, text_y, rm.label.data(), face, item_px,
                       rgb_to_gpu(text_rgb, content_alpha), text_scale);

      // Right-hand value / submenu chevron / < value > choice chevrons.
      if (rm.kind == RowKind::Submenu) {
        const f32 ch_h = static_cast<f32>(item_px) * 0.78f;
        draw_chevron(val_right - ch_h * 0.65f, ry + (item_row_h - ch_h) * 0.5f, ch_h, true,
                     rgb_to_gpu(rm.selected ? kSelectedRgb : kNormalRgb,
                                (rm.selected ? 1.0f : 0.55f) * content_alpha));
      } else if (!is_toggle && rm.value[0] != '\0') {
        const std::string_view val(rm.value.data());
        const f32 vw = draw_or_measure_rich_text(0.0f, text_y, val, face, item_px,
                                                 rgb_to_gpu(text_rgb, content_alpha),
                                                 rgb_to_gpu(text_rgb, content_alpha), false);
        if (rm.is_choice) {
          const f32 ch_h = static_cast<f32>(item_px) * 0.72f;
          const f32 ch_w = ch_h * 0.65f;
          const f32 ch_gap = 3.5f * fp_px;
          const f32 ch_y = ry + (item_row_h - ch_h) * 0.5f;
          const GpuColor ch_col = rgb_to_gpu(rm.selected ? kSelectedRgb : kNormalRgb,
                                             (rm.selected ? 0.95f : 0.50f) * content_alpha);
          draw_chevron(val_right - ch_w, ch_y, ch_h, true, ch_col);
          draw_or_measure_rich_text(val_right - ch_w - ch_gap - vw, text_y, val, face, item_px,
                                    rgb_to_gpu(text_rgb, content_alpha),
                                    rgb_to_gpu(text_rgb, content_alpha), true);
          draw_chevron(val_right - ch_w - ch_gap - vw - ch_gap - ch_w, ch_y, ch_h, false, ch_col);
        } else {
          draw_or_measure_rich_text(val_right - vw, text_y, val, face, item_px,
                                    rgb_to_gpu(text_rgb, content_alpha),
                                    rgb_to_gpu(text_rgb, content_alpha), true);
        }
      }
    }
  }
  if (!drew_cursor)
    g_cursor_now.on = false;

  // 5. Wrapped hint area (reserved height from widest_hint so panel never jumps).
  if (hint_lines > 0) {
    cur_y += gap_row_h;
    (void)wrap_and_draw_hint(cx0, cur_y, inner_w, hint_row_h, hint, line_px, content_alpha, true);
    cur_y += static_cast<f32>(hint_lines) * hint_row_h;
  }

  // 6. Controls bar at foot ("select [L]   return [R]+[d-left]   close [R]+[rs-down]").
  if (panel.show_controls) {
    cur_y += gap_row_h;
    (void)draw_or_measure_controls(cx0, cur_y + (guide_row_h - static_cast<f32>(line_px)) * 0.5f,
                                   line_px, panel, true);
  }
}

struct RectF {
  f32 x = 0, y = 0, w = 0, h = 0;
  bool valid = false;
};

void place_corner_rect(PanelCorner corner, i32 custom_x, i32 custom_y, f32 w, f32 h, i32 tex_w,
                       i32 tex_h, f32 margin, f32& out_x, f32& out_y) noexcept {
  out_x = static_cast<f32>(custom_x);
  out_y = static_cast<f32>(custom_y);
  switch (corner) {
    case PanelCorner::TopLeft:
      out_x = margin;
      out_y = margin;
      break;
    case PanelCorner::TopRight:
      out_x = static_cast<f32>(tex_w) - w - margin;
      out_y = margin;
      break;
    case PanelCorner::BottomLeft:
      out_x = margin;
      out_y = static_cast<f32>(tex_h) - h - margin;
      break;
    case PanelCorner::BottomRight:
      out_x = static_cast<f32>(tex_w) - w - margin;
      out_y = static_cast<f32>(tex_h) - h - margin;
      break;
    case PanelCorner::Custom:
      break;
  }
  if (out_x < 0.0f) out_x = 0.0f;
  if (out_y < 0.0f) out_y = 0.0f;
}

void measure_watches_gpu(const WatchFrame& watches, f32 fp_px, f32& out_w, f32& out_h) noexcept {
  const i32 row_px = static_cast<i32>(9.0f * fp_px + 0.5f);
  const f32 cap_h = watches.show_header ? (12.0f * fp_px) : 0.0f;
  const f32 row_h = 11.0f * fp_px;
  const f32 pad_x = 10.0f * fp_px;
  const f32 pad_y = 6.0f * fp_px;
  const f32 fl = 12.0f * fp_px;
  const f32 fr = 16.0f * fp_px;

  f32 max_lbl = 56.0f * fp_px;
  f32 max_val = 48.0f * fp_px;
  for (usize i = 0; i < watches.count && i < watches.rows.size(); ++i) {
    const auto& r = watches.rows[i];
    const f32 lw = measure_text(r.label.data(), FontFace::Regular, row_px);
    const f32 vw = measure_text(r.value.data(), FontFace::Regular, row_px);
    if (lw > max_lbl) max_lbl = lw;
    if (vw > max_val) max_val = vw;
  }
  const f32 content_w = max_lbl + 12.0f * fp_px + max_val;
  out_w = fl + pad_x + content_w + pad_x + fr;
  out_h = pad_y * 2.0f + cap_h + static_cast<f32>(watches.count) * row_h;
}

void draw_watches_at_gpu(const WatchFrame& watches, f32 x, f32 y, f32 band_w, f32 band_h,
                         f32 fp_px, f32 opacity) noexcept {
  const i32 cap_px = static_cast<i32>(7.5f * fp_px + 0.5f);
  const i32 row_px = static_cast<i32>(9.0f * fp_px + 0.5f);
  const f32 cap_h = watches.show_header ? (12.0f * fp_px) : 0.0f;
  const f32 row_h = 11.0f * fp_px;
  const f32 pad_x = 10.0f * fp_px;
  const f32 pad_y = 6.0f * fp_px;
  const f32 fl = 12.0f * fp_px;
  const f32 fr = 16.0f * fp_px;

  draw_band(x, y, band_w, band_h, fl, fr, 0.0f, 0.0f, opacity);
  const f32 cx = x + fl + pad_x;
  const f32 rx = x + band_w - fr - pad_x;
  f32 cy = y + pad_y;
  if (watches.show_header) {
    push_text(cx, cy + (cap_h - static_cast<f32>(cap_px)) * 0.38f, "watches", FontFace::Bold,
              cap_px, rgb_to_gpu(kTitleRgb, 0.92f));
    draw_faded_strip(cx, rx, cy + cap_h - 2.5f * fp_px, 1.0f * fp_px, 0.02f, 0.35f, kTitleRgb,
                     0.55f);
    cy += cap_h;
  }
  for (usize i = 0; i < watches.count && i < watches.rows.size(); ++i) {
    const auto& r = watches.rows[i];
    const f32 ty = cy + (row_h - static_cast<f32>(row_px)) * 0.5f;
    push_text(cx, ty, r.label.data(), FontFace::Regular, row_px, rgb_to_gpu(kDimRgb, 1.0f));
    const u32 vcol = r.locked ? kNoticeRgb : (r.rgb ? r.rgb : kNormalRgb);
    const f32 vw = measure_text(r.value.data(), FontFace::Regular, row_px);
    push_text(rx - vw, ty, r.value.data(), FontFace::Regular, row_px, rgb_to_gpu(vcol, 1.0f));
    cy += row_h;
  }
}

// --- Master-parity Input Display (Row, Controller Picture + Fallback, Minimal) -----------------

namespace {

constexpr f32 kInputCellW = 8.0f;
constexpr f32 kInputCellHt = 10.0f;
constexpr f32 kInputTextTop = 5.0f;
constexpr f32 kInputTextFill = 0.90f;
constexpr f32 kCtrlPicW = 1160.0f;
constexpr f32 kCtrlPicH = 680.0f;
constexpr f32 kHeldAlpha = 0.70f;

struct CtrlSpot {
  i16 x, y, r;
};
struct CtrlPoint {
  f32 x, y;
};

constexpr std::array<CtrlPoint, 28> kProLBand = {{
    {255, 106}, {270, 86},  {285, 75},  {300, 67},  {315, 61},  {330, 56},  {345, 53},
    {360, 51},  {375, 49},  {390, 47},  {405, 46},  {420, 48},  {435, 54},  {452, 62},
    {452, 64},  {435, 65},  {420, 66},  {405, 67},  {390, 68},  {375, 70},  {360, 72},
    {345, 74},  {330, 78},  {315, 82},  {300, 87},  {285, 94},  {270, 102}, {255, 111},
}};

struct CtrlPictureGeom {
  i16 crop[4];
  f32 stick_x[2], stick_y[2], stick_r, stick_line, travel;
  u8 under_stick;
  bool cross;
  f32 cross_x, cross_y, arm_half, arm_len;
  CtrlSpot dpad[4];  // Up, Down, Left, Right
  CtrlSpot abxy[4];  // A, B, X, Y
  CtrlSpot minus, plus;
  bool bands;
  i16 shoulder[2];
};

constexpr std::array<CtrlPictureGeom, 3> kCtrlPics = {{
    // 0: Controller_Pro
    {{150, 30, 1010, 660},
     {348.5f, 683.5f},
     {227.3f, 347.7f},
     51.5f,
     2.0f,
     17.0f,
     59,
     true,
     455.5f,
     347.75f,
     21.5f,
     66.0f,
     {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}},
     {{868, 228, 33}, {800, 288, 33}, {800, 168, 33}, {732, 228, 33}},
     {478, 160, 18},
     {683, 160, 18},
     true,
     {353, 807}},
    // 1: Controller_Grip
    {{195, 25, 965, 665},
     {364.7f, 792.0f},
     {196.8f, 351.8f},
     47.5f,
     1.6f,
     14.0f,
     92,
     false,
     0,
     0,
     0,
     0,
     {{368, 305, 22}, {366, 392, 22}, {320, 350, 22}, {410, 352, 22}},
     {{838, 196, 22}, {792, 238, 22}, {792, 152, 22}, {745, 195, 22}},
     {425, 108, 14},
     {738, 106, 14},
     false,
     {360, 800}},
    // 2: Controller_Console
    {{25, 90, 1125, 585},
     {110.5f, 1046.5f},
     {226.0f, 343.0f},
     36.0f,
     1.3f,
     11.0f,
     92,
     false,
     0,
     0,
     0,
     0,
     {{112, 308, 18}, {112, 376, 18}, {75, 343, 18}, {146, 342, 18}},
     {{1078, 225, 18}, {1045, 258, 18}, {1045, 190, 18}, {1012, 225, 18}},
     {152, 160, 10},
     {1005, 157, 10},
     false,
     {100, 1050}},
}};

constexpr u8 cov_byte(f32 v) noexcept {
  if (v <= 0.0f) return 0u;
  if (v >= 1.0f) return 255u;
  return static_cast<u8>(v * 255.0f + 0.5f);
}

void write_rg8_pixel(u8* base, i32 ax, i32 ay, i32 x, i32 y, u8 alpha) noexcept {
  const usize off = static_cast<usize>(ay + y) * kAtlasStride + static_cast<usize>(ax + x) * 2u;
  base[off + 0u] = 255u;
  base[off + 1u] = alpha;
}

void paint_sampled_rg8(u8* base, i32 ax, i32 ay, i32 w, i32 h,
                       bool (*inside)(f32 x, f32 y, i32 w, i32 h, const void* arg) noexcept,
                       const void* arg) noexcept {
  for (i32 y = 0; y < h; ++y) {
    for (i32 x = 0; x < w; ++x) {
      int hits = 0;
      for (int sy = 0; sy < 4; ++sy) {
        for (int sx = 0; sx < 4; ++sx) {
          if (inside(static_cast<f32>(x) + (static_cast<f32>(sx) + 0.5f) * 0.25f,
                     static_cast<f32>(y) + (static_cast<f32>(sy) + 0.5f) * 0.25f, w, h, arg))
            ++hits;
        }
      }
      write_rg8_pixel(base, ax, ay, x, y, static_cast<u8>((hits * 255 + 8) / 16));
    }
  }
}

bool inside_pad_arm(f32 x, f32 y, i32 w, i32 h, const void* arg) noexcept {
  const int dir = *static_cast<const int*>(arg);  // 0=Up, 1=Down, 2=Left, 3=Right
  const f32 across = (dir == 0 || dir == 1) ? static_cast<f32>(w) : static_cast<f32>(h);
  const f32 r = across * 0.2f;
  const f32 u = (dir == 0) ? y : (dir == 1 ? static_cast<f32>(h) - y : (dir == 2 ? x : static_cast<f32>(w) - x));
  const f32 v = (dir == 0 || dir == 1) ? x : y;
  if (u >= r || (v >= r && v <= across - r))
    return true;
  const f32 cv = (v < r) ? r : (across - r);
  const f32 du = u - r;
  const f32 dv = v - cv;
  return du * du + dv * dv <= r * r;
}

void paint_pad_arm(u8* base, i32 ax, i32 ay, i32 w, i32 h, const void* arg) noexcept {
  paint_sampled_rg8(base, ax, ay, w, h, inside_pad_arm, arg);
}

struct BandPaintArg {
  f32 x0, y0, k;
  bool mirror;
};

bool inside_pad_band(f32 x, f32 y, i32 w, i32 /*h*/, const void* arg) noexcept {
  const auto* b = static_cast<const BandPaintArg*>(arg);
  const f32 px = b->x0 + (b->mirror ? static_cast<f32>(w) - x : x) / b->k;
  const f32 py = b->y0 + y / b->k;
  bool in = false;
  const int n = static_cast<int>(kProLBand.size());
  for (int i = 0, j = n - 1; i < n; j = i++) {
    const CtrlPoint a = kProLBand[static_cast<usize>(i)];
    const CtrlPoint c = kProLBand[static_cast<usize>(j)];
    if ((a.y > py) != (c.y > py) && px < (c.x - a.x) * (py - a.y) / (c.y - a.y) + a.x)
      in = !in;
  }
  return in;
}

void paint_pad_band(u8* base, i32 ax, i32 ay, i32 w, i32 h, const void* arg) noexcept {
  paint_sampled_rg8(base, ax, ay, w, h, inside_pad_band, arg);
}

void paint_cap_ring(u8* base, i32 ax, i32 ay, i32 w, i32 h, const void* arg) noexcept {
  const f32 line = *static_cast<const f32*>(arg);
  const f32 radius = static_cast<f32>(w) * 0.5f;
  for (i32 y = 0; y < h; ++y) {
    for (i32 x = 0; x < w; ++x) {
      const f32 dx = static_cast<f32>(x) + 0.5f - static_cast<f32>(w) * 0.5f;
      const f32 dy = static_cast<f32>(y) + 0.5f - static_cast<f32>(h) * 0.5f;
      const f32 d = radius - fast_sqrt(dx * dx + dy * dy);
      const f32 cov = (d < line * 0.5f) ? (d + 0.5f) : (line + 0.5f - d);
      write_rg8_pixel(base, ax, ay, x, y, cov_byte(cov));
    }
  }
}

struct MiniPaintArg {
  int kind;     // 0=rounded box/circle, 1=cross
  bool filled;
  f32 line;
};

f32 mini_box_sdf(f32 px, f32 py, f32 w, f32 h) noexcept {
  const f32 r = (w < h ? w : h) * 0.5f;
  const f32 ax = px - w * 0.5f;
  const f32 ay = py - h * 0.5f;
  const f32 qx = (ax < 0.0f ? -ax : ax) - (w * 0.5f - r);
  const f32 qy = (ay < 0.0f ? -ay : ay) - (h * 0.5f - r);
  const f32 ox = qx > 0.0f ? qx : 0.0f;
  const f32 oy = qy > 0.0f ? qy : 0.0f;
  const f32 in = qx > qy ? qx : qy;
  return fast_sqrt(ox * ox + oy * oy) + (in < 0.0f ? in : 0.0f) - r;
}

void paint_mini_shape(u8* base, i32 ax, i32 ay, i32 w, i32 h, const void* arg) noexcept {
  const auto* m = static_cast<const MiniPaintArg*>(arg);
  const f32 fw = static_cast<f32>(w);
  const f32 fh = static_cast<f32>(h);
  // Master: arm_w = w * (2 * 3 + 1) / (2 * 9 + 1) = w * 7 / 19
  const f32 arm_w = fw * (7.0f / 19.0f);
  for (i32 y = 0; y < h; ++y) {
    for (i32 x = 0; x < w; ++x) {
      const f32 px = static_cast<f32>(x) + 0.5f;
      const f32 py = static_cast<f32>(y) + 0.5f;
      f32 d = 0.0f;
      if (m->kind == 1) {
        const f32 dx = px - fw * 0.5f;
        const f32 dy = py - fh * 0.5f;
        const f32 adx = dx < 0.0f ? -dx : dx;
        const f32 ady = dy < 0.0f ? -dy : dy;
        const f32 across = adx - arm_w * 0.5f;
        const f32 down = ady - arm_w * 0.5f;
        const f32 along_x = adx - fw * 0.5f;
        const f32 along_y = ady - fh * 0.5f;
        const f32 bar_v = across > along_y ? across : along_y;
        const f32 bar_h = down > along_x ? down : along_x;
        d = bar_v < bar_h ? bar_v : bar_h;
      } else {
        d = mini_box_sdf(px, py, fw, fh);
      }
      f32 cov = 0.0f;
      if (m->filled) {
        cov = 0.5f - d;
      } else {
        const f32 edge = d + m->line * 0.5f;
        const f32 aedge = edge < 0.0f ? -edge : edge;
        cov = m->line * 0.5f + 0.5f - aedge;
      }
      write_rg8_pixel(base, ax, ay, x, y, cov_byte(cov));
    }
  }
}

void draw_centred_glyph(u32 cp, i32 em, f32 cx, f32 cy, GpuColor col, bool shadow = false) noexcept {
  if (em < 6) em = 6;
  const RasterGlyph* rg = game_font_glyph(FontFace::Glyphs, cp, em);
  if (!rg || rg->w <= 0 || rg->h <= 0)
    return;
  const AtlasEntry* ae = get_atlas_glyph(*rg);
  if (!ae)
    return;
  const f32 gx = cx - static_cast<f32>(rg->w) * 0.5f;
  const f32 gy = cy - static_cast<f32>(rg->h) * 0.5f;
  if (shadow) {
    const f32 off = static_cast<f32>(em) > 18.0f ? 2.0f : 1.0f;
    push_atlas_entry(ae, gx + off, gy + off, static_cast<f32>(rg->w), static_cast<f32>(rg->h),
                     GpuColor{0.0f, 0.0f, 0.0f, 0.55f * col.a});
  }
  push_atlas_entry(ae, gx, gy, static_cast<f32>(rg->w), static_cast<f32>(rg->h), col);
}

i32 stick_percent(i32 raw) noexcept {
  i32 p = raw * 100 / 32767;
  if (p < -100) p = -100;
  if (p > 100) p = 100;
  return p;
}

constinit f32 g_stick_press_amt[2]{};
constinit u64 g_stick_press_last[2]{};

f32 stick_pressed_ease(int s, bool clicked) noexcept {
  const u64 now = platform::monotonic_ms();
  f32 ms = 1000.0f;
  if (g_stick_press_last[s] != 0 && now >= g_stick_press_last[s]) {
    ms = static_cast<f32>(now - g_stick_press_last[s]);
  }
  g_stick_press_last[s] = now;
  const f32 step = ms / (clicked ? 70.0f : 140.0f);
  g_stick_press_amt[s] = clampf(g_stick_press_amt[s] + (clicked ? step : -step), 0.0f, 1.0f);
  return smooth(g_stick_press_amt[s]);
}

void draw_mini_shape(int kind, bool filled, f32 ox, f32 oy, f32 x0, f32 y0, f32 x1, f32 y1,
                     f32 sc, GpuColor col, bool shadow) noexcept {
  i32 line = static_cast<i32>(1.1f * sc + 0.5f);
  if (line < 1) line = 1;
  if (line > 15) line = 15;
  const i32 w = static_cast<i32>((x1 - x0 + 1.0f) * sc + 0.5f);
  const i32 h = static_cast<i32>((y1 - y0 + 1.0f) * sc + 0.5f);
  if (w < 2 || h < 2)
    return;
  const u32 key = 0x90000000u ^ (static_cast<u32>(kind) << 26) ^ (static_cast<u32>(filled) << 25) ^
                  (static_cast<u32>(line) << 20) ^ (static_cast<u32>(w) << 10) ^ static_cast<u32>(h);
  const MiniPaintArg arg{kind, filled, static_cast<f32>(line)};
  const AtlasEntry* ae = get_or_paint_shape_arg(key, w, h, paint_mini_shape, &arg);
  if (!ae)
    return;
  const f32 sx = ox + x0 * sc;
  const f32 sy = oy + y0 * sc;
  if (shadow) {
    const f32 off = sc > 1.0f ? sc * 0.6f : 1.0f;
    push_atlas_entry(ae, sx + off, sy + off, static_cast<f32>(w), static_cast<f32>(h),
                     GpuColor{0.0f, 0.0f, 0.0f, 0.5f * col.a});
  }
  push_atlas_entry(ae, sx, sy, static_cast<f32>(w), static_cast<f32>(h), col);
}

struct InputRowSlot {
  u32 bit;
  i32 name_len;
  u32 glyph_cp;
};

constexpr std::array<InputRowSlot, 16> kRowButtonSlots = {{
    {app::btn::A, 1, glyph::kBtnA},         {app::btn::B, 1, glyph::kBtnB},
    {app::btn::X, 1, glyph::kBtnX},         {app::btn::Y, 1, glyph::kBtnY},
    {app::btn::L, 1, glyph::kBtnL},         {app::btn::R, 1, glyph::kBtnR},
    {app::btn::ZL, 2, glyph::kBtnZL},       {app::btn::ZR, 2, glyph::kBtnZR},
    {app::btn::Plus, 1, glyph::kPlus},      {app::btn::Minus, 1, glyph::kMinus},
    {app::btn::L3, 2, glyph::kLStickPress}, {app::btn::R3, 2, glyph::kRStickPress},
    {app::btn::DUp, 1, glyph::kDpadUp},     {app::btn::DDown, 1, glyph::kDpadDown},
    {app::btn::DLeft, 1, glyph::kDpadLeft}, {app::btn::DRight, 1, glyph::kDpadRight},
}};

struct MiniBtnBox {
  u32 bit;
  i16 x0, y0, x1, y1;
};

constexpr std::array<MiniBtnBox, 10> kMiniButtons = {{
    {app::btn::ZL, 4, 0, 18, 4},       {app::btn::L, 22, 0, 36, 4},
    {app::btn::R, 116, 0, 130, 4},     {app::btn::ZR, 134, 0, 148, 4},
    {app::btn::Minus, 62, 0, 68, 6},   {app::btn::Plus, 84, 0, 90, 6},
    {app::btn::A, 140, 16, 146, 22},   {app::btn::B, 133, 23, 139, 29},
    {app::btn::X, 133, 9, 139, 15},    {app::btn::Y, 126, 16, 132, 22},
}};

}  // namespace

f32 input_display_scale(const InputDisplayFrame& pad, f32 fp_px) noexcept {
  const f32 sz_mult = (pad.size == InputDisplaySize::Small)
                          ? 0.50f
                          : (pad.size == InputDisplaySize::Medium ? 0.75f : 1.00f);
  return fp_px * sz_mult;
}

void measure_input_display_gpu(const InputDisplayFrame& pad, f32 fp_px, f32 band_sc, f32& out_w,
                               f32& out_h) noexcept {
  const f32 sc = input_display_scale(pad, fp_px);
  const int dev = pad.controller <= 2 ? static_cast<int>(pad.controller) : 0;
  const bool have_pic = (pad.style == InputDisplayStyle::Pro) && g_ctrl_ok[dev];
  const f32 fl = pad.show_background ? (12.0f * band_sc) : 0.0f;
  const f32 fr = pad.show_background ? (16.0f * band_sc) : 0.0f;
  const f32 pad_l = pad.show_background ? (fl + 4.0f * band_sc) : 0.0f;
  const f32 pad_r = pad.show_background ? (fr + 4.0f * band_sc) : 0.0f;
  const f32 pad_y = pad.show_background ? (4.0f * sc) : 0.0f;

  f32 content_w = 0.0f;
  f32 content_h = 0.0f;
  if (pad.style == InputDisplayStyle::Row) {
    i32 total_cols = 0;
    if (pad.show_lstick) total_cols += 10;
    if (pad.show_rstick) total_cols += 10;
    if (pad.show_buttons) {
      for (const auto& s : kRowButtonSlots)
        total_cols += s.name_len + 1;
    }
    if (total_cols == 0) total_cols = 10;
    content_w = static_cast<f32>(total_cols + 2) * kInputCellW * sc;
    content_h = (kInputTextTop * 2.0f + kInputCellHt) * sc;
  } else if (pad.style == InputDisplayStyle::Minimal) {
    content_w = 21.0f * kInputCellW * sc;
    content_h = (kInputTextTop + 1.0f + 4.0f * kInputCellHt + kInputTextTop - 3.0f) * sc;
  } else {
    content_h = (kInputTextTop + 1.0f + 10.0f * kInputCellHt + kInputTextTop) * sc;
    if (have_pic) {
      const f32 readouts_top = (kInputTextTop + 1.0f + 9.0f * kInputCellHt) * sc;
      const f32 area_h = readouts_top - kInputCellHt * sc - 3.0f * sc;
      const auto& geom = kCtrlPics[static_cast<usize>(dev)];
      const f32 cw = static_cast<f32>(geom.crop[2] - geom.crop[0]);
      const f32 ch = static_cast<f32>(geom.crop[3] - geom.crop[1]);
      content_w = (area_h > 0.0f && ch > 0.0f) ? (cw * area_h / ch + 2.0f * kInputCellW * sc)
                                               : (22.0f * kInputCellW * sc);
    } else {
      content_w = 22.0f * kInputCellW * sc;
    }
  }
  out_w = content_w + pad_l + pad_r;
  out_h = content_h + pad_y * 2.0f;
}

void draw_input_display_at_gpu(const InputDisplayFrame& pad, f32 x, f32 y, f32 band_w, f32 band_h,
                               f32 fp_px, f32 band_sc, f32 opacity) noexcept {
  const f32 sc = input_display_scale(pad, fp_px);
  const int dev = pad.controller <= 2 ? static_cast<int>(pad.controller) : 0;
  const bool have_pic = (pad.style == InputDisplayStyle::Pro) && g_ctrl_ok[dev];
  const f32 fl = pad.show_background ? (12.0f * band_sc) : 0.0f;
  const f32 fr = pad.show_background ? (16.0f * band_sc) : 0.0f;
  const f32 pad_l = pad.show_background ? (fl + 4.0f * band_sc) : 0.0f;
  const f32 pad_r = pad.show_background ? (fr + 4.0f * band_sc) : 0.0f;
  const f32 pad_y = pad.show_background ? (4.0f * sc) : 0.0f;

  if (pad.show_background)
    draw_band(x, y, band_w, band_h, fl, fr, 0.0f, 0.0f, opacity);

  const f32 ix = x + pad_l;
  const f32 iy = y + pad_y;
  const f32 iw = band_w - pad_l - pad_r;
  const f32 ih = band_h - pad_y * 2.0f;
  const i32 sticks[4] = {
      pad.show_lstick ? stick_percent(pad.lx) : 0,
      pad.show_lstick ? stick_percent(pad.ly) : 0,
      pad.show_rstick ? stick_percent(pad.rx) : 0,
      pad.show_rstick ? stick_percent(pad.ry) : 0,
  };
  const i32 em = static_cast<i32>(kInputCellHt * kInputTextFill * sc + 0.5f) > 7
                     ? static_cast<i32>(kInputCellHt * kInputTextFill * sc + 0.5f)
                     : 7;
  const i32 gem = static_cast<i32>(static_cast<f32>(em) * 1.5f);
  const bool shadow = !pad.show_background;

  // --- 1. Row style ----------------------------------------------------------------------------
  if (pad.style == InputDisplayStyle::Row) {
    const f32 ox = ix + kInputCellW * sc;
    const f32 mid_y = iy + ih * 0.5f;
    const f32 ty = mid_y - static_cast<f32>(em) * 0.5f;
    i32 col = 0;
    auto draw_stick_pair = [&](i32 sx, i32 sy) {
      std::array<char, 8> bx{}, by{};
      std::snprintf(bx.data(), bx.size(), "%d", sx);
      std::snprintf(by.data(), by.size(), "%d", sy);
      const f32 wx = measure_text(bx.data(), FontFace::Regular, em);
      const f32 wy = measure_text(by.data(), FontFace::Regular, em);
      const f32 rx1 = ox + static_cast<f32>(col + 4) * kInputCellW * sc;
      const f32 rx2 = ox + static_cast<f32>(col + 9) * kInputCellW * sc;
      push_text(rx1 - wx, ty, bx.data(), FontFace::Regular, em, rgb_to_gpu(kLogRgb, 1.0f));
      push_text(rx2 - wy, ty, by.data(), FontFace::Regular, em, rgb_to_gpu(kLogRgb, 1.0f));
      col += 10;
    };
    if (pad.show_lstick) draw_stick_pair(sticks[0], sticks[1]);
    if (pad.show_rstick) draw_stick_pair(sticks[2], sticks[3]);
    if (pad.show_buttons) {
      for (const auto& s : kRowButtonSlots) {
        if ((pad.buttons & s.bit) != 0) {
          const f32 cx = ox + (static_cast<f32>(col) + static_cast<f32>(s.name_len) * 0.5f) *
                                  kInputCellW * sc;
          draw_centred_glyph(s.glyph_cp, gem, cx, mid_y, rgb_to_gpu(kNormalRgb, 1.0f), shadow);
        }
        col += s.name_len + 1;
      }
    }
    return;
  }

  // --- 2. Minimal style ------------------------------------------------------------------------
  if (pad.style == InputDisplayStyle::Minimal) {
    const f32 grid_w = 19.0f * kInputCellW * sc;
    f32 ox = ix + (iw - grid_w) * 0.5f;
    if (ox < ix + kInputCellW * sc) ox = ix + kInputCellW * sc;
    const f32 oy = iy + (kInputTextTop + 1.0f) * sc;
    const GpuColor line_col = rgb_to_gpu(kNormalRgb, 0.90f);
    const GpuColor lit_col = rgb_to_gpu(kNormalRgb, 1.00f);

    if (pad.show_buttons) {
      for (const auto& b : kMiniButtons) {
        const bool held = (pad.buttons & b.bit) != 0;
        draw_mini_shape(0, held, ox, oy, static_cast<f32>(b.x0), static_cast<f32>(b.y0),
                        static_cast<f32>(b.x1), static_cast<f32>(b.y1), sc,
                        held ? lit_col : line_col, shadow);
      }
      // D-pad cross outline + filled held arms.
      constexpr f32 kDx = 16.0f, kDy = 19.0f, kArm = 9.0f, kHalf = 3.0f;
      draw_mini_shape(1, false, ox, oy, kDx - kArm, kDy - kArm, kDx + kArm, kDy + kArm, sc,
                      line_col, shadow);
      constexpr struct { u32 bit; f32 x0, y0, x1, y1; } kMiniArms[4] = {
          {app::btn::DUp, -kHalf, -kArm, kHalf, -1.0f},
          {app::btn::DDown, -kHalf, 1.0f, kHalf, kArm},
          {app::btn::DLeft, -kArm, -kHalf, -1.0f, kHalf},
          {app::btn::DRight, 1.0f, -kHalf, kArm, kHalf},
      };
      for (const auto& a : kMiniArms) {
        if ((pad.buttons & a.bit) != 0)
          draw_mini_shape(0, true, ox, oy, kDx + a.x0, kDy + a.y0, kDx + a.x1, kDy + a.y1, sc,
                          lit_col, false);
      }
    }

    // Left & right sticks: ring + faint click fill + moving dot.
    constexpr f32 kStickX[2] = {62.0f, 90.0f};
    constexpr f32 kStickY = 19.0f, kStickR = 10.0f, kDot = 3.0f;
    constexpr u32 kClickBit[2] = {app::btn::L3, app::btn::R3};
    for (int k = 0; k < 2; ++k) {
      const f32 cx = kStickX[k];
      if ((pad.buttons & kClickBit[k]) != 0) {
        draw_mini_shape(0, true, ox, oy, cx - kStickR, kStickY - kStickR, cx + kStickR,
                        kStickY + kStickR, sc, rgb_to_gpu(kNormalRgb, 0.30f), false);
      }
      draw_mini_shape(0, false, ox, oy, cx - kStickR, kStickY - kStickR, cx + kStickR,
                      kStickY + kStickR, sc, line_col, shadow);
      const f32 sx = cx + static_cast<f32>(sticks[2 * k]) * kStickR / 100.0f;
      const f32 sy = kStickY - static_cast<f32>(sticks[2 * k + 1]) * kStickR / 100.0f;
      draw_mini_shape(0, true, ox, oy, sx - kDot, sy - kDot, sx + kDot, sy + kDot, sc, lit_col,
                      shadow);
    }

    // Readouts on row 3 under the schematic.
    const f32 row_top = oy + 3.0f * kInputCellHt * sc;
    const f32 ty = row_top + (kInputCellHt * sc - static_cast<f32>(em)) * 0.5f;
    const f32 slot_w = measure_text("-100", FontFace::Regular, em);
    const f32 gap = static_cast<f32>(em) * 0.45f;
    const f32 lw = measure_text("L", FontFace::Regular, em);
    const f32 rw = measure_text("R", FontFace::Regular, em);
    const f32 label_w = lw > rw ? lw : rw;
    const f32 total_w = label_w + 2.0f * (gap + slot_w);
    const f32 grid_right = ox + grid_w;
    const bool show_s[2] = {pad.show_lstick, pad.show_rstick};
    for (int s = 0; s < 2; ++s) {
      if (!show_s[s]) continue;
      const f32 left = s ? (grid_right - total_w) : ox;
      push_text(left, ty, s ? "R" : "L", FontFace::Regular, em, rgb_to_gpu(kLogRgb, 1.0f));
      for (int v = 0; v < 2; ++v) {
        std::array<char, 8> txt{};
        std::snprintf(txt.data(), txt.size(), "%d", sticks[2 * s + v]);
        const f32 right = left + label_w + static_cast<f32>(v + 1) * (gap + slot_w);
        const f32 tw = measure_text(txt.data(), FontFace::Regular, em);
        push_text(right - tw, ty, txt.data(), FontFace::Regular, em, rgb_to_gpu(kLogRgb, 1.0f));
      }
    }
    return;
  }

  // --- 3. Controller style (Pro / Grip / Console) ----------------------------------------------
  const f32 readouts_top = iy + (kInputTextTop + 1.0f + 9.0f * kInputCellHt) * sc;
  if (have_pic) {
    const auto& geom = kCtrlPics[static_cast<usize>(dev)];
    const f32 shoulder_row = kInputCellHt * sc;
    const f32 area_x = ix + kInputCellW * sc;
    const f32 area_w = iw - 2.0f * kInputCellW * sc;
    const f32 area_y = iy + shoulder_row + 2.0f * sc;
    const f32 area_h = readouts_top - area_y - sc;
    const f32 cw = static_cast<f32>(geom.crop[2] - geom.crop[0]);
    const f32 ch = static_cast<f32>(geom.crop[3] - geom.crop[1]);
    const f32 k = (area_w / cw < area_h / ch) ? (area_w / cw) : (area_h / ch);
    const f32 px = area_x + (area_w - cw * k) * 0.5f;
    const f32 py = area_y + (area_h - ch * k) * 0.5f;
    auto on_x = [&](f32 ux) -> f32 { return px + (ux - static_cast<f32>(geom.crop[0])) * k; };
    auto on_y = [&](f32 uy) -> f32 { return py + (uy - static_cast<f32>(geom.crop[1])) * k; };

    // Base controller picture.
    const f32 pic_st[4] = {
        static_cast<f32>(geom.crop[0]) / kCtrlPicW,
        static_cast<f32>(geom.crop[1]) / kCtrlPicH,
        static_cast<f32>(geom.crop[2]) / kCtrlPicW,
        static_cast<f32>(geom.crop[3]) / kCtrlPicH,
    };
    push_ctrl_image(dev, px, py, cw * k, ch * k, pic_st, GpuColor{1.0f, 1.0f, 1.0f, 1.0f});

    // Moving & clicking stick caps cut from the picture.
    constexpr u32 kClickBit[2] = {app::btn::L3, app::btn::R3};
    for (int s = 0; s < 2; ++s) {
      const f32 press = stick_pressed_ease(s, (pad.buttons & kClickBit[s]) != 0);
      const i32 tx = sticks[2 * s];
      const i32 ty_s = sticks[2 * s + 1];
      if (tx == 0 && ty_s == 0 && press <= 0.0f)
        continue;
      const f32 cx = geom.stick_x[s];
      const f32 cy = geom.stick_y[s];
      const f32 r = geom.stick_r;
      const f32 under = static_cast<f32>(geom.under_stick) / 255.0f;
      draw_disc(on_x(cx), on_y(cy), (r + 1.0f) * k, GpuColor{under, under, under, 1.0f});
      const f32 scale = 1.0f - 0.08f * press;
      const f32 shade = 1.0f - 0.22f * press;
      const f32 mx = on_x(cx + static_cast<f32>(tx) * geom.travel / 100.0f);
      const f32 my = on_y(cy - static_cast<f32>(ty_s) * geom.travel / 100.0f);
      const f32 R = r * k * scale;
      const int rows = static_cast<int>(2.0f * R + 1.0f);
      for (int j = 0; j < rows; ++j) {
        const f32 top = my - R + static_cast<f32>(j);
        const f32 dy = top + 0.5f - my;
        if (dy * dy >= R * R) continue;
        const f32 half = fast_sqrt(R * R - dy * dy);
        const f32 h = (top + 1.0f > my + R) ? (my + R - top) : 1.0f;
        const f32 sx0 = cx - half / (k * scale);
        const f32 sx1 = cx + half / (k * scale);
        const f32 sy0 = cy + (top - my) / (k * scale);
        const f32 sy1 = cy + (top + h - my) / (k * scale);
        const f32 st[4] = {sx0 / kCtrlPicW, sy0 / kCtrlPicH, sx1 / kCtrlPicW, sy1 / kCtrlPicH};
        push_ctrl_image(dev, mx - half, top, 2.0f * half, h, st,
                        GpuColor{shade, shade, shade, 1.0f});
      }
      const i32 ring = static_cast<i32>(2.0f * R + 0.5f);
      f32 line = geom.stick_line * k * scale;
      if (line < 1.0f) line = 1.0f;
      const u32 rkey = 0x91000000u ^ (static_cast<u32>(dev) << 20) ^
                       (static_cast<u32>(ring) << 8) ^ static_cast<u32>(line * 16.0f);
      if (const AtlasEntry* ae = get_or_paint_shape_arg(rkey, ring, ring, paint_cap_ring, &line)) {
        push_atlas_entry(ae, mx - static_cast<f32>(ring) * 0.5f, my - static_cast<f32>(ring) * 0.5f,
                         static_cast<f32>(ring), static_cast<f32>(ring),
                         GpuColor{0.0f, 0.0f, 0.0f, 0.90f});
      }
    }

    // Lit held buttons on the controller picture.
    if (pad.show_buttons) {
      auto light_spot = [&](CtrlSpot sp) {
        const f32 r = static_cast<f32>(sp.r) * k;
        draw_disc(on_x(static_cast<f32>(sp.x)), on_y(static_cast<f32>(sp.y)), r < 1.5f ? 1.5f : r,
                  rgb_to_gpu(kNormalRgb, kHeldAlpha));
      };
      constexpr u32 kAbxyBits[4] = {app::btn::A, app::btn::B, app::btn::X, app::btn::Y};
      for (int i = 0; i < 4; ++i) {
        if ((pad.buttons & kAbxyBits[i]) != 0)
          light_spot(geom.abxy[i]);
      }
      if ((pad.buttons & app::btn::Minus) != 0) light_spot(geom.minus);
      if ((pad.buttons & app::btn::Plus) != 0) light_spot(geom.plus);

      constexpr u32 kDpadBits[4] = {app::btn::DUp, app::btn::DDown, app::btn::DLeft, app::btn::DRight};
      for (int dir = 0; dir < 4; ++dir) {
        if ((pad.buttons & kDpadBits[dir]) == 0) continue;
        if (geom.cross) {
          const f32 hw = geom.arm_half, len = geom.arm_len, inner = hw + 2.0f;
          f32 x0 = 0, y0 = 0, x1 = 0, y1 = 0;
          if (dir == 0) { x0 = geom.cross_x - hw; x1 = geom.cross_x + hw; y0 = geom.cross_y - len; y1 = geom.cross_y - inner; }
          else if (dir == 1) { x0 = geom.cross_x - hw; x1 = geom.cross_x + hw; y0 = geom.cross_y + inner; y1 = geom.cross_y + len; }
          else if (dir == 2) { x0 = geom.cross_x - len; x1 = geom.cross_x - inner; y0 = geom.cross_y - hw; y1 = geom.cross_y + hw; }
          else { x0 = geom.cross_x + inner; x1 = geom.cross_x + len; y0 = geom.cross_y - hw; y1 = geom.cross_y + hw; }
          const i32 aw = static_cast<i32>((x1 - x0) * k + 0.5f);
          const i32 ah = static_cast<i32>((y1 - y0) * k + 0.5f);
          if (aw >= 2 && ah >= 2) {
            const u32 akey = 0x92000000u ^ (static_cast<u32>(dir) << 20) ^
                             (static_cast<u32>(aw) << 10) ^ static_cast<u32>(ah);
            if (const AtlasEntry* ae = get_or_paint_shape_arg(akey, aw, ah, paint_pad_arm, &dir)) {
              push_atlas_entry(ae, on_x(x0), on_y(y0), static_cast<f32>(aw), static_cast<f32>(ah),
                               rgb_to_gpu(kNormalRgb, kHeldAlpha));
            }
          }
        } else {
          light_spot(geom.dpad[dir]);
        }
      }

      if (geom.bands) {
        for (int side = 0; side < 2; ++side) {
          const u32 bit = side == 0 ? app::btn::L : app::btn::R;
          if ((pad.buttons & bit) == 0) continue;
          f32 bx0 = 1e9f, bx1 = -1e9f, by0 = 1e9f, by1 = -1e9f;
          for (const auto& q : kProLBand) {
            if (q.x < bx0) bx0 = q.x;
            if (q.x > bx1) bx1 = q.x;
            if (q.y < by0) by0 = q.y;
            if (q.y > by1) by1 = q.y;
          }
          const i32 bw = static_cast<i32>((bx1 - bx0) * k + 1.5f);
          const i32 bh = static_cast<i32>((by1 - by0) * k + 1.5f);
          if (bw >= 2 && bh >= 2) {
            const BandPaintArg barg{bx0, by0, k, side == 1};
            const f32 left = side ? (kCtrlPicW - bx1) : bx0;
            const u32 bkey = 0x93000000u ^ (static_cast<u32>(side) << 20) ^
                             (static_cast<u32>(bw) << 10) ^ static_cast<u32>(bh);
            if (const AtlasEntry* ae = get_or_paint_shape_arg(bkey, bw, bh, paint_pad_band, &barg)) {
              push_atlas_entry(ae, on_x(left), on_y(by0), static_cast<f32>(bw),
                               static_cast<f32>(bh), rgb_to_gpu(kNormalRgb, kHeldAlpha));
            }
          }
        }
      }

      // Shoulder glyphs above the picture: ZL/ZR always, and L/R when not drawn as bands.
      const RasterGlyph* zl_g = game_font_glyph(FontFace::Glyphs, glyph::kBtnZL, gem);
      const f32 step = zl_g ? static_cast<f32>(zl_g->w) * 1.15f : static_cast<f32>(gem) * 0.8f;
      const f32 gy = iy + shoulder_row * 0.5f + sc;
      for (int side = 0; side < 2; ++side) {
        const u32 in_bit = side ? app::btn::R : app::btn::L;
        const u32 out_bit = side ? app::btn::ZR : app::btn::ZL;
        const u32 in_cp = side ? glyph::kBtnR : glyph::kBtnL;
        const u32 out_cp = side ? glyph::kBtnZR : glyph::kBtnZL;
        const f32 sx = on_x(static_cast<f32>(geom.shoulder[side]));
        f32 ox = geom.bands ? sx : (sx + (side ? step : -step));
        if (ox - step * 0.5f < area_x) ox = area_x + step * 0.5f;
        if (ox + step * 0.5f > area_x + area_w) ox = area_x + area_w - step * 0.5f;
        if (!geom.bands) {
          draw_centred_glyph(in_cp, gem, sx, gy,
                             rgb_to_gpu(kNormalRgb, (pad.buttons & in_bit) ? 1.0f : 0.38f), shadow);
        }
        draw_centred_glyph(out_cp, gem, ox, gy,
                           rgb_to_gpu(kNormalRgb, (pad.buttons & out_bit) ? 1.0f : 0.38f), shadow);
      }
    }

    // Stick readouts "%d, %d" centered under each shown stick (or side-by-side if close).
    const f32 ty = readouts_top + (kInputCellHt * sc - static_cast<f32>(em)) * 0.5f;
    const f32 widest = measure_text("-100, -100", FontFace::Regular, em);
    const f32 gap = static_cast<f32>(em) * 1.2f;
    f32 at[2] = {on_x(geom.stick_x[0]), on_x(geom.stick_x[1])};
    if (pad.show_lstick && pad.show_rstick && at[1] - at[0] < widest + gap) {
      const f32 mid = on_x(static_cast<f32>(geom.crop[0] + geom.crop[2]) * 0.5f);
      at[0] = mid - (widest + gap) * 0.5f;
      at[1] = mid + (widest + gap) * 0.5f;
    }
    const bool show_s[2] = {pad.show_lstick, pad.show_rstick};
    for (int s = 0; s < 2; ++s) {
      if (!show_s[s]) continue;
      std::array<char, 16> txt{};
      std::snprintf(txt.data(), txt.size(), "%d, %d", sticks[2 * s], sticks[2 * s + 1]);
      const f32 tw = measure_text(txt.data(), FontFace::Regular, em);
      f32 left = at[s] - tw * 0.5f;
      if (at[s] - widest * 0.5f < area_x)
        left = area_x;
      else if (at[s] + widest * 0.5f > area_x + area_w)
        left = area_x + area_w - tw;
      push_text(left, ty, txt.data(), FontFace::Regular, em, rgb_to_gpu(kLogRgb, 1.0f));
    }
    return;
  }

  // Fallback controller view (when controller pictures aren't cached): exact master glyph layout.
  const f32 ox = ix + kInputCellW * sc;
  const f32 oy = iy + (kInputTextTop + 1.0f) * sc;
  if (pad.show_buttons) {
    constexpr struct { u32 bit; f32 col; f32 row; u32 cp; } kPadGlyphs[] = {
        {app::btn::ZL, 2.0f, 0.5f, glyph::kBtnZL},    {app::btn::L, 4.5f, 0.5f, glyph::kBtnL},
        {app::btn::R, 16.5f, 0.5f, glyph::kBtnR},     {app::btn::ZR, 19.0f, 0.5f, glyph::kBtnZR},
        {app::btn::Minus, 8.5f, 2.5f, glyph::kMinus}, {app::btn::Plus, 12.5f, 2.5f, glyph::kPlus},
        {app::btn::X, 16.5f, 2.5f, glyph::kBtnX},     {app::btn::Y, 14.5f, 3.5f, glyph::kBtnY},
        {app::btn::A, 18.5f, 3.5f, glyph::kBtnA},     {app::btn::B, 16.5f, 4.5f, glyph::kBtnB},
    };
    for (const auto& b : kPadGlyphs) {
      draw_centred_glyph(b.cp, gem, ox + b.col * kInputCellW * sc, oy + b.row * kInputCellHt * sc,
                         rgb_to_gpu(kNormalRgb, (pad.buttons & b.bit) ? 1.0f : 0.38f), shadow);
    }
    // D-pad glyph + lit held arms.
    const f32 dx = ox + 64.0f * sc;
    const f32 dy = oy + 56.0f * sc;
    const u32 dmask = app::btn::DUp | app::btn::DDown | app::btn::DLeft | app::btn::DRight;
    if ((pad.buttons & dmask) == 0) {
      draw_centred_glyph(glyph::kDpad, gem * 2, dx, dy, rgb_to_gpu(kNormalRgb, 0.38f), shadow);
    } else {
      if (pad.buttons & app::btn::DUp) draw_centred_glyph(glyph::kDpadUp, gem * 2, dx, dy, rgb_to_gpu(kNormalRgb, 1.0f), shadow);
      if (pad.buttons & app::btn::DDown) draw_centred_glyph(glyph::kDpadDown, gem * 2, dx, dy, rgb_to_gpu(kNormalRgb, 1.0f), shadow);
      if (pad.buttons & app::btn::DLeft) draw_centred_glyph(glyph::kDpadLeft, gem * 2, dx, dy, rgb_to_gpu(kNormalRgb, 1.0f), shadow);
      if (pad.buttons & app::btn::DRight) draw_centred_glyph(glyph::kDpadRight, gem * 2, dx, dy, rgb_to_gpu(kNormalRgb, 1.0f), shadow);
    }
  }
  constexpr f32 kFallbackSticks[2][2] = {{36.0f, 36.0f}, {96.0f, 56.0f}};
  constexpr u32 kClickBit[2] = {app::btn::L3, app::btn::R3};
  for (int k = 0; k < 2; ++k) {
    const f32 cx = kFallbackSticks[k][0], cy = kFallbackSticks[k][1];
    if ((pad.buttons & kClickBit[k]) != 0)
      draw_disc(ox + cx * sc, oy + cy * sc, 10.0f * sc, rgb_to_gpu(kNormalRgb, 0.30f));
    draw_mini_shape(0, false, ox, oy, cx - 10.0f, cy - 10.0f, cx + 10.0f, cy + 10.0f, sc,
                    rgb_to_gpu(kNormalRgb, 0.55f), shadow);
    const f32 sx = ox + (cx + static_cast<f32>(sticks[2 * k]) * 7.0f / 100.0f) * sc;
    const f32 sy = oy + (cy - static_cast<f32>(sticks[2 * k + 1]) * 7.0f / 100.0f) * sc;
    draw_disc(sx, sy, 2.3f * sc, rgb_to_gpu(kNormalRgb, 1.0f));
  }
  const f32 ty = readouts_top + (kInputCellHt * sc - static_cast<f32>(em)) * 0.5f;
  if (pad.show_lstick) {
    std::array<char, 20> buf{};
    std::snprintf(buf.data(), buf.size(), "L%4d%4d", sticks[0], sticks[1]);
    push_text(ox + 1.0f * kInputCellW * sc, ty, buf.data(), FontFace::Regular, em,
              rgb_to_gpu(kLogRgb, 1.0f));
  }
  if (pad.show_rstick) {
    std::array<char, 20> buf{};
    std::snprintf(buf.data(), buf.size(), "R%4d%4d", sticks[2], sticks[3]);
    push_text(ox + 11.0f * kInputCellW * sc, ty, buf.data(), FontFace::Regular, em,
              rgb_to_gpu(kLogRgb, 1.0f));
  }
}

void emit_guide_gpu(const GuideFrame& guide, i32 tex_w, i32 tex_h, f32 fp_px,
                    f32 opacity) noexcept {
  if (!guide.visible || guide.alpha <= 0.01f)
    return;
  const std::string_view text(guide.text.data());
  if (text.empty())
    return;
  const i32 px_h = static_cast<i32>(9.0f * fp_px + 0.5f);
  const f32 row_h = 14.0f * fp_px;
  const f32 pad_em = 0.9f * static_cast<f32>(px_h);
  const f32 fade_em = 2.5f * static_cast<f32>(px_h);
  const GpuColor tc = rgb_to_gpu(kNormalRgb, guide.alpha);
  const GpuColor bc = rgb_to_gpu(kSelectedRgb, guide.alpha);

  std::string_view lines[3]{};
  f32 widths[3]{};
  int n = 0;
  usize pos = 0;
  f32 max_w = 0.0f;
  while (pos < text.size() && n < 3) {
    const usize nl = text.find('\n', pos);
    lines[n] = (nl == std::string_view::npos) ? sv_slice(text, pos) : sv_slice(text, pos, nl - pos);
    widths[n] = draw_or_measure_rich_text(0.0f, 0.0f, lines[n], FontFace::Regular, px_h, tc, bc, false);
    if (widths[n] > max_w) max_w = widths[n];
    ++n;
    if (nl == std::string_view::npos)
      break;
    pos = nl + 1;
  }
  if (n == 0)
    return;

  const f32 band_w = max_w + (pad_em + fade_em) * 2.0f;
  const f32 band_h = static_cast<f32>(n) * row_h + 6.0f * fp_px;
  const f32 bx = (static_cast<f32>(tex_w) - band_w) * 0.5f;
  const f32 by = static_cast<f32>(tex_h) - band_h - 6.0f * fp_px;
  draw_band(bx, by, band_w, band_h, fade_em, fade_em, 0.0f, 0.0f, opacity * guide.alpha);
  for (int i = 0; i < n; ++i) {
    const f32 lx = (static_cast<f32>(tex_w) - widths[i]) * 0.5f;
    const f32 ly = by + 3.0f * fp_px + static_cast<f32>(i) * row_h + (row_h - static_cast<f32>(px_h)) * 0.5f;
    (void)draw_or_measure_rich_text(lx, ly, lines[i], FontFace::Regular, px_h, tc, bc, true);
  }
}

void emit_splash_and_logs_gpu(const SplashState& splash, const LogFrame& logs,
                              f32 bottom_right_offset, i32 tex_w, i32 tex_h, f32 fp_px) noexcept {
  const i32 px_h = static_cast<i32>(9.0f * fp_px + 0.5f);
  const f32 row_h = 11.5f * fp_px;
  const f32 margin = 16.0f * fp_px;
  f32 cur_bottom = static_cast<f32>(tex_h) - margin - bottom_right_offset;

  // Bottom-right on-screen log notices (no background, right-aligned, fading row by row).
  for (usize i = 0; i < logs.count && i < logs.entries.size(); ++i) {
    const auto& e = logs.entries[i];
    const std::string_view t(e.text.data());
    if (t.empty())
      continue;
    f32 fade = 1.0f;
    const u16 solid = e.max_frames / 2u;
    if (e.max_frames > solid && e.age_frames > solid)
      fade = clampf(static_cast<f32>(e.max_frames - e.age_frames) /
                        static_cast<f32>(e.max_frames - solid),
                    0.0f, 1.0f);
    cur_bottom -= row_h;
    const f32 tw = measure_text(t, FontFace::Regular, px_h);
    push_text(static_cast<f32>(tex_w) - margin - tw, cur_bottom, t, FontFace::Regular, px_h,
              rgb_to_gpu(e.rgb ? e.rgb : kLogRgb, fade));
  }

  // Master startup splash: bottom-right, NO background, exact master colors & button-glyph prompt.
  if (splash.visible && splash.alpha > 0.01f) {
    const struct { std::string_view s; u32 col; } lines[5] = {
        {splash.title.data(), kDimRgb},
        {splash.date.data(), kDimRgb},
        {splash.url.data(), kLogRgb},
        {"", kLogRgb},
        {splash.prompt.data(), kNormalRgb},
    };
    for (int i = 4; i >= 0; --i) {
      cur_bottom -= row_h;
      if (lines[i].s.empty())
        continue;
      const GpuColor tc = rgb_to_gpu(lines[i].col, splash.alpha);
      const GpuColor bc = rgb_to_gpu(kSelectedRgb, splash.alpha);
      const f32 tw = draw_or_measure_rich_text(0.0f, cur_bottom, lines[i].s, FontFace::Regular,
                                               px_h, tc, bc, false);
      (void)draw_or_measure_rich_text(static_cast<f32>(tex_w) - margin - tw, cur_bottom, lines[i].s,
                                      FontFace::Regular, px_h, tc, bc, true);
    }
  }
}

void emit_pause_icon_gpu(const PauseIconState& pause, i32 tex_w, i32 tex_h, f32 fp_px) noexcept {
  if (!pause.visible)
    return;
  const f32 h = 17.0f * fp_px;
  const f32 x = static_cast<f32>(tex_w) * 0.035f;
  const f32 y = static_cast<f32>(tex_h) * 0.045f;
  const f32 sh = 1.5f * fp_px;
  const GpuColor shadow{0.0f, 0.0f, 0.0f, 0.50f};
  const GpuColor fg = rgb_to_gpu(kPauseRgb, 0.96f);
  if (pause.stepping) {
    // Stepping: play triangle approximated with 5 horizontal tapering bars.
    const f32 w = h * 0.85f;
    for (int i = 0; i < 6; ++i) {
      const f32 frac = 1.0f - static_cast<f32>(i) / 6.0f;
      const f32 bh = h * frac;
      const f32 bx = x + w * (static_cast<f32>(i) / 6.0f);
      const f32 by = y + (h - bh) * 0.5f;
      push_rect(bx + sh, by + sh, w / 6.0f + 0.5f, bh, shadow);
      push_rect(bx, by, w / 6.0f + 0.5f, bh, fg);
    }
  } else {
    const f32 bw = h * 0.28f;
    const f32 gap = h * 0.22f;
    push_rect(x + sh, y + sh, bw, h, shadow);
    push_rect(x + bw + gap + sh, y + sh, bw, h, shadow);
    push_rect(x, y, bw, h, fg);
    push_rect(x + bw + gap, y, bw, h, fg);
  }
}

void emit_watch_panel_gpu(const TextPanel& panel) noexcept {
  if (!panel.visible || panel.cols == 0 || panel.rows == 0)
    return;

  const i32 font_px = 16 + (panel.scale - 1) * 3;
  const f32 row_h = static_cast<f32>(font_px + 7);
  const f32 pad_x = 18.0f;
  const f32 pad_y = 12.0f;

  f32 max_w = 140.0f;
  usize used_rows = 0;
  for (usize r = 0; r < panel.rows && r < kPanelRows; ++r) {
    char raw[kPanelCols + 1]{};
    usize len = 0;
    for (usize c = 0; c < panel.cols && c < kPanelCols; ++c) {
      const char ch = panel.cells[r * kPanelCols + c].ch
                          ? static_cast<char>(panel.cells[r * kPanelCols + c].ch)
                          : ' ';
      raw[c] = ch;
      if (ch != ' ')
        len = c + 1;
    }
    if (len > 0) {
      used_rows = r + 1;
      const f32 w = measure_text(std::string_view(raw, len), FontFace::Regular, font_px);
      if (w > max_w)
        max_w = w;
    }
  }
  if (used_rows == 0)
    return;

  const f32 panel_w = max_w + pad_x * 2.0f;
  const f32 panel_h = static_cast<f32>(used_rows) * row_h + pad_y * 2.0f;
  const f32 px = static_cast<f32>(panel.x);
  const f32 py = static_cast<f32>(panel.y);

  draw_band(px - 10.0f, py - 8.0f, panel_w + 34.0f, panel_h + 16.0f, 14.0f, 32.0f, 10.0f, 10.0f,
            0.70f);

  for (usize r = 0; r < used_rows; ++r) {
    char raw[kPanelCols + 1]{};
    usize len = 0;
    for (usize c = 0; c < panel.cols && c < kPanelCols; ++c) {
      const char ch = panel.cells[r * kPanelCols + c].ch
                          ? static_cast<char>(panel.cells[r * kPanelCols + c].ch)
                          : ' ';
      raw[c] = ch;
      if (ch != ' ')
        len = c + 1;
    }
    if (len == 0)
      continue;
    const f32 ry = py + pad_y + static_cast<f32>(r) * row_h;
    const u32 col = r == 0 ? kTitleRgb : kNormalRgb;
    (void)draw_or_measure_rich_text(px + pad_x, ry, std::string_view(raw, len), FontFace::Regular,
                                    font_px, rgb_to_gpu(col, 1.0f), rgb_to_gpu(kSelectedRgb, 1.0f),
                                    true);
  }
}

void write_element(u8* dst, const Quad& q) noexcept {
  f32 e[kElementWords]{};
  e[0] = q.m00;
  e[1] = q.m01;
  e[3] = q.x;
  e[4] = q.m10;
  e[5] = q.m11;
  e[7] = q.y;
  for (int i = 0; i < 4; ++i) {
    e[12 + 4 * i] = q.c[i].r;
    e[13 + 4 * i] = q.c[i].g;
    e[14 + 4 * i] = q.c[i].b;
    e[15 + 4 * i] = q.c[i].a;
  }
  e[28] = q.w;
  e[29] = q.h;
  if (q.textured) {
    e[32] = q.u0; e[33] = q.v0;
    e[34] = q.u1; e[35] = q.v0;
    e[36] = q.u0; e[37] = q.v1;
    e[38] = q.u1; e[39] = q.v1;
  }
  e[40] = 1.0f;
  e[43] = 1.0f;
  std::memcpy(dst, e, sizeof(e));
}

}  // namespace

bool gpu_ui_init(NvnDevice* device, NvnGetProcFn get_proc) noexcept {
  if (g_ready)
    return true;
  if (g_failed || !device || !get_proc)
    return false;

  const auto* p_solid = ui_shader_program(UiProgram::Solid);
  const auto* p_tex = ui_shader_program(UiProgram::Texture);
  if (!p_solid || !p_tex || !game_font_ready())
    return false;

  g_dev = device;
  if (!load_procs(device, get_proc)) {
    g_failed = true;
    platform::log_raw("gpu_ui: missing NVN procs");
    return false;
  }

  // 1. Shader code pool + NVN programs.
  const UiShaderProgram* progs[2] = {p_solid, p_tex};
  usize code_off[2][2]{};
  usize code_total = 0;
  for (int i = 0; i < 2; ++i) {
    code_total = round_up(code_total, kCodeAlign);
    code_off[i][0] = code_total;
    code_total += progs[i]->vertex.code_size;
    code_total = round_up(code_total, kCodeAlign);
    code_off[i][1] = code_total;
    code_total += progs[i]->fragment.code_size;
  }
  code_total = round_up(code_total + kCodePadding, kPage);
  g_code_mem = GameBuf::alloc(code_total, kPage);
  if (!g_code_mem || !make_pool(&g_code_pool, g_code_mem.data(), code_total,
                                (NvnPoolFlag::CpuUncached | NvnPoolFlag::GpuCached |
                                 NvnPoolFlag::ShaderCode)
                                    .raw())) {
    g_failed = true;
    platform::log_raw("gpu_ui: failed to create shader code pool");
    return false;
  }
  const NvnAddr code_gpu = g.pool.address(&g_code_pool);
  for (int i = 0; i < 2; ++i) {
    std::memcpy(g_code_mem.data() + code_off[i][0], progs[i]->vertex.code,
                progs[i]->vertex.code_size);
    std::memcpy(g_code_mem.data() + code_off[i][1], progs[i]->fragment.code,
                progs[i]->fragment.code_size);
    const ShaderData sd[2] = {
        {code_gpu + code_off[i][0], progs[i]->vertex.control},
        {code_gpu + code_off[i][1], progs[i]->fragment.control},
    };
    if (!g.program_init(&g_programs[i], device) || !g.program_set_shaders(&g_programs[i], 2, sd)) {
      g_failed = true;
      platform::log_raw("gpu_ui: nvnProgramSetShaders failed");
      return false;
    }
  }

  // 2. Atlas texture builders to measure size/alignment (RG8 glyph atlas + RGBA8 icon atlas).
  NvnObj tb{};
  g.tb_device(&tb, device);
  g.tb_defaults(&tb);
  g.tb_target(&tb, kTarget2D);
  g.tb_format(&tb, kFmtRg8);
  g.tb_size(&tb, kAtlasW, kAtlasH);
  g.tb_levels(&tb, 1);
  g.tb_flags(&tb, 0);
  g.tb_swizzle(&tb, kSwizzleR, kSwizzleR, kSwizzleR, kSwizzleG);
  const usize atlas_size = g.tb_storage_size(&tb);
  const usize atlas_align = g.tb_storage_align(&tb);

  NvnObj icon_tb{};
  g.tb_device(&icon_tb, device);
  g.tb_defaults(&icon_tb);
  g.tb_target(&icon_tb, kTarget2D);
  g.tb_format(&icon_tb, kFmtRgba8);
  g.tb_size(&icon_tb, kIconAtlasW, kIconAtlasH);
  g.tb_levels(&icon_tb, 1);
  g.tb_flags(&icon_tb, 0);
  g.tb_swizzle(&icon_tb, kSwizzleR, kSwizzleG, kSwizzleB, kSwizzleA);
  const usize icon_atlas_size = g.tb_storage_size(&icon_tb);
  const usize icon_atlas_align = g.tb_storage_align(&icon_tb);

  // 3. Layout unified GPU data pool.
  usize at = 0;
  g_off_vertices = at; at += kUniformSize;
  g_off_shadow = at; at += kUniformSize;
  g_off_material = at; at += kUniformSize;
  g_off_view = at; at += kSlots * kUniformSize;
  at = round_up(at, kPage);
  const usize tex_desc = static_cast<usize>(dev_info(kInfoTexDescSize, 32));
  const usize smp_desc = static_cast<usize>(dev_info(kInfoSmpDescSize, 32));
  const int our_tex_id = dev_info(kInfoReservedTex, 256);
  const int our_smp_id = dev_info(kInfoReservedSmp, 256);
  g_off_textures = at; at += static_cast<usize>(kPoolEntries) * tex_desc;
  at = round_up(at, kPage);
  g_off_samplers = at; at += static_cast<usize>(kPoolEntries) * smp_desc;
  at = round_up(at, kPage);
  g_off_elements = at; at += kSlots * kMaxQuads * kElementSize;
  g_off_staging = at; at += kAtlasStride * static_cast<usize>(kAtlasH);
  g_off_icon_staging = at; at += static_cast<usize>(kIconSizePx * kIconSizePx * 4);
  at = round_up(at, atlas_align > kPage ? atlas_align : kPage);
  g_off_atlas = at; at += atlas_size;
  at = round_up(at, icon_atlas_align > kPage ? icon_atlas_align : kPage);
  g_off_icon_atlas = at; at += icon_atlas_size;
  const usize data_size = round_up(at, kPage);

  g_data_mem = GameBuf::alloc(data_size, kPage);
  if (!g_data_mem ||
      !make_pool(&g_data_pool, g_data_mem.data(), data_size,
                 (NvnPoolFlag::CpuUncached | NvnPoolFlag::GpuCached).raw())) {
    g_failed = true;
    platform::log_raw("gpu_ui: failed to allocate GPU data pool");
    return false;
  }
  std::memset(g_data_mem.data(), 0, g_off_elements);
  std::memset(g_data_mem.data() + g_off_staging, 0, kAtlasStride * static_cast<usize>(kAtlasH));
  std::memset(g_data_mem.data() + g_off_icon_staging, 0,
              static_cast<usize>(kIconSizePx * kIconSizePx * 4));
  g_data_gpu = g.pool.address(&g_data_pool);

  static constexpr f32 kCorners[8] = {0, 0, 1, 0, 0, 1, 1, 1};
  std::memcpy(g_data_mem.data() + g_off_vertices, kCorners, sizeof(kCorners));
  f32 mat[16] = {1, 1, 1, 1, 0, 0, 0, 0, 1, 1};
  const u32 discard_clear = 0x2u;
  std::memcpy(&mat[10], &discard_clear, 4);
  std::memcpy(g_data_mem.data() + g_off_material, mat, sizeof(mat));

  g.tb_storage(&tb, &g_data_pool, static_cast<isize>(g_off_atlas));
  g.tb_storage(&icon_tb, &g_data_pool, static_cast<isize>(g_off_icon_atlas));
  NvnObj sb{};
  g.sb_device(&sb, device);
  g.sb_defaults(&sb);
  g.sb_filter(&sb, kFilterLinear, kFilterLinear);
  g.sb_wrap(&sb, kWrapClampToEdge, kWrapClampToEdge, kWrapClampToEdge);

  if (!g.texture_init(&g_atlas, &tb) || !g.texture_init(&g_icon_atlas, &icon_tb) ||
      !g.sampler_init(&g_sampler, &sb) ||
      !g.texture_pool_init(&g_texture_pool, &g_data_pool, static_cast<isize>(g_off_textures),
                           kPoolEntries) ||
      !g.sampler_pool_init(&g_sampler_pool, &g_data_pool, static_cast<isize>(g_off_samplers),
                           kPoolEntries)) {
    g_failed = true;
    platform::log_raw("gpu_ui: failed to init atlas/sampler/descriptor pools");
    return false;
  }
  g_our_tex_id = our_tex_id;
  g_our_smp_id = our_smp_id;
  g.texture_pool_register(&g_texture_pool, our_tex_id, &g_atlas, nullptr);
  g.texture_pool_register(&g_texture_pool, our_tex_id + 1, &g_icon_atlas, nullptr);
  g.sampler_pool_register(&g_sampler_pool, our_smp_id, &g_sampler);
  g_atlas_handle = g.texture_handle(device, our_tex_id, our_smp_id);
  g_icon_handle = g.texture_handle(device, our_tex_id + 1, our_smp_id);

  // 4. Static pipeline states.
  g.blend_defaults(&g_blend);
  g.blend_target(&g_blend, 0);
  g.blend_func(&g_blend, kBlendSrcAlpha, kBlendOneMinusSrcAlpha, kBlendSrcAlpha,
               kBlendOneMinusSrcAlpha);
  g.blend_equation(&g_blend, kBlendAdd, kBlendAdd);

  g.colour_defaults(&g_colour);
  g.colour_blend_enable(&g_colour, 0, true);
  g.channel_defaults(&g_channels);
  g.multisample_defaults(&g_multisample);
  g.polygon_defaults(&g_polygon);
  g.polygon_cull(&g_polygon, kFaceNone);
  g.depth_defaults(&g_depth);
  g.depth_test(&g_depth, false);
  g.depth_write(&g_depth, false);

  for (int a = 0; a < 2; ++a) {
    g.attrib_defaults(&g_attribs[a]);
    g.attrib_format(&g_attribs[a], kFmtRg32f, 0);
    g.attrib_stream(&g_attribs[a], 0);
  }
  g.stream_defaults(&g_streams[0]);
  g.stream_stride(&g_streams[0], 8);

  g_ready = true;
  platform::log_raw("gpu_ui: NVN MergeShader + ClarimoUDPE Native UI ready");
  return true;
}

bool gpu_ui_ready() noexcept { return g_ready; }

GpuColor rgba_to_gpu(u32 rgba) noexcept {
  return GpuColor{
      .r = static_cast<f32>((rgba >> 16) & 0xFFu) / 255.0f,
      .g = static_cast<f32>((rgba >> 8) & 0xFFu) / 255.0f,
      .b = static_cast<f32>(rgba & 0xFFu) / 255.0f,
      .a = static_cast<f32>((rgba >> 24) & 0xFFu) / 255.0f,
  };
}

class GpuUiCanvas final : public IUiCanvas {
 public:
  void fill_rect(i32 x, i32 y, i32 w, i32 h, u32 rgba) noexcept override {
    push_rect(static_cast<f32>(x), static_cast<f32>(y), static_cast<f32>(w), static_cast<f32>(h),
              rgba_to_gpu(rgba));
  }

  void draw_band(i32 x, i32 y, i32 w, i32 h, u32 rgba, i32 feather) noexcept override {
    const f32 fw = feather > 0 ? static_cast<f32>(feather) : 0.0f;
    const f32 alpha = static_cast<f32>((rgba >> 24) & 0xFFu) / 255.0f;
    gz::render::draw_band(static_cast<f32>(x), static_cast<f32>(y), static_cast<f32>(w),
                          static_cast<f32>(h), fw, fw, 0.0f, 0.0f, alpha);
  }

  void draw_text(i32 x, i32 y, std::string_view text, u32 rgba, i32 scale) noexcept override {
    const i32 px_h = (scale > 0 ? scale : 2) * 11;
    const GpuColor col = rgba_to_gpu(rgba);
    (void)draw_or_measure_rich_text(static_cast<f32>(x), static_cast<f32>(y), text,
                                    FontFace::Regular, px_h, col, col, true);
  }
};

void paint_line_profile(u8* base, i32 ax, i32 ay, i32 w, i32 h) noexcept {
  // Smooth symmetric vertical line profile (matching master gpuui.c paint_line_profile).
  const f32 mid = static_cast<f32>(h) * 0.5f;
  for (i32 y = 0; y < h; ++y) {
    const f32 d = (static_cast<f32>(y) + 0.5f - mid) / mid;
    const f32 ad = d < 0.0f ? -d : d;
    // Solid core up to 0.5, smooth falloff to 0 at 1.0.
    f32 a = 1.0f;
    if (ad >= 1.0f) {
      a = 0.0f;
    } else if (ad > 0.5f) {
      const f32 t = (1.0f - ad) / 0.5f;
      a = smooth(t);
    }
    const u8 alpha = static_cast<u8>(clampf(a, 0.0f, 1.0f) * 255.0f + 0.5f);
    u8* row = base + static_cast<usize>(ay + y) * kAtlasStride + static_cast<usize>(ax) * 2u;
    for (i32 x = 0; x < w; ++x) {
      row[static_cast<usize>(x) * 2u] = 255u;
      row[static_cast<usize>(x) * 2u + 1u] = alpha;
    }
  }
}

void paint_tri_mask(u8* base, i32 ax, i32 ay, i32 w, i32 h) noexcept {
  // Right triangle mask in [0,1]^2 where u + v <= 1, anti-aliased along the hypotenuse.
  const f32 inv_w = 1.0f / static_cast<f32>(w);
  const f32 inv_h = 1.0f / static_cast<f32>(h);
  const f32 aa = 1.25f * inv_w;
  for (i32 y = 0; y < h; ++y) {
    const f32 v = (static_cast<f32>(y) + 0.5f) * inv_h;
    u8* row = base + static_cast<usize>(ay + y) * kAtlasStride + static_cast<usize>(ax) * 2u;
    for (i32 x = 0; x < w; ++x) {
      const f32 u = (static_cast<f32>(x) + 0.5f) * inv_w;
      const f32 d = 1.0f - (u + v);
      const f32 a = clampf(d / aa + 0.5f, 0.0f, 1.0f);
      row[static_cast<usize>(x) * 2u] = 255u;
      row[static_cast<usize>(x) * 2u + 1u] = static_cast<u8>(a * 255.0f + 0.5f);
    }
  }
}

void push_line(f32 x0, f32 y0, f32 x1, f32 y1, f32 width, GpuColor col) noexcept {
  if (g_n_quads >= kMaxQuads || width <= 0.0f || col.a <= 0.001f)
    return;
  const f32 dx = x1 - x0;
  const f32 dy = y1 - y0;
  const f32 len = fast_sqrt(dx * dx + dy * dy);
  if (len < 0.01f)
    return;
  constexpr u32 kLineProfileKey = 0x51000010u;
  const auto* ae = get_or_paint_shape(kLineProfileKey, 4, 32, paint_line_profile);
  if (!ae)
    return;
  const f32 h = width * 2.0f;
  const f32 c = dx / len;
  const f32 sn = dy / len;
  Quad q{};
  q.m00 = c;
  q.m01 = -sn;
  q.m10 = sn;
  q.m11 = c;
  q.x = x0 + sn * (h * 0.5f);
  q.y = y0 - c * (h * 0.5f);
  q.w = len;
  q.h = h;
  for (int i = 0; i < 4; ++i)
    q.c[i] = col;
  const f32 sm = (static_cast<f32>(ae->x) + 2.0f) / static_cast<f32>(kAtlasW);
  q.u0 = sm;
  q.u1 = sm;
  q.v0 = static_cast<f32>(ae->y) / static_cast<f32>(kAtlasH);
  q.v1 = static_cast<f32>(ae->y + ae->h) / static_cast<f32>(kAtlasH);
  q.textured = true;
  q.tex_slot = 0;
  g_quads[g_n_quads++] = q;
}

void push_tri_2d(f32 ax, f32 ay, f32 bx, f32 by, f32 cx, f32 cy, GpuColor col) noexcept {
  if (g_n_quads >= kMaxQuads || col.a <= 0.001f)
    return;
  // Skip degenerate or huge off-screen triangles.
  const f32 area2 = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
  if (area2 > -0.25f && area2 < 0.25f)
    return;
  constexpr u32 kTriMaskKey = 0x51000011u;
  const auto* ae = get_or_paint_shape(kTriMaskKey, 32, 32, paint_tri_mask);
  if (!ae)
    return;
  Quad q{};
  q.m00 = bx - ax;
  q.m01 = cx - ax;
  q.m10 = by - ay;
  q.m11 = cy - ay;
  q.x = ax;
  q.y = ay;
  q.w = 1.0f;
  q.h = 1.0f;
  for (int i = 0; i < 4; ++i)
    q.c[i] = col;
  q.u0 = static_cast<f32>(ae->x) / static_cast<f32>(kAtlasW);
  q.u1 = static_cast<f32>(ae->x + ae->w) / static_cast<f32>(kAtlasW);
  q.v0 = static_cast<f32>(ae->y) / static_cast<f32>(kAtlasH);
  q.v1 = static_cast<f32>(ae->y + ae->h) / static_cast<f32>(kAtlasH);
  q.textured = true;
  q.tex_slot = 0;
  g_quads[g_n_quads++] = q;
}

void emit_overlay3d_gpu(const Overlay3DList& ov, i32 tex_w, i32 tex_h) noexcept {
  if (!ov.has_camera)
    return;

  // Reserve ~600 quads for menu/watches/input-display UI drawn afterwards.
  constexpr usize kOverlayQuadBudget = kMaxQuads > 640u ? (kMaxQuads - 640u) : 512u;
  const f32 sw = static_cast<f32>(tex_w);
  const f32 sh = static_cast<f32>(tex_h);
  const f32 px_scale = sh / 1080.0f;

  // 1. 3D translucent triangles (voidmap cells, guard cones, hitbox fills), near-plane clipped.
  constexpr f32 kNearW = 0.05f;
  auto to_screen = [&](const Vec4& c) -> Vec2 {
    const f32 inv = 1.0f / c.w;
    return {(c.x * inv * 0.5f + 0.5f) * sw, (0.5f - c.y * inv * 0.5f) * sh};
  };
  for (const auto& tr : ov.tris) {
    if (g_n_quads + 2u >= kOverlayQuadBudget)
      break;
    const Vec4 v[3] = {
        ov.view_proj.mul({tr.a.x, tr.a.y, tr.a.z, 1.0f}),
        ov.view_proj.mul({tr.b.x, tr.b.y, tr.b.z, 1.0f}),
        ov.view_proj.mul({tr.c.x, tr.c.y, tr.c.z, 1.0f}),
    };
    Vec4 poly[4]{};
    int n_out = 0;
    for (int i = 0; i < 3; ++i) {
      const Vec4& cur = v[i];
      const Vec4& nxt = v[(i + 1) % 3];
      const bool cur_in = cur.w >= kNearW;
      const bool nxt_in = nxt.w >= kNearW;
      if (cur_in && n_out < 4)
        poly[n_out++] = cur;
      if (cur_in != nxt_in && n_out < 4) {
        const f32 t = (kNearW - cur.w) / (nxt.w - cur.w);
        poly[n_out++] = {
            cur.x + (nxt.x - cur.x) * t,
            cur.y + (nxt.y - cur.y) * t,
            cur.z + (nxt.z - cur.z) * t,
            kNearW,
        };
      }
    }
    if (n_out < 3)
      continue;
    const GpuColor col = rgba_to_gpu(tr.rgba);
    const Vec2 p0 = to_screen(poly[0]);
    const Vec2 p1 = to_screen(poly[1]);
    const Vec2 p2 = to_screen(poly[2]);
    // Frustum reject if all vertices are far off the same side of the screen.
    auto outside = [&](const Vec2& a, const Vec2& b, const Vec2& c) {
      return (a.x < -64.0f && b.x < -64.0f && c.x < -64.0f) ||
             (a.x > sw + 64.0f && b.x > sw + 64.0f && c.x > sw + 64.0f) ||
             (a.y < -64.0f && b.y < -64.0f && c.y < -64.0f) ||
             (a.y > sh + 64.0f && b.y > sh + 64.0f && c.y > sh + 64.0f);
    };
    if (!outside(p0, p1, p2))
      push_tri_2d(p0.x, p0.y, p1.x, p1.y, p2.x, p2.y, col);
    if (n_out == 4) {
      const Vec2 p3 = to_screen(poly[3]);
      if (!outside(p0, p2, p3))
        push_tri_2d(p0.x, p0.y, p2.x, p2.y, p3.x, p3.y, col);
    }
  }

  // 2. 3D lines (smooth rotated anti-aliased GPU quads, matching master overlayui.c).
  const bool draw_glow = ov.lines.size() <= 350u;
  for (const auto& ln : ov.lines) {
    if (g_n_quads + 2u >= kOverlayQuadBudget)
      break;
    auto proj = clip_and_project_line(ov.view_proj, ln.a, ln.b, tex_w, tex_h);
    if (!proj.has_value())
      continue;
    if ((proj->a.x < -64.0f && proj->b.x < -64.0f) ||
        (proj->a.x > sw + 64.0f && proj->b.x > sw + 64.0f) ||
        (proj->a.y < -64.0f && proj->b.y < -64.0f) ||
        (proj->a.y > sh + 64.0f && proj->b.y > sh + 64.0f)) {
      continue;
    }
    const f32 w = (ln.width > 0.5f ? ln.width : 2.2f) * px_scale;
    const GpuColor col = rgba_to_gpu(ln.rgba);
    if (draw_glow && g_n_quads + 2u < kOverlayQuadBudget) {
      GpuColor glow = col;
      glow.a *= 0.22f;
      push_line(proj->a.x, proj->a.y, proj->b.x, proj->b.y, w * 3.2f, glow);
    }
    push_line(proj->a.x, proj->a.y, proj->b.x, proj->b.y, w, col);
  }

  // 3. Floating enemy HP bars (master overlayui.c style + scene_depth 4-probe occlusion).
  const u64 now = platform::monotonic_ticks();
  struct ProjectedBar {
    usize idx = 0;
    f32 sx = 0.0f;
    f32 sy = 0.0f;
    f32 dist = 0.0f;
  };
  ProjectedBar pbars[kMaxOverlayBars]{};
  usize n_pbars = 0;
  DepthBarProbe depth_probes[64]{};
  usize n_probes = 0;
  const Vec3 cam_fwd{ov.view_proj.m[3][0], ov.view_proj.m[3][1], ov.view_proj.m[3][2]};

  for (usize i = 0; i < ov.bars.size() && n_pbars < kMaxOverlayBars; ++i) {
    const auto& bar = ov.bars[i];
    const Vec4 c = ov.view_proj.mul({bar.world_pos.x, bar.world_pos.y, bar.world_pos.z, 1.0f});
    if (c.w < 0.05f)
      continue;
    const f32 inv_w = 1.0f / c.w;
    const f32 sx = (c.x * inv_w * 0.5f + 0.5f);
    const f32 sy = (0.5f - c.y * inv_w * 0.5f);
    if (sx < -0.05f || sx > 1.05f || sy < -0.05f || sy > 1.05f)
      continue;
    pbars[n_pbars++] = ProjectedBar{i, sx, sy, c.w};

    // Emit 4 depth probes along the enemy's body (25%, 50%, 75%, 100% height) for scene occlusion.
    if (!bar.xray && bar.id != 0) {
      constexpr f32 kHiddenM = 0.5f;
      constexpr f32 kHiddenShare = 0.04f;
      for (int k = 1; k <= 4 && n_probes < 64u; ++k) {
        const f32 f = static_cast<f32>(k) * 0.25f;
        const Vec3 up{
            bar.base_pos.x + (bar.world_pos.x - bar.base_pos.x) * f,
            bar.base_pos.y + (bar.world_pos.y - bar.base_pos.y) * f,
            bar.base_pos.z + (bar.world_pos.z - bar.base_pos.z) * f,
        };
        const Vec4 pc = ov.view_proj.mul({up.x, up.y, up.z, 1.0f});
        if (pc.w < 0.05f)
          continue;
        const f32 psx = (pc.x / pc.w) * 0.5f + 0.5f;
        const f32 psy = 0.5f - (pc.y / pc.w) * 0.5f;
        if (psx < 0.0f || psx > 1.0f || psy < 0.0f || psy > 1.0f)
          continue;
        const f32 margin = kHiddenM + kHiddenShare * pc.w;
        const Vec3 shifted{up.x - cam_fwd.x * margin, up.y - cam_fwd.y * margin,
                           up.z - cam_fwd.z * margin};
        const Vec4 sc = ov.view_proj.mul({shifted.x, shifted.y, shifted.z, 1.0f});
        const f32 ref_d = sc.w > 0.01f ? clampf(sc.z / sc.w, 0.0f, 1.0f) : 0.0f;
        depth_probes[n_probes++] = DepthBarProbe{bar.id, psx, psy, ref_d, pc.w};
      }
    }
  }
  scene_depth_ask_bars({depth_probes, n_probes});

  // Sort back-to-front (farthest first so nearest bar draws on top, matching master overlayui.c).
  for (usize i = 1; i < n_pbars; ++i) {
    const ProjectedBar key = pbars[i];
    usize j = i;
    while (j > 0 && pbars[j - 1].dist < key.dist) {
      pbars[j] = pbars[j - 1];
      --j;
    }
    pbars[j] = key;
  }

  const u64 freq = platform::tick_frequency();
  const u64 pulse_period = freq > 0 ? (freq * 6u / 5u) : 1u;
  const f32 pulse_t = static_cast<f32>(now % pulse_period) / static_cast<f32>(pulse_period);
  const f32 low_glow = 1.25f - 0.25f * (2.0f * (pulse_t < 0.5f ? pulse_t : 1.0f - pulse_t));

  for (usize i = 0; i < n_pbars; ++i) {
    if (g_n_quads + 24u >= kOverlayQuadBudget)
      break;
    const auto& bar = ov.bars[pbars[i].idx];
    const uptr bar_id = bar.id != 0 ? bar.id : static_cast<uptr>(bar.probe_slot + 1);
    const f32 occ = bar.xray ? 1.0f : scene_depth_bar_alpha(bar_id, now);
    if (occ <= 0.004f)
      continue;

    // Master dimensions (1080p ref): BAR_W=120, BAR_ASPECT=21/160 (~15.75px high), whole-pixel snapped.
    const f32 bw = 120.0f * px_scale;
    const f32 bh = bw * (21.0f / 160.0f);
    const f32 cx = static_cast<f32>(static_cast<i32>(pbars[i].sx * sw + 0.5f));
    const f32 x = static_cast<f32>(static_cast<i32>(cx - bw * 0.5f + 0.5f));
    const f32 y = static_cast<f32>(static_cast<i32>(pbars[i].sy * sh - bh + 0.5f));
    const f32 rim_t = (bh * 0.12f) > 1.0f ? (bh * 0.12f) : 1.0f;
    const f32 inset = bh * 0.17f;
    const f32 fx = x + inset;
    const f32 fy = y + inset;
    const f32 fw = bw - 2.0f * inset;
    const f32 fh = bh - 2.0f * inset;

    // Soft drop shadow behind meter.
    push_rect(x - 3.0f * px_scale, y - 2.5f * px_scale, bw + 6.0f * px_scale,
              bh + 5.0f * px_scale, GpuColor{0.0f, 0.0f, 0.0f, 0.42f * occ});
    // Dark grainy track (master track = {0.16, 0.13, 0.11, 0.92}).
    push_rect(x, y, bw, bh, GpuColor{0.16f, 0.13f, 0.11f, 0.92f * occ});

    const f32 hp = clampf(bar.hp_frac, 0.0f, 1.0f);
    const f32 trail = clampf(bar.trail_frac, 0.0f, 1.0f);
    // Pale gold draining damage trail (master {0.96, 0.86, 0.62}).
    if (trail > hp) {
      push_rect(fx + fw * hp, fy, fw * (trail - hp), fh,
                GpuColor{0.96f, 0.86f, 0.62f, 0.95f * occ});
    }
    // Red health fill (master {0.82, 0.17, 0.13}, pulsing gently below 25%).
    if (hp > 0.0f) {
      const f32 g = hp < 0.25f ? low_glow : 1.0f;
      push_rect(fx, fy, fw * hp, fh,
                GpuColor{clampf(0.82f * g, 0.0f, 1.0f), clampf(0.17f * g, 0.0f, 1.0f),
                         clampf(0.13f * g, 0.0f, 1.0f), occ});
    }
    // Segment dividers (master segments).
    if (bar.max_hp > 1 && bar.max_hp <= 16) {
      const GpuColor div_c{0.12f, 0.09f, 0.07f, 0.55f * occ};
      for (i32 s = 1; s < bar.max_hp; ++s) {
        const f32 sx_div = fx + fw * (static_cast<f32>(s) / static_cast<f32>(bar.max_hp));
        push_rect(sx_div, fy, 1.0f * px_scale, fh, div_c);
      }
    }
    // Warm cream/gold border frame (master rim = {0.93, 0.88, 0.76, 1}).
    const GpuColor rim{0.93f, 0.88f, 0.76f, occ};
    push_rect(x, y, bw, rim_t, rim);
    push_rect(x, y + bh - rim_t, bw, rim_t, rim);
    push_rect(x, y, rim_t, bh, rim);
    push_rect(x + bw - rim_t, y, rim_t, bh, rim);

    // Number plate above bar (master plate = {0.07, 0.06, 0.05, 0.88}, plate_rim = {0.93, 0.84, 0.58, 0.9}).
    if (!bar.label.empty()) {
      const i32 lpx = static_cast<i32>(15.0f * px_scale + 0.5f);
      const i32 use_px = lpx > 10 ? lpx : 10;
      const f32 tw = measure_text(bar.label.view(), FontFace::Bold, use_px);
      const f32 ph = 22.0f * px_scale;
      const f32 pw = tw + ph * 0.9f;
      const f32 plx = static_cast<f32>(static_cast<i32>(cx - pw * 0.5f + 0.5f));
      const f32 ply = static_cast<f32>(static_cast<i32>(y - 5.0f * px_scale - ph + 0.5f));
      const f32 pr_t = 1.2f * px_scale > 1.0f ? 1.2f * px_scale : 1.0f;
      push_rect(plx, ply, pw, ph, GpuColor{0.07f, 0.06f, 0.05f, 0.88f * occ});
      const GpuColor prim{0.93f, 0.84f, 0.58f, 0.90f * occ};
      push_rect(plx, ply, pw, pr_t, prim);
      push_rect(plx, ply + ph - pr_t, pw, pr_t, prim);
      push_rect(plx, ply, pr_t, ph, prim);
      push_rect(plx + pw - pr_t, ply, pr_t, ph, prim);
      const f32 tx = static_cast<f32>(static_cast<i32>(cx - tw * 0.5f + 0.5f));
      const f32 ty = static_cast<f32>(
          static_cast<i32>(ply + (ph - static_cast<f32>(use_px)) * 0.5f + 0.5f));
      push_text(tx, ty, bar.label.view(), FontFace::Bold, use_px, GpuColor{1.0f, 1.0f, 1.0f, occ});
    }
  }

  // 4. 3D world labels.
  for (const auto& lbl : ov.labels) {
    if (g_n_quads + 24u >= kOverlayQuadBudget)
      break;
    auto p = project_world_point(ov.view_proj, lbl.pos, tex_w, tex_h);
    if (!p.has_value())
      continue;
    if (p->x < -120.0f || p->x > sw + 120.0f || p->y < -60.0f || p->y > sh + 60.0f)
      continue;
    const i32 lpx = static_cast<i32>(18.0f * px_scale + 0.5f);
    push_text(p->x, p->y, lbl.text.view(), FontFace::Regular, lpx > 12 ? lpx : 12,
              rgba_to_gpu(lbl.rgba));
  }
}

void ensure_ctrl_textures() noexcept {
  if (g_ctrl_init_tried || !g_ready || !g_dev)
    return;
  const ControllerPicBatch* batch = game_image_controller_batch();
  if (!batch || !batch->ready || !batch->mem || batch->size == 0)
    return;
  g_ctrl_init_tried = true;
  if (!g.tb_packaged_layout || !g.pool_flush) {
    platform::log_raw("gpu_ui: NVN missing packaged layout/flush procs; controller pictures disabled");
    return;
  }
  if (!make_pool(&g_ctrl_pool, batch->mem, batch->size, kPoolCpuCached | kPoolGpuCached)) {
    platform::log_raw("gpu_ui: failed to create memory pool for controller pictures");
    return;
  }
  g.pool_flush(&g_ctrl_pool, 0, batch->size);
  int made = 0;
  for (int i = 0; i < 3; ++i) {
    const auto& im = batch->pics[static_cast<usize>(i)];
    if (im.size == 0)
      continue;
    NvnObj tb{};
    g.tb_device(&tb, g_dev);
    g.tb_defaults(&tb);
    g.tb_target(&tb, kTarget2D);
    g.tb_format(&tb, im.format);
    g.tb_size(&tb, im.width, im.height);
    g.tb_levels(&tb, 1);
    g.tb_flags(&tb, 0);
    g.tb_swizzle(&tb, im.swizzle[0], im.swizzle[1], im.swizzle[2], im.swizzle[3]);
    g.tb_packaged_layout(&tb, im.layout.data());
    g.tb_storage(&tb, &g_ctrl_pool, static_cast<isize>(im.offset));
    if (g.tb_storage_size(&tb) > im.size || !g.texture_init(&g_ctrl_tex[i], &tb)) {
      platform::log_raw("gpu_ui: failed to init controller texture");
      continue;
    }
    g.texture_pool_register(&g_texture_pool, g_our_tex_id + 2 + i, &g_ctrl_tex[i], nullptr);
    g_ctrl_handle[i] = g.texture_handle(g_dev, g_our_tex_id + 2 + i, g_our_smp_id);
    g_ctrl_ok[i] = true;
    g_descriptors_dirty = true;
    ++made;
  }
  if (made > 0)
    platform::log_raw("gpu_ui: registered controller textures in NVN");
}

bool gpu_ui_render(NvnCommandBuffer* cmd, NvnTexture* target, i32 tex_w, i32 tex_h, usize slot_idx,
                   const CpuUiFrame& frame, const Overlay3DList& ov) noexcept {
  if (!g_ready || !cmd || !target || tex_w <= 0 || tex_h <= 0)
    return false;
  ensure_ctrl_textures();
  const bool has_3d = ov.has_camera && (!ov.lines.empty() || !ov.bars.empty() || !ov.labels.empty());
  const bool has_ui = frame.menu.visible || frame.notice.visible || frame.watches.visible ||
                      frame.input_display.visible || frame.guide.visible ||
                      frame.log_notices.count > 0 || frame.splash.visible ||
                      frame.pause_icon.visible;
  if (!has_ui && !has_3d)
    return false;

  g_n_quads = 0;
  const f32 fp_px = compute_fp_px(frame.scale_units, frame.menu.scale, tex_h);
  const f32 band_op = clampf(frame.opacity, 0.0f, 1.0f);

  emit_overlay3d_gpu(ov, tex_w, tex_h);

  // Stack watches & input display neatly as one unified block when attached or sharing BottomLeft
  // (matching master nvn.c: shared max width, shared feather scale, flush vertical stacking).
  const bool has_w = frame.watches.visible && frame.watches.count > 0;
  const bool has_i = frame.input_display.visible;
  const bool attached = has_w && has_i && frame.input_display.attach != InputDisplayAttach::Free;
  const bool both_bl = has_w && has_i && !attached &&
                       frame.watches.corner == PanelCorner::BottomLeft &&
                       frame.input_display.corner == PanelCorner::BottomLeft &&
                       frame.input_display.show_background;
  const bool stacked = attached || both_bl;
  const f32 margin = 14.0f * fp_px;
  const f32 in_band_sc = stacked ? fp_px : input_display_scale(frame.input_display, fp_px);

  f32 w_w = 0.0f, w_h = 0.0f, i_w = 0.0f, i_h = 0.0f;
  if (has_w) measure_watches_gpu(frame.watches, fp_px, w_w, w_h);
  if (has_i) measure_input_display_gpu(frame.input_display, fp_px, in_band_sc, i_w, i_h);
  if (stacked) {
    const f32 wider = w_w > i_w ? w_w : i_w;
    w_w = wider;
    i_w = wider;
  }

  f32 wx = 0.0f, wy = 0.0f, ix = 0.0f, iy = 0.0f;
  if (attached) {
    f32 bx = 0.0f, by = 0.0f;
    place_corner_rect(frame.watches.corner, frame.watches.x, frame.watches.y, w_w, w_h + i_h,
                      tex_w, tex_h, margin, bx, by);
    wx = ix = bx;
    if (frame.input_display.attach == InputDisplayAttach::AboveWatches) {
      iy = by;
      wy = by + i_h;
    } else {
      wy = by;
      iy = by + w_h;
    }
  } else {
    if (has_w)
      place_corner_rect(frame.watches.corner, frame.watches.x, frame.watches.y, w_w, w_h,
                        tex_w, tex_h, margin, wx, wy);
    if (has_i) {
      if (both_bl) {
        ix = wx;
        iy = wy - i_h;
        if (iy < margin) iy = margin;
      } else {
        place_corner_rect(frame.input_display.corner, frame.input_display.x, frame.input_display.y,
                          i_w, i_h, tex_w, tex_h, margin, ix, iy);
      }
    }
  }
  if (has_w) draw_watches_at_gpu(frame.watches, wx, wy, w_w, w_h, fp_px, band_op);
  if (has_i) draw_input_display_at_gpu(frame.input_display, ix, iy, i_w, i_h, fp_px, in_band_sc, band_op);

  emit_menu_panel_gpu(frame.menu, tex_w, tex_h);
  emit_watch_panel_gpu(frame.notice);
  f32 br_offset = 0.0f;
  if (has_w && frame.watches.corner == PanelCorner::BottomRight) {
    const f32 top_y = (attached && iy < wy) ? iy : wy;
    br_offset = (static_cast<f32>(tex_h) - margin - top_y) + 8.0f * fp_px;
  } else if (has_i && !attached && frame.input_display.corner == PanelCorner::BottomRight) {
    br_offset = i_h + 8.0f * fp_px;
  }
  emit_splash_and_logs_gpu(frame.splash, frame.log_notices, br_offset, tex_w, tex_h, fp_px);
  emit_guide_gpu(frame.guide, tex_w, tex_h, fp_px, band_op);
  emit_pause_icon_gpu(frame.pause_icon, tex_w, tex_h, fp_px);
  if (g_n_quads == 0)
    return false;

  if (g_descriptors_dirty) {
    g.cmd_barrier(cmd, std::to_underlying(NvnBarrierBit::InvalidateTextureDescriptor));
    g_descriptors_dirty = false;
  }

  // Upload any newly rasterized glyph rows to the GPU atlas.
  if (g_dirty_y0 < g_dirty_y1) {
    const i32 dh = g_dirty_y1 - g_dirty_y0;
    if (g.cmd_copy_stride)
      g.cmd_copy_stride(cmd, 0);
    const NvnRegion reg{0, g_dirty_y0, 0, kAtlasW, dh, 1};
    const NvnAddr src = g_data_gpu + g_off_staging +
                        static_cast<usize>(g_dirty_y0) * kAtlasStride;
    g.cmd_copy_to_texture(cmd, src, &g_atlas, nullptr, &reg, 0);
    g.cmd_barrier(cmd, (NvnBarrierBit::OrderPrimitives | NvnBarrierBit::OrderFragments |
                        NvnBarrierBit::InvalidateTexture)
                           .raw());
    g_dirty_y0 = kAtlasH;
    g_dirty_y1 = 0;
  }

  // Upload at most 1 newly decoded 64x64 RGBA8 game icon per present frame.
  const u32 cur_icon_ver = game_image_atlas_version();
  if (cur_icon_ver != g_last_icon_ver) {
    bool uploaded_one = false;
    for (usize i = 0; i < kGamePicCount; ++i) {
      const auto pic = static_cast<GamePic>(i);
      const i32 islot = game_image_icon_slot(pic);
      if (islot < 0 || islot >= kIconAtlasSlots || g_icon_uploaded[static_cast<usize>(islot)])
        continue;
      const u8* px = game_image_icon_rgba(pic);
      if (!px)
        continue;
      constexpr usize kIconBytes = static_cast<usize>(kIconSizePx * kIconSizePx * 4);
      std::memcpy(g_data_mem.data() + g_off_icon_staging, px, kIconBytes);
      if (g.cmd_copy_stride)
        g.cmd_copy_stride(cmd, 0);
      const NvnRegion reg{(islot % kIconAtlasCols) * kIconSizePx,
                          (islot / kIconAtlasCols) * kIconSizePx, 0, kIconSizePx, kIconSizePx, 1};
      g.cmd_copy_to_texture(cmd, g_data_gpu + g_off_icon_staging, &g_icon_atlas, nullptr, &reg, 0);
      g.cmd_barrier(cmd, (NvnBarrierBit::OrderPrimitives | NvnBarrierBit::OrderFragments |
                          NvnBarrierBit::InvalidateTexture)
                             .raw());
      g_icon_uploaded[static_cast<usize>(islot)] = true;
      uploaded_one = true;
      break;
    }
    if (!uploaded_one)
      g_last_icon_ver = cur_icon_ver;
  }

  const usize slot = slot_idx % kSlots;
  const f32 sw = static_cast<f32>(tex_w);
  const f32 sh = static_cast<f32>(tex_h);
  const f32 view[16] = {2.0f / sw, 0, 0, 0, 0, -2.0f / sh, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1};
  const usize view_at = g_off_view + slot * kUniformSize;
  std::memcpy(g_data_mem.data() + view_at, view, sizeof(view));

  const usize elems_base = g_off_elements + slot * kMaxQuads * kElementSize;
  for (usize i = 0; i < g_n_quads; ++i)
    write_element(g_data_mem.data() + elems_base + i * kElementSize, g_quads[i]);

  NvnTexture* rt = target;
  g.cmd_render_enable(cmd, true);
  g.cmd_targets(cmd, 1, &rt, nullptr, nullptr, nullptr);
  g.cmd_viewport(cmd, 0, 0, tex_w, tex_h);
  g.cmd_scissor(cmd, 0, 0, tex_w, tex_h);
  g.cmd_blend(cmd, &g_blend);
  g.cmd_colour(cmd, &g_colour);
  g.cmd_channels(cmd, &g_channels);
  g.cmd_multisample(cmd, &g_multisample);
  g.cmd_polygon(cmd, &g_polygon);
  g.cmd_depth(cmd, &g_depth);
  g.cmd_attribs(cmd, 2, g_attribs);
  g.cmd_streams(cmd, 1, g_streams);
  g.cmd_vertex_buffer(cmd, 0, g_data_gpu + g_off_vertices, 32);
  g.cmd_uniform(cmd, kStageVertex, 1, g_data_gpu + view_at, kUniformSize);
  g.cmd_uniform(cmd, kStageVertex, 2, g_data_gpu + g_off_shadow, 64);
  g.cmd_uniform(cmd, kStageFragment, 4, g_data_gpu + g_off_material, 64);
  g.cmd_texture_pool(cmd, &g_texture_pool);
  g.cmd_sampler_pool(cmd, &g_sampler_pool);
  g.cmd_texture(cmd, kStageFragment, 8, g_atlas_handle);

  int bound_prog = -1;
  int bound_tex = 0;
  for (usize i = 0; i < g_n_quads; ++i) {
    if (g.cmd_free && g.cmd_free(cmd) < kCmdReserve)
      break;
    const int want_prog = g_quads[i].textured ? 1 : 0;
    if (want_prog != bound_prog) {
      g.cmd_program(cmd, &g_programs[want_prog], kStagesGraphics);
      bound_prog = want_prog;
    }
    if (g_quads[i].textured && static_cast<int>(g_quads[i].tex_slot) != bound_tex) {
      bound_tex = static_cast<int>(g_quads[i].tex_slot);
      NvnHandle h = g_atlas_handle;
      if (bound_tex == 1)
        h = g_icon_handle;
      else if (bound_tex >= 2 && bound_tex <= 4)
        h = g_ctrl_handle[bound_tex - 2];
      g.cmd_texture(cmd, kStageFragment, 8, h);
    }
    const NvnAddr elem_addr = g_data_gpu + elems_base + i * kElementSize;
    g.cmd_storage(cmd, kStageVertex, 6, elem_addr, kElementSize);
    g.cmd_draw(cmd, kPrimTriangleStrip, 0, 4);
  }
  return true;
}

}  // namespace gz::render
