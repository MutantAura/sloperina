#include "features/scene/timeofday.hpp"

#include <cstdio>

#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/env.hpp"

namespace gz::features {

namespace {

constexpr u32 kWmTimeOffset = 0x30;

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
  return (wm.has_value() && *wm >= 0x1000u) ? *wm : 0;
}

}  // namespace

TimeOfDayFeature& timeofday_feature() noexcept { return g_tod; }

uptr TimeOfDayFeature::time_address() const noexcept {
  const uptr wm = world_manager();
  return wm ? wm + kWmTimeOffset : 0;
}

std::optional<f32> TimeOfDayFeature::get_seconds() const noexcept {
  const auto env = game::active_env();
  const uptr addr = time_address();
  if (!env.mem || !addr)
    return std::nullopt;
  auto secs = env.mem->read<f32>(addr);
  if (!secs.has_value())
    return std::nullopt;
  return *secs;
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
  game::call_game<void(uptr, f32)>(env.main_base, env.build->wm_set_time, wm, seconds);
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
      sub.dynamic_value("clock", [](void*, StringSink& out) noexcept {
           if (auto s = g_tod.get_seconds(); s.has_value()) {
             const i32 total_min = static_cast<i32>(*s / 60.0f) % 1440;
             const i32 hh = total_min / 60;
             const i32 mm = total_min % 60;
             char buf[16]{};
             std::snprintf(buf, sizeof(buf), "%02d:%02d", hh, mm);
             out.append(buf);
           } else {
             out.append("N/A");
           }
         })
          .toggle("freeze time", frozen)
          .action("+1 hour",
                  []() noexcept {
                    const f32 cur = g_tod.get_seconds().value_or(0.0f);
                    (void)g_tod.set_seconds(cur + 3600.0f);
                  })
          .action("-1 hour",
                  []() noexcept {
                    const f32 cur = g_tod.get_seconds().value_or(0.0f);
                    (void)g_tod.set_seconds(cur - 3600.0f);
                  })
          .action("+15 min",
                  []() noexcept {
                    const f32 cur = g_tod.get_seconds().value_or(0.0f);
                    (void)g_tod.set_seconds(cur + 900.0f);
                  })
          .action("dawn (06:00)", act_dawn)
          .action("noon (12:00)", act_noon)
          .action("dusk (18:00)", act_dusk)
          .action("midnight (00:00)", act_midnight);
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
