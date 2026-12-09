#include "render/gpu/gpu_context.hpp"

#include <array>
#include <cstring>
#include <optional>
#include <utility>

#include "core/alloc.hpp"
#include "platform/libc_imports.hpp"
#include "platform/log.hpp"
#include "render/scene_depth.hpp"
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
  kFmtR8 = 0x01,
  kSwizzleOne = 1,
  kTextureCompressible = 0x8,
  kDepthFuncLess = 2,
  kDepthFuncLequal = 4,
  kDepthFuncAlways = 8,
  kDepthModeNearIsMinusW = 0,
  kOriginLowerLeft = 0,
  kClearAllChannels = 0xF,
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

// Needed together for hiding overlay lines and faces behind the scenery.
#define GPU_NVN_DEPTH(X) \
  X(depth_func, "nvnDepthStencilStateSetDepthFunc", void, (void*, int)) \
  X(cmd_depth_range, "nvnCommandBufferSetDepthRange", void, (NvnCommandBuffer*, f32, f32)) \
  X(cmd_clear_depth, "nvnCommandBufferClearDepthStencil", void, (NvnCommandBuffer*, f32, bool, int, int)) \
  X(depth_mode, "nvnDeviceGetDepthMode", int, (const NvnDevice*)) \
  X(cmd_clear_colour, "nvnCommandBufferClearColor", void, (NvnCommandBuffer*, int, const f32*, int)) \
  X(view_defaults, "nvnTextureViewSetDefaults", void, (void*)) \
  X(view_swizzle, "nvnTextureViewSetSwizzle", void, (void*, int, int, int, int))

struct GpuNvn {
  NvnPoolProcs pool{};
#define X(n, str, ret, args) ret(*n) args = nullptr;
  GPU_NVN_REQUIRED(X)
  GPU_NVN_OPTIONAL(X)
  GPU_NVN_DEPTH(X)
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

// The depth layer: R8 coverage at the scene depth copy's size. Depth-tested quads are drawn into
// it one colour at a time, in white with their alpha, against that depth; it is then laid over the
// picture in that colour (sampled as 1, 1, 1, R).
constinit bool g_depth_usable = false;
constinit NvnObj g_depth_tested{};
constinit NvnObj g_depth_beyond{};
constinit NvnObj g_depth_far{};
constinit usize g_off_world = 0;
constinit usize g_off_mask = 0;
constinit NvnMemoryPool g_layer_pool{};
constinit NvnObj g_layer{};
constinit NvnObj g_layer_view{};
constinit GameBuf g_layer_mem{};
constinit i32 g_layer_w = 0;
constinit i32 g_layer_h = 0;
constinit NvnHandle g_layer_handle = 0;
constinit bool g_layer_failed = false;
constinit const NvnTexture* g_frame_depth = nullptr;
constinit bool g_frame_depth_clear = false;
constinit std::array<GpuColor, kLayerColours> g_layer_colours{};
constinit std::array<bool, kLayerColours> g_layer_scene{};
constinit std::optional<OverlayLinkBox> g_frame_link{};
constinit usize g_n_layer_colours = 0;
constinit f32 g_world[16]{};  // world points to clip space, column-major
constexpr f32 kFaceNearer = 0.05f;  // units a face is tested nearer than it is
constexpr u8 kTexSlotLayer = 5;


bool load_procs(NvnDevice* dev, NvnGetProcFn get_proc) noexcept {
  bool ok = g.pool.load(dev, get_proc);
#define X(n, str, ret, args) ok = ok && (g.n = reinterpret_cast<decltype(g.n)>(get_proc(dev, str)));
  GPU_NVN_REQUIRED(X)
#undef X
  if (ok) {
#define X(n, str, ret, args) g.n = reinterpret_cast<decltype(g.n)>(get_proc(dev, str));
    GPU_NVN_OPTIONAL(X)
#undef X
    g_depth_usable = true;
#define X(n, str, ret, args) \
  g_depth_usable = (g.n = reinterpret_cast<decltype(g.n)>(get_proc(dev, str))) && g_depth_usable;
    GPU_NVN_DEPTH(X)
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
  e[2] = q.m02;
  e[3] = q.x;
  e[4] = q.custom_xform ? q.m10 : 0.0f;
  e[5] = q.custom_xform ? q.m11 : 1.0f;
  e[6] = q.m12;
  e[7] = q.y;
  e[8] = q.m20;
  e[9] = q.m21;
  e[10] = q.m22;
  e[11] = q.z;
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
  if (g_n_quads < kFrameQuads)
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
  if (w <= 0.0f || h <= 0.0f || g_n_quads >= kFrameQuads)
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
  if (dev < 0 || dev > 2 || !g_ctrl_ok[dev] || w <= 0.0f || h <= 0.0f || g_n_quads >= kFrameQuads)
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
  if (!ae || g_n_quads >= kFrameQuads)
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
  if (g_n_quads >= kFrameQuads || width <= 0.0f || col.a <= 0.001f)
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
  if (g_n_quads >= kFrameQuads || col.a <= 0.001f)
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

namespace {

// The clip z giving depth `d` (0..1): GL depth mode maps clip z -1..1 to depth 0..1.
f32 clip_z(f32 d) noexcept {
  const bool gl = !g.depth_mode || g.depth_mode(g_dev) == kDepthModeNearIsMinusW;
  return gl ? 2.0f * d - 1.0f : d;
}

// Puts `q` in its colour's layer, in white with the colour's alpha; false when all the frame's
// layer colours are taken by other colours.
bool into_layer(Quad& q, GpuColor col, bool scene) noexcept {
  usize k = 0;
  while (k < g_n_layer_colours &&
         (g_layer_colours[k].r != col.r || g_layer_colours[k].g != col.g ||
          g_layer_colours[k].b != col.b || g_layer_scene[k] != scene))
    ++k;
  if (k == kLayerColours)
    return false;
  if (k == g_n_layer_colours) {
    g_layer_scene[k] = scene;
    g_layer_colours[g_n_layer_colours++] = col;
  }
  q.layer = static_cast<u8>(k);
  q.scene = scene;
  for (auto& c : q.c)
    c = GpuColor{1.0f, 1.0f, 1.0f, col.a};
  return true;
}

}  // namespace

bool scene_depth_active() noexcept { return g_frame_depth != nullptr; }

bool link_depth_active() noexcept { return g_frame_depth != nullptr && g_frame_link.has_value(); }

void set_world_view(const Mat44& vp) noexcept {
  const f32 k = clip_z(1.0f) - clip_z(0.0f);
  const f32 c0 = clip_z(0.0f);
  f32 m[4][4]{};
  for (int col = 0; col < 4; ++col) {
    m[0][col] = vp.m[0][col];
    m[1][col] = vp.m[1][col];
    m[3][col] = vp.m[3][col];
    m[2][col] = k * vp.m[2][col] + c0 * vp.m[3][col];
  }
  const f32 z_ahead = m[2][0] * m[3][0] + m[2][1] * m[3][1] + m[2][2] * m[3][2];
  m[2][3] -= z_ahead * kFaceNearer;
  for (int col = 0; col < 4; ++col)
    for (int row = 0; row < 4; ++row)
      g_world[col * 4 + row] = m[row][col];
}

void push_line_tested(f32 x0, f32 y0, f32 d0, f32 x1, f32 y1, f32 d1, f32 width, GpuColor col,
                      bool scene) noexcept {
  const usize before = g_n_quads;
  push_line(x0, y0, x1, y1, width, col);
  if (g_n_quads == before || !g_frame_depth)
    return;
  Quad& q = g_quads[g_n_quads - 1];
  if (!into_layer(q, col, scene))
    return;
  const f32 z0 = clip_z(d0);
  const f32 z1 = clip_z(d1);
  q.m20 = (z1 - z0) / q.w;
  q.z = z0;
  q.depth_tested = true;
}

void push_world_face(Vec3 corner, Vec3 u, Vec3 v, bool triangle, GpuColor col,
                     bool scene) noexcept {
  const f32 w = fast_sqrtf(u.x * u.x + u.y * u.y + u.z * u.z);
  const f32 h = fast_sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
  if (!g_frame_depth || g_n_quads >= kFrameQuads || w < 1e-4f || h < 1e-4f || col.a <= 0.001f)
    return;
  Quad q{};
  if (!into_layer(q, col, scene))
    return;
  q.custom_xform = true;
  q.x = corner.x;
  q.y = corner.y;
  q.z = corner.z;
  q.m00 = u.x / w;
  q.m01 = v.x / h;
  q.m10 = u.y / w;
  q.m11 = v.y / h;
  q.m20 = u.z / w;
  q.m21 = v.z / h;
  q.w = w;
  q.h = h;
  q.depth_tested = true;
  q.world = true;
  q.triangle = triangle;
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
  g_off_world = at; at += kSlots * kUniformSize;
  g_off_mask = at; at += kUniformSize;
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
  // The Link mask (the layer, sampled as 1, 1, 1, R) to its opposite's alpha: discarded on him.
  f32 mask[16] = {0, 0, 0, -1, 1, 1, 1, 1, 1, 1};
  std::memcpy(&mask[10], &discard_clear, 4);
  std::memcpy(g_data_mem.data() + g_off_mask, mask, sizeof(mask));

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
  if (g_depth_usable) {
    NvnObj* states[3] = {&g_depth_tested, &g_depth_beyond, &g_depth_far};
    static constexpr int kFuncs[3] = {kDepthFuncLequal, kDepthFuncLess, kDepthFuncAlways};
    for (int i = 0; i < 3; ++i) {
      g.depth_defaults(states[i]);
      g.depth_test(states[i], true);
      g.depth_write(states[i], i == 2);
      g.depth_func(states[i], kFuncs[i]);
    }
  }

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

// The depth layer at w x h: an R8 render target, sampled as 1, 1, 1, R.
bool make_layer(i32 w, i32 h) noexcept {
  NvnObj tb{};
  g.tb_device(&tb, g_dev);
  g.tb_defaults(&tb);
  g.tb_target(&tb, kTarget2D);
  g.tb_format(&tb, kFmtR8);
  g.tb_size(&tb, w, h);
  g.tb_levels(&tb, 1);
  g.tb_flags(&tb, kTextureCompressible);
  usize align = g.tb_storage_align(&tb);
  if (align < kPage)
    align = kPage;
  const usize size = round_up(g.tb_storage_size(&tb), align);
  g_layer_mem = GameBuf::alloc(size, align);
  if (!g_layer_mem ||
      !make_pool(&g_layer_pool, g_layer_mem.data(), size,
                 (NvnPoolFlag::CpuNoAccess | NvnPoolFlag::GpuCached | NvnPoolFlag::Compressible)
                     .raw())) {
    platform::log_printf("gpu_ui: no memory for the depth layer (%u KiB)",
                         static_cast<unsigned>(size / 1024));
    return false;
  }
  g.tb_storage(&tb, &g_layer_pool, 0);
  if (!g.texture_init(&g_layer, &tb)) {
    platform::log_raw("gpu_ui: depth layer texture failed to initialise");
    return false;
  }
  const int id = g_our_tex_id + kTexSlotLayer;
  g.view_defaults(&g_layer_view);
  g.view_swizzle(&g_layer_view, kSwizzleOne, kSwizzleOne, kSwizzleOne, kSwizzleR);
  g.texture_pool_register(&g_texture_pool, id, &g_layer, &g_layer_view);
  g_layer_handle = g.texture_handle(g_dev, id, g_our_smp_id);
  g_descriptors_dirty = true;
  g_layer_w = w;
  g_layer_h = h;
  platform::log_printf("gpu_ui: depth layer %dx%d (%u KiB)", w, h,
                       static_cast<unsigned>(size / 1024));
  return true;
}

// Whether the overlay has lines or faces to hide behind the scenery or behind Link.
bool overlay_needs_depth(const Overlay3DList& ov) noexcept {
  if (!ov.has_camera)
    return false;
  const bool link = ov.link_box.has_value();
  for (const auto& ln : ov.lines)
    if (ln.depth_test || link)
      return true;
  for (const auto& tr : ov.tris)
    if (tr.depth_test || link)
      return true;
  return false;
}

// Sets this frame's scene depth from scene_depth_lines, making the layer on first use.
void begin_frame_depth(const Overlay3DList& ov, i32 tex_w, i32 tex_h) noexcept {
  g_frame_depth = nullptr;
  g_frame_depth_clear = false;
  g_frame_link.reset();
  g_n_layer_colours = 0;
  if (!g_depth_usable || g_layer_failed || !overlay_needs_depth(ov))
    return;
  const auto lines = scene_depth_lines(tex_w, tex_h);
  if (!lines.has_value() || !lines->texture)
    return;
  if (!g_layer_mem && !make_layer(lines->w, lines->h)) {
    g_layer_failed = true;
    scene_depth_lines_give_up();
    return;
  }
  if (lines->w != g_layer_w || lines->h != g_layer_h)
    return;
  g_frame_depth = lines->texture;
  g_frame_depth_clear = lines->prime;
  g_frame_link = ov.link_box;
}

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
  begin_frame_depth(ov, tex_w, tex_h);
  const f32 fp_px = gpu::compute_fp_px(frame.scale_units, frame.menu.scale, tex_h);
  const f32 band_op = clampf(frame.opacity, 0.0f, 1.0f);

  gpu::emit_overlay3d_gpu(ov, tex_w, tex_h);
  const f32 br_offset = gpu::emit_hud_widgets_gpu(frame, tex_w, tex_h, fp_px, band_op);
  gpu::emit_menu_panel_gpu(frame.menu, tex_w, tex_h);
  gpu::emit_hud_overlays_gpu(frame, br_offset, tex_w, tex_h, fp_px, band_op);
  return g_n_quads != 0 || g_frame_depth_clear;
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

struct DrawState {
  int prog = -1;
  int tex = 0;
  bool mask = false;
};

// Binds the pipeline state, the pixel view and the glyph atlas shared by every pass.
void bind_frame(NvnCommandBuffer* cmd, usize view_at) noexcept {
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
}

// Draws `q` from its element at `elem_at`; false when command memory runs short.
bool draw_quad(NvnCommandBuffer* cmd, const Quad& q, usize elem_at, DrawState& st) noexcept {
  if (g.cmd_free && g.cmd_free(cmd) < kCmdReserve)
    return false;
  const int want_prog = q.textured ? 1 : 0;
  if (want_prog != st.prog) {
    g.cmd_program(cmd, &g_programs[want_prog], kStagesGraphics);
    st.prog = want_prog;
  }
  if (q.mask != st.mask) {
    st.mask = q.mask;
    g.cmd_uniform(cmd, kStageFragment, 4, g_data_gpu + (q.mask ? g_off_mask : g_off_material), 64);
  }
  if (q.textured && static_cast<int>(q.tex_slot) != st.tex) {
    st.tex = static_cast<int>(q.tex_slot);
    NvnHandle h = g_atlas_handle;
    if (st.tex == 1)
      h = g_icon_handle;
    else if (st.tex >= 2 && st.tex <= 4)
      h = g_ctrl_handle[st.tex - 2];
    else if (st.tex == kTexSlotLayer)
      h = g_layer_handle;
    g.cmd_texture(cmd, kStageFragment, 8, h);
  }
  g.cmd_storage(cmd, kStageVertex, 6, g_data_gpu + elem_at, kElementSize);
  g.cmd_draw(cmd, kPrimTriangleStrip, 0, q.triangle ? 3 : 4);
  return true;
}

struct LayerPass {
  NvnCommandBuffer* cmd;
  NvnTexture* target;
  i32 tex_w, tex_h;
  usize elems_base, view_at, world_at;
  bool clear_depth;
  bool after_composite;
};

// A quad over the whole picture sampling the layer.
Quad layer_quad(const LayerPass& pass, GpuColor c) noexcept {
  Quad q = make_quad(0.0f, 0.0f, static_cast<f32>(pass.tex_w), static_cast<f32>(pass.tex_h), c);
  const bool lower_left = g.device_origin && g.device_origin(g_dev) == kOriginLowerLeft;
  q.u0 = 0.0f;
  q.u1 = 1.0f;
  q.v0 = lower_left ? 1.0f : 0.0f;
  q.v1 = 1.0f - q.v0;
  q.textured = true;
  q.tex_slot = kTexSlotLayer;
  return q;
}

// Writes `q` to reserved element `index` and draws it.
void draw_reserved(const LayerPass& pass, const Quad& q, usize index, DrawState& st) noexcept {
  const usize at = pass.elems_base + index * kElementSize;
  write_element(g_data_mem.data() + at, q);
  draw_quad(pass.cmd, q, at, st);
}

// Puts translated quad `q` at a depth plane on the picture: depth = p[0] x + p[1] y + p[2], x and
// y 0..1.
void plane_z(Quad& q, const std::array<f32, 3>& p, f32 sw, f32 sh) noexcept {
  const f32 k = clip_z(1.0f) - clip_z(0.0f);
  q.m20 = k * p[0] / sw;
  q.m21 = k * p[1] / sh;
  q.z = k * (p[0] * q.x / sw + p[1] * q.y / sh + p[2]) + clip_z(0.0f);
}

// Binds the layer and the scene depth as targets, cleared to transparent.
void target_layer(LayerPass& pass) noexcept {
  static constexpr f32 kClear[4] = {0, 0, 0, 0};
  auto* layer_target = reinterpret_cast<NvnTexture*>(&g_layer);
  g.cmd_targets(pass.cmd, 1, &layer_target, nullptr, g_frame_depth, nullptr);
  g.cmd_viewport(pass.cmd, 0, 0, g_layer_w, g_layer_h);
  g.cmd_scissor(pass.cmd, 0, 0, g_layer_w, g_layer_h);
  g.cmd_depth_range(pass.cmd, 0.0f, 1.0f);
  g.cmd_clear_colour(pass.cmd, 0, kClear, kClearAllChannels);
  if (pass.clear_depth) {
    g.cmd_clear_depth(pass.cmd, 1.0f, true, 0, 0);
    pass.clear_depth = false;
  }
}

// Makes the scene depth Link's alone. Into the layer, his mask: what of the depth is in his box
// (in its rectangle, between his front and back, above the ground); then the depth goes to the
// far plane wherever the mask isn't.
void draw_link_mask(LayerPass& pass) noexcept {
  NvnCommandBuffer* cmd = pass.cmd;
  const auto barrier_zcull = (NvnBarrierBit::OrderPrimitives | NvnBarrierBit::OrderFragments |
                              NvnBarrierBit::InvalidateZcull)
                                 .raw();
  g.cmd_barrier(cmd, barrier_zcull);
  target_layer(pass);
  bind_frame(cmd, pass.view_at);
  const f32 sw = static_cast<f32>(pass.tex_w);
  const f32 sh = static_cast<f32>(pass.tex_h);
  const OverlayLinkBox& box = *g_frame_link;
  const Quad rect = make_quad(box.x0 * sw, box.y0 * sh, (box.x1 - box.x0) * sw,
                              (box.y1 - box.y0) * sh, GpuColor{1.0f, 1.0f, 1.0f, 1.0f});
  Quad in_front = rect;
  Quad behind = rect;
  for (auto& c : behind.c)
    c = GpuColor{0.0f, 0.0f, 0.0f, 1.0f};
  Quad ground = behind;
  plane_z(in_front, box.front, sw, sh);
  plane_z(behind, box.back, sw, sh);
  plane_z(ground, box.ground, sw, sh);
  const usize base = kMaxQuads - kLayerColours - kMaskQuads;
  DrawState st{};
  g.cmd_depth(cmd, &g_depth_tested);
  draw_reserved(pass, in_front, base, st);
  g.cmd_depth(cmd, &g_depth_beyond);
  draw_reserved(pass, behind, base + 1, st);
  g.cmd_depth(cmd, &g_depth_tested);
  draw_reserved(pass, ground, base + 2, st);
  g.cmd_barrier(cmd, (NvnBarrierBit::OrderPrimitives | NvnBarrierBit::OrderFragments |
                      NvnBarrierBit::InvalidateTexture)
                         .raw());

  g.cmd_targets(cmd, 0, nullptr, nullptr, g_frame_depth, nullptr);
  g.cmd_viewport(cmd, 0, 0, g_layer_w, g_layer_h);
  g.cmd_scissor(cmd, 0, 0, g_layer_w, g_layer_h);
  Quad far = layer_quad(pass, GpuColor{1.0f, 1.0f, 1.0f, 1.0f});
  far.mask = true;
  far.z = clip_z(1.0f);
  g.cmd_depth(cmd, &g_depth_far);
  draw_reserved(pass, far, base + 3, st);
  g.cmd_depth(cmd, &g_depth);
  g.cmd_uniform(cmd, kStageFragment, 4, g_data_gpu + g_off_material, 64);
  g.cmd_barrier(cmd, barrier_zcull);
  pass.after_composite = false;
}

// Colour k's layer: cleared, its depth-tested quads drawn into it against the depth as it is
// now, then laid over the picture in that colour.
void draw_layer_colour(LayerPass& pass, usize k) noexcept {
  NvnCommandBuffer* cmd = pass.cmd;
  if (pass.after_composite)
    g.cmd_barrier(cmd, (NvnBarrierBit::OrderPrimitives | NvnBarrierBit::OrderFragments).raw());
  target_layer(pass);
  bind_frame(cmd, pass.view_at);
  g.cmd_depth(cmd, &g_depth_tested);
  DrawState st{};
  for (int world = 1; world >= 0; --world) {
    g.cmd_uniform(cmd, kStageVertex, 1, g_data_gpu + (world ? pass.world_at : pass.view_at),
                  kUniformSize);
    for (usize i = 0; i < g_n_quads; ++i) {
      const Quad& q = g_quads[i];
      if (q.depth_tested && q.layer == k && q.world == (world != 0) &&
          !draw_quad(cmd, q, pass.elems_base + i * kElementSize, st))
        break;
    }
  }
  g.cmd_depth(cmd, &g_depth);
  g.cmd_barrier(cmd, (NvnBarrierBit::OrderPrimitives | NvnBarrierBit::OrderFragments |
                      NvnBarrierBit::InvalidateTexture)
                         .raw());

  g.cmd_targets(cmd, 1, &pass.target, nullptr, nullptr, nullptr);
  g.cmd_viewport(cmd, 0, 0, pass.tex_w, pass.tex_h);
  g.cmd_scissor(cmd, 0, 0, pass.tex_w, pass.tex_h);
  GpuColor c = g_layer_colours[k];
  c.a = 1.0f;
  st = DrawState{-1, -1};
  draw_reserved(pass, layer_quad(pass, c), kMaxQuads - kLayerColours + k, st);
  pass.after_composite = true;
}

// Writes view/element data for the slot, draws the depth layers, then every other quad.
void record_quad_draws(NvnCommandBuffer* cmd, NvnTexture* target, i32 tex_w, i32 tex_h,
                       usize slot) noexcept {
  const f32 sw = static_cast<f32>(tex_w);
  const f32 sh = static_cast<f32>(tex_h);
  const f32 view[16] = {2.0f / sw, 0, 0, 0, 0, -2.0f / sh, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1};
  const usize view_at = g_off_view + slot * kUniformSize;
  std::memcpy(g_data_mem.data() + view_at, view, sizeof(view));
  const usize world_at = g_off_world + slot * kUniformSize;
  std::memcpy(g_data_mem.data() + world_at, g_world, sizeof(g_world));

  const usize elems_base = g_off_elements + slot * kMaxQuads * kElementSize;
  for (usize i = 0; i < g_n_quads; ++i)
    write_element(g_data_mem.data() + elems_base + i * kElementSize, g_quads[i]);

  g.cmd_render_enable(cmd, true);
  // The scene-tested colours first, against the scene depth as the game left it; then the depth
  // is made Link's alone and the Link-tested colours go against it. On a new depth's first frame
  // the game's isn't copied in yet: all go against the cleared depth.
  const bool layered = g_frame_depth && (g_n_layer_colours > 0 || g_frame_depth_clear);
  if (layered) {
    LayerPass pass{cmd, target, tex_w, tex_h, elems_base, view_at, world_at,
                   g_frame_depth_clear, false};
    const bool scene_first = !g_frame_depth_clear;
    if (scene_first) {
      g.cmd_barrier(cmd, (NvnBarrierBit::OrderPrimitives | NvnBarrierBit::OrderFragments |
                          NvnBarrierBit::InvalidateZcull)
                             .raw());
      for (usize k = 0; k < g_n_layer_colours; ++k)
        if (g_layer_scene[k])
          draw_layer_colour(pass, k);
    }
    if (g_frame_link.has_value()) {
      draw_link_mask(pass);
    } else if (pass.clear_depth) {
      target_layer(pass);
    }
    for (usize k = 0; k < g_n_layer_colours; ++k)
      if (!g_layer_scene[k] || !scene_first)
        draw_layer_colour(pass, k);
    if (g_frame_depth_clear)
      scene_depth_primed();
  }

  NvnTexture* rt = target;
  g.cmd_targets(cmd, 1, &rt, nullptr, nullptr, nullptr);
  g.cmd_viewport(cmd, 0, 0, tex_w, tex_h);
  g.cmd_scissor(cmd, 0, 0, tex_w, tex_h);
  bind_frame(cmd, view_at);
  DrawState st{};
  for (usize i = 0; i < g_n_quads; ++i) {
    const Quad& q = g_quads[i];
    if ((q.depth_tested && layered) || q.world)
      continue;
    if (!draw_quad(cmd, q, elems_base + i * kElementSize, st))
      break;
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
