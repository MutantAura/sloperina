#include "features/views/watches.hpp"

#include <cmath>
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
#include "platform/input.hpp"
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

constexpr std::array<std::string_view, 3> kInputStyles = {{"row", "controller", "minimal"}};
constexpr std::array<std::string_view, 3> kInputSizes = {{"small", "medium", "large"}};
constexpr std::array<std::string_view, 5> kCornerLabels = {
    {"top-left", "top-right", "bottom-left", "bottom-right", "custom"}};
constexpr std::array<std::string_view, 3> kAttachLabels = {
    {"off", "above watches", "below watches"}};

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
  // Default visible watches matching master (watches.c): X, Y, Z, Facing, Speed, JsHeight.
  builtins_[static_cast<usize>(BuiltinWatch::X)].enabled = true;
  builtins_[static_cast<usize>(BuiltinWatch::Y)].enabled = true;
  builtins_[static_cast<usize>(BuiltinWatch::Z)].enabled = true;
  builtins_[static_cast<usize>(BuiltinWatch::Facing)].enabled = true;
  builtins_[static_cast<usize>(BuiltinWatch::Speed)].enabled = true;
  builtins_[static_cast<usize>(BuiltinWatch::JsHeight)].enabled = true;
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
  auto sink = out.sink();
  const usize before = sink.size();
  switch (w.type) {
    case WatchType::U8:
      if (auto v = mem.read<u8>(w.addr))
        sink.append_int(*v);
      break;
    case WatchType::I8:
      if (auto v = mem.read<i8>(w.addr))
        sink.append_int(*v);
      break;
    case WatchType::U16:
      if (auto v = mem.read<u16>(w.addr))
        sink.append_int(*v);
      break;
    case WatchType::I16:
      if (auto v = mem.read<i16>(w.addr))
        sink.append_int(*v);
      break;
    case WatchType::U32:
      if (auto v = mem.read<u32>(w.addr))
        sink.append_int(*v);
      break;
    case WatchType::I32:
      if (auto v = mem.read<i32>(w.addr))
        sink.append_int(*v);
      break;
    case WatchType::F32:
      if (auto v = mem.read<f32>(w.addr))
        sink.append_fixed(static_cast<f64>(*v), 3);
      break;
    case WatchType::Hex32:
      if (auto v = mem.read<u32>(w.addr)) {
        sink.append("0x");
        sink.append_hex_padded(*v, 8);
      }
      break;
    case WatchType::Hex64:
      if (auto v = mem.read<u64>(w.addr)) {
        sink.append("0x");
        sink.append_hex_padded(*v, 16);
      }
      break;
  }
  if (sink.size() == before)
    sink.append("?");
  return out;
}

void WatchesFeature::on_frame(bool menu_open) noexcept {
  ensure_builtins_init();

  if (!menu_open) {
    auto& b = app::binds();
    if (b.triggered(app::Command::Watches)) {
      show_hud = !show_hud;
      render::post_notice(show_hud ? "watches shown" : "watches hidden");
    }
    if (b.triggered(app::Command::Timer)) {
      toggle_timer();
      render::post_notice("timer started/stopped");
    }
    if (b.triggered(app::Command::ResetTimer)) {
      reset_timer();
      render::post_notice("timer reset");
    }
    if (b.triggered(app::Command::ResetLag)) {
      reset_lag();
      render::post_notice("lag counter reset");
    }
    if (b.triggered(app::Command::ResetJs)) {
      const auto env = game::active_env();
      const uptr link = game::link_actor();
      const bool ok = env.valid() && link && reset_js_height(link, *env.mem);
      render::post_notice(ok ? "jump height reset" : "jump height: Link not found");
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
  const usize before = out.size();
  switch (id) {
    case BuiltinWatch::X:
      if (has_pos_)
        out.append_fixed(static_cast<f64>(pos_.x), 2);
      break;
    case BuiltinWatch::Y:
      if (has_pos_)
        out.append_fixed(static_cast<f64>(pos_.y), 2);
      break;
    case BuiltinWatch::Z:
      if (has_pos_)
        out.append_fixed(static_cast<f64>(pos_.z), 2);
      break;
    case BuiltinWatch::Speed:
      out.append_fixed(static_cast<f64>(h_speed_), 2);
      break;
    case BuiltinWatch::YSpeed:
      out.append_fixed(static_cast<f64>(y_speed_), 2);
      break;
    case BuiltinWatch::Facing:
      out.append_fixed(static_cast<f64>(facing_deg_), 1);
      break;
    case BuiltinWatch::Health:
      if (has_hp_) {
        out.append_int(hp_cur_);
        out.push_back('/');
        out.append_int(hp_max_);
      }
      break;
    case BuiltinWatch::Rupees:
      out.append_int(rupees_);
      break;
    case BuiltinWatch::Magic:
      out.append_int(magic_);
      break;
    case BuiltinWatch::Map:
      out.append(map_name_.view());
      return;
    case BuiltinWatch::Age:
      out.append(is_child_ ? "child" : "adult");
      return;
    case BuiltinWatch::Frame:
      out.append_int(game_frame_);
      break;
    case BuiltinWatch::Timer: {
      const u32 total_cs = (timer_frames_ * 100u) / 60u;
      const u32 mins = total_cs / 6000u;
      const u32 secs = (total_cs / 100u) % 60u;
      const u32 cs = total_cs % 100u;
      out.append_int(mins);
      out.push_back(':');
      out.append_uint_padded(secs, 2);
      out.push_back('.');
      out.append_uint_padded(cs, 2);
      break;
    }
    case BuiltinWatch::Lag:
      out.append_int(lag_frames_);
      break;
    case BuiltinWatch::Airwall:
      if (auto q = airwall_feature().query_link()) {
        out.append_fixed(static_cast<f64>(q->penetration), 2);
        if (q->inside)
          out.append(" IN");
      }
      break;
    case BuiltinWatch::JsHeight:
      if (has_js_height_)
        out.append_fixed(static_cast<f64>(js_height_), 2);
      break;
    case BuiltinWatch::TimeOfDay:
      if (auto sec = timeofday_feature().get_seconds()) {
        const u32 s_int = static_cast<u32>(*sec);
        out.append_uint_padded((s_int / 3600u) % 24u, 2);
        out.push_back(':');
        out.append_uint_padded((s_int / 60u) % 60u, 2);
      }
      break;
    case BuiltinWatch::DoorClose:
      if (auto t = interactview_feature().door_close_timer())
        out.append_fixed(static_cast<f64>(*t), 2);
      break;
    case BuiltinWatch::Drown:
      if (const auto& d = drownview_feature().telemetry(); d.active)
        out.append_fixed(static_cast<f64>(d.drown_timer), 2);
      break;
    case BuiltinWatch::FadeOut:
      if (const auto& d = drownview_feature().telemetry(); d.active)
        out.append_fixed(static_cast<f64>(d.fade_out_timer), 2);
      break;
    case BuiltinWatch::Respawn:
      if (const auto& d = drownview_feature().telemetry(); d.active)
        out.append_fixed(static_cast<f64>(d.respawn_timer), 2);
      break;
    case BuiltinWatch::DrownState:
      if (const auto& d = drownview_feature().telemetry(); d.active)
        out.append_int(d.state);
      break;
    case BuiltinWatch::RespawnX:
      if (const auto& d = drownview_feature().telemetry(); d.has_respawn_pos)
        out.append_fixed(static_cast<f64>(d.respawn_pos.x), 2);
      break;
    case BuiltinWatch::RespawnY:
      if (const auto& d = drownview_feature().telemetry(); d.has_respawn_pos)
        out.append_fixed(static_cast<f64>(d.respawn_pos.y), 2);
      break;
    case BuiltinWatch::RespawnZ:
      if (const auto& d = drownview_feature().telemetry(); d.has_respawn_pos)
        out.append_fixed(static_cast<f64>(d.respawn_pos.z), 2);
      break;
    default:
      break;
  }
  if (out.size() == before)
    out.append("--");
}

void WatchesFeature::on_hud(render::TextPanel& /*hud*/) noexcept {
  // Watches & input display are rendered via on_ui_frame() using WatchFrame & InputDisplayFrame.
}

void WatchesFeature::on_ui_frame(render::CpuUiFrame& ui) noexcept {
  ensure_builtins_init();

  if (show_hud) {
    auto& wf = ui.watches;
    wf.count = 0;
    wf.corner = static_cast<render::PanelCorner>(
        watches_corner >= 0 && watches_corner <= 4 ? watches_corner : 2);
    wf.x = watches_x;
    wf.y = watches_y;
    for (usize i = 0; i < kBuiltinWatchCount && wf.count < wf.rows.size(); ++i) {
      if (!builtins_[i].enabled)
        continue;
      const auto id = static_cast<BuiltinWatch>(i);
      auto& row = wf.rows[wf.count++];
      copy_to_array(row.label, builtin_label(id));
      std::array<char, 40> vbuf{};
      StringSink vs(vbuf);
      format_builtin_value(id, vs);
      copy_to_array(row.value, vs.view());
      row.locked = builtins_[i].locked;
      row.rgb = builtins_[i].locked ? 0xFFE090u : 0xECE8DEu;
    }
    const auto env = game::active_env();
    if (env.valid()) {
      for (usize i = 0; i < custom_.size() && wf.count < wf.rows.size(); ++i) {
        if (!custom_[i].visible)
          continue;
        auto& row = wf.rows[wf.count++];
        copy_to_array(row.label, custom_[i].label.view());
        auto txt = format_watch(custom_[i], *env.mem);
        copy_to_array(row.value, txt.view());
        row.locked = custom_[i].locked;
        row.rgb = custom_[i].locked ? 0xFFE090u : 0xECE8DEu;
      }
    }
    wf.visible = wf.count > 0;
  }

  if (input_display_show) {
    auto& idf = ui.input_display;
    idf.visible = true;
    idf.show_background = input_display_bg;
    idf.show_lstick = input_display_lstick;
    idf.show_rstick = input_display_rstick;
    idf.show_buttons = input_display_buttons;
    idf.style = static_cast<render::InputDisplayStyle>(
        input_display_style >= 0 && input_display_style <= 2 ? input_display_style : 0);
    idf.size = static_cast<render::InputDisplaySize>(
        input_display_size >= 0 && input_display_size <= 2 ? input_display_size : 1);
    idf.attach = (input_display_attach == 1)
                     ? render::InputDisplayAttach::AboveWatches
                     : (input_display_attach == 2 ? render::InputDisplayAttach::BelowWatches
                                                  : render::InputDisplayAttach::Free);
    idf.corner = static_cast<render::PanelCorner>(
        input_display_corner >= 0 && input_display_corner <= 4 ? input_display_corner : 2);
    idf.x = input_display_x;
    idf.y = input_display_y;
    const auto& inp = platform::npad_input();
    const auto st = inp.sticks();
    idf.buttons = inp.held();
    idf.lx = st.lx;
    idf.ly = st.ly;
    idf.rx = st.rx;
    idf.ry = st.ry;
    idf.controller = static_cast<u8>(inp.controller());
  }
}

void WatchesFeature::on_menu(app::MenuBuilder& root) noexcept {
  ensure_builtins_init();
  root.submenu("watches", [this](app::MenuBuilder& m) {
    m.setting_toggle("show on screen", show_hud)
        .hint("display the watches box on screen")
        .setting_toggle("show in free camera", show_in_freecam)
        .hint("keep watches visible while free camera is active")
        .heading("watches box")
        .choice("position", watches_corner, kCornerLabels,
                []() noexcept { app::core_settings().dirty = true; })
        .action("move watches position",
                [this]() noexcept {
                  watches_corner = 4;
                  app::menu_system().start_edit(
                      [](void* ctx, u32 held, u32 /*pressed*/, u32 /*fired*/) noexcept -> bool {
                        auto* w = static_cast<WatchesFeature*>(ctx);
                        const i32 step = (held & app::btn::L) ? 16 : 4;
                        if (held & app::btn::DLeft) w->watches_x -= step;
                        if (held & app::btn::DRight) w->watches_x += step;
                        if (held & app::btn::DUp) w->watches_y -= step;
                        if (held & app::btn::DDown) w->watches_y += step;
                        if (w->watches_x < 0) w->watches_x = 0;
                        if (w->watches_y < 0) w->watches_y = 0;
                        app::core_settings().dirty = true;
                        return true;
                      },
                      this, "d-pad: move   L: faster   {bind_return}: done", true);
                })
        .hint("move the watches box with the d-pad")
        .heading("watches")
        .submenu("known watches",
                 [this](app::MenuBuilder& bm) {
                   for (usize i = 0; i < kBuiltinWatchCount; ++i)
                     bm.toggle(kBuiltinNames[i], builtins_[i].enabled);
                 })
        .gfx_icon(render::gfx_icon::kFolder)
        .hint("choose built-in watches to show")
        .heading("timer")
        .action("start/stop timer", [this]() noexcept { toggle_timer(); })
        .hint("{bind_timer}: start or stop the timer")
        .action("reset timer", [this]() noexcept { reset_timer(); })
        .hint("{bind_reset_timer}: reset the timer to zero")
        .action("reset lag counter", [this]() noexcept { reset_lag(); })
        .hint("{bind_reset_lag}: reset the lag counter")
        .end_group();
  });

  root.submenu("settings", [this](app::MenuBuilder& settings) {
    settings.submenu("input display", [this](app::MenuBuilder& sub) {
      sub.heading("display options")
          .setting_toggle("show", input_display_show)
          .hint("show controller inputs on screen")
          .setting_toggle("background", input_display_bg)
          .indent(2)
          .setting_toggle("left stick", input_display_lstick)
          .indent(2)
          .setting_toggle("right stick", input_display_rstick)
          .indent(2)
          .setting_toggle("buttons", input_display_buttons)
          .indent(2)
          .choice("style", input_display_style, kInputStyles,
                  []() noexcept { app::core_settings().dirty = true; })
          .indent(2)
          .choice("size", input_display_size, kInputSizes,
                  []() noexcept { app::core_settings().dirty = true; })
          .indent(2)
          .choice("attach to watches", input_display_attach, kAttachLabels,
                  []() noexcept { app::core_settings().dirty = true; })
          .indent(2)
          .choice("position", input_display_corner, kCornerLabels,
                  []() noexcept { app::core_settings().dirty = true; })
          .indent(2)
          .action("move input display position",
                  [this]() noexcept {
                    input_display_attach = 0;
                    input_display_corner = 4;
                    app::menu_system().start_edit(
                        [](void* ctx, u32 held, u32 /*pressed*/, u32 /*fired*/) noexcept -> bool {
                          auto* w = static_cast<WatchesFeature*>(ctx);
                          const i32 step = (held & app::btn::L) ? 16 : 4;
                          if (held & app::btn::DLeft) w->input_display_x -= step;
                          if (held & app::btn::DRight) w->input_display_x += step;
                          if (held & app::btn::DUp) w->input_display_y -= step;
                          if (held & app::btn::DDown) w->input_display_y += step;
                          if (w->input_display_x < 0) w->input_display_x = 0;
                          if (w->input_display_y < 0) w->input_display_y = 0;
                          app::core_settings().dirty = true;
                          return true;
                        },
                        this, "d-pad: move   L: faster   {bind_return}: done", true);
                  })
          .indent(2)
          .end_group();
    });
  });
}

void WatchesFeature::on_settings(app::SettingsVisitor& v) noexcept {
  ensure_builtins_init();
  v.visit("watches_shown", show_hud);
  v.visit("watches_in_freecam", show_in_freecam);
  v.visit("watches_corner", watches_corner);
  v.visit("watches_x", watches_x);
  v.visit("watches_y", watches_y);
  v.visit("input_display_show", input_display_show);
  v.visit("input_display_bg", input_display_bg);
  v.visit("input_display_lstick", input_display_lstick);
  v.visit("input_display_rstick", input_display_rstick);
  v.visit("input_display_buttons", input_display_buttons);
  v.visit("input_display_style", input_display_style);
  v.visit("input_display_size", input_display_size);
  v.visit("input_display_attach", input_display_attach);
  v.visit("input_display_corner", input_display_corner);
  v.visit("input_display_x", input_display_x);
  v.visit("input_display_y", input_display_y);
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
      out.append(" pos=(");
      out.append_fixed(static_cast<f64>(pos_.x), 2);
      out.push_back(',');
      out.append_fixed(static_cast<f64>(pos_.y), 2);
      out.push_back(',');
      out.append_fixed(static_cast<f64>(pos_.z), 2);
      out.push_back(')');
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
