#include "app/runtime.hpp"

#include "app/binds.hpp"
#include "app/feature.hpp"
#include "app/job_queue.hpp"
#include "app/remote.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "build_info.hpp"
// TODO(PORT_TODO PT-10): L4->L5 layer violation — dispatch feature GOT hooks via
// Feature::on_module_init(main_base) in feature_registry() instead of including savebackup.hpp.
#include "features/saves/savebackup.hpp"
#include "game/builds.hpp"
#include "game/camera.hpp"
#include "game/patch_abi.hpp"
#include "platform/fs.hpp"
#include "platform/input.hpp"
#include "platform/log.hpp"
#include "platform/memory.hpp"
#include "platform/nn_sdk.hpp"
#include "platform/svc.hpp"
#include "render/cpu_ui.hpp"
#include "render/game_font.hpp"
#include "render/nvn_hook.hpp"
#include "render/overlay3d.hpp"
#include "render/ui_shader.hpp"

namespace gz::app {

constinit RuntimeState g_runtime{};

namespace {

constexpr u32 kMod0Magic = 0x30444F4Du;
constexpr u32 kA64BOpcode = 0x14000000u;
constexpr u32 kA64BImm26Mask = 0x3FFFFFFu;

u32 encode_branch(uptr from, uptr to) noexcept {
  return kA64BOpcode | (static_cast<u32>((static_cast<isize>(to - from)) >> 2) & kA64BImm26Mask);
}

const game::BuildOffsets* detect_build(uptr nnmain_addr) noexcept {
  auto& mem = platform::safe_mem();
  for (const auto& build : game::kBuilds) {
    const uptr base = nnmain_addr - build.nnmain;
    auto mod0 = mem.read<u32>(base + 4u);
    if (!mod0.has_value() || *mod0 != build.mod0)
      continue;
    auto magic = mem.read<u32>(base + *mod0);
    if (magic.has_value() && *magic == kMod0Magic)
      return &build;
  }
  return nullptr;
}

const char* verify_patch(uptr main_base, const game::BuildOffsets& build) noexcept {
  auto& mem = platform::safe_mem();
  const uptr cave = main_base + build.cave_start;
  if (!mem.is_mapped(cave, 16, platform::svc::kPermR))
    return "patch marker is not mapped";

  const auto* cave_bytes = reinterpret_cast<const u8*>(cave);
  for (usize i = 0; i < 8; ++i) {
    if (cave_bytes[i] != static_cast<u8>(game::kPatchMarker[i]))
      return "no ootgz patch in main: install the .ips next to subsdk9";
  }

  auto patch_ver = mem.read<u32>(cave + 8u);
  auto game_rev = mem.read<u32>(cave + 12u);
  if (!patch_ver.has_value() || *patch_ver != game::kPatchVersion || !game_rev.has_value() ||
      *game_rev != build.revision) {
    return "patch version or game revision mismatch: install the matching .ips";
  }

  const uptr site_addr = main_base + build.frame_site;
  const uptr stub_addr = main_base + build.cave_start + game::kStubOffset;
  auto site_insn = mem.read<u32>(site_addr);
  if (!site_insn.has_value() || *site_insn != encode_branch(site_addr, stub_addr))
    return "frame site not patched";

  const uptr slot = main_base + build.hook_slot;
  auto slot_val = mem.read<uptr>(slot);
  if (!mem.is_mapped(slot, sizeof(uptr), platform::svc::kPermR | platform::svc::kPermW) ||
      !slot_val.has_value() || *slot_val != 0) {
    return "hook slot in main's bss is unavailable";
  }
  return nullptr;
}

void mark_settings_dirty(void*) noexcept { core_settings().dirty = true; }

void action_save_settings(void*) noexcept {
  auto res = save_settings(platform::sd_fs());
  platform::log_raw(res.has_value() ? "settings saved" : "settings save failed");
}

void build_menu_tree() noexcept {
  auto& ms = menu_system();
  ms.reset();
  MenuBuilder root(ms, ms.root_page());

  // Pre-register the 8 top-level categories in master order so features merge cleanly.
  auto noop = [](MenuBuilder&) {};
  root.submenu("link", noop)
      .submenu("warps", noop)
      .submenu("scene", noop)
      .submenu("cheats", noop)
      .submenu("inventory", noop)
      .submenu("watches", noop)
      .submenu("debug", noop)
      .submenu("settings", noop);

  for (Feature* f : feature_registry()) {
    if (f)
      f->on_menu(root);
  }

  root.submenu("settings", [](MenuBuilder& sub) {
    sub.int_range("menu scale", core_settings().menu_scale, 1, 3, 1, mark_settings_dirty)
        .toggle("frame advance", core_settings().frame_advance, mark_settings_dirty)
        .toggle("remote control", core_settings().remote_control, mark_settings_dirty)
        .action("save settings", action_save_settings)
        .submenu("about", [](MenuBuilder& about) {
          about.label("sloperinaGZ (C++23)")
              .label(kBuildVersion)
              .label(kBuildWhen);
        });
  });
}

void first_frame() noexcept {
  platform::log_printf("running C++23 MVP (%s) on game %.*s (patch v%u, main 0x%llx)",
                       kBuildVersion, static_cast<int>(g_runtime.build->version.size()),
                       g_runtime.build->version.data(), game::kPatchVersion,
                       static_cast<unsigned long long>(g_runtime.main_base));

  (void)load_settings(platform::sd_fs());
  (void)render::ui_shader_load();
  (void)render::game_font_load();
  for (Feature* f : feature_registry()) {
    if (f)
      f->on_init();
  }
  build_menu_tree();
}

void on_frame() noexcept {
  if (!g_runtime.started) {
    g_runtime.started = true;
    first_frame();
  }
  ++g_runtime.frames_run;

  platform::safe_mem().begin_frame();
  auto& inp = platform::npad_input();
  inp.update();

  auto& bm = binds();
  bm.update(inp.held());

  auto& ms = menu_system();
  if (bm.triggered(Command::MenuOpen))
    ms.toggle_open();

  // Frame advance: when enabled and menu is closed, L pauses & steps one frame at a time;
  // L + L3 resumes normal play.
  static constinit bool fa_paused = false;
  if (!core_settings().frame_advance) {
    fa_paused = false;
  } else if (!ms.is_open()) {
    if (bm.triggered(Command::FrameRun)) {
      fa_paused = false;
    } else if (bm.triggered(Command::FrameAdvance)) {
      fa_paused = true;
    }
  }

  while (fa_paused && core_settings().frame_advance) {
    platform::svc::sleep_ns(8'000'000);  // ~8 ms poll while holding game thread
    inp.update();
    bm.update(inp.held());
    if (bm.triggered(Command::MenuOpen))
      ms.toggle_open();
    inp.set_block_game(true);
    if (ms.is_open()) {
      ms.handle_input(inp.fired(), bm.triggered(Command::MenuSelect),
                      bm.triggered(Command::MenuBack));
    } else {
      if (bm.triggered(Command::FrameRun)) {
        fa_paused = false;
        break;
      }
      if (bm.triggered(Command::FrameAdvance))
        break;  // release for exactly 1 game frame
    }
    remote_controller().tick(platform::sd_fs());
    auto& ui_buf = render::cpu_ui_channel().write_buf();
    ms.render(ui_buf.menu, core_settings().menu_scale);
    render::cpu_ui_channel().publish();
  }

  inp.set_block_game(ms.is_open());
  if (ms.is_open()) {
    ms.handle_input(inp.fired(), bm.triggered(Command::MenuSelect), bm.triggered(Command::MenuBack));
  } else if (core_settings().dirty) {
    (void)save_settings(platform::sd_fs());
  }

  for (Feature* f : feature_registry()) {
    if (f)
      f->on_frame(ms.is_open());
  }
  remote_controller().tick(platform::sd_fs());
  job_queue().tick();

  auto& ui_buf = render::cpu_ui_channel().write_buf();
  ms.render(ui_buf.menu, core_settings().menu_scale);
  ui_buf.notice.clear();
  for (Feature* f : feature_registry()) {
    if (f)
      f->on_hud(ui_buf.notice);
  }
  render::cpu_ui_channel().publish();

  auto& ov_list = render::overlay3d_channel().write_buf();
  ov_list.clear();
  render::Overlay3D ov(ov_list);
  if (auto vp = game::camera_view_proj(); vp.has_value())
    ov.set_camera(*vp);
  for (Feature* f : feature_registry()) {
    if (f)
      f->on_overlay(ov);
  }
  render::overlay3d_channel().publish();
}

}  // namespace

const RuntimeState& runtime_state() noexcept { return g_runtime; }

}  // namespace gz::app

extern "C" {

using GdUnlockFn = gz::u64 (*)(void*);

__attribute__((used)) gz::u64 ootgz_frame_entry(void* lock) {
  const auto& rt = gz::app::runtime_state();
  auto unlock = reinterpret_cast<GdUnlockFn>(rt.main_base + rt.build->gd_unlock);
  const gz::u64 result = unlock(lock);
  gz::app::on_frame();
  return result;
}

__attribute__((used)) void ootgz_module_init() {
  const auto nnmain_addr = reinterpret_cast<gz::uptr>(&nnMain);
  const auto* build = gz::app::detect_build(nnmain_addr);
  if (!build) {
    gz::platform::log_raw("unsupported Ocarina of Time build");
    return;
  }

  const gz::uptr main_base = nnmain_addr - build->nnmain;
  if (const char* err = gz::app::verify_patch(main_base, *build)) {
    gz::platform::log_raw(err);
    return;
  }

  gz::app::g_runtime.build = build;
  gz::app::g_runtime.main_base = main_base;

  *reinterpret_cast<volatile gz::uptr*>(main_base + build->hook_slot) =
      reinterpret_cast<gz::uptr>(&ootgz_frame_entry);
  gz::platform::log_raw(build->version);
  gz::platform::log_raw("frame hook installed (C++23)");

  const char* nvn_err = gz::render::nvn_hook_game(main_base);
  gz::platform::log_raw(nvn_err ? "NVN hook failed" : "NVN hook installed");
  if (nvn_err)
    gz::platform::log_raw(nvn_err);

  const char* input_err = gz::platform::npad_input().hook_game(main_base);
  gz::platform::log_raw(input_err ? "input hook failed" : "input hook installed");
  if (input_err)
    gz::platform::log_raw(input_err);

  const char* save_err = gz::features::savebackup_feature().hook_game(main_base);
  gz::platform::log_raw(save_err ? "save hook skipped" : "save hook installed");
}

}  // extern "C"
