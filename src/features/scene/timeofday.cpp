#include "features/scene/timeofday.hpp"

#include <optional>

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

// Minutes since midnight of the current clock, or nullopt without one.
std::optional<i32> clock_minutes() noexcept {
  return g_tod.get_seconds().transform(
      [](f32 s) { return (static_cast<i32>(s / 60.0f) % 1440 + 1440) % 1440; });
}

template <u32 Hour>
void set_hour() noexcept {
  (void)g_tod.set_seconds(static_cast<f32>(Hour) * 3600.0f);
}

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
             [](StringSink& out) noexcept {
               const auto mins = clock_minutes();
               if (!mins) {
                 out.append("N/A");
                 return;
               }
               const i32 hh = *mins / 60;
               out.append_uint_padded(static_cast<u64>(hh), 2);
               out.push_back(':');
               out.append_uint_padded(static_cast<u64>(*mins % 60), 2);
               out.append((hh >= 6 && hh < 18) ? " (day)" : " (night)");
               if (g_tod.frozen)
                 out.append(" [frozen]");
             })
          .dynamic_value(
              "hour",
              [](StringSink& out) noexcept {
                if (const auto mins = clock_minutes())
                  out.append_uint_padded(static_cast<u64>(*mins / 60), 2);
                else
                  out.append("N/A");
              },
              true)
          .on_change([](int delta) noexcept {
            const f32 cur = g_tod.get_seconds().value_or(0.0f);
            (void)g_tod.set_seconds(cur + static_cast<f32>(delta) * 3600.0f);
          })
          .hint("d-left/right: change the hour")
          .dynamic_value(
              "minute",
              [](StringSink& out) noexcept {
                if (const auto mins = clock_minutes())
                  out.append_uint_padded(static_cast<u64>(*mins % 60), 2);
                else
                  out.append("N/A");
              },
              true)
          .on_change([](int delta) noexcept {
            const f32 cur = g_tod.get_seconds().value_or(0.0f);
            (void)g_tod.set_seconds(cur + static_cast<f32>(delta) * 60.0f);
          })
          .hint("d-left/right: change the minute");
      sub.toggle("freeze time", frozen)
          .hint("stop the day/night clock from advancing")
          .heading("set to")
          .action("dawn  06:00", set_hour<6>)
          .hint("set time of day to 06:00")
          .action("noon  12:00", set_hour<12>)
          .hint("set time of day to 12:00")
          .action("dusk  18:00", set_hour<18>)
          .hint("set time of day to 18:00")
          .action("midnight  00:00", set_hour<0>)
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
