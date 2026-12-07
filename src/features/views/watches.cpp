#include "features/views/watches.hpp"

#include <array>
#include <bit>

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "platform/libc_imports.hpp"
#include "platform/memory.hpp"
#include "render/cpu_ui.hpp"

namespace gz::features {

namespace {
constinit WatchesFeature g_watches{};
void mark_dirty(void*) noexcept { app::core_settings().dirty = true; }
void act_reset_timer(void*) noexcept { g_watches.timer_running = false; }
void act_clear_watches(void*) noexcept { g_watches.clear_watches(); }

WatchType parse_watch_type(std::string_view s) noexcept {
  if (iequals(s, "u8")) return WatchType::U8;
  if (iequals(s, "i8")) return WatchType::I8;
  if (iequals(s, "u16")) return WatchType::U16;
  if (iequals(s, "i16")) return WatchType::I16;
  if (iequals(s, "i32")) return WatchType::I32;
  if (iequals(s, "f32")) return WatchType::F32;
  if (iequals(s, "hex32") || iequals(s, "x32")) return WatchType::Hex32;
  if (iequals(s, "hex64") || iequals(s, "x64")) return WatchType::Hex64;
  return WatchType::U32;
}
}  // namespace

WatchesFeature& watches_feature() noexcept { return g_watches; }

bool WatchesFeature::add_watch(uptr addr, WatchType type, std::string_view label) noexcept {
  MemoryWatch w{};
  w.addr = addr;
  w.type = type;
  w.label.assign(label);
  return custom_.push_back(w);
}

// TODO(PORT_TODO PT-16): Collapse duplicated 9-case WatchType switches in apply_locks() and
// format_watch() with a templated dispatch_watch(WatchType, auto&& fn) helper.
void WatchesFeature::apply_locks(platform::IMemory& mem) noexcept {
  for (const auto& w : custom_) {
    if (!w.locked || w.addr < 0x1000u)
      continue;
    switch (w.type) {
      case WatchType::U8:
      case WatchType::I8:
        (void)mem.write<u8>(w.addr, static_cast<u8>(w.locked_raw));
        break;
      case WatchType::U16:
      case WatchType::I16:
        (void)mem.write<u16>(w.addr, static_cast<u16>(w.locked_raw));
        break;
      case WatchType::U32:
      case WatchType::I32:
      case WatchType::F32:
      case WatchType::Hex32:
        (void)mem.write<u32>(w.addr, static_cast<u32>(w.locked_raw));
        break;
      case WatchType::Hex64:
        (void)mem.write<u64>(w.addr, w.locked_raw);
        break;
    }
  }
}

FixedString<48> WatchesFeature::format_watch(const MemoryWatch& w,
                                             platform::IMemory& mem) noexcept {
  std::array<char, 48> buf{};
  const char* lbl = w.label.empty() ? "w" : w.label.c_str();
  switch (w.type) {
    case WatchType::U8:
      if (auto v = mem.read<u8>(w.addr)) snprintf(buf.data(), buf.size(), "%s: %u", lbl, *v);
      else snprintf(buf.data(), buf.size(), "%s: N/A", lbl);
      break;
    case WatchType::I8:
      if (auto v = mem.read<i8>(w.addr)) snprintf(buf.data(), buf.size(), "%s: %d", lbl, *v);
      else snprintf(buf.data(), buf.size(), "%s: N/A", lbl);
      break;
    case WatchType::U16:
      if (auto v = mem.read<u16>(w.addr)) snprintf(buf.data(), buf.size(), "%s: %u", lbl, *v);
      else snprintf(buf.data(), buf.size(), "%s: N/A", lbl);
      break;
    case WatchType::I16:
      if (auto v = mem.read<i16>(w.addr)) snprintf(buf.data(), buf.size(), "%s: %d", lbl, *v);
      else snprintf(buf.data(), buf.size(), "%s: N/A", lbl);
      break;
    case WatchType::U32:
      if (auto v = mem.read<u32>(w.addr)) snprintf(buf.data(), buf.size(), "%s: %u", lbl, *v);
      else snprintf(buf.data(), buf.size(), "%s: N/A", lbl);
      break;
    case WatchType::I32:
      if (auto v = mem.read<i32>(w.addr)) snprintf(buf.data(), buf.size(), "%s: %d", lbl, *v);
      else snprintf(buf.data(), buf.size(), "%s: N/A", lbl);
      break;
    case WatchType::F32:
      if (auto v = mem.read<f32>(w.addr)) snprintf(buf.data(), buf.size(), "%s: %.3f", lbl, *v);
      else snprintf(buf.data(), buf.size(), "%s: N/A", lbl);
      break;
    case WatchType::Hex32:
      if (auto v = mem.read<u32>(w.addr)) snprintf(buf.data(), buf.size(), "%s: 0x%08x", lbl, *v);
      else snprintf(buf.data(), buf.size(), "%s: N/A", lbl);
      break;
    case WatchType::Hex64:
      if (auto v = mem.read<u64>(w.addr))
        snprintf(buf.data(), buf.size(), "%s: 0x%llx", lbl, static_cast<unsigned long long>(*v));
      else
        snprintf(buf.data(), buf.size(), "%s: N/A", lbl);
      break;
  }
  return FixedString<48>(buf.data());
}

void WatchesFeature::on_frame(bool /*menu_open*/) noexcept {
  apply_locks(platform::safe_mem());
  if (timer_running)
    ++timer_frames_;

  if (!show_hud)
    return;

  game_frame_ = game::frame_counter();

  if (auto gd = game::active_gamedata(); gd.has_value()) {
    if (auto map = gd->get_str(game::field::kCurrentMap); map.has_value() && !map->empty())
      map_name_ = *map;
  }

  if (auto p = game::link_drawn_pos(); p.has_value()) {
    pos_ = *p;
    has_pos_ = true;
  } else {
    has_pos_ = false;
  }

  if (auto hp = game::link_health(); hp.has_value() && hp->cur && hp->max) {
    hp_cur_ = *hp->cur;
    hp_max_ = *hp->max;
    has_hp_ = true;
  } else {
    has_hp_ = false;
  }
}

void WatchesFeature::on_hud(render::TextPanel& hud) noexcept {
  if (!show_hud)
    return;
  hud.clear(0x10141Cu);
  hud.visible = true;
  hud.x = 24;
  hud.y = 500;
  hud.scale = 2;

  usize row = 0;
  std::array<char, 80> line{};
  snprintf(line.data(), line.size(), "map: %s", map_name_.c_str());
  hud.put_text(0, row++, line.data(), 0x7DD3FCu);

  if (has_pos_) {
    snprintf(line.data(), line.size(), "pos: %.1f %.1f %.1f", pos_.x, pos_.y, pos_.z);
    hud.put_text(0, row++, line.data(), 0xE2E8F0u);
  }
  if (has_hp_) {
    snprintf(line.data(), line.size(), "hp: %d/%d  f:%u", hp_cur_, hp_max_, game_frame_);
    hud.put_text(0, row++, line.data(), 0x4ADE80u);
  } else {
    snprintf(line.data(), line.size(), "f: %u", game_frame_);
    hud.put_text(0, row++, line.data(), 0x94A3B8u);
  }
  if (show_timer) {
    const u32 secs = timer_frames_ / kGameFps;
    const u32 cs = ((timer_frames_ % kGameFps) * 100u) / kGameFps;
    snprintf(line.data(), line.size(), "time: %u:%02u.%02u", secs / 60u, secs % 60u, cs);
    hud.put_text(0, row++, line.data(), 0xFACC15u);
  }
  for (const auto& w : custom_) {
    if (!w.visible || row >= render::kPanelRows)
      break;
    auto formatted = format_watch(w, platform::safe_mem());
    hud.put_text(0, row++, formatted.view(), w.locked ? 0xFB923Cu : 0xE2E8F0u);
  }
}

void WatchesFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("watches", [&](app::MenuBuilder& sub) {
    sub.toggle("show hud", show_hud, mark_dirty)
        .toggle("show timer", show_timer, mark_dirty)
        .toggle("timer running", timer_running)
        .action("stop timer", act_reset_timer)
        .action("clear custom watches", act_clear_watches);
  });
}

void WatchesFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit_bool("watches_hud", show_hud);
  v.visit_bool("watches_timer", show_timer);
}

bool WatchesFeature::on_remote(std::string_view cmd, std::string_view args,
                               FixedString<512>& out) noexcept {
  if (!iequals(cmd, "watch"))
    return false;
  if (iequals(args, "on")) {
    show_hud = true;
  } else if (iequals(args, "off")) {
    show_hud = false;
  } else if (iequals(args, "clear")) {
    clear_watches();
    out.append("watches cleared\n");
    return true;
  } else if (args.starts_with("add ")) {
    std::string_view rest = trim_ascii(args.substr(4));
    const usize sp1 = rest.find(' ');
    if (sp1 != std::string_view::npos) {
      auto addr = parse_u64(rest.substr(0, sp1), 0);
      rest = trim_ascii(rest.substr(sp1 + 1));
      const usize sp2 = rest.find(' ');
      const std::string_view type_s = (sp2 == std::string_view::npos) ? rest : rest.substr(0, sp2);
      const std::string_view lbl =
          (sp2 == std::string_view::npos) ? std::string_view("w") : trim_ascii(rest.substr(sp2 + 1));
      if (addr.has_value() && add_watch(static_cast<uptr>(*addr), parse_watch_type(type_s), lbl)) {
        out.append("watch added\n");
        return true;
      }
    }
    out.append("err: watch add <hex_addr> <type> <label>\n");
    return true;
  }

  std::array<char, 128> line{};
  snprintf(line.data(), line.size(), "map=%s hp=%d/%d pos=%.1f,%.1f,%.1f f=%u\n",
           map_name_.c_str(), hp_cur_, hp_max_, pos_.x, pos_.y, pos_.z, game_frame_);
  out.append(line.data());
  return true;
}

}  // namespace gz::features
