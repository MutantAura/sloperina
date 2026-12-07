#include "features/debug/debug_tools.hpp"

#include <array>
#include <cmath>
#include <cstdio>

#include "app/binds.hpp"
#include "app/runtime.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/actors.hpp"
#include "game/camera.hpp"
#include "game/gamedata.hpp"
#include "game/generated/flagnames.h"
#include "game/link.hpp"
#include "game/phive.hpp"
#include "game/safety_mgr.hpp"
#include "platform/input.hpp"
#include "platform/libc_imports.hpp"
#include "platform/log.hpp"
#include "platform/memory.hpp"

namespace gz::features {

namespace {

// TODO(PORT_TODO PT-19): Audit parity with master's actorsmenu, memview, placer, freecam,
// physdump, flaglog, and frametrace.
constinit DebugToolsFeature g_debug{};
void mark_dirty(void*) noexcept { app::core_settings().dirty = true; }

void on_dump_actors(void*) noexcept {
  FixedVec<game::ActorInfo, 128> list{};
  const usize n = game::collect_actors(list);
  char buf[96]{};
  std::snprintf(buf, sizeof(buf), "actors: %u live", static_cast<unsigned>(n));
  platform::log_raw(buf);
  for (usize i = 0; i < n && i < 24; ++i) {
    const auto& a = list[i];
    std::snprintf(buf, sizeof(buf), "  [%02u] %s (%.1f,%.1f,%.1f) hp=%d/%d",
                  static_cast<unsigned>(i), a.name.c_str(), a.pos.x, a.pos.y, a.pos.z, a.hp,
                  a.max_hp);
    platform::log_raw(buf);
  }
}

void on_phys_dump(void*) noexcept {
  auto lp = game::link_drawn_pos();
  auto cct = game::link_cct();
  char buf[96]{};
  if (lp.has_value()) {
    std::snprintf(buf, sizeof(buf), "physdump: link=(%.2f,%.2f,%.2f) cct=%s", lp->x, lp->y, lp->z,
                  cct.has_value() ? "ok" : "none");
  } else {
    std::snprintf(buf, sizeof(buf), "physdump: link=N/A");
  }
  platform::log_raw(buf);
}

void on_dive_test(void*) noexcept {
  auto cct = game::link_cct();
  if (cct.has_value()) {
    (void)game::cct_set_velocity(*cct, {0.0f, -15.0f, 0.0f});
    platform::log_raw("divetest: applied downward velocity -15.0");
  } else {
    platform::log_raw("divetest: no CCT");
  }
}

void on_cucco_test(void*) noexcept {
  FixedVec<game::ActorInfo, 128> list{};
  game::collect_actors(list);
  u32 cuccos = 0;
  for (const auto& a : list) {
    if (a.name.view().find("Kokko") != std::string_view::npos ||
        a.name.view().find("Cucco") != std::string_view::npos) {
      ++cuccos;
    }
  }
  char buf[64]{};
  std::snprintf(buf, sizeof(buf), "cuccotest: %u cucco actor(s)", cuccos);
  platform::log_raw(buf);
}

}  // namespace

DebugToolsFeature& debug_tools_feature() noexcept { return g_debug; }

void DebugToolsFeature::on_frame(bool menu_open) noexcept {
  // 1. Free camera 6DOF flight when active and menu is closed.
  if (freecam_enabled) {
    if (!freecam_seeded) {
      if (auto lp = game::link_drawn_pos(); lp.has_value()) {
        freecam_pos = {lp->x, lp->y + 2.0f, lp->z};
        freecam_seeded = true;
      }
    }
    if (!menu_open && freecam_seeded) {
      const u32 held = platform::npad_input().held();
      const auto st = platform::npad_input().sticks();
      const f32 lx = static_cast<f32>(st.lx) / 32768.0f;
      const f32 ly = static_cast<f32>(st.ly) / 32768.0f;
      const f32 rx = static_cast<f32>(st.rx) / 32768.0f;
      const f32 ry = static_cast<f32>(st.ry) / 32768.0f;
      const f32 speed = (held & app::btn::B) != 0 ? 0.6f : 0.25f;
      freecam_yaw -= rx * 0.06f;
      freecam_pitch += ry * 0.05f;
      if (freecam_pitch > 1.4f) freecam_pitch = 1.4f;
      if (freecam_pitch < -1.4f) freecam_pitch = -1.4f;

      const f32 cy = std::cos(freecam_yaw);
      const f32 sy = std::sin(freecam_yaw);
      freecam_pos.x += (lx * cy + ly * sy) * speed;
      freecam_pos.z += (-lx * sy + ly * cy) * speed;
      if ((held & app::btn::ZR) != 0)
        freecam_pos.y += speed;
      if ((held & app::btn::ZL) != 0)
        freecam_pos.y -= speed;
    }
  } else {
    freecam_seeded = false;
  }

  // 2. Frame trace: log Link position per game frame when enabled.
  if (frametrace_enabled) {
    if (auto lp = game::link_drawn_pos(); lp.has_value()) {
      char buf[96]{};
      std::snprintf(buf, sizeof(buf), "trace f=%u pos=(%.3f,%.3f,%.3f)",
                    game::frame_counter(), lp->x, lp->y, lp->z);
      platform::log_raw(buf);
    }
  }
}

void DebugToolsFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("debug", [&](app::MenuBuilder& sub) {
    sub.toggle("free camera", freecam_enabled, mark_dirty)
        .toggle("flag log", flag_log_enabled, mark_dirty)
        .toggle("frame trace", frametrace_enabled, mark_dirty)
        .action("dump actors", on_dump_actors)
        .action("phys dump", on_phys_dump)
        .action("dive test", on_dive_test)
        .action("cucco test", on_cucco_test);
  });
}

void DebugToolsFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit_bool("flag_log", flag_log_enabled);
  v.visit_bool("frame_trace", frametrace_enabled);
}

bool DebugToolsFeature::on_remote(std::string_view cmd, std::string_view args,
                                  FixedString<512>& out) noexcept {
  if (iequals(cmd, "peek")) {
    auto addr = parse_u64(args, 0);
    if (!addr.has_value()) {
      out.append("err: peek <hex_addr>\n");
      return true;
    }
    auto val = platform::safe_mem().read<u32>(static_cast<uptr>(*addr));
    std::array<char, 64> line{};
    if (val.has_value())
      snprintf(line.data(), line.size(), "0x%llx=0x%08x\n",
               static_cast<unsigned long long>(*addr), *val);
    else
      snprintf(line.data(), line.size(), "err: unmapped 0x%llx\n",
               static_cast<unsigned long long>(*addr));
    out.append(line.data());
    return true;
  }

  if (iequals(cmd, "poke")) {
    const auto sp = args.find(' ');
    if (sp == std::string_view::npos) {
      out.append("err: poke <hex_addr> <hex_u32>\n");
      return true;
    }
    auto addr = parse_u64(trim_ascii(args.substr(0, sp)), 0);
    auto val = parse_u64(trim_ascii(args.substr(sp + 1)), 0);
    if (!addr.has_value() || !val.has_value()) {
      out.append("err: poke <hex_addr> <hex_u32>\n");
      return true;
    }
    if (platform::safe_mem().write<u32>(static_cast<uptr>(*addr), static_cast<u32>(*val)).has_value())
      out.append("poke=ok\n");
    else
      out.append("err: write failed\n");
    return true;
  }

  if (iequals(cmd, "actors")) {
    FixedVec<game::ActorInfo, 128> list{};
    const usize n = game::collect_actors(list);
    std::array<char, 80> line{};
    snprintf(line.data(), line.size(), "actors=%u\n", static_cast<unsigned>(n));
    out.append(line.data());
    const std::string_view filter = trim_ascii(args);
    usize shown = 0;
    for (usize i = 0; i < n && shown < 8; ++i) {
      const auto& a = list[i];
      if (!filter.empty() && a.name.view().find(filter) == std::string_view::npos)
        continue;
      snprintf(line.data(), line.size(), " %s (%.1f,%.1f,%.1f) hp=%d/%d\n",
               a.name.empty() ? "?" : a.name.c_str(), a.pos.x, a.pos.y, a.pos.z, a.hp, a.max_hp);
      out.append(line.data());
      ++shown;
    }
    return true;
  }

  if (iequals(cmd, "flagname")) {
    auto hash = parse_u64(args, 0);
    if (!hash.has_value()) {
      out.append("err: flagname <hex_hash>\n");
      return true;
    }
    const char* fn = flagname(static_cast<uint32_t>(*hash));
    out.append(fn ? fn : "(unknown)");
    out.push_back('\n');
    return true;
  }

  if (iequals(cmd, "safety")) {
    const auto& rt = app::runtime_state();
    if (!rt.build || !rt.main_base) {
      out.append("safety=N/A\n");
      return true;
    }
    auto st = game::read_safety_state(platform::safe_mem(), rt.main_base, *rt.build);
    std::array<char, 64> line{};
    if (st.has_value())
      snprintf(line.data(), line.size(), "safety hash=0x%08x flags=0x%08x_%08x\n",
               st->setting_hash, st->flags_hi, st->flags_lo);
    else
      snprintf(line.data(), line.size(), "safety=N/A\n");
    out.append(line.data());
    return true;
  }

  if (iequals(cmd, "freecam")) {
    freecam_enabled = !freecam_enabled;
    out.append(freecam_enabled ? "freecam=on\n" : "freecam=off\n");
    return true;
  }

  if (iequals(cmd, "frametrace")) {
    frametrace_enabled = !frametrace_enabled;
    out.append(frametrace_enabled ? "frametrace=on\n" : "frametrace=off\n");
    return true;
  }

  return false;
}

}  // namespace gz::features
