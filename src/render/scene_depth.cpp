#include "render/scene_depth.hpp"

#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>

#include "core/triple_buffer.hpp"
#include "platform/log.hpp"
#include "platform/time.hpp"

namespace gz::render {

namespace {

constexpr int kNvnFmtDepth32F = 0x34;
constexpr int kNvnPoolCpuUncached = 0x2;
constexpr int kNvnPoolGpuUncached = 0x10;
constexpr int kNvnSyncFlushForCpu = 0x1;
constexpr int kNvnSyncTimeoutExpired = 2;
constexpr int kNvnOriginLowerLeft = 0;

constexpr usize kPageSize = 0x1000;
constexpr i32 kMinSceneW = 256;
constexpr u32 kSceneGonePresents = 4;
constexpr usize kSlots = 8;
constexpr usize kMaxAskedBars = 16;
constexpr usize kMaxPoints = 64;  // 16 bars * 4 probes
constexpr usize kPointBytes = 16;
constexpr usize kResultSize = kSlots * kMaxPoints * kPointBytes;
constexpr u32 kUnwritten = 0x7FC0DEADu;
constexpr u32 kReadAfterPresents = 2;
constexpr i32 kMaxTries = 30;
constexpr f32 kNoDepthMs = 500.0f;
constexpr f32 kPendingMs = 300.0f;
constexpr f32 kFadeMs = 140.0f;
constexpr f32 kForgetMs = 1000.0f;
constexpr usize kMaxKnown = 32;

struct NvnObjStorage {
  alignas(16) u8 data[512];
};

struct NvnCopyRegion {
  i32 x, y, z, w, h, d;
};

using PoolBuilderDefaultsFn = void (*)(NvnObjStorage*);
using PoolBuilderDeviceFn = void (*)(NvnObjStorage*, NvnDevice*);
using PoolBuilderFlagsFn = void (*)(NvnObjStorage*, int);
using PoolBuilderStorageFn = void (*)(NvnObjStorage*, void*, usize);
using PoolInitFn = bool (*)(NvnObjStorage*, const NvnObjStorage*);
using PoolAddressFn = u64 (*)(const NvnObjStorage*);
using TexGetFormatFn = int (*)(const NvnTexture*);
using TexGetWidthFn = int (*)(const NvnTexture*);
using TexGetHeightFn = int (*)(const NvnTexture*);
using CopyTexToBufFn = void (*)(NvnCommandBuffer*, const NvnTexture*, const void*,
                                const NvnCopyRegion*, u64, int);
using CopyTexToTexFn = void (*)(NvnCommandBuffer*, const NvnTexture*, const void*,
                                const NvnCopyRegion*, const NvnTexture*, const void*,
                                const NvnCopyRegion*, int);
using SyncInitFn = bool (*)(NvnObjStorage*, NvnDevice*);
using QueueFenceFn = void (*)(NvnQueue*, NvnObjStorage*, int, int);
using SyncWaitFn = int (*)(const NvnObjStorage*, u64);
using WindowOriginFn = int (*)(const NvnDevice*);

struct DepthNvnFns {
  PoolBuilderDefaultsFn pool_builder_defaults = nullptr;
  PoolBuilderDeviceFn pool_builder_device = nullptr;
  PoolBuilderFlagsFn pool_builder_flags = nullptr;
  PoolBuilderStorageFn pool_builder_storage = nullptr;
  PoolInitFn pool_init = nullptr;
  PoolAddressFn pool_address = nullptr;
  TexGetFormatFn tex_format = nullptr;
  TexGetWidthFn tex_width = nullptr;
  TexGetHeightFn tex_height = nullptr;
  CopyTexToBufFn copy_to_buffer = nullptr;
  SyncInitFn sync_init = nullptr;
  QueueFenceFn queue_fence = nullptr;
  SyncWaitFn sync_wait = nullptr;
  WindowOriginFn window_origin = nullptr;
};

struct AskBatch {
  usize n_points = 0;
  usize n_bars = 0;
  std::array<f32, kMaxPoints> x{};
  std::array<f32, kMaxPoints> y{};
  std::array<f32, kMaxPoints> depth{};
  std::array<u8, kMaxPoints> bar_idx{};
  std::array<uptr, kMaxAskedBars> bar_id{};
};

enum SlotState : i32 {
  kSlotFree = 0,
  kSlotRecorded = 1,
  kSlotFenced = 2,
};

struct KnownBar {
  uptr id = 0;
  bool told = false;
  bool hidden = false;
  f32 shown = 0.0f;
  u64 born = 0;
  u64 drawn = 0;
};

constinit SceneDepthState g_state{};
constinit DepthNvnFns g_fns{};
constinit CopyTexToTexFn g_orig_copy_tex = nullptr;
constinit NvnDevice* g_device = nullptr;
constinit std::atomic<bool> g_ready{false};
constinit bool g_failed = false;
constinit bool g_lower_left = true;
constinit bool g_keep_last = false;
constinit bool g_lines_given_up = false;

constinit std::atomic<u32> g_presents{0};
constinit u32 g_scene_area = 0;
constinit u32 g_scene_seen = 0;

constinit TripleBuffer<AskBatch> g_ask_channel{};
constinit std::array<std::atomic<i32>, kSlots> g_slot_state{};
constinit std::array<AskBatch, kSlots> g_slot_ask{};
constinit std::array<u32, kSlots> g_slot_fenced{};
constinit std::array<i32, kSlots> g_slot_tries{};
constinit std::array<NvnObjStorage, kSlots> g_slot_sync{};
constinit NvnObjStorage g_result_pool{};
constinit u8* g_result_mem = nullptr;

constinit std::array<KnownBar, kMaxKnown> g_known{};
constinit u64 g_last_result = 0;

f32 ms_between(u64 then, u64 now) noexcept {
  const u64 freq = platform::tick_frequency();
  if (freq == 0 || now <= then)
    return 0.0f;
  return static_cast<f32>(now - then) * 1000.0f / static_cast<f32>(freq);
}

volatile u32* result_at(usize slot, usize i) noexcept {
  return reinterpret_cast<volatile u32*>(g_result_mem + (slot * kMaxPoints + i) * kPointBytes);
}

bool make_pool(NvnObjStorage& pool, void* mem, usize size, int flags) noexcept {
  NvnObjStorage builder{};
  g_fns.pool_builder_defaults(&builder);
  g_fns.pool_builder_device(&builder, g_device);
  g_fns.pool_builder_flags(&builder, flags);
  g_fns.pool_builder_storage(&builder, mem, size);
  return g_fns.pool_init(&pool, &builder);
}

bool init_depth_nvn(NvnGetProcFn get_proc, NvnDevice* dev) noexcept {
  if (!get_proc || !dev || !g_orig_copy_tex)
    return false;
  g_device = dev;
  g_fns.pool_builder_defaults =
      reinterpret_cast<PoolBuilderDefaultsFn>(get_proc(dev, "nvnMemoryPoolBuilderSetDefaults"));
  g_fns.pool_builder_device =
      reinterpret_cast<PoolBuilderDeviceFn>(get_proc(dev, "nvnMemoryPoolBuilderSetDevice"));
  g_fns.pool_builder_flags =
      reinterpret_cast<PoolBuilderFlagsFn>(get_proc(dev, "nvnMemoryPoolBuilderSetFlags"));
  g_fns.pool_builder_storage =
      reinterpret_cast<PoolBuilderStorageFn>(get_proc(dev, "nvnMemoryPoolBuilderSetStorage"));
  g_fns.pool_init = reinterpret_cast<PoolInitFn>(get_proc(dev, "nvnMemoryPoolInitialize"));
  g_fns.pool_address =
      reinterpret_cast<PoolAddressFn>(get_proc(dev, "nvnMemoryPoolGetBufferAddress"));
  g_fns.tex_format = reinterpret_cast<TexGetFormatFn>(get_proc(dev, "nvnTextureGetFormat"));
  g_fns.tex_width = reinterpret_cast<TexGetWidthFn>(get_proc(dev, "nvnTextureGetWidth"));
  g_fns.tex_height = reinterpret_cast<TexGetHeightFn>(get_proc(dev, "nvnTextureGetHeight"));
  g_fns.copy_to_buffer =
      reinterpret_cast<CopyTexToBufFn>(get_proc(dev, "nvnCommandBufferCopyTextureToBuffer"));
  g_fns.sync_init = reinterpret_cast<SyncInitFn>(get_proc(dev, "nvnSyncInitialize"));
  g_fns.queue_fence = reinterpret_cast<QueueFenceFn>(get_proc(dev, "nvnQueueFenceSync"));
  g_fns.sync_wait = reinterpret_cast<SyncWaitFn>(get_proc(dev, "nvnSyncWait"));
  g_fns.window_origin =
      reinterpret_cast<WindowOriginFn>(get_proc(dev, "nvnDeviceGetWindowOriginMode"));

  if (!g_fns.pool_builder_defaults || !g_fns.pool_builder_device || !g_fns.pool_builder_flags ||
      !g_fns.pool_builder_storage || !g_fns.pool_init || !g_fns.pool_address || !g_fns.tex_format ||
      !g_fns.tex_width || !g_fns.tex_height || !g_fns.copy_to_buffer || !g_fns.sync_init ||
      !g_fns.queue_fence || !g_fns.sync_wait || !g_fns.window_origin) {
    platform::log_raw("scene_depth: missing NVN proc; bars will show through walls");
    g_failed = true;
    return false;
  }

  g_result_mem = static_cast<u8*>(std::aligned_alloc(kPageSize, kResultSize));
  bool ok = g_result_mem != nullptr &&
            make_pool(g_result_pool, g_result_mem, kResultSize,
                      kNvnPoolCpuUncached | kNvnPoolGpuUncached);
  for (usize s = 0; s < kSlots && ok; ++s) {
    ok = g_fns.sync_init(&g_slot_sync[s], dev);
    g_slot_state[s].store(kSlotFree, std::memory_order_relaxed);
  }
  if (!ok) {
    platform::log_raw("scene_depth: failed to allocate depth readback pool/sync");
    g_failed = true;
    return false;
  }
  for (usize s = 0; s < kSlots; ++s)
    for (usize i = 0; i < kMaxPoints; ++i)
      *result_at(s, i) = kUnwritten;

  g_lower_left = (g_fns.window_origin(dev) == kNvnOriginLowerLeft);
  g_ready.store(true, std::memory_order_release);
  platform::log_printf("scene_depth: ready (origin %s)", g_lower_left ? "lower-left" : "upper-left");
  return true;
}

bool is_scene_copy(const NvnTexture* src, const NvnCopyRegion* sr, const NvnTexture* dst, i32& w,
                   i32& h) noexcept {
  if (!src || !dst || g_fns.tex_format(src) != kNvnFmtDepth32F ||
      g_fns.tex_format(dst) != kNvnFmtDepth32F) {
    return false;
  }
  w = g_fns.tex_width(src);
  h = g_fns.tex_height(src);
  if (w < kMinSceneW || g_fns.tex_width(dst) != w || g_fns.tex_height(dst) != h)
    return false;
  if (sr && (sr->x != 0 || sr->y != 0 || sr->w != w || sr->h != h))
    return false;
  const u32 area = static_cast<u32>(w) * static_cast<u32>(h);
  const u32 now = g_presents.load(std::memory_order_relaxed);
  if (now - g_scene_seen > kSceneGonePresents)
    g_scene_area = 0;
  if (area * 2u < g_scene_area)  // half-size depth copy
    return false;
  g_scene_area = area;
  g_scene_seen = now;
  g_state.depth_tex = src;
  g_state.width = w;
  g_state.height = h;
  g_state.valid = true;
  return true;
}

void copy_points(NvnCommandBuffer* cmd, const NvnTexture* src, const void* view, i32 w,
                 i32 h) noexcept {
  (void)g_ask_channel.acquire();
  const auto& latest = g_ask_channel.read_buf();
  if (latest.n_points == 0)
    return;
  usize s = 0;
  while (s < kSlots && g_slot_state[s].load(std::memory_order_acquire) != kSlotFree)
    ++s;
  if (s == kSlots)
    return;
  g_slot_ask[s] = latest;
  const auto& a = g_slot_ask[s];
  const u64 base_addr =
      g_fns.pool_address(&g_result_pool) + static_cast<u64>(s * kMaxPoints * kPointBytes);
  for (usize i = 0; i < a.n_points; ++i) {
    i32 px = static_cast<i32>(a.x[i] * static_cast<f32>(w));
    i32 py = static_cast<i32>((g_lower_left ? (1.0f - a.y[i]) : a.y[i]) * static_cast<f32>(h));
    if (px < 0) px = 0;
    if (px >= w) px = w - 1;
    if (py < 0) py = 0;
    if (py >= h) py = h - 1;
    const NvnCopyRegion texel{px, py, 0, 1, 1, 1};
    g_fns.copy_to_buffer(cmd, src, view, &texel, base_addr + static_cast<u64>(i * kPointBytes), 0);
  }
  g_slot_state[s].store(kSlotRecorded, std::memory_order_release);
}

void wrap_copy_tex_to_tex(NvnCommandBuffer* cmd, const NvnTexture* src, const void* src_view,
                          const NvnCopyRegion* src_reg, const NvnTexture* dst,
                          const void* dst_view, const NvnCopyRegion* dst_reg, int flags) {
  if (g_orig_copy_tex)
    g_orig_copy_tex(cmd, src, src_view, src_reg, dst, dst_view, dst_reg, flags);
  i32 w = 0, h = 0;
  if (!g_ready.load(std::memory_order_acquire) || !cmd ||
      !is_scene_copy(src, src_reg, dst, w, h)) {
    return;
  }
  copy_points(cmd, src, src_view, w, h);
}

i32 known_slot(uptr id, u64 now, bool make) noexcept {
  i32 free_slot = -1;
  for (usize i = 0; i < kMaxKnown; ++i) {
    if (g_known[i].drawn != 0 && g_known[i].id == id)
      return static_cast<i32>(i);
    if (free_slot < 0 && (g_known[i].drawn == 0 || ms_between(g_known[i].drawn, now) > kForgetMs))
      free_slot = static_cast<i32>(i);
  }
  if (!make || free_slot < 0)
    return -1;
  auto& k = g_known[static_cast<usize>(free_slot)];
  k.id = id;
  k.told = false;
  k.hidden = false;
  k.shown = 0.0f;
  k.born = now;
  k.drawn = now;
  return free_slot;
}

bool read_slot(usize s, u64 now) noexcept {
  const auto& a = g_slot_ask[s];
  std::array<bool, kMaxAskedBars> shows{};
  for (usize i = 0; i < a.n_points; ++i) {
    const u32 bits = *result_at(s, i);
    if (bits == kUnwritten)
      return false;
    f32 depth = 1.0f;
    std::memcpy(&depth, &bits, 4);
    if (!(depth < a.depth[i]))
      shows[a.bar_idx[i]] = true;
  }
  for (usize b = 0; b < a.n_bars; ++b) {
    const i32 k = known_slot(a.bar_id[b], now, false);
    if (k >= 0) {
      g_known[static_cast<usize>(k)].told = true;
      g_known[static_cast<usize>(k)].hidden = !shows[b];
    }
  }
  g_last_result = now;
  return true;
}

}  // namespace

void* scene_depth_wrap(std::string_view name, void* proc) noexcept {
  if (name == "nvnCommandBufferCopyTextureToTexture" && proc) {
    g_orig_copy_tex = reinterpret_cast<CopyTexToTexFn>(proc);
    return reinterpret_cast<void*>(&wrap_copy_tex_to_tex);
  }
  return nullptr;
}

void scene_depth_present(NvnGetProcFn get_proc, NvnDevice* device, NvnQueue* queue) noexcept {
  const u32 cur_presents = g_presents.fetch_add(1, std::memory_order_relaxed) + 1u;
  if (!g_ready.load(std::memory_order_acquire)) {
    if (g_failed || !init_depth_nvn(get_proc, device))
      return;
  }
  if (!queue)
    return;
  const u64 now = platform::monotonic_ticks();
  for (usize s = 0; s < kSlots; ++s) {
    const i32 st = g_slot_state[s].load(std::memory_order_acquire);
    if (st == kSlotRecorded) {
      g_fns.queue_fence(queue, &g_slot_sync[s], kNvnSyncAllGpuComplete, kNvnSyncFlushForCpu);
      g_slot_fenced[s] = cur_presents;
      g_slot_tries[s] = 0;
      g_slot_state[s].store(kSlotFenced, std::memory_order_release);
    } else if (st == kSlotFenced && cur_presents - g_slot_fenced[s] >= kReadAfterPresents) {
      if (g_fns.sync_wait(&g_slot_sync[s], 0) >= kNvnSyncTimeoutExpired)
        continue;
      if (!read_slot(s, now) && ++g_slot_tries[s] < kMaxTries) {
        g_fns.queue_fence(queue, &g_slot_sync[s], kNvnSyncAllGpuComplete, kNvnSyncFlushForCpu);
        g_slot_fenced[s] = cur_presents;
        continue;
      }
      for (usize i = 0; i < kMaxPoints; ++i)
        *result_at(s, i) = kUnwritten;
      g_slot_state[s].store(kSlotFree, std::memory_order_release);
    }
  }
}

void scene_depth_ask_bars(std::span<const DepthBarProbe> probes) noexcept {
  if (!g_ready.load(std::memory_order_acquire))
    return;
  auto& a = g_ask_channel.write_buf();
  a.n_points = 0;
  a.n_bars = 0;
  for (const auto& p : probes) {
    if (a.n_points >= kMaxPoints)
      break;
    // Find or register bar_id in this batch.
    usize bidx = a.n_bars;
    for (usize b = 0; b < a.n_bars; ++b) {
      if (a.bar_id[b] == p.id) {
        bidx = b;
        break;
      }
    }
    if (bidx == a.n_bars) {
      if (a.n_bars >= kMaxAskedBars)
        continue;
      a.bar_id[a.n_bars++] = p.id;
    }
    a.x[a.n_points] = p.x;
    a.y[a.n_points] = p.y;
    a.depth[a.n_points] = p.ref_depth;
    a.bar_idx[a.n_points] = static_cast<u8>(bidx);
    ++a.n_points;
  }
  g_ask_channel.publish();
}

f32 scene_depth_bar_alpha(uptr id, u64 now_ticks) noexcept {
  if (!g_ready.load(std::memory_order_acquire) || g_last_result == 0 ||
      ms_between(g_last_result, now_ticks) > kNoDepthMs) {
    return 1.0f;
  }
  const i32 k = known_slot(id, now_ticks, true);
  if (k < 0)
    return 1.0f;
  auto& kb = g_known[static_cast<usize>(k)];
  const f32 dt = ms_between(kb.drawn, now_ticks);
  kb.drawn = now_ticks;
  const bool show = kb.told ? !kb.hidden : (ms_between(kb.born, now_ticks) > kPendingMs);
  const f32 step = dt / kFadeMs;
  f32 v = kb.shown + (show ? step : -step);
  if (v < 0.0f) v = 0.0f;
  if (v > 1.0f) v = 1.0f;
  kb.shown = v;
  return v * v * (3.0f - 2.0f * v);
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
  g_lines_given_up = false;
  g_last_result = 0;
  for (auto& k : g_known)
    k = {};
}

}  // namespace gz::render
