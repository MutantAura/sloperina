#include "features/link/title.hpp"

#include "app/binds.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "core/string.hpp"
#include "features/scene/eventskip.hpp"
#include "game/env.hpp"
#include "game/events.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "platform/input.hpp"

namespace gz::features {

namespace {

constexpr u32 kFieldEventResult = 0x6000F875u;  // Sequence_EventResult (String16)
constexpr u32 kGiveUpFrames = 60 * kGameFps;

constinit TitleFeature g_title{};

void act_title(void*) noexcept {
  g_title.start();
  app::menu_system().set_open(false);
}

void set_event_result(const char* val) noexcept {
  const auto env = game::active_env();
  auto gd = game::active_gamedata();
  if (!env.valid() || !env.build->gd_set_string16 || !gd.has_value())
    return;
  const uptr mgr = gd->manager();
  if (!mgr)
    return;
  const char* ptr = val;
  game::call_game<void(void*, const char* const*, u32)>(
      env.main_base, env.build->gd_set_string16, reinterpret_cast<void*>(mgr), &ptr,
      kFieldEventResult);
}

}  // namespace

TitleFeature& title_feature() noexcept { return g_title; }

void TitleFeature::start() noexcept {
  going_ = true;
  requested_ = false;
  frames_ = 0;
}

void TitleFeature::on_input(platform::InputArbitrator& arb) noexcept {
  if (!going_)
    return;
  // Pulse B while an in-game pause menu is open so the game exits the menu before title transition.
  auto gd = game::active_gamedata();
  if (gd.has_value() && gd->game_paused() && (frames_ & 3u) < 2u)
    arb.title_buttons |= app::btn::B;
}

void TitleFeature::on_frame(bool menu_open) noexcept {
  if (!menu_open && !going_ && app::binds().triggered(app::Command::Title))
    start();
  if (!going_)
    return;
  if (++frames_ > kGiveUpFrames || game::link_actor() == 0) {
    set_event_result("");
    going_ = false;
    requested_ = false;
    return;
  }
  if (auto gd = game::active_gamedata(); gd.has_value() && gd->game_paused())
    return;
  if (!requested_ && !game::event_running()) {
    set_event_result("Title");
    if (game::request_event("Sequence_ToTitleFromGameOver"))
      requested_ = true;
  }
  if (game::event_running()) {
    set_event_result("Title");
    if (frames_ % 20 == 2)
      (void)eventskip_feature().skip_now();
  }
}

void TitleFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("debug", [](app::MenuBuilder& sub) {
    sub.action("return to title screen", act_title)
        .hint("leave play and return to the title screen");
  });
}

bool TitleFeature::on_remote(std::string_view cmd, std::string_view /*args*/,
                             StringSink& out) noexcept {
  if (!iequals(cmd, "title"))
    return false;
  start();
  out.append("returning to title\n");
  return true;
}

}  // namespace gz::features
