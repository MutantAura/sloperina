#include "render/nvn_hook.hpp"

#include <array>
#include <atomic>
#include <string_view>

#include "platform/got.hpp"
#include "platform/libc_imports.hpp"
#include "platform/log.hpp"
#include "platform/svc.hpp"
#include "render/cpu_ui.hpp"
#include "render/nvn_types.hpp"

extern "C" void* nvnBootstrapLoader(const char* name);

namespace gz::render {

namespace {

using BootstrapFn = void* (*)(const char*);
using PresentFn = void (*)(NvnQueue*, NvnWindow*, int);
using SetTexturesFn = void (*)(void*, int, NvnTexture* const*);
using DeviceInitFn = bool (*)(NvnDevice*, const void*);

constexpr usize kMaxTextures = 8;
constexpr usize kSlots = 2;
constexpr usize kPage = 0x1000;
constexpr usize kCmdMemSize = 0x10000;
constexpr usize kCtrlMemSize = 0x4000;
constexpr usize kPixelBufSize = 0x180000;  // 1.5 MiB per slot (fits 848x432 RGBA8/RGB10A2)
constexpr usize kSlotPoolSize = kCmdMemSize + kPixelBufSize;
constexpr u64 kSlotWaitNs = 100'000'000ull;

struct NvnFns {
  void (*pool_builder_defaults)(NvnObj*) = nullptr;
  void (*pool_builder_device)(NvnObj*, NvnDevice*) = nullptr;
  void (*pool_builder_flags)(NvnObj*, int) = nullptr;
  void (*pool_builder_storage)(NvnObj*, void*, usize) = nullptr;
  bool (*pool_init)(NvnObj*, const NvnObj*) = nullptr;
  NvnAddr (*pool_address)(const NvnObj*) = nullptr;
  bool (*cmd_init)(NvnObj*, NvnDevice*) = nullptr;
  void (*cmd_add_command)(NvnObj*, const NvnObj*, isize, usize) = nullptr;
  void (*cmd_add_control)(NvnObj*, void*, usize) = nullptr;
  void (*cmd_begin)(NvnObj*) = nullptr;
  NvnHandle (*cmd_end)(NvnObj*) = nullptr;
  void (*cmd_copy_to_texture)(NvnObj*, NvnAddr, const NvnTexture*, const void*, const NvnRegion*, int) = nullptr;
  void (*queue_submit)(NvnQueue*, int, const NvnHandle*) = nullptr;
  void (*queue_fence)(NvnQueue*, NvnObj*, int, int) = nullptr;
  bool (*sync_init)(NvnObj*, NvnDevice*) = nullptr;
  int (*sync_wait)(const NvnObj*, u64) = nullptr;
  int (*tex_width)(const NvnTexture*) = nullptr;
  int (*tex_height)(const NvnTexture*) = nullptr;
  int (*tex_format)(const NvnTexture*) = nullptr;
};

struct RenderSlot {
  u8* pool_mem = nullptr;
  u8* ctrl_mem = nullptr;
  NvnObj pool{};
  NvnObj cmd{};
  NvnObj sync{};
  NvnAddr pool_gpu_addr = 0;
  bool fenced = false;
};

constinit void* g_next_bootstrap = nullptr;
constinit NvnGetProcFn g_real_getproc = nullptr;
constinit PresentFn g_real_present = nullptr;
constinit SetTexturesFn g_real_set_textures = nullptr;
constinit DeviceInitFn g_real_device_init = nullptr;
constinit NvnDevice* g_device = nullptr;
constinit std::array<NvnTexture*, kMaxTextures> g_swapchain{};
constinit int g_swapchain_count = 0;
constinit NvnFns g_fn{};
constinit std::array<RenderSlot, kSlots> g_slots{};
constinit usize g_cur_slot = 0;
constinit bool g_ready = false;
constinit bool g_failed = false;
constinit u32 g_fail_code = 0;
constinit std::atomic<u32> g_presents{0};

bool load_nvn_procs() noexcept {
  if (!g_real_getproc || !g_device)
    return false;
  auto load = [&]<typename Fn>(Fn& dst, const char* name) -> bool {
    dst = reinterpret_cast<Fn>(g_real_getproc(g_device, name));
    return dst != nullptr;
  };
  return load(g_fn.pool_builder_defaults, "nvnMemoryPoolBuilderSetDefaults") &&
         load(g_fn.pool_builder_device, "nvnMemoryPoolBuilderSetDevice") &&
         load(g_fn.pool_builder_flags, "nvnMemoryPoolBuilderSetFlags") &&
         load(g_fn.pool_builder_storage, "nvnMemoryPoolBuilderSetStorage") &&
         load(g_fn.pool_init, "nvnMemoryPoolInitialize") &&
         load(g_fn.pool_address, "nvnMemoryPoolGetBufferAddress") &&
         load(g_fn.cmd_init, "nvnCommandBufferInitialize") &&
         load(g_fn.cmd_add_command, "nvnCommandBufferAddCommandMemory") &&
         load(g_fn.cmd_add_control, "nvnCommandBufferAddControlMemory") &&
         load(g_fn.cmd_begin, "nvnCommandBufferBeginRecording") &&
         load(g_fn.cmd_end, "nvnCommandBufferEndRecording") &&
         load(g_fn.cmd_copy_to_texture, "nvnCommandBufferCopyBufferToTexture") &&
         load(g_fn.queue_submit, "nvnQueueSubmitCommands") &&
         load(g_fn.queue_fence, "nvnQueueFenceSync") &&
         load(g_fn.sync_init, "nvnSyncInitialize") &&
         load(g_fn.sync_wait, "nvnSyncWait") &&
         load(g_fn.tex_width, "nvnTextureGetWidth") &&
         load(g_fn.tex_height, "nvnTextureGetHeight") &&
         load(g_fn.tex_format, "nvnTextureGetFormat");
}

bool init_render_slots() noexcept {
  if (g_ready)
    return true;
  if (g_failed)
    return false;
  if (!load_nvn_procs()) {
    g_failed = true;
    g_fail_code = g_device ? 1u : 4u;
    platform::log_raw("nvn: missing required NVN procs");
    return false;
  }

  for (auto& s : g_slots) {
    s.pool_mem = static_cast<u8*>(aligned_alloc(kPage, kSlotPoolSize));
    s.ctrl_mem = static_cast<u8*>(aligned_alloc(kPage, kCtrlMemSize));
    if (!s.pool_mem || !s.ctrl_mem) {
      g_failed = true;
      g_fail_code = 2u;
      platform::log_raw("nvn: failed to allocate render slot memory");
      return false;
    }
    NvnObj pb{};
    g_fn.pool_builder_defaults(&pb);
    g_fn.pool_builder_device(&pb, g_device);
    g_fn.pool_builder_flags(&pb, kNvnPoolCpuUncached | kNvnPoolGpuCached);
    g_fn.pool_builder_storage(&pb, s.pool_mem, kSlotPoolSize);
    if (!g_fn.pool_init(&s.pool, &pb) || !g_fn.cmd_init(&s.cmd, g_device) ||
        !g_fn.sync_init(&s.sync, g_device)) {
      g_failed = true;
      g_fail_code = 3u;
      platform::log_raw("nvn: failed to initialize pool/cmd/sync");
      return false;
    }
    s.pool_gpu_addr = g_fn.pool_address(&s.pool);
    s.fenced = false;
  }
  g_ready = true;
  platform::log_raw("nvn: CPU overlay ready");
  return true;
}

void draw_cpu_overlay(NvnQueue* queue, int tex_index) noexcept {
  if (tex_index < 0 || tex_index >= g_swapchain_count)
    return;
  NvnTexture* tex = g_swapchain[static_cast<usize>(tex_index)];
  if (!tex)
    return;

  auto& ch = cpu_ui_channel();
  ch.acquire();
  const auto& frame = ch.read_buf();
  if (!frame.menu.visible && !frame.notice.visible)
    return;

  if (!init_render_slots())
    return;

  const int fmt = g_fn.tex_format(tex);
  const int tw = g_fn.tex_width(tex);
  const int th = g_fn.tex_height(tex);
  const usize bpp = nvn_format_bpp(fmt);
  if (bpp == 0 || tw <= 0 || th <= 0)
    return;

  RenderSlot& slot = g_slots[g_cur_slot];
  if (slot.fenced) {
    const int wait_rc = g_fn.sync_wait(&slot.sync, kSlotWaitNs);
    if (wait_rc != kNvnSyncAlreadySignalled && wait_rc != kNvnSyncConditionSatisfied)
      return;
    slot.fenced = false;
  }

  g_fn.cmd_add_command(&slot.cmd, &slot.pool, 0, kCmdMemSize);
  g_fn.cmd_add_control(&slot.cmd, slot.ctrl_mem, kCtrlMemSize);
  g_fn.cmd_begin(&slot.cmd);

  usize buf_off = kCmdMemSize;
  bool drew_any = false;

  auto emit_panel = [&](const TextPanel& panel) {
    if (!panel.visible || buf_off >= kSlotPoolSize)
      return;
    buf_off = (buf_off + 255u) & ~usize{255u};
    if (buf_off >= kSlotPoolSize)
      return;
    const auto sz = rasterize_panel(panel, fmt, slot.pool_mem + buf_off, kSlotPoolSize - buf_off);
    if (sz.w <= 0 || sz.h <= 0 || panel.x < 0 || panel.y < 0 || panel.x + sz.w > tw || panel.y + sz.h > th)
      return;
    const NvnRegion region{panel.x, panel.y, 0, sz.w, sz.h, 1};
    g_fn.cmd_copy_to_texture(&slot.cmd, slot.pool_gpu_addr + buf_off, tex, nullptr, &region, 0);
    buf_off += static_cast<usize>(sz.w) * static_cast<usize>(sz.h) * bpp;
    drew_any = true;
  };

  emit_panel(frame.menu);
  emit_panel(frame.notice);

  const NvnHandle handle = g_fn.cmd_end(&slot.cmd);
  if (drew_any) {
    g_fn.queue_submit(queue, 1, &handle);
    g_fn.queue_fence(queue, &slot.sync, kNvnSyncAllGpuComplete, 0);
    slot.fenced = true;
    g_cur_slot = (g_cur_slot + 1u) % kSlots;
  }
}

void hook_present(NvnQueue* queue, NvnWindow* window, int index) {
  g_presents.fetch_add(1u, std::memory_order_relaxed);
  draw_cpu_overlay(queue, index);
  g_real_present(queue, window, index);
}

void hook_set_textures(void* builder, int count, NvnTexture* const* textures) {
  g_swapchain_count = 0;
  const int n = count < static_cast<int>(kMaxTextures) ? count : static_cast<int>(kMaxTextures);
  for (int i = 0; i < n; ++i)
    g_swapchain[static_cast<usize>(i)] = textures[i];
  g_swapchain_count = n;
  g_real_set_textures(builder, count, textures);
}

bool hook_device_init(NvnDevice* dev, const void* builder) {
  const bool ok = g_real_device_init(dev, builder);
  if (ok)
    g_device = dev;
  return ok;
}

void* hook_getproc(NvnDevice* dev, const char* name) {
  if (dev && !g_device)
    g_device = dev;
  void* proc = g_real_getproc(dev, name);
  if (!proc || !name)
    return proc;
  const std::string_view sv(name);
  if (sv == "nvnQueuePresentTexture") {
    g_real_present = reinterpret_cast<PresentFn>(proc);
    return reinterpret_cast<void*>(&hook_present);
  }
  if (sv == "nvnWindowBuilderSetTextures") {
    g_real_set_textures = reinterpret_cast<SetTexturesFn>(proc);
    return reinterpret_cast<void*>(&hook_set_textures);
  }
  if (sv == "nvnDeviceInitialize") {
    g_real_device_init = reinterpret_cast<DeviceInitFn>(proc);
    return reinterpret_cast<void*>(&hook_device_init);
  }
  return proc;
}

void* hook_bootstrap(const char* name) {
  void* proc = reinterpret_cast<BootstrapFn>(g_next_bootstrap)(name);
  if (proc && name && std::string_view(name) == "nvnDeviceGetProcAddress") {
    g_real_getproc = reinterpret_cast<NvnGetProcFn>(proc);
    return reinterpret_cast<void*>(&hook_getproc);
  }
  return proc;
}

}  // namespace

const char* nvn_hook_game(uptr main_base) noexcept {
  return platform::got_hook(main_base, "nvnBootstrapLoader",
                            reinterpret_cast<void*>(&hook_bootstrap),
                            reinterpret_cast<void*>(&nvnBootstrapLoader), &g_next_bootstrap);
}

u32 nvn_present_count() noexcept { return g_presents.load(std::memory_order_relaxed); }

}  // namespace gz::render
