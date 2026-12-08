#include "render/gpu/gpu_context.hpp"

#include <array>
#include <cstring>
#include <utility>

#include "core/alloc.hpp"
#include "platform/libc_imports.hpp"
#include "platform/log.hpp"
#include "render/ui_shader.hpp"

namespace gz::render {

using namespace gz::render::gpu;
using namespace gz::render::theme;  // the UI palette (this file only)

namespace {

constexpr usize kPage = 0x1000;
constexpr usize kSlots = 2;
constexpr usize kElementSize = 0x100;
constexpr usize kElementWords = 46;
constexpr usize kUniformSize = 0x100;
constexpr int kPoolEntries = 512;
constexpr usize kCodeAlign = 0x100;
constexpr usize kCodePadding = 0x800;
constexpr usize kCmdReserve = 0x2000;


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

// X(member, "nvnProcName", return type, (params)): drives both the proc struct and its loader.
#define GPU_NVN_REQUIRED(X) \
  X(program_init, "nvnProgramInitialize", bool, (NvnProgram*, NvnDevice*)) \
  X(program_set_shaders, "nvnProgramSetShaders", bool, (NvnProgram*, int, const ShaderData*)) \
  X(blend_defaults, "nvnBlendStateSetDefaults", void, (void*)) \
  X(blend_target, "nvnBlendStateSetBlendTarget", void, (void*, int)) \
  X(blend_func, "nvnBlendStateSetBlendFunc", void, (void*, int, int, int, int)) \
  X(blend_equation, "nvnBlendStateSetBlendEquation", void, (void*, int, int)) \
  X(colour_defaults, "nvnColorStateSetDefaults", void, (void*)) \
  X(colour_blend_enable, "nvnColorStateSetBlendEnable", void, (void*, int, bool)) \
  X(channel_defaults, "nvnChannelMaskStateSetDefaults", void, (void*)) \
  X(multisample_defaults, "nvnMultisampleStateSetDefaults", void, (void*)) \
  X(polygon_defaults, "nvnPolygonStateSetDefaults", void, (void*)) \
  X(polygon_cull, "nvnPolygonStateSetCullFace", void, (void*, int)) \
  X(depth_defaults, "nvnDepthStencilStateSetDefaults", void, (void*)) \
  X(depth_test, "nvnDepthStencilStateSetDepthTestEnable", void, (void*, bool)) \
  X(depth_write, "nvnDepthStencilStateSetDepthWriteEnable", void, (void*, bool)) \
  X(attrib_defaults, "nvnVertexAttribStateSetDefaults", void, (NvnVertexAttribState*)) \
  X(attrib_format, "nvnVertexAttribStateSetFormat", void, (NvnVertexAttribState*, int, isize)) \
  X(attrib_stream, "nvnVertexAttribStateSetStreamIndex", void, (NvnVertexAttribState*, int)) \
  X(stream_defaults, "nvnVertexStreamStateSetDefaults", void, (NvnVertexStreamState*)) \
  X(stream_stride, "nvnVertexStreamStateSetStride", void, (NvnVertexStreamState*, isize)) \
  X(tb_device, "nvnTextureBuilderSetDevice", void, (void*, NvnDevice*)) \
  X(tb_defaults, "nvnTextureBuilderSetDefaults", void, (void*)) \
  X(tb_target, "nvnTextureBuilderSetTarget", void, (void*, int)) \
  X(tb_format, "nvnTextureBuilderSetFormat", void, (void*, int)) \
  X(tb_size, "nvnTextureBuilderSetSize2D", void, (void*, int, int)) \
  X(tb_levels, "nvnTextureBuilderSetLevels", void, (void*, int)) \
  X(tb_flags, "nvnTextureBuilderSetFlags", void, (void*, int)) \
  X(tb_swizzle, "nvnTextureBuilderSetSwizzle", void, (void*, int, int, int, int)) \
  X(tb_storage_size, "nvnTextureBuilderGetStorageSize", usize, (const void*)) \
  X(tb_storage_align, "nvnTextureBuilderGetStorageAlignment", usize, (const void*)) \
  X(tb_storage, "nvnTextureBuilderSetStorage", void, (void*, const NvnMemoryPool*, isize)) \
  X(texture_init, "nvnTextureInitialize", bool, (void*, const void*)) \
  X(sb_device, "nvnSamplerBuilderSetDevice", void, (void*, NvnDevice*)) \
  X(sb_defaults, "nvnSamplerBuilderSetDefaults", void, (void*)) \
  X(sb_filter, "nvnSamplerBuilderSetMinMagFilter", void, (void*, int, int)) \
  X(sb_wrap, "nvnSamplerBuilderSetWrapMode", void, (void*, int, int, int)) \
  X(sampler_init, "nvnSamplerInitialize", bool, (void*, const void*)) \
  X(texture_pool_init, "nvnTexturePoolInitialize", bool, (void*, const NvnMemoryPool*, isize, int)) \
  X(sampler_pool_init, "nvnSamplerPoolInitialize", bool, (void*, const NvnMemoryPool*, isize, int)) \
  X(texture_pool_register, "nvnTexturePoolRegisterTexture", void, (const void*, int, const void*, const void*)) \
  X(sampler_pool_register, "nvnSamplerPoolRegisterSampler", void, (const void*, int, const void*)) \
  X(texture_handle, "nvnDeviceGetTextureHandle", NvnHandle, (const NvnDevice*, int, int)) \
  X(cmd_render_enable, "nvnCommandBufferSetRenderEnable", void, (NvnCommandBuffer*, bool)) \
  X(cmd_targets, "nvnCommandBufferSetRenderTargets", void, (NvnCommandBuffer*, int, NvnTexture* const*, const void* const*, const void*, const void*)) \
  X(cmd_viewport, "nvnCommandBufferSetViewport", void, (NvnCommandBuffer*, int, int, int, int)) \
  X(cmd_scissor, "nvnCommandBufferSetScissor", void, (NvnCommandBuffer*, int, int, int, int)) \
  X(cmd_program, "nvnCommandBufferBindProgram", void, (NvnCommandBuffer*, const NvnProgram*, int)) \
  X(cmd_blend, "nvnCommandBufferBindBlendState", void, (NvnCommandBuffer*, const void*)) \
  X(cmd_colour, "nvnCommandBufferBindColorState", void, (NvnCommandBuffer*, const void*)) \
  X(cmd_channels, "nvnCommandBufferBindChannelMaskState", void, (NvnCommandBuffer*, const void*)) \
  X(cmd_multisample, "nvnCommandBufferBindMultisampleState", void, (NvnCommandBuffer*, const void*)) \
  X(cmd_polygon, "nvnCommandBufferBindPolygonState", void, (NvnCommandBuffer*, const void*)) \
  X(cmd_depth, "nvnCommandBufferBindDepthStencilState", void, (NvnCommandBuffer*, const void*)) \
  X(cmd_attribs, "nvnCommandBufferBindVertexAttribState", void, (NvnCommandBuffer*, int, const NvnVertexAttribState*)) \
  X(cmd_streams, "nvnCommandBufferBindVertexStreamState", void, (NvnCommandBuffer*, int, const NvnVertexStreamState*)) \
  X(cmd_vertex_buffer, "nvnCommandBufferBindVertexBuffer", void, (NvnCommandBuffer*, int, NvnAddr, usize)) \
  X(cmd_uniform, "nvnCommandBufferBindUniformBuffer", void, (NvnCommandBuffer*, int, int, NvnAddr, usize)) \
  X(cmd_storage, "nvnCommandBufferBindStorageBuffer", void, (NvnCommandBuffer*, int, int, NvnAddr, usize)) \
  X(cmd_texture_pool, "nvnCommandBufferSetTexturePool", void, (NvnCommandBuffer*, const void*)) \
  X(cmd_sampler_pool, "nvnCommandBufferSetSamplerPool", void, (NvnCommandBuffer*, const void*)) \
  X(cmd_texture, "nvnCommandBufferBindTexture", void, (NvnCommandBuffer*, int, int, NvnHandle)) \
  X(cmd_draw, "nvnCommandBufferDrawArrays", void, (NvnCommandBuffer*, int, int, int)) \
  X(cmd_copy_to_texture, "nvnCommandBufferCopyBufferToTexture", void, (NvnCommandBuffer*, NvnAddr, const void*, const void*, const NvnRegion*, int)) \
  X(cmd_barrier, "nvnCommandBufferBarrier", void, (NvnCommandBuffer*, int))

#define GPU_NVN_OPTIONAL(X) \
  X(device_get_int, "nvnDeviceGetInteger", void, (const NvnDevice*, int, int*)) \
  X(device_origin, "nvnDeviceGetWindowOriginMode", int, (const NvnDevice*)) \
  X(cmd_copy_stride, "nvnCommandBufferSetCopyRowStride", void, (NvnCommandBuffer*, isize)) \
  X(cmd_free, "nvnCommandBufferGetCommandMemoryFree", usize, (const NvnCommandBuffer*)) \
  X(tb_packaged_layout, "nvnTextureBuilderSetPackagedTextureLayout", void, (void*, const u8*)) \
  X(pool_flush, "nvnMemoryPoolFlushMappedRange", void, (const NvnMemoryPool*, isize, usize))

struct GpuNvn {
  NvnPoolProcs pool{};
#define X(n, str, ret, args) ret(*n) args = nullptr;
  GPU_NVN_REQUIRED(X)
  GPU_NVN_OPTIONAL(X)
#undef X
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


bool load_procs(NvnDevice* dev, NvnGetProcFn get_proc) noexcept {
  bool ok = g.pool.load(dev, get_proc);
#define X(n, str, ret, args) ok = ok && (g.n = reinterpret_cast<decltype(g.n)>(get_proc(dev, str)));
  GPU_NVN_REQUIRED(X)
#undef X
  if (ok) {
#define X(n, str, ret, args) g.n = reinterpret_cast<decltype(g.n)>(get_proc(dev, str));
    GPU_NVN_OPTIONAL(X)
#undef X
  }
  return ok;
}

int dev_info(int key, int fallback) noexcept {
  int val = fallback;
  if (g.device_get_int)
    g.device_get_int(g_dev, key, &val);
  return val > 0 ? val : fallback;
}

void init_tex_builder(NvnObj& tb, int fmt, int w, int h, int s0, int s1, int s2,
                      int s3) noexcept {
  g.tb_device(&tb, g_dev);
  g.tb_defaults(&tb);
  g.tb_target(&tb, kTarget2D);
  g.tb_format(&tb, fmt);
  g.tb_size(&tb, w, h);
  g.tb_levels(&tb, 1);
  g.tb_flags(&tb, 0);
  g.tb_swizzle(&tb, s0, s1, s2, s3);
}

bool make_pool(NvnMemoryPool* pool, void* mem, usize size, int flags) noexcept {
  return g.pool.make_pool(g_dev, pool, mem, size, flags);
}


void write_element(u8* dst, const Quad& q) noexcept {
  f32 e[kElementWords]{};
  e[0] = q.custom_xform ? q.m00 : 1.0f;
  e[1] = q.custom_xform ? q.m01 : 0.0f;
  e[3] = q.x;
  e[4] = q.custom_xform ? q.m10 : 0.0f;
  e[5] = q.custom_xform ? q.m11 : 1.0f;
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


void paint_line_profile(u8* base, i32 ax, i32 ay, i32 w, i32 h) noexcept {
  // Smooth symmetric vertical line profile (matching master gpuui.c paint_line_profile).
  const f32 mid = static_cast<f32>(h) * 0.5f;
  paint_rg8(base, ax, ay, w, h, [&](f32, f32 fy) {
    const f32 d = (fy - mid) / mid;
    const f32 ad = d < 0.0f ? -d : d;
    // Solid core up to 0.5, smooth falloff to 0 at 1.0.
    f32 a = 1.0f;
    if (ad >= 1.0f)
      a = 0.0f;
    else if (ad > 0.5f)
      a = smooth((1.0f - ad) / 0.5f);
    return Rg8{255u, cov8(clampf(a, 0.0f, 1.0f))};
  });
}

void paint_tri_mask(u8* base, i32 ax, i32 ay, i32 w, i32 h) noexcept {
  // Right triangle mask in [0,1]^2 where u + v <= 1, anti-aliased along the hypotenuse.
  const f32 inv_w = 1.0f / static_cast<f32>(w);
  const f32 inv_h = 1.0f / static_cast<f32>(h);
  const f32 aa = 1.25f * inv_w;
  paint_rg8(base, ax, ay, w, h, [&](f32 fx, f32 fy) {
    const f32 d = 1.0f - (fx * inv_w + fy * inv_h);
    return Rg8{255u, cov8(clampf(d / aa + 0.5f, 0.0f, 1.0f))};
  });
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
    init_tex_builder(tb, im.format, im.width, im.height, im.swizzle[0], im.swizzle[1],
                     im.swizzle[2], im.swizzle[3]);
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


}  // namespace

namespace gpu {

usize quad_count() noexcept { return g_n_quads; }

void push_quad(const Quad& q) noexcept {
  if (g_n_quads < kMaxQuads)
    g_quads[g_n_quads++] = q;
}

bool icon_is_uploaded(i32 slot) noexcept {
  return slot >= 0 && slot < kIconAtlasSlots && g_icon_uploaded[static_cast<usize>(slot)];
}

bool ctrl_tex_ready(int dev) noexcept {
  return dev >= 0 && dev < 3 && g_ctrl_ok[dev];
}

Quad make_quad(f32 x, f32 y, f32 w, f32 h, GpuColor c) noexcept {
  Quad q{};
  q.x = x;
  q.y = y;
  q.w = w;
  q.h = h;
  for (auto& qc : q.c)
    qc = c;
  return q;
}

void push_rect_corners(f32 x, f32 y, f32 w, f32 h, const GpuColor c[4]) noexcept {
  if (w <= 0.0f || h <= 0.0f || g_n_quads >= kMaxQuads)
    return;
  Quad& q = g_quads[g_n_quads++];
  q = make_quad(x, y, w, h, c[0]);
  for (int i = 1; i < 4; ++i)
    q.c[i] = c[i];
}

// Border of thickness `t` inside (x, y, w, h): top, bottom, then full-height left/right (corners
// overlap, which matters for translucent colours).
void push_rect_outline(f32 x, f32 y, f32 w, f32 h, f32 t, GpuColor c) noexcept {
  push_rect(x, y, w, t, c);
  push_rect(x, y + h - t, w, t, c);
  push_rect(x, y, t, h, c);
  push_rect(x + w - t, y, t, h, c);
}

void push_rect(f32 x, f32 y, f32 w, f32 h, GpuColor c) noexcept {
  const GpuColor corners[4] = {c, c, c, c};
  push_rect_corners(x, y, w, h, corners);
}

// Fills a symmetric smoothstep ramp of 8 stops: positions (lo..lo+fade_lo, hi-fade_hi..hi) + alpha.
void fade_ramp(f32* pos, f32* alpha, f32 lo, f32 hi, f32 fade_lo, f32 fade_hi) noexcept {
  constexpr int kSteps = 3;
  for (int i = 0; i <= kSteps; ++i) {
    const f32 t = static_cast<f32>(i) / static_cast<f32>(kSteps);
    pos[i] = lo + fade_lo * t;
    alpha[i] = smooth(t);
    pos[2 * (kSteps + 1) - 1 - i] = hi - fade_hi * t;
    alpha[2 * (kSteps + 1) - 1 - i] = alpha[i];
  }
}

// Soft-edged dark band matching master nativeui.c's draw_band() (smoothstep fade on all sides).
void draw_band(f32 x, f32 y, f32 w, f32 h, f32 fl, f32 fr, f32 ft, f32 fb, f32 alpha) noexcept {
  constexpr int kSteps = 3;
  constexpr int kN = 2 * (kSteps + 1);
  f32 xs[kN]{}, ax[kN]{}, ys[kN]{}, ay[kN]{};
  fade_ramp(xs, ax, x, x + w, fl, fr);
  fade_ramp(ys, ay, y, y + h, ft, fb);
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
  fade_ramp(xs, ax, x0, x1, fl, fr);
  for (int i = 0; i + 1 < kN; ++i) {
    if (xs[i + 1] <= xs[i])
      continue;
    const GpuColor c0 = rgb_to_gpu(rgb, alpha * ax[i]);
    const GpuColor c1 = rgb_to_gpu(rgb, alpha * ax[i + 1]);
    const GpuColor corners[4] = {c0, c1, c0, c1};
    push_rect_corners(xs[i], y, xs[i + 1] - xs[i], h, corners);
  }
}


// Shelf-allocates a w x h slot (plus 1px gutter), resetting the atlas map when full.
void alloc_atlas_slot(i32 w, i32 h, i32& ax, i32& ay) noexcept {
  auto reset = [] {
    g_atlas_count = 0;
    g_atlas_cx = 1;
    g_atlas_cy = 1;
    g_atlas_row_h = 0;
  };
  if (g_atlas_count >= g_atlas_map.size())
    reset();
  if (g_atlas_cx + w + 1 >= kAtlasW) {
    g_atlas_cx = 1;
    g_atlas_cy += g_atlas_row_h + 1;
    g_atlas_row_h = 0;
  }
  if (g_atlas_cy + h + 1 >= kAtlasH)
    reset();
  ax = g_atlas_cx;
  ay = g_atlas_cy;
  g_atlas_cx += w + 1;
  if (h > g_atlas_row_h)
    g_atlas_row_h = h;
}

void mark_dirty(i32 ay, i32 h) noexcept {
  if (ay < g_dirty_y0) g_dirty_y0 = ay;
  if (ay + h > g_dirty_y1) g_dirty_y1 = ay + h;
}

const AtlasEntry* get_or_paint_shape(u32 key, i32 w, i32 h,
                                     void (*paint)(u8* staging_base, i32 ax, i32 ay, i32 w,
                                                   i32 h) noexcept) noexcept {
  for (usize i = 0; i < g_atlas_count; ++i) {
    if (g_atlas_map[i].key == key)
      return &g_atlas_map[i];
  }
  if (w <= 0 || h <= 0 || w >= kAtlasW - 4 || h >= kAtlasH - 4)
    return nullptr;
  i32 ax, ay;
  alloc_atlas_slot(w, h, ax, ay);

  paint(g_data_mem.data() + g_off_staging, ax, ay, w, h);
  mark_dirty(ay, h);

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
  i32 ax, ay;
  alloc_atlas_slot(w, h, ax, ay);

  paint(g_data_mem.data() + g_off_staging, ax, ay, w, h, arg);
  mark_dirty(ay, h);

  AtlasEntry& e = g_atlas_map[g_atlas_count++];
  e = AtlasEntry{key, ax, ay, w, h};
  return &e;
}

void push_ctrl_image(int dev, f32 x, f32 y, f32 w, f32 h, const f32 st[4], GpuColor col) noexcept {
  if (dev < 0 || dev > 2 || !g_ctrl_ok[dev] || w <= 0.0f || h <= 0.0f || g_n_quads >= kMaxQuads)
    return;
  Quad& q = g_quads[g_n_quads++];
  q = make_quad(x, y, w, h, col);
  q.u0 = st[0];
  q.v0 = st[1];
  q.u1 = st[2];
  q.v1 = st[3];
  q.textured = true;
  q.tex_slot = static_cast<u8>(2 + dev);
}

void push_atlas_entry(const AtlasEntry* ae, f32 x, f32 y, f32 w, f32 h, GpuColor c) noexcept {
  if (!ae || g_n_quads >= kMaxQuads)
    return;
  Quad& q = g_quads[g_n_quads++];
  q = make_quad(x, y, w, h, c);
  q.u0 = static_cast<f32>(ae->x) / static_cast<f32>(kAtlasW);
  q.v0 = static_cast<f32>(ae->y) / static_cast<f32>(kAtlasH);
  q.u1 = static_cast<f32>(ae->x + ae->w) / static_cast<f32>(kAtlasW);
  q.v1 = static_cast<f32>(ae->y + ae->h) / static_cast<f32>(kAtlasH);
  q.textured = true;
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
  i32 ax, ay;
  alloc_atlas_slot(pw, ph, ax, ay);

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
  mark_dirty(ay, ph);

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
                      f32 scale_about_start) noexcept {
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
    if (const auto* ae = get_atlas_glyph(*rg)) {
      const f32 gx = cx + static_cast<f32>(rg->xoff);
      const f32 gy = static_cast<f32>(asc + rg->yoff) - static_cast<f32>(px_h) * 0.5f;
      push_atlas_entry(ae, x + gx * scale_about_start, mid_y + gy * scale_about_start,
                       static_cast<f32>(ae->w) * scale_about_start,
                       static_cast<f32>(ae->h) * scale_about_start, c);
    }
    cx += static_cast<f32>(rg->advance);
    prev = cp;
  }
}

void push_text(f32 x, f32 y, std::string_view text, FontFace face, i32 px_h, GpuColor c) noexcept {
  push_text_scaled(x, y, text, face, px_h, c);
}


void push_line(f32 x0, f32 y0, f32 x1, f32 y1, f32 width, GpuColor col) noexcept {
  if (g_n_quads >= kMaxQuads || width <= 0.0f || col.a <= 0.001f)
    return;
  const f32 dx = x1 - x0;
  const f32 dy = y1 - y0;
  const f32 len = fast_sqrtf(dx * dx + dy * dy);
  if (len < 0.01f)
    return;
  constexpr u32 kLineProfileKey = 0x51000010u;
  const auto* ae = get_or_paint_shape(kLineProfileKey, 4, 32, paint_line_profile);
  if (!ae)
    return;
  const f32 h = width * 2.0f;
  const f32 c = dx / len;
  const f32 sn = dy / len;
  Quad q = make_quad(x0 + sn * (h * 0.5f), y0 - c * (h * 0.5f), len, h, col);
  q.custom_xform = true;
  q.m00 = c;
  q.m01 = -sn;
  q.m10 = sn;
  q.m11 = c;
  const f32 sm = (static_cast<f32>(ae->x) + 2.0f) / static_cast<f32>(kAtlasW);
  q.u0 = sm;
  q.u1 = sm;
  q.v0 = static_cast<f32>(ae->y) / static_cast<f32>(kAtlasH);
  q.v1 = static_cast<f32>(ae->y + ae->h) / static_cast<f32>(kAtlasH);
  q.textured = true;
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
  Quad q = make_quad(ax, ay, 1.0f, 1.0f, col);
  q.custom_xform = true;
  q.m00 = bx - ax;
  q.m01 = cx - ax;
  q.m10 = by - ay;
  q.m11 = cy - ay;
  q.u0 = static_cast<f32>(ae->x) / static_cast<f32>(kAtlasW);
  q.u1 = static_cast<f32>(ae->x + ae->w) / static_cast<f32>(kAtlasW);
  q.v0 = static_cast<f32>(ae->y) / static_cast<f32>(kAtlasH);
  q.v1 = static_cast<f32>(ae->y + ae->h) / static_cast<f32>(kAtlasH);
  q.textured = true;
  g_quads[g_n_quads++] = q;
}


}  // namespace gpu

namespace {

// Shader code pool + NVN programs.
bool init_shader_programs(NvnDevice* device, const UiShaderProgram* p_solid,
                          const UiShaderProgram* p_tex) noexcept {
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
  return true;
}

struct AtlasInit {
  NvnObj tb{};
  NvnObj icon_tb{};
  int tex_id = 0;
  int smp_id = 0;
};

// Atlas texture builders, unified GPU data pool layout and initial contents.
bool init_data_pool(AtlasInit& ai) noexcept {
  // 2. Atlas texture builders to measure size/alignment (RG8 glyph atlas + RGBA8 icon atlas).
  init_tex_builder(ai.tb, kFmtRg8, kAtlasW, kAtlasH, kSwizzleR, kSwizzleR, kSwizzleR, kSwizzleG);
  const usize atlas_size = g.tb_storage_size(&ai.tb);
  const usize atlas_align = g.tb_storage_align(&ai.tb);

  init_tex_builder(ai.icon_tb, kFmtRgba8, kIconAtlasW, kIconAtlasH, kSwizzleR, kSwizzleG, kSwizzleB,
                   kSwizzleA);
  const usize icon_atlas_size = g.tb_storage_size(&ai.icon_tb);
  const usize icon_atlas_align = g.tb_storage_align(&ai.icon_tb);

  // 3. Layout unified GPU data pool.
  usize at = 0;
  g_off_vertices = at; at += kUniformSize;
  g_off_shadow = at; at += kUniformSize;
  g_off_material = at; at += kUniformSize;
  g_off_view = at; at += kSlots * kUniformSize;
  at = round_up(at, kPage);
  const usize tex_desc = static_cast<usize>(dev_info(kInfoTexDescSize, 32));
  const usize smp_desc = static_cast<usize>(dev_info(kInfoSmpDescSize, 32));
  ai.tex_id = dev_info(kInfoReservedTex, 256);
  ai.smp_id = dev_info(kInfoReservedSmp, 256);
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

  g.tb_storage(&ai.tb, &g_data_pool, static_cast<isize>(g_off_atlas));
  g.tb_storage(&ai.icon_tb, &g_data_pool, static_cast<isize>(g_off_icon_atlas));
  return true;
}

// Sampler, atlas textures, descriptor pools and texture handles.
bool init_textures(NvnDevice* device, AtlasInit& ai) noexcept {
  NvnObj sb{};
  g.sb_device(&sb, device);
  g.sb_defaults(&sb);
  g.sb_filter(&sb, kFilterLinear, kFilterLinear);
  g.sb_wrap(&sb, kWrapClampToEdge, kWrapClampToEdge, kWrapClampToEdge);

  if (!g.texture_init(&g_atlas, &ai.tb) || !g.texture_init(&g_icon_atlas, &ai.icon_tb) ||
      !g.sampler_init(&g_sampler, &sb) ||
      !g.texture_pool_init(&g_texture_pool, &g_data_pool, static_cast<isize>(g_off_textures),
                           kPoolEntries) ||
      !g.sampler_pool_init(&g_sampler_pool, &g_data_pool, static_cast<isize>(g_off_samplers),
                           kPoolEntries)) {
    g_failed = true;
    platform::log_raw("gpu_ui: failed to init atlas/sampler/descriptor pools");
    return false;
  }
  g_our_tex_id = ai.tex_id;
  g_our_smp_id = ai.smp_id;
  g.texture_pool_register(&g_texture_pool, ai.tex_id, &g_atlas, nullptr);
  g.texture_pool_register(&g_texture_pool, ai.tex_id + 1, &g_icon_atlas, nullptr);
  g.sampler_pool_register(&g_sampler_pool, ai.smp_id, &g_sampler);
  g_atlas_handle = g.texture_handle(device, ai.tex_id, ai.smp_id);
  g_icon_handle = g.texture_handle(device, ai.tex_id + 1, ai.smp_id);
  return true;
}

// 4. Static pipeline states.
void init_pipeline_states() noexcept {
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

  AtlasInit ai;
  if (!init_shader_programs(device, p_solid, p_tex) || !init_data_pool(ai) ||
      !init_textures(device, ai))
    return false;
  init_pipeline_states();

  g_ready = true;
  platform::log_raw("gpu_ui: NVN MergeShader + ClarimoUDPE Native UI ready");
  return true;
}

bool gpu_ui_ready() noexcept { return g_ready; }

namespace {

// Emits all HUD/menu/overlay quads into g_quads; false if there is nothing to draw.
bool emit_ui_quads(const CpuUiFrame& frame, const Overlay3DList& ov, i32 tex_w,
                   i32 tex_h) noexcept {
  const bool has_3d = ov.has_camera && (!ov.lines.empty() || !ov.tris.empty() ||
                                        !ov.bars.empty() || !ov.labels.empty());
  const bool has_ui = frame.menu.visible || frame.notice.visible || frame.watches.visible ||
                      frame.input_display.visible || frame.guide.visible ||
                      frame.log_notices.count > 0 || frame.splash.visible ||
                      frame.pause_icon.visible;
  if (!has_ui && !has_3d)
    return false;

  g_n_quads = 0;
  const f32 fp_px = gpu::compute_fp_px(frame.scale_units, frame.menu.scale, tex_h);
  const f32 band_op = clampf(frame.opacity, 0.0f, 1.0f);

  gpu::emit_overlay3d_gpu(ov, tex_w, tex_h);
  const f32 br_offset = gpu::emit_hud_widgets_gpu(frame, tex_w, tex_h, fp_px, band_op);
  gpu::emit_menu_panel_gpu(frame.menu, tex_w, tex_h);
  gpu::emit_hud_overlays_gpu(frame, br_offset, tex_w, tex_h, fp_px, band_op);
  return g_n_quads != 0;
}

// Upload any newly rasterized glyph rows to the GPU atlas.
void upload_dirty_glyphs(NvnCommandBuffer* cmd) noexcept {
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

}

// Upload at most 1 newly decoded 64x64 RGBA8 game icon per present frame.
void upload_one_icon(NvnCommandBuffer* cmd) noexcept {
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

}

// Writes view/element data for the slot, binds pipeline state and draws all quads.
void record_quad_draws(NvnCommandBuffer* cmd, NvnTexture* target, i32 tex_w, i32 tex_h,
                       usize slot) noexcept {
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
}

}  // namespace

bool gpu_ui_render(NvnCommandBuffer* cmd, NvnTexture* target, i32 tex_w, i32 tex_h, usize slot_idx,
                   const CpuUiFrame& frame, const Overlay3DList& ov) noexcept {
  if (!g_ready || !cmd || !target || tex_w <= 0 || tex_h <= 0)
    return false;
  ensure_ctrl_textures();
  if (!emit_ui_quads(frame, ov, tex_w, tex_h))
    return false;

  if (g_descriptors_dirty) {
    g.cmd_barrier(cmd, std::to_underlying(NvnBarrierBit::InvalidateTextureDescriptor));
    g_descriptors_dirty = false;
  }
  upload_dirty_glyphs(cmd);
  upload_one_icon(cmd);
  record_quad_draws(cmd, target, tex_w, tex_h, slot_idx % kSlots);
  return true;
}

}  // namespace gz::render
