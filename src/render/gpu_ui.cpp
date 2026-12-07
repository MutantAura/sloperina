#include "render/gpu_ui.hpp"

#include <array>
#include <cstring>

#include "app/binds.hpp"
#include "core/alloc.hpp"
#include "core/string.hpp"
#include "platform/libc_imports.hpp"
#include "platform/log.hpp"
#include "render/game_font.hpp"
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
constexpr u32 kBandDarkRgb = 0x12100Eu;
constexpr u32 kBandLightRgb = 0xFFF4DCu;
constexpr u32 kTitleRgb = 0xF5D685u;
constexpr u32 kCrumbRgb = 0xC4B284u;
constexpr u32 kNormalRgb = 0xECE8DEu;
constexpr u32 kSelectedRgb = 0xFFFFFFu;
constexpr u32 kDimRgb = 0x969187u;
constexpr u32 kCheckOnRgb = 0xF5D685u;

enum : int {
  kPoolCpuUncached = 0x02,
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
  kTarget2D = 1,
  kSwizzleR = 2,
  kSwizzleG = 3,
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
  GpuColor c[4]{};
  f32 u0 = 0.0f, v0 = 0.0f, u1 = 0.0f, v1 = 0.0f;
  bool textured = false;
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
constinit usize g_off_atlas = 0;

constinit NvnObj g_atlas{};
constinit NvnObj g_sampler{};
constinit NvnObj g_texture_pool{};
constinit NvnObj g_sampler_pool{};
constinit NvnHandle g_atlas_handle = 0;
constinit bool g_descriptors_dirty = true;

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

void draw_checkbox(f32 x, f32 y, f32 sz, bool on, u32 rgb) noexcept {
  const GpuColor frame = rgb_to_gpu(rgb, on ? 0.90f : 0.55f);
  const f32 t = 1.5f;
  push_rect(x, y, sz, t, frame);
  push_rect(x, y + sz - t, sz, t, frame);
  push_rect(x, y, t, sz, frame);
  push_rect(x + sz - t, y, t, sz, frame);
  if (on) {
    const f32 pad = 3.5f;
    push_rect(x + pad, y + pad, sz - pad * 2.0f, sz - pad * 2.0f, rgb_to_gpu(kCheckOnRgb, 0.95f));
  }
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
  for (char ch : text) {
    const auto* rg = game_font_glyph(face, static_cast<u8>(ch), px_h);
    if (rg)
      w += static_cast<f32>(rg->advance);
  }
  return w;
}

void push_text(f32 x, f32 y, std::string_view text, FontFace face, i32 px_h, GpuColor c) noexcept {
  const i32 asc = game_font_ascent(face, px_h);
  f32 cx = x;
  for (char ch : text) {
    const u32 cp = static_cast<u8>(ch);
    const auto* rg = game_font_glyph(face, cp, px_h);
    if (!rg)
      continue;
    if (const auto* ae = get_atlas_glyph(*rg); ae && g_n_quads < kMaxQuads) {
      Quad& q = g_quads[g_n_quads++];
      q = {};
      q.x = cx + static_cast<f32>(rg->xoff);
      q.y = y + static_cast<f32>(asc + rg->yoff);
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
    cx += static_cast<f32>(rg->advance);
  }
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

void emit_menu_panel_gpu(const TextPanel& panel) noexcept {
  if (!panel.visible || panel.cols == 0 || panel.rows == 0)
    return;

  const i32 font_px = 18 + (panel.scale - 1) * 4;
  const i32 hint_px = font_px - 3;
  const f32 row_h = static_cast<f32>(font_px + 10);
  const f32 pad_x = 28.0f;
  const f32 pad_y = 18.0f;
  const f32 indent_px = 18.0f;

  // Measure required panel width across title, items, hint, and bottom controls.
  f32 panel_w = 340.0f + static_cast<f32>(panel.scale - 1) * 56.0f;
  const std::string_view crumb(panel.crumb.data());
  if (!crumb.empty()) {
    const f32 cw = measure_text(crumb, FontFace::Bold, font_px + 2) + pad_x * 2.0f + 40.0f;
    if (cw > panel_w)
      panel_w = cw;
  }

  usize item_rows = 0;
  for (usize r = 2; r < panel.rows && r < kPanelRows; ++r) {
    const auto& rm = panel.row_meta[r];
    if (rm.label[0] == '\0')
      continue;
    item_rows = r - 1;
    const f32 lw = measure_text(rm.label.data(), FontFace::Bold, font_px);
    const f32 vw = rm.value[0] ? measure_text(rm.value.data(), FontFace::Bold, font_px) : 0.0f;
    const f32 need = pad_x + static_cast<f32>(rm.indent) * indent_px + lw +
                     (vw > 0.0f ? (36.0f + vw) : 0.0f) + 28.0f;
    if (need > panel_w)
      panel_w = need;
  }

  const std::string_view hint(panel.hint.data());
  if (!hint.empty()) {
    const f32 hw = draw_or_measure_rich_text(0.0f, 0.0f, hint, FontFace::Regular, hint_px,
                                             rgb_to_gpu(kDimRgb), rgb_to_gpu(kNormalRgb), false) +
                   pad_x * 2.0f;
    if (hw > panel_w)
      panel_w = hw;
  }

  if (panel.show_controls) {
    const f32 ctrl_w = draw_or_measure_controls(0.0f, 0.0f, hint_px, panel, false) + pad_x * 2.0f;
    if (ctrl_w > panel_w)
      panel_w = ctrl_w;
  }

  const f32 title_h = row_h + 6.0f;
  const f32 list_h = static_cast<f32>(item_rows) * row_h;
  const f32 hint_h = !hint.empty() ? static_cast<f32>(hint_px + 12) : 0.0f;
  const f32 ctrl_h = panel.show_controls ? static_cast<f32>(hint_px + 14) : 0.0f;
  const f32 panel_h = pad_y * 2.0f + title_h + list_h + hint_h + ctrl_h;
  const f32 px = static_cast<f32>(panel.x);
  const f32 py = static_cast<f32>(panel.y);

  // Soft-feathered warm charcoal backdrop (master nativeui.c draw_band style).
  draw_band(px - 14.0f, py - 12.0f, panel_w + 48.0f, panel_h + 24.0f, 18.0f, 44.0f, 14.0f, 14.0f,
            0.80f);

  // 1. Breadcrumb title row (warm crumb prefix + gold current title + faded hairline).
  f32 cur_y = py + pad_y;
  {
    const std::string_view title_str = !crumb.empty() ? crumb : std::string_view(panel.row_meta[0].label.data());
    const usize last_sep = title_str.rfind(" > ");
    f32 tx = px + pad_x;
    if (last_sep != std::string_view::npos) {
      const std::string_view prefix = sv_slice(title_str, 0, last_sep + 3);
      const std::string_view cur_name = sv_slice(title_str, last_sep + 3);
      push_text(tx, cur_y, prefix, FontFace::Regular, font_px, rgb_to_gpu(kCrumbRgb, 1.0f));
      tx += measure_text(prefix, FontFace::Regular, font_px);
      push_text(tx, cur_y - 1.0f, cur_name, FontFace::Bold, font_px + 2,
                rgb_to_gpu(kTitleRgb, 1.0f));
      tx += measure_text(cur_name, FontFace::Bold, font_px + 2);
    } else {
      push_text(tx, cur_y - 1.0f, title_str, FontFace::Bold, font_px + 2,
                rgb_to_gpu(kTitleRgb, 1.0f));
      tx += measure_text(title_str, FontFace::Bold, font_px + 2);
    }
    draw_faded_strip(tx + 14.0f, px + panel_w - 8.0f, cur_y + static_cast<f32>(font_px) * 0.55f,
                     1.5f, 0.05f, 0.55f, kBandLightRgb, 0.30f);
  }
  cur_y += title_h;

  // 2. Scroll bar on the left when list overflows visible rows.
  const f32 list_top_y = cur_y;
  if (panel.scroll_total > panel.scroll_visible && panel.scroll_visible > 0 && item_rows > 0) {
    const f32 track_h = static_cast<f32>(item_rows) * row_h - 6.0f;
    const f32 track_x = px + 11.0f;
    push_rect(track_x, list_top_y + 2.0f, 3.0f, track_h, rgb_to_gpu(kBandLightRgb, 0.14f));
    const f32 frac_h = static_cast<f32>(panel.scroll_visible) / static_cast<f32>(panel.scroll_total);
    const f32 frac_y = static_cast<f32>(panel.scroll_top) / static_cast<f32>(panel.scroll_total);
    const f32 thumb_h = (track_h * frac_h < 14.0f) ? 14.0f : (track_h * frac_h);
    const f32 thumb_y = list_top_y + 2.0f + (track_h - thumb_h) * (frac_y / (1.0f - frac_h + 0.0001f));
    push_rect(track_x, thumb_y, 3.0f, thumb_h, rgb_to_gpu(kTitleRgb, 0.72f));
  }

  // 3. Item rows (headings, submenus, toggles, values, binds, return/close).
  for (usize r = 2; r < panel.rows && r < kPanelRows; ++r) {
    const auto& rm = panel.row_meta[r];
    if (rm.label[0] == '\0')
      continue;
    const f32 ry = cur_y;
    cur_y += row_h;

    if (rm.kind == RowKind::Heading) {
      const std::string_view hlbl(rm.label.data());
      push_text(px + pad_x, ry + 1.0f, hlbl, FontFace::Bold, font_px - 2,
                rgb_to_gpu(kCrumbRgb, 0.95f));
      const f32 hw = measure_text(hlbl, FontFace::Bold, font_px - 2);
      draw_faded_strip(px + pad_x + hw + 10.0f, px + panel_w - 14.0f,
                       ry + static_cast<f32>(font_px) * 0.52f, 1.0f, 0.05f, 0.50f, kBandLightRgb,
                       0.20f);
      continue;
    }

    if (rm.selected) {
      draw_faded_strip(px + 6.0f, px + panel_w + 10.0f, ry - 3.0f, row_h - 1.0f, 0.08f, 0.35f,
                       kBandLightRgb, 0.16f);
      draw_faded_strip(px + 6.0f, px + panel_w + 10.0f, ry - 3.0f, 1.5f, 0.08f, 0.35f,
                       kBandLightRgb, 0.45f);
      draw_faded_strip(px + 6.0f, px + panel_w + 10.0f, ry + row_h - 5.5f, 1.5f, 0.08f, 0.35f,
                       kBandLightRgb, 0.45f);
    }

    const FontFace face = rm.selected ? FontFace::Bold : FontFace::Regular;
    const u32 text_rgb = (rm.kind == RowKind::Normal)
                             ? kDimRgb
                             : (rm.selected ? kSelectedRgb : kNormalRgb);
    const f32 lx = px + pad_x + static_cast<f32>(rm.indent) * indent_px;
    push_text(lx, ry, rm.label.data(), face, font_px, rgb_to_gpu(text_rgb, 1.0f));

    const f32 right_x = px + panel_w - 18.0f;
    if (rm.kind == RowKind::ToggleOn || rm.kind == RowKind::ToggleOff) {
      const f32 csz = static_cast<f32>(font_px) * 0.72f;
      draw_checkbox(right_x - csz, ry + (row_h - csz) * 0.32f, csz, rm.kind == RowKind::ToggleOn,
                    text_rgb);
    } else if (rm.kind == RowKind::Submenu) {
      const f32 vw = measure_text(">", face, font_px);
      push_text(right_x - vw, ry, ">", face, font_px,
                rgb_to_gpu(rm.selected ? kTitleRgb : kDimRgb, 1.0f));
    } else if (rm.value[0] != '\0') {
      const std::string_view val(rm.value.data());
      const f32 vw = draw_or_measure_rich_text(0.0f, ry, val, face, font_px,
                                               rgb_to_gpu(text_rgb, 1.0f),
                                               rgb_to_gpu(text_rgb, 1.0f), false);
      draw_or_measure_rich_text(right_x - vw, ry, val, face, font_px, rgb_to_gpu(text_rgb, 1.0f),
                                rgb_to_gpu(text_rgb, 1.0f), true);
    }
  }

  // 4. Selected item hint with inline Switch button glyphs.
  if (!hint.empty()) {
    cur_y += 6.0f;
    draw_or_measure_rich_text(px + pad_x, cur_y, hint, FontFace::Regular, hint_px,
                              rgb_to_gpu(kDimRgb, 1.0f), rgb_to_gpu(kNormalRgb, 1.0f), true);
    cur_y += static_cast<f32>(hint_px + 6);
  }

  // 5. Bottom controls bar: "select [L]   return [R]+[d-left]   close [R]+[rs-down]"
  if (panel.show_controls) {
    cur_y += 6.0f;
    draw_faded_strip(px + 14.0f, px + panel_w - 8.0f, cur_y - 4.0f, 1.0f, 0.08f, 0.45f,
                     kBandLightRgb, 0.18f);
    (void)draw_or_measure_controls(px + pad_x, cur_y + 2.0f, hint_px, panel, true);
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

  // Soft-feathered watch guide band matching master nativeui.c.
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
  e[0] = 1.0f;
  e[3] = q.x;
  e[5] = 1.0f;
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

  // 2. Atlas texture builder to measure size/alignment.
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
  at = round_up(at, atlas_align > kPage ? atlas_align : kPage);
  g_off_atlas = at; at += atlas_size;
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
  g_data_gpu = g.pool.address(&g_data_pool);

  static constexpr f32 kCorners[8] = {0, 0, 1, 0, 0, 1, 1, 1};
  std::memcpy(g_data_mem.data() + g_off_vertices, kCorners, sizeof(kCorners));
  f32 mat[16] = {1, 1, 1, 1, 0, 0, 0, 0, 1, 1};
  const u32 discard_clear = 0x2u;
  std::memcpy(&mat[10], &discard_clear, 4);
  std::memcpy(g_data_mem.data() + g_off_material, mat, sizeof(mat));

  g.tb_storage(&tb, &g_data_pool, static_cast<isize>(g_off_atlas));
  NvnObj sb{};
  g.sb_device(&sb, device);
  g.sb_defaults(&sb);
  g.sb_filter(&sb, kFilterLinear, kFilterLinear);
  g.sb_wrap(&sb, kWrapClampToEdge, kWrapClampToEdge, kWrapClampToEdge);

  if (!g.texture_init(&g_atlas, &tb) || !g.sampler_init(&g_sampler, &sb) ||
      !g.texture_pool_init(&g_texture_pool, &g_data_pool, static_cast<isize>(g_off_textures),
                           kPoolEntries) ||
      !g.sampler_pool_init(&g_sampler_pool, &g_data_pool, static_cast<isize>(g_off_samplers),
                           kPoolEntries)) {
    g_failed = true;
    platform::log_raw("gpu_ui: failed to init atlas/sampler/descriptor pools");
    return false;
  }
  g.texture_pool_register(&g_texture_pool, our_tex_id, &g_atlas, nullptr);
  g.sampler_pool_register(&g_sampler_pool, our_smp_id, &g_sampler);
  g_atlas_handle = g.texture_handle(device, our_tex_id, our_smp_id);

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

void emit_overlay3d_gpu(const Overlay3DList& ov, i32 tex_w, i32 tex_h) noexcept {
  if (!ov.has_camera)
    return;

  // 1. 3D lines (near-plane clipped, axis-stepped GPU quads).
  for (const auto& ln : ov.lines) {
    if (g_n_quads + 16u >= kMaxQuads)
      break;
    auto proj = clip_and_project_line(ov.view_proj, ln.a, ln.b, tex_w, tex_h);
    if (!proj.has_value())
      continue;
    const f32 dx = proj->b.x - proj->a.x;
    const f32 dy = proj->b.y - proj->a.y;
    const f32 adx = dx < 0.0f ? -dx : dx;
    const f32 ady = dy < 0.0f ? -dy : dy;
    const f32 span = adx + ady;
    const f32 w = ln.width > 1.0f ? ln.width : 2.0f;
    const GpuColor col = rgba_to_gpu(ln.rgba);
    if (span < 1.5f) {
      push_rect(proj->a.x - w * 0.5f, proj->a.y - w * 0.5f, w, w, col);
      continue;
    }
    const int steps = span < 12.0f ? 2 : (span > 160.0f ? 16 : static_cast<int>(span / 10.0f));
    for (int s = 0; s < steps && g_n_quads < kMaxQuads; ++s) {
      const f32 t0 = static_cast<f32>(s) / static_cast<f32>(steps);
      const f32 t1 = static_cast<f32>(s + 1) / static_cast<f32>(steps);
      const f32 x0 = proj->a.x + dx * t0;
      const f32 y0 = proj->a.y + dy * t0;
      const f32 x1 = proj->a.x + dx * t1;
      const f32 y1 = proj->a.y + dy * t1;
      const f32 rx = x0 < x1 ? x0 : x1;
      const f32 ry = y0 < y1 ? y0 : y1;
      const f32 rw = (x0 < x1 ? (x1 - x0) : (x0 - x1)) + w;
      const f32 rh = (y0 < y1 ? (y1 - y0) : (y0 - y1)) + w;
      push_rect(rx - w * 0.5f, ry - w * 0.5f, rw, rh, col);
    }
  }

  // 2. Floating enemy HP bars with drain trail & scene_depth occlusion.
  const u64 now = platform::monotonic_ticks();
  for (const auto& bar : ov.bars) {
    if (g_n_quads + 16u >= kMaxQuads)
      break;
    auto p = project_world_point(ov.view_proj, bar.world_pos, tex_w, tex_h);
    if (!p.has_value())
      continue;
    const f32 occ = bar.xray ? 1.0f : scene_depth_bar_alpha(static_cast<uptr>(bar.probe_slot + 1), now);
    if (occ <= 0.01f)
      continue;
    const f32 bw = 96.0f;
    const f32 bh = 10.0f;
    const f32 bx = p->x - bw * 0.5f;
    const f32 by = p->y - bh * 0.5f;
    push_rect(bx - 2.0f, by - 2.0f, bw + 4.0f, bh + 4.0f, GpuColor{0.05f, 0.06f, 0.08f, 0.80f * occ});
    const f32 trail = bar.trail_frac < 0.0f ? 0.0f : (bar.trail_frac > 1.0f ? 1.0f : bar.trail_frac);
    const f32 hp = bar.hp_frac < 0.0f ? 0.0f : (bar.hp_frac > 1.0f ? 1.0f : bar.hp_frac);
    if (trail > hp) {
      GpuColor tc = rgba_to_gpu(bar.trail_rgba);
      tc.a *= occ;
      push_rect(bx, by, bw * trail, bh, tc);
    }
    if (hp > 0.0f) {
      GpuColor fc = rgba_to_gpu(bar.fill_rgba);
      fc.a *= occ;
      push_rect(bx, by, bw * hp, bh, fc);
    }
    if (!bar.label.empty()) {
      push_text(bx, by - 16.0f, bar.label.view(), FontFace::Regular, 14,
                GpuColor{1.0f, 0.98f, 0.90f, occ});
    }
  }

  // 3. 3D world labels.
  for (const auto& lbl : ov.labels) {
    if (g_n_quads + 24u >= kMaxQuads)
      break;
    auto p = project_world_point(ov.view_proj, lbl.pos, tex_w, tex_h);
    if (!p.has_value())
      continue;
    push_text(p->x, p->y, lbl.text.view(), FontFace::Regular, 18, rgba_to_gpu(lbl.rgba));
  }
}

bool gpu_ui_render(NvnCommandBuffer* cmd, NvnTexture* target, i32 tex_w, i32 tex_h, usize slot_idx,
                   const CpuUiFrame& frame, const Overlay3DList& ov) noexcept {
  if (!g_ready || !cmd || !target || tex_w <= 0 || tex_h <= 0)
    return false;
  const bool has_3d = ov.has_camera && (!ov.lines.empty() || !ov.bars.empty() || !ov.labels.empty());
  const bool has_ui = frame.menu.visible || frame.notice.visible || frame.watches.visible ||
                      frame.input_display.visible || frame.guide.visible ||
                      frame.log_notices.count > 0;
  if (!has_ui && !has_3d)
    return false;

  g_n_quads = 0;
  emit_overlay3d_gpu(ov, tex_w, tex_h);
  emit_menu_panel_gpu(frame.menu);
  emit_watch_panel_gpu(frame.notice);

  GpuUiCanvas canvas;
  render_native_watches(canvas, frame.watches, tex_w, tex_h, frame.opacity);
  render_native_input_display(canvas, frame.input_display, tex_w, tex_h, frame.opacity);
  render_native_log_notices(canvas, frame.log_notices, tex_w, tex_h, frame.opacity);
  render_native_guide(canvas, frame.guide, tex_w, tex_h, frame.opacity);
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
  for (usize i = 0; i < g_n_quads; ++i) {
    if (g.cmd_free && g.cmd_free(cmd) < kCmdReserve)
      break;
    const int want_prog = g_quads[i].textured ? 1 : 0;
    if (want_prog != bound_prog) {
      g.cmd_program(cmd, &g_programs[want_prog], kStagesGraphics);
      bound_prog = want_prog;
    }
    const NvnAddr elem_addr = g_data_gpu + elems_base + i * kElementSize;
    g.cmd_storage(cmd, kStageVertex, 6, elem_addr, kElementSize);
    g.cmd_draw(cmd, kPrimTriangleStrip, 0, 4);
  }
  return true;
}

}  // namespace gz::render
