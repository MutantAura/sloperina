#include "features/scene/timeofday.hpp"

#include <optional>

#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/world.hpp"
#include "game/env.hpp"

namespace gz::features {

namespace {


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

// Moves the clock by `delta` units of `Seconds` (menu d-left/right).
template <u32 Seconds>
void shift_time(int delta) noexcept {
  const f32 cur = g_tod.get_seconds().value_or(0.0f);
  (void)g_tod.set_seconds(cur + static_cast<f32>(delta) * static_cast<f32>(Seconds));
}

}  // namespace

TimeOfDayFeature& timeofday_feature() noexcept { return g_tod; }

uptr TimeOfDayFeature::time_address() const noexcept { return game::world_clock(); }

std::optional<f32> TimeOfDayFeature::get_seconds() const noexcept {
  return game::world_time_seconds().transform([](u32 s) { return static_cast<f32>(s); });
}

bool TimeOfDayFeature::set_seconds(f32 seconds) noexcept {
  constexpr f32 kDay = static_cast<f32>(game::kDaySeconds);
  while (seconds < 0.0f)
    seconds += kDay;
  while (seconds >= kDay)
    seconds -= kDay;
  frozen_seconds_ = seconds;
  has_frozen_ = true;

  return game::set_world_time_seconds(static_cast<u32>(seconds));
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
          .on_change(shift_time<3600>)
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
          .on_change(shift_time<60>)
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
