#include "app/runtime.hpp"

#include "app/binds.hpp"
#include "app/feature.hpp"
#include "app/job_queue.hpp"
#include "app/remote.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "app/ui/osk.hpp"
#include "build_info.hpp"
#include "game/builds.hpp"
#include "game/camera.hpp"
#include "game/env.hpp"
#include "game/game_patch.hpp"
#include "game/gamedata.hpp"
#include "game/nav_state.hpp"
#include "game/patch_abi.hpp"
#include "game/save_pos.hpp"
#include "platform/fs.hpp"
#include "platform/input.hpp"
#include "platform/log.hpp"
#include "platform/memory.hpp"
#include "platform/nn_sdk.hpp"
#include "platform/svc.hpp"
#include "render/cpu_ui.hpp"
#include "render/game_font.hpp"
#include "render/game_image.hpp"
#include "render/nvn_hook.hpp"
#include "render/overlay3d.hpp"
#include "render/scene_depth.hpp"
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
  if (!mem.is_mapped(cave, 16, platform::MemPerm::Read))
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
  if (!mem.is_mapped(slot, sizeof(uptr), platform::MemPerm::ReadWrite) ||
      !slot_val.has_value() || *slot_val != 0) {
    return "hook slot in main's bss is unavailable";
  }
  return nullptr;
}

void action_save_settings(void*) noexcept {
  auto res = save_settings(platform::sd_fs());
  platform::log_raw(res.has_value() ? "settings saved" : "settings save failed");
}

void action_reset_binds(void*) noexcept {
  binds().reset_defaults();
  core_settings().dirty = true;
  platform::log_raw("binds reset to defaults");
}

void build_menu_tree() noexcept {
  auto& ms = menu_system();
  ms.reset();
  MenuBuilder root(ms, ms.root_page());

  // Pre-register the 10 canonical master root categories in exact master order.
  auto noop = [](MenuBuilder&) {};
  root.submenu("link",
               [](MenuBuilder& link) {
                 auto n = [](MenuBuilder&) {};
                 link.submenu("scene interaction", n)
                     .submenu("position", n)
                     .submenu("actions", n);
               })
      .submenu("warps", noop)
      .submenu("scene", noop)
      .submenu("cheats", noop)
      .submenu("inventory", noop)
      .submenu("watches", noop)
      .submenu("save / memfile management",
               [](MenuBuilder& saves) {
                 auto n = [](MenuBuilder&) {};
                 saves.submenu("save management", n).submenu("memfiles", n);
               })
      .submenu("debug", noop)
      .submenu("settings",
               [](MenuBuilder& settings) {
                 auto n = [](MenuBuilder&) {};
                 settings.submenu("menu settings", n)
                     .submenu("levitate", n)
                     .submenu("frame advance", n)
                     .submenu("rebind commands", n);
               })
      .submenu("about", noop);

  for (Feature* f : feature_registry()) {
    if (f)
      f->on_menu(root);
  }

  root.submenu("settings", [](MenuBuilder& sub) {
    sub.submenu("menu settings", [](MenuBuilder& ms_sub) {
      ms_sub.setting_int_range("menu scale", core_settings().menu_scale, 1, 3, 1)
          .hint("d-left/right: resize the menu")
          .setting_toggle("remote control", core_settings().remote_control)
          .hint("allow scripts via sd:/sloperinaGZ/remote/")
          .action("save settings", action_save_settings)
          .hint("L: write settings.ini to SD");
    });
    sub.submenu("frame advance", [](MenuBuilder& fa) {
      fa.heading("frame advance options")
          .setting_toggle("enable frame advance", core_settings().frame_advance)
          .hint("L: pause / step 1 frame   L + L3: run again");
    });
    sub.submenu("rebind commands", [](MenuBuilder& rb) {
      for (usize g = 0; g < kCommandGroupCount; ++g) {
        rb.heading(kCommandGroupNames[g]);
        for (usize i = 0; i < kCommandCount; ++i) {
          if (static_cast<usize>(kCommandMeta[i].group) == g)
            rb.bind_item(kCommandMeta[i].id);
        }
      }
      rb.end_group()
          .action("reset to defaults", action_reset_binds)
          .hint("L: restore all default hotkeys");
    });
  });

  root.submenu("about", [](MenuBuilder& about) {
    about.heading("sloperinaGZ")
        .label(kBuildVersion)
        .label(kBuildWhen)
        .end_group()
        .label("practicerom.com/oothd");
  });

  root.back("close");
  ms.finalize_pages();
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

  auto& ms = menu_system();
  auto& bm = binds();
  bm.set_enabled(Command::FrameAdvance, core_settings().frame_advance && !ms.is_open());
  bm.set_enabled(Command::FrameRun, core_settings().frame_advance && !ms.is_open());
  bm.update(inp.held());

  if (!bm.is_recording() && bm.triggered(Command::MenuOpen))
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
    bm.set_enabled(Command::FrameAdvance, !ms.is_open());
    bm.set_enabled(Command::FrameRun, !ms.is_open());
    bm.update(inp.held());
    if (!bm.is_recording() && bm.triggered(Command::MenuOpen))
      ms.toggle_open();
    inp.set_block_game(true);
    if (ms.is_open()) {
      ms.handle_binds(bm, inp.held(), inp.pressed());
    } else {
      if (bm.triggered(Command::FrameRun)) {
        fa_paused = false;
        break;
      }
      if (bm.triggered(Command::FrameAdvance))
        break;  // release for exactly 1 game frame
    }
    for (Feature* f : feature_registry()) {
      if (f)
        f->on_pause_tick();
    }
    remote_controller().tick(platform::sd_fs());
    auto& ui_buf = render::cpu_ui_channel().write_buf();
    ui_buf.pause_icon.visible = core_settings().pause_display;
    ui_buf.pause_icon.stepping = false;
    ms.render(ui_buf.menu, core_settings().menu_scale);
    render::cpu_ui_channel().publish();
  }

  auto& arb = inp.arbitrator();
  arb.block_game = ms.is_open() || ui::osk().active();
  arb.hide_from_game = 0;
  for (Feature* f : feature_registry()) {
    if (f)
      f->on_input(arb);
  }

  if (ui::osk().active()) {
    (void)ui::osk().update(inp.fired());
  } else if (ms.is_open()) {
    ms.handle_binds(bm, inp.held(), inp.pressed());
  } else if (core_settings().dirty) {
    (void)save_settings(platform::sd_fs());
  }

  game::save_pos_frame();
  game::game_patch_frame();
  render::game_image_frame();
  settings_log_frame(platform::sd_fs());

  for (Feature* f : feature_registry()) {
    if (f)
      f->on_frame(ms.is_open());
  }
  remote_controller().tick(platform::sd_fs());
  job_queue().tick();

  const bool wheel_open = game::wheel_phase() > 0;
  const bool game_menu_up = [&]() noexcept {
    if (auto gd = game::active_gamedata(); gd.has_value())
      return gd->game_menu_screen();
    return false;
  }();
  const bool hide_hud = (core_settings().hide_in_game_menus && game_menu_up) ||
                        (core_settings().hide_over_item_wheel && wheel_open);
  render::scene_depth_set_keep_last(wheel_open && !core_settings().hide_world_over_item_wheel);

  auto& ui_buf = render::cpu_ui_channel().write_buf();
  ui_buf.pause_icon.visible = false;
  ui_buf.watches.visible = false;
  ui_buf.watches.count = 0;
  ui_buf.input_display.visible = false;
  ui_buf.guide.visible = false;
  if (ui::osk().active()) {
    ui::osk().render(ui_buf.menu);
  } else {
    ms.render(ui_buf.menu, core_settings().menu_scale);
  }
  ui_buf.notice.clear();
  if (!hide_hud) {
    for (Feature* f : feature_registry()) {
      if (f) {
        f->on_hud(ui_buf.notice);
        f->on_ui_frame(ui_buf);
      }
    }
  }
  // Master startup splash (first 8 seconds when menu is closed and HUD is free).
  constexpr u64 kSplashFrames = 8u * 60u;
  if (!ui_buf.notice.visible && !ms.is_open() && g_runtime.frames_run <= kSplashFrames) {
    ui_buf.notice.visible = true;
    ui_buf.notice.x = 24;
    ui_buf.notice.y = 24;
    ui_buf.notice.scale = core_settings().menu_scale;
    FixedString<64> title;
    title.append("sloperinaGZ - ");
    title.append(kBuildVersion);
    FixedString<64> date;
    date.append("Build Date: ");
    date.append(kBuildWhen);
    FixedString<96> prompt;
    const auto bname = format_bind(bm.bind(Command::MenuOpen));
    prompt.append(bname.view());
    prompt.append(": open the menu");
    ui_buf.notice.put_text(0, 0, title.view(), 0xF5D685u);
    ui_buf.notice.put_text(0, 1, date.view(), 0x969187u);
    ui_buf.notice.put_text(0, 2, "practicerom.com/oothd", 0x969187u);
    ui_buf.notice.put_text(0, 4, prompt.view(), 0xECE8DEu);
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

  for (Feature* f : feature_registry()) {
    if (f)
      f->on_frame_end();
  }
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
  gz::game::set_active_env({&gz::platform::safe_mem(), main_base, build});
  gz::platform::log_set_frame_counter(
      []() noexcept -> gz::u32 { return gz::app::runtime_state().frames_run; });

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

  for (gz::app::Feature* f : gz::app::feature_registry()) {
    if (!f)
      continue;
    if (const char* ferr = f->on_module_init(main_base))
      gz::platform::log_raw(ferr);
  }
}

}  // extern "C"
