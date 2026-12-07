#include "features/scene/timeofday.hpp"

#include <cstdio>

#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/env.hpp"

namespace gz::features {

namespace {

constexpr u32 kWmClockOffset = 0x578u;
constexpr u32 kClockGetTimeSlot = 0x30u;
constexpr u32 kDaySeconds = 86400u;
constexpr u32 kMainCodeSize = 0x3C80000u;

constinit TimeOfDayFeature g_tod{};

void act_dawn(void*) noexcept { (void)g_tod.set_seconds(6.0f * 3600.0f); }
void act_noon(void*) noexcept { (void)g_tod.set_seconds(12.0f * 3600.0f); }
void act_dusk(void*) noexcept { (void)g_tod.set_seconds(18.0f * 3600.0f); }
void act_midnight(void*) noexcept { (void)g_tod.set_seconds(0.0f); }

uptr world_manager() noexcept {
  const auto env = game::active_env();
  if (!env.valid() || !env.build->wm_ptr)
    return 0;
  auto holder = env.main_ptr<uptr>(env.build->wm_ptr).read();
  if (!holder.has_value() || *holder < 0x1000u)
    return 0;
  auto wm = env.mem->read_ptr(*holder);
  if (!wm.has_value() || *wm < 0x1000u ||
      !env.mem->is_mapped(*wm + kWmClockOffset, 8u, platform::MemPerm::Read)) {
    return 0;
  }
  return *wm;
}

}  // namespace

TimeOfDayFeature& timeofday_feature() noexcept { return g_tod; }

uptr TimeOfDayFeature::time_address() const noexcept {
  const auto env = game::active_env();
  const uptr wm = world_manager();
  if (!wm || !env.mem)
    return 0;
  auto clock = env.mem->read_ptr(wm + kWmClockOffset);
  return (clock.has_value() && *clock >= 0x1000u) ? *clock : 0;
}

std::optional<f32> TimeOfDayFeature::get_seconds() const noexcept {
  const auto env = game::active_env();
  const uptr clock = time_address();
  if (!env.valid() || !clock || !env.mem->is_mapped(clock, 8u, platform::MemPerm::Read))
    return std::nullopt;
  auto vt = env.mem->read_ptr(clock);
  if (!vt.has_value() || *vt < 0x1000u ||
      !env.mem->is_mapped(*vt + kClockGetTimeSlot, 8u, platform::MemPerm::Read)) {
    return std::nullopt;
  }
  auto fn = env.mem->read_ptr(*vt + kClockGetTimeSlot);
  if (!fn.has_value() || *fn < env.main_base || (*fn - env.main_base) >= kMainCodeSize)
    return std::nullopt;
  const u32 raw = reinterpret_cast<u32 (*)(uptr)>(*fn)(clock);
  const i32 t = static_cast<i32>(raw) % static_cast<i32>(kDaySeconds);
  const u32 secs = static_cast<u32>(t < 0 ? t + static_cast<i32>(kDaySeconds) : t);
  return static_cast<f32>(secs);
}

bool TimeOfDayFeature::set_seconds(f32 seconds) noexcept {
  while (seconds < 0.0f)
    seconds += 86400.0f;
  while (seconds >= 86400.0f)
    seconds -= 86400.0f;
  frozen_seconds_ = seconds;
  has_frozen_ = true;

  const auto env = game::active_env();
  const uptr wm = world_manager();
  if (!wm || !env.valid() || !env.build->wm_set_time)
    return false;
  const u32 secs = static_cast<u32>(seconds) % kDaySeconds;
  game::call_game<void(uptr, u32)>(env.main_base, env.build->wm_set_time, wm, secs);
  return true;
}

void TimeOfDayFeature::on_frame(bool /*menu_open*/) noexcept {
  if (!frozen) {
    has_frozen_ = false;
    return;
  }
  if (!has_frozen_) {
    if (auto cur = get_seconds(); cur.has_value()) {
      frozen_seconds_ = *cur;
      has_frozen_ = true;
    }
  }
  if (has_frozen_)
    (void)set_seconds(frozen_seconds_);
}

void TimeOfDayFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("scene", [&](app::MenuBuilder& scene) {
    scene.submenu("time of day", [&](app::MenuBuilder& sub) {
      sub.dynamic_value(
             "now",
             [](void*, StringSink& out) noexcept {
               if (auto s = g_tod.get_seconds(); s.has_value()) {
                 const i32 total_min = (static_cast<i32>(*s / 60.0f) % 1440 + 1440) % 1440;
                 const i32 hh = total_min / 60;
                 const i32 mm = total_min % 60;
                 const bool is_day = (hh >= 6 && hh < 18);
                 char buf[36]{};
                 std::snprintf(buf, sizeof(buf), "%02d:%02d (%s)%s", hh, mm,
                               is_day ? "day" : "night", g_tod.frozen ? " [frozen]" : "");
                 out.append(buf);
               } else {
                 out.append("N/A");
               }
             },
             nullptr, false)
          .dynamic_value(
              "hour",
              [](void*, StringSink& out) noexcept {
                if (auto s = g_tod.get_seconds(); s.has_value()) {
                  const i32 hh = ((static_cast<i32>(*s / 60.0f) % 1440 + 1440) % 1440) / 60;
                  char buf[8]{};
                  std::snprintf(buf, sizeof(buf), "%02d", hh);
                  out.append(buf);
                } else {
                  out.append("N/A");
                }
              },
              nullptr, true)
          .hint("d-left/right: change the hour");
      if (auto* pg = app::menu_system().page(sub.page_id()); pg && !pg->items.empty()) {
        if (auto* dv = std::get_if<app::DynamicValueData>(&pg->items.back().data)) {
          dv->on_change = [](int delta, void*) noexcept {
            const f32 cur = g_tod.get_seconds().value_or(0.0f);
            (void)g_tod.set_seconds(cur + static_cast<f32>(delta) * 3600.0f);
          };
        }
      }
      sub.dynamic_value(
             "minute",
             [](void*, StringSink& out) noexcept {
               if (auto s = g_tod.get_seconds(); s.has_value()) {
                 const i32 mm = ((static_cast<i32>(*s / 60.0f) % 1440 + 1440) % 1440) % 60;
                 char buf[8]{};
                 std::snprintf(buf, sizeof(buf), "%02d", mm);
                 out.append(buf);
               } else {
                 out.append("N/A");
               }
             },
             nullptr, true)
          .hint("d-left/right: change the minute");
      if (auto* pg = app::menu_system().page(sub.page_id()); pg && !pg->items.empty()) {
        if (auto* dv = std::get_if<app::DynamicValueData>(&pg->items.back().data)) {
          dv->on_change = [](int delta, void*) noexcept {
            const f32 cur = g_tod.get_seconds().value_or(0.0f);
            (void)g_tod.set_seconds(cur + static_cast<f32>(delta) * 60.0f);
          };
        }
      }
      sub.toggle("freeze time", frozen)
          .hint("stop the day/night clock from advancing")
          .heading("set to")
          .action("dawn  06:00", act_dawn)
          .hint("set time of day to 06:00")
          .action("noon  12:00", act_noon)
          .hint("set time of day to 12:00")
          .action("dusk  18:00", act_dusk)
          .hint("set time of day to 18:00")
          .action("midnight  00:00", act_midnight)
          .hint("set time of day to 00:00")
          .end_group();
    });
  });
}

bool TimeOfDayFeature::on_remote(std::string_view cmd, std::string_view args,
                                 StringSink& out) noexcept {
  if (!iequals(cmd, "time"))
    return false;
  if (iequals(args, "freeze")) {
    frozen = !frozen;
    out.append(frozen ? "time frozen\n" : "time unfrozen\n");
    return true;
  }
  if (auto secs = parse_u64(args, 10); secs.has_value()) {
    out.append(set_seconds(static_cast<f32>(*secs % 86400u)) ? "time ok\n" : "time failed\n");
    return true;
  }
  out.append("err: time <seconds 0..86399|freeze>\n");
  return true;
}

}  // namespace gz::features
