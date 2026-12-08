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
  Quad q{};
  q.custom_xform = true;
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
  q.custom_xform = true;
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


}  // namespace gpu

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

bool gpu_ui_render(NvnCommandBuffer* cmd, NvnTexture* target, i32 tex_w, i32 tex_h, usize slot_idx,
                   const CpuUiFrame& frame, const Overlay3DList& ov) noexcept {
  if (!g_ready || !cmd || !target || tex_w <= 0 || tex_h <= 0)
    return false;
  ensure_ctrl_textures();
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
