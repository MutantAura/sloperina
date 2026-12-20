#include "features/scene/scene.hpp"

#include <array>
#include <optional>

#include "app/binds.hpp"
#include "app/remote_args.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "core/string.hpp"
#include "game/events.hpp"
#include "game/world.hpp"
#include "platform/log.hpp"
#include "render/ui_frame.hpp"

namespace gz::features {

namespace {

constexpr u32 kRepeatFrames = 180;
constexpr u32 kGiveUpFrames = kRepeatFrames * 10;
constexpr u32 kFreezeEvery = 10;  // frames between settings of a frozen clock

struct TimePreset {
  std::string_view label;
  u32 hour;
};
constexpr std::array<TimePreset, 4> kTimePresets{{
    {"dawn  06:00", 6},
    {"noon  12:00", 12},
    {"dusk  18:00", 18},
    {"midnight  00:00", 0},
}};

// Closes the menu once started, so the skip can be watched.
void act_skip() noexcept {
  if (g_scene.skip_now())
    app::menu_system().set_open(false);
}

// Minutes since midnight of the current clock, or nullopt without one.
std::optional<i32> clock_minutes() noexcept {
  return g_scene.get_seconds().transform(
      [](f32 s) { return (static_cast<i32>(s / 60.0f) % 1440 + 1440) % 1440; });
}

void set_hour(u32 hour) noexcept {
  if (!g_scene.set_seconds(static_cast<f32>(hour * 3600u)))
    render::post_notice("time of day: no clock now");
}

template <bool Minute>
i32 get_part() noexcept {
  return clock_minutes()
      .transform([](i32 mins) { return Minute ? mins % 60 : mins / 60; })
      .value_or(app::kNumUnknown);
}

template <bool Minute>
void set_part(i32 v) noexcept {
  const auto mins = clock_minutes();
  if (!mins) {
    render::post_notice("time of day: no clock now");
    return;
  }
  i32 hour = *mins / 60, minute = *mins % 60;
  if (Minute)
    minute = static_cast<i32>(static_cast<u32>(v) % 60u);
  else
    hour = static_cast<i32>(static_cast<u32>(v) % 24u);
  (void)g_scene.set_seconds(static_cast<f32>(hour * 3600 + minute * 60));
}

}  // namespace

constinit SceneFeature g_scene{};

bool SceneFeature::skip_now() noexcept {
  using game::EventSkip;
  if (!game::event_running()) {
    render::post_notice("no cutscene is playing");
    return false;
  }
  const EventSkip result = game::skip_current_event();
  waited_ = 0;
  repeat_ = result == EventSkip::Timeline;
  switch (result) {
    case EventSkip::Timeline:
      render::post_notice("cutscene skipped");
      break;
    case EventSkip::Ended:
      render::post_notice("cutscene ended");
      break;
    case EventSkip::Refused:
      render::post_notice("the game refused the skip");
      return false;
    default:
      render::post_notice("event not found");
      return false;
  }
  waiting_ = true;
  return true;
}

bool SceneFeature::end_now() noexcept {
  return game::event_running() &&
         (game::end_current_event() || game::skip_event_timelines() == game::EventSkip::Timeline);
}

std::optional<f32> SceneFeature::get_seconds() const noexcept {
  return game::world_time_seconds().transform([](u32 s) { return static_cast<f32>(s); });
}

bool SceneFeature::set_seconds(f32 seconds) noexcept {
  constexpr f32 kDay = static_cast<f32>(game::kDaySeconds);
  while (seconds < 0.0f)
    seconds += kDay;
  while (seconds >= kDay)
    seconds -= kDay;
  if (!game::set_world_time_seconds(static_cast<u32>(seconds)))
    return false;
  if (frozen) {
    frozen_seconds_ = seconds;
    has_frozen_ = true;
  }
  return true;
}

void SceneFeature::on_frame(bool menu_open) noexcept {
  if (!menu_open && app::binds().triggered(app::Command::EndCutscene))
    (void)skip_now();
  if (waiting_) {
    if (!game::event_active_or_busy()) {
      waiting_ = false;
      platform::log_printf("eventskip: the event was gone after %u frames", waited_);
    } else if (++waited_ >= kGiveUpFrames) {
      waiting_ = false;
      render::post_notice("cutscene still playing, stopped skipping");
    } else if (repeat_ && (waited_ % kRepeatFrames) == 0) {
      (void)game::skip_event_timelines();
    }
  }

  if (!frozen) {
    has_frozen_ = false;
    return;
  }
  if (!has_frozen_) {
    if (auto cur = get_seconds(); cur.has_value()) {
      frozen_seconds_ = *cur;
      has_frozen_ = true;
    }
    return;
  }
  if (++frames_ % kFreezeEvery)
    return;
  if (const auto now = get_seconds(); now && *now != frozen_seconds_)
    (void)game::set_world_time_seconds(static_cast<u32>(frozen_seconds_));
}

void SceneFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("scene", [&](app::MenuBuilder& scene) {
    scene.action("end cutscene", act_skip)
        .hint("L: end the cutscene or event that's playing");
    scene.submenu("time of day", [&](app::MenuBuilder& sub) {
      sub.dynamic_value(
             "",
             [](StringSink& out) noexcept {
               const auto mins = clock_minutes();
               if (!mins) {
                 out.cat("no clock now");
                 return;
               }
               const u32 hh = static_cast<u32>(*mins / 60);
               const u32 mm = static_cast<u32>(*mins % 60);
               out.cat("now ", Pad{hh, 2, '0'}, ":", Pad{mm, 2, '0'}, "  (",
                       hh >= 6 && hh < 18 ? "day" : "night", ")",
                       g_scene.frozen ? "  frozen" : "");
             },
             false)
          .number("hour", get_part<false>, set_part<false>, 0, []() noexcept { return 23; })
          .hint("d-left/right: the clock's hour (0 to 23); with L held, by 10")
          .number("minute", get_part<true>, set_part<true>, 0, []() noexcept { return 59; })
          .hint("d-left/right: the clock's minute; with L held, by 10");
      sub.check("freeze time", [this]() noexcept { return frozen; },
                [this](bool on) noexcept {
                  const auto now = get_seconds();
                  if (on && !now) {
                    render::post_notice("time of day: no clock now");
                    return;
                  }
                  if (on) {
                    frozen_seconds_ = *now;
                    has_frozen_ = true;
                  }
                  frozen = on;
                })
          .hint("hold the clock at the time it shows (setting it moves the held time)")
          .log_label("time frozen:")
          .heading("set to");
      for (const TimePreset& p : kTimePresets) {
        const u32 h = p.hour;
        sub.action(p.label, [h]() noexcept { set_hour(h); })
            .hint("L: set the clock to this time");
      }
      sub.end_group();
    }).hint("the game's clock: see it, set it, freeze it");
  });
}

bool SceneFeature::remote_eventskip(std::string_view args, StringSink& out) noexcept {
  if (!args.empty())
    return app::reply_err(out, "eventskip takes no arguments");
  out.cat(skip_now() ? "eventskip ok\n" : "eventskip: no event\n");
  return true;
}

bool SceneFeature::remote_time(std::string_view args, StringSink& out) noexcept {
  if (iequals(args, "freeze")) {
    frozen = !frozen;
    out.cat(frozen ? "time frozen\n" : "time unfrozen\n");
    return true;
  }
  if (auto secs = parse_u64(args, 10); secs.has_value() && *secs < 86400u) {
    if (!set_seconds(static_cast<f32>(*secs)))
      return app::reply_err(out, "time failed");
    out.cat("time ok\n");
    return true;
  }
  out.cat("err: time <seconds 0..86399|freeze>\n");
  return true;
}

}  // namespace gz::features
