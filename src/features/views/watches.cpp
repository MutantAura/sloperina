#include "features/views/watches.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "app/binds.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/osk.hpp"
#include "core/string.hpp"
#include "features/scene/timeofday.hpp"
#include "features/views/airwall.hpp"
#include "features/views/drownview.hpp"
#include "features/views/interactview.hpp"
#include "game/env.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "game/phive.hpp"
#include "game/safety_mgr.hpp"
#include "platform/time.hpp"
#include "render/cpu_ui.hpp"

namespace gz::features {

namespace {

constinit WatchesFeature g_watches{};

constexpr u32 kActorComps = 0x270u;
constexpr u32 kPlayerCompOff = 0x358u;  // JS height player component slot (1.0.0 & 1.1.1)
constexpr u32 kPlayerJsHeightOff = 0x18E8u;
constexpr u32 kFieldMagic = 0x76B18200u;

constexpr std::array<std::string_view, kBuiltinWatchCount> kBuiltinNames = {{
    "X",          "Y",          "Z",          "speed",      "y speed",
    "facing",     "health",     "rupees",     "magic",      "map",
    "age",        "frame",      "timer",      "lag",        "action",
    "on ground",  "airwall",    "js height",  "safety",     "safety flg",
    "time",       "door close", "drown",      "fade out",   "respawn",
    "drown st",   "respawn X",  "respawn Y",  "respawn Z",
}};

constexpr std::array<std::string_view, 4> kInputStyles = {{"off", "row", "pro", "minimal"}};
constexpr std::array<std::string_view, 3> kInputSizes = {{"small", "medium", "large"}};

}  // namespace

WatchesFeature& watches_feature() noexcept { return g_watches; }

std::string_view WatchesFeature::builtin_default_name(BuiltinWatch id) noexcept {
  const usize idx = static_cast<usize>(id);
  return idx < kBuiltinWatchCount ? kBuiltinNames[idx] : std::string_view{"?"};
}

void WatchesFeature::ensure_builtins_init() noexcept {
  if (builtins_ready_)
    return;
  for (usize i = 0; i < kBuiltinWatchCount; ++i) {
    builtins_[i] = BuiltinWatchEntry{};
    builtins_[i].id = static_cast<BuiltinWatch>(i);
  }
  // Default visible watches: X, Y, Z, Health, Map.
  builtins_[static_cast<usize>(BuiltinWatch::X)].enabled = true;
  builtins_[static_cast<usize>(BuiltinWatch::Y)].enabled = true;
  builtins_[static_cast<usize>(BuiltinWatch::Z)].enabled = true;
  builtins_[static_cast<usize>(BuiltinWatch::Health)].enabled = true;
  builtins_[static_cast<usize>(BuiltinWatch::Map)].enabled = true;
  builtins_ready_ = true;
}

void WatchesFeature::on_init() noexcept { ensure_builtins_init(); }

bool WatchesFeature::builtin_enabled(BuiltinWatch id) const noexcept {
  const usize idx = static_cast<usize>(id);
  return idx < kBuiltinWatchCount && builtins_[idx].enabled;
}

void WatchesFeature::set_builtin_enabled(BuiltinWatch id, bool on) noexcept {
  ensure_builtins_init();
  const usize idx = static_cast<usize>(id);
  if (idx < kBuiltinWatchCount)
    builtins_[idx].enabled = on;
}

void WatchesFeature::set_builtin_label(BuiltinWatch id, std::string_view label) noexcept {
  ensure_builtins_init();
  const usize idx = static_cast<usize>(id);
  if (idx < kBuiltinWatchCount)
    builtins_[idx].custom_label.assign(label);
}

std::string_view WatchesFeature::builtin_label(BuiltinWatch id) const noexcept {
  const usize idx = static_cast<usize>(id);
  if (idx >= kBuiltinWatchCount)
    return "?";
  return builtins_[idx].custom_label.empty() ? kBuiltinNames[idx]
                                             : builtins_[idx].custom_label.view();
}

void WatchesFeature::set_builtin_locked(BuiltinWatch id, bool on) noexcept {
  ensure_builtins_init();
  const usize idx = static_cast<usize>(id);
  if (idx >= kBuiltinWatchCount)
    return;
  builtins_[idx].locked = on;
  if (on) {
    if (id == BuiltinWatch::TimeOfDay) {
      builtins_[idx].locked_u32 = timeofday_feature().get_seconds().value_or(0u);
    } else if (id == BuiltinWatch::YSpeed) {
      builtins_[idx].locked_val = y_speed_;
    } else if (id == BuiltinWatch::Facing) {
      builtins_[idx].locked_val = facing_deg_;
    } else if (id == BuiltinWatch::Drown || id == BuiltinWatch::DrownState) {
      drownview_feature().set_locked(true);
    }
  } else {
    if (id == BuiltinWatch::Drown || id == BuiltinWatch::DrownState)
      drownview_feature().set_locked(false);
  }
}

bool WatchesFeature::builtin_locked(BuiltinWatch id) const noexcept {
  const usize idx = static_cast<usize>(id);
  return idx < kBuiltinWatchCount && builtins_[idx].locked;
}

std::optional<f32> WatchesFeature::read_js_height(uptr link_actor,
                                                  platform::IMemory& mem) noexcept {
  if (!link_actor || (link_actor & 7u) != 0)
    return std::nullopt;
  auto comps = mem.read_ptr(link_actor + kActorComps);
  if (!comps || (*comps & 7u) != 0)
    return std::nullopt;
  auto player = mem.read_ptr(*comps + kPlayerCompOff);
  if (!player || (*player & 7u) != 0)
    return std::nullopt;
  auto v = mem.read<f32>(*player + kPlayerJsHeightOff);
  if (!v || !(*v == *v))
    return std::nullopt;
  return *v;
}

bool WatchesFeature::reset_js_height(uptr link_actor, platform::IMemory& mem) noexcept {
  if (!link_actor || (link_actor & 7u) != 0)
    return false;
  auto comps = mem.read_ptr(link_actor + kActorComps);
  if (!comps || (*comps & 7u) != 0)
    return false;
  auto player = mem.read_ptr(*comps + kPlayerCompOff);
  if (!player || (*player & 7u) != 0)
    return false;
  return mem.write<f32>(*player + kPlayerJsHeightOff, 0.0f).has_value();
}

bool WatchesFeature::add_watch(uptr addr, WatchType type, std::string_view label) noexcept {
  if (custom_.full())
    return false;
  MemoryWatch w{};
  w.addr = addr;
  w.type = type;
  w.label.assign(label);
  return custom_.push_back(w);
}

void WatchesFeature::apply_locks(platform::IMemory& mem) noexcept {
  for (usize i = 0; i < custom_.size(); ++i) {
    const auto& w = custom_[i];
    if (!w.locked || w.addr == 0)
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
  FixedString<48> out{};
  if (!w.label.empty()) {
    out.append(w.label.view());
    out.append(": ");
  }
  std::array<char, 32> buf{};
  int n = 0;
  switch (w.type) {
    case WatchType::U8: {
      auto v = mem.read<u8>(w.addr);
      n = v ? std::snprintf(buf.data(), buf.size(), "%u", static_cast<unsigned>(*v)) : 0;
      break;
    }
    case WatchType::I8: {
      auto v = mem.read<i8>(w.addr);
      n = v ? std::snprintf(buf.data(), buf.size(), "%d", static_cast<int>(*v)) : 0;
      break;
    }
    case WatchType::U16: {
      auto v = mem.read<u16>(w.addr);
      n = v ? std::snprintf(buf.data(), buf.size(), "%u", static_cast<unsigned>(*v)) : 0;
      break;
    }
    case WatchType::I16: {
      auto v = mem.read<i16>(w.addr);
      n = v ? std::snprintf(buf.data(), buf.size(), "%d", static_cast<int>(*v)) : 0;
      break;
    }
    case WatchType::U32: {
      auto v = mem.read<u32>(w.addr);
      n = v ? std::snprintf(buf.data(), buf.size(), "%u", static_cast<unsigned>(*v)) : 0;
      break;
    }
    case WatchType::I32: {
      auto v = mem.read<i32>(w.addr);
      n = v ? std::snprintf(buf.data(), buf.size(), "%d", static_cast<int>(*v)) : 0;
      break;
    }
    case WatchType::F32: {
      auto v = mem.read<f32>(w.addr);
      n = v ? std::snprintf(buf.data(), buf.size(), "%.3f", static_cast<double>(*v)) : 0;
      break;
    }
    case WatchType::Hex32: {
      auto v = mem.read<u32>(w.addr);
      n = v ? std::snprintf(buf.data(), buf.size(), "0x%08X", static_cast<unsigned>(*v)) : 0;
      break;
    }
    case WatchType::Hex64: {
      auto v = mem.read<u64>(w.addr);
      n = v ? std::snprintf(buf.data(), buf.size(), "0x%016llX",
                            static_cast<unsigned long long>(*v))
            : 0;
      break;
    }
  }
  if (n > 0)
    out.append({buf.data(), static_cast<usize>(n)});
  else
    out.append("?");
  return out;
}

void WatchesFeature::on_frame(bool menu_open) noexcept {
  ensure_builtins_init();

  if (!menu_open) {
    auto& b = app::binds();
    if (b.triggered(app::Command::Watches))
      show_hud = !show_hud;
    if (b.triggered(app::Command::Timer))
      toggle_timer();
    if (b.triggered(app::Command::ResetTimer))
      reset_timer();
    if (b.triggered(app::Command::ResetLag))
      reset_lag();
    if (b.triggered(app::Command::ResetJs)) {
      const auto env = game::active_env();
      const uptr link = game::link_actor();
      if (env.valid() && link)
        (void)reset_js_height(link, *env.mem);
    }
  }

  // Wall-clock cntpct timer + 60 Hz lag counter.
  const u64 now = platform::monotonic_ticks();
  const u64 freq = platform::tick_frequency();
  if (last_cntpct_ != 0 && now > last_cntpct_ && freq > 0) {
    const u64 dt = now - last_cntpct_;
    if (timer_running) {
      timer_ticks_ += dt;
      ++timer_frames_;
    }
    const u64 frame_ticks = freq / 60u;
    if (frame_ticks > 0 && dt > frame_ticks + frame_ticks / 2u) {
      const u32 missed = static_cast<u32>((dt - frame_ticks / 2u) / frame_ticks);
      if (missed > 1u && missed < 60u)
        lag_frames_ += (missed - 1u);
    }
  }
  last_cntpct_ = now;
  ++game_frame_;

  const auto env = game::active_env();
  if (env.valid())
    apply_locks(*env.mem);

  if (auto gd = game::active_gamedata(); gd.has_value()) {
    if (auto m = gd->get_str(game::field::kCurrentMap); m.has_value())
      map_name_ = *m;
    rupees_ = gd->get_int(game::field::kRupees).value_or(0);
    magic_ = gd->get_int(kFieldMagic).value_or(0);
    is_child_ = gd->get_bool(game::field::kIsChildhood).value_or(true);
  }

  if (auto p = game::link_drawn_pos(); p.has_value()) {
    pos_ = *p;
    has_pos_ = true;
  } else {
    has_pos_ = false;
  }

  const uptr link = game::link_actor();
  if (link) {
    if (auto v = game::cct_velocity(link); v.has_value()) {
      h_speed_ = __builtin_sqrtf(v->x * v->x + v->z * v->z);
      y_speed_ = v->y;
    }
    if (env.valid()) {
      auto jsh = read_js_height(link, *env.mem);
      has_js_height_ = jsh.has_value();
      js_height_ = jsh.value_or(0.0f);
    }
  }
  if (auto f = game::link_facing(); f.has_value()) {
    facing_deg_ =
        std::atan2(static_cast<f32>(f->fx), static_cast<f32>(f->fz)) * (180.0f / 3.14159265f);
  }
  if (auto hp = game::link_health(); hp.has_value()) {
    hp_cur_ = hp->cur.read().value_or(0);
    hp_max_ = hp->max.read().value_or(0);
    has_hp_ = true;
  } else {
    has_hp_ = false;
  }

  // Apply special built-in locks.
  if (builtins_[static_cast<usize>(BuiltinWatch::TimeOfDay)].locked) {
    timeofday_feature().set_seconds(
        builtins_[static_cast<usize>(BuiltinWatch::TimeOfDay)].locked_u32);
  }
  if (builtins_[static_cast<usize>(BuiltinWatch::YSpeed)].locked && link) {
    (void)game::cct_set_vertical_velocity(
        link, static_cast<f32>(builtins_[static_cast<usize>(BuiltinWatch::YSpeed)].locked_val));
  }
}

void WatchesFeature::format_builtin_value(BuiltinWatch id, StringSink& out) const noexcept {
  std::array<char, 48> buf{};
  int n = 0;
  switch (id) {
    case BuiltinWatch::X:
      n = has_pos_ ? std::snprintf(buf.data(), buf.size(), "%.2f", static_cast<double>(pos_.x)) : 0;
      break;
    case BuiltinWatch::Y:
      n = has_pos_ ? std::snprintf(buf.data(), buf.size(), "%.2f", static_cast<double>(pos_.y)) : 0;
      break;
    case BuiltinWatch::Z:
      n = has_pos_ ? std::snprintf(buf.data(), buf.size(), "%.2f", static_cast<double>(pos_.z)) : 0;
      break;
    case BuiltinWatch::Speed:
      n = std::snprintf(buf.data(), buf.size(), "%.2f", static_cast<double>(h_speed_));
      break;
    case BuiltinWatch::YSpeed:
      n = std::snprintf(buf.data(), buf.size(), "%.2f", static_cast<double>(y_speed_));
      break;
    case BuiltinWatch::Facing:
      n = std::snprintf(buf.data(), buf.size(), "%.1f", static_cast<double>(facing_deg_));
      break;
    case BuiltinWatch::Health:
      n = has_hp_ ? std::snprintf(buf.data(), buf.size(), "%d/%d", hp_cur_, hp_max_) : 0;
      break;
    case BuiltinWatch::Rupees:
      n = std::snprintf(buf.data(), buf.size(), "%d", rupees_);
      break;
    case BuiltinWatch::Magic:
      n = std::snprintf(buf.data(), buf.size(), "%d", magic_);
      break;
    case BuiltinWatch::Map:
      out.append(map_name_.view());
      return;
    case BuiltinWatch::Age:
      out.append(is_child_ ? "child" : "adult");
      return;
    case BuiltinWatch::Frame:
      n = std::snprintf(buf.data(), buf.size(), "%u", game_frame_);
      break;
    case BuiltinWatch::Timer: {
      const u32 total_cs = (timer_frames_ * 100u) / 60u;
      const u32 mins = total_cs / 6000u;
      const u32 secs = (total_cs / 100u) % 60u;
      const u32 cs = total_cs % 100u;
      n = std::snprintf(buf.data(), buf.size(), "%u:%02u.%02u", mins, secs, cs);
      break;
    }
    case BuiltinWatch::Lag:
      n = std::snprintf(buf.data(), buf.size(), "%u", lag_frames_);
      break;
    case BuiltinWatch::Airwall: {
      auto q = airwall_feature().query_link();
      n = q ? std::snprintf(buf.data(), buf.size(), "%.2f%s", static_cast<double>(q->penetration),
                            q->inside ? " IN" : "")
            : 0;
      break;
    }
    case BuiltinWatch::JsHeight:
      n = has_js_height_
              ? std::snprintf(buf.data(), buf.size(), "%.2f", static_cast<double>(js_height_))
              : 0;
      break;
    case BuiltinWatch::TimeOfDay: {
      auto sec = timeofday_feature().get_seconds();
      if (sec) {
        const u32 s_int = static_cast<u32>(*sec);
        const u32 h = (s_int / 3600u) % 24u;
        const u32 m = (s_int / 60u) % 60u;
        n = std::snprintf(buf.data(), buf.size(), "%02u:%02u", h, m);
      }
      break;
    }
    case BuiltinWatch::DoorClose: {
      auto t = interactview_feature().door_close_timer();
      n = t ? std::snprintf(buf.data(), buf.size(), "%.2f", static_cast<double>(*t)) : 0;
      break;
    }
    case BuiltinWatch::Drown: {
      const auto& d = drownview_feature().telemetry();
      n = d.active ? std::snprintf(buf.data(), buf.size(), "%.2f",
                                   static_cast<double>(d.drown_timer))
                   : 0;
      break;
    }
    case BuiltinWatch::FadeOut: {
      const auto& d = drownview_feature().telemetry();
      n = d.active ? std::snprintf(buf.data(), buf.size(), "%.2f",
                                   static_cast<double>(d.fade_out_timer))
                   : 0;
      break;
    }
    case BuiltinWatch::Respawn: {
      const auto& d = drownview_feature().telemetry();
      n = d.active ? std::snprintf(buf.data(), buf.size(), "%.2f",
                                   static_cast<double>(d.respawn_timer))
                   : 0;
      break;
    }
    case BuiltinWatch::DrownState: {
      const auto& d = drownview_feature().telemetry();
      n = d.active ? std::snprintf(buf.data(), buf.size(), "%u", d.state) : 0;
      break;
    }
    case BuiltinWatch::RespawnX: {
      const auto& d = drownview_feature().telemetry();
      n = d.has_respawn_pos
              ? std::snprintf(buf.data(), buf.size(), "%.2f", static_cast<double>(d.respawn_pos.x))
              : 0;
      break;
    }
    case BuiltinWatch::RespawnY: {
      const auto& d = drownview_feature().telemetry();
      n = d.has_respawn_pos
              ? std::snprintf(buf.data(), buf.size(), "%.2f", static_cast<double>(d.respawn_pos.y))
              : 0;
      break;
    }
    case BuiltinWatch::RespawnZ: {
      const auto& d = drownview_feature().telemetry();
      n = d.has_respawn_pos
              ? std::snprintf(buf.data(), buf.size(), "%.2f", static_cast<double>(d.respawn_pos.z))
              : 0;
      break;
    }
    default:
      break;
  }
  if (n > 0)
    out.append({buf.data(), static_cast<usize>(n)});
  else
    out.append("--");
}

void WatchesFeature::on_hud(render::TextPanel& hud) noexcept {
  if (!show_hud)
    return;
  ensure_builtins_init();

  usize row = 0;
  for (usize i = 0; i < kBuiltinWatchCount && row < render::kPanelRows; ++i) {
    if (!builtins_[i].enabled)
      continue;
    const auto id = static_cast<BuiltinWatch>(i);
    std::array<char, 80> line{};
    StringSink s(line);
    s.append(builtin_label(id));
    s.append(": ");
    format_builtin_value(id, s);
    hud.put_text(0, row++, s.view(), builtins_[i].locked ? 0xFFD040u : 0xFFFFFFu);
  }

  const auto env = game::active_env();
  if (env.valid()) {
    for (usize i = 0; i < custom_.size() && row < render::kPanelRows; ++i) {
      if (!custom_[i].visible)
        continue;
      auto txt = format_watch(custom_[i], *env.mem);
      hud.put_text(0, row++, txt.view(), custom_[i].locked ? 0xFFD040u : 0xE0F0FFu);
    }
  }
  hud.visible = row > 0;
  hud.rows = row;
}

void WatchesFeature::on_menu(app::MenuBuilder& root) noexcept {
  ensure_builtins_init();
  root.submenu("watches", [this](app::MenuBuilder& m) {
    m.toggle("show watches", show_hud);
    m.toggle("timer running", timer_running);
    m.action("reset timer", [this]() noexcept { reset_timer(); });
    m.action("reset lag", [this]() noexcept { reset_lag(); });
    m.choice("input display", input_display_style, kInputStyles, {});
    m.choice("input display size", input_display_size, kInputSizes, {});
    m.submenu("built-in watches", [this](app::MenuBuilder& bm) {
      for (usize i = 0; i < kBuiltinWatchCount; ++i) {
        bm.toggle(kBuiltinNames[i], builtins_[i].enabled);
      }
    });
  });
}

void WatchesFeature::on_settings(app::SettingsVisitor& v) noexcept {
  ensure_builtins_init();
  v.visit("watches_shown", show_hud);
  v.visit("watches_x", watches_x);
  v.visit("watches_y", watches_y);
  v.visit("input_display_style", input_display_style);
  v.visit("input_display_size", input_display_size);
  u32 mask = 0;
  for (usize i = 0; i < kBuiltinWatchCount; ++i) {
    if (builtins_[i].enabled)
      mask |= (1u << i);
  }
  v.visit("watch_list", mask);
  for (usize i = 0; i < kBuiltinWatchCount; ++i)
    builtins_[i].enabled = ((mask & (1u << i)) != 0);
}

bool WatchesFeature::on_remote(std::string_view cmd, std::string_view args,
                               StringSink& out) noexcept {
  if (cmd == "watch") {
    out.append("map=");
    out.append(map_name_.view());
    if (has_pos_) {
      std::array<char, 64> buf{};
      const int n = std::snprintf(buf.data(), buf.size(), " pos=(%.2f,%.2f,%.2f)",
                                  static_cast<double>(pos_.x), static_cast<double>(pos_.y),
                                  static_cast<double>(pos_.z));
      if (n > 0)
        out.append({buf.data(), static_cast<usize>(n)});
    }
    if (has_hp_) {
      out.append(" hp=");
      out.append_int(hp_cur_);
      out.push_back('/');
      out.append_int(hp_max_);
    }
    return true;
  }
  if (cmd == "watches") {
    if (args == "on" || args == "1")
      show_hud = true;
    else if (args == "off" || args == "0")
      show_hud = false;
    out.append(show_hud ? "on" : "off");
    return true;
  }
  if (cmd == "timer") {
    if (args == "start")
      timer_running = true;
    else if (args == "stop")
      timer_running = false;
    else if (args == "reset")
      reset_timer();
    else
      toggle_timer();
    out.append(timer_running ? "running" : "stopped");
    return true;
  }
  return false;
}

}  // namespace gz::features
