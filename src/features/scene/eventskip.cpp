#include "features/scene/eventskip.hpp"

#include "app/binds.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/events.hpp"

namespace gz::features {

namespace {

constexpr u32 kRepeatFrames = 180;
constexpr u32 kGiveUpFrames = kRepeatFrames * 10;

constinit EventSkipFeature g_eventskip{};

void act_skip() noexcept { (void)g_eventskip.skip_now(); }

}  // namespace

EventSkipFeature& eventskip_feature() noexcept { return g_eventskip; }

FixedString<64> EventSkipFeature::flow_name() const noexcept {
  return game::current_event_flow_name();
}

bool EventSkipFeature::skip_now() noexcept {
  const game::EventSkip result = game::skip_current_event();
  if (result == game::EventSkip::None)
    return false;
  waiting_ = true;
  repeat_ = result == game::EventSkip::Timeline;
  waited_ = 0;
  return true;
}

void EventSkipFeature::on_frame(bool menu_open) noexcept {
  if (!menu_open && app::binds().triggered(app::Command::EndCutscene))
    (void)skip_now();
  if (!waiting_)
    return;
  if (!game::event_active_or_busy()) {
    waiting_ = false;
    return;
  }
  if (++waited_ >= kGiveUpFrames) {
    waiting_ = false;
    return;
  }
  if (repeat_ && (waited_ % kRepeatFrames) == 0)
    (void)skip_now();
}

void EventSkipFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("scene", [](app::MenuBuilder& scene) {
    scene.action("end cutscene", act_skip)
        .hint("skip the cutscene currently playing");
  });
}

bool EventSkipFeature::on_remote(std::string_view cmd, std::string_view /*args*/,
                                 StringSink& out) noexcept {
  if (!iequals(cmd, "eventskip") && !iequals(cmd, "skip"))
    return false;
  out.append(skip_now() ? "eventskip ok\n" : "eventskip: no event\n");
  return true;
}

}  // namespace gz::features
