#include "features/link/title.hpp"

#include "app/runtime.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "core/string.hpp"
#include "features/scene/eventskip.hpp"
#include "game/events.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"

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
  const auto& rt = app::runtime_state();
  auto gd = game::active_gamedata();
  if (!rt.build || !rt.main_base || !rt.build->gd_set_string16 || !gd.has_value())
    return;
  const uptr mgr = gd->manager();
  if (!mgr)
    return;
  using SetStr16Fn = void (*)(void*, const char* const*, u32);
  const char* ptr = val;
  reinterpret_cast<SetStr16Fn>(rt.main_base + rt.build->gd_set_string16)(
      reinterpret_cast<void*>(mgr), &ptr, kFieldEventResult);
}
}  // namespace

TitleFeature& title_feature() noexcept { return g_title; }

void TitleFeature::start() noexcept {
  going_ = true;
  frames_ = 0;
}

void TitleFeature::on_frame(bool /*menu_open*/) noexcept {
  if (!going_)
    return;
  if (++frames_ > kGiveUpFrames || game::link_actor() == 0) {
    set_event_result("");
    going_ = false;
    return;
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
        .hint("L: leave play and return to the title screen");
  });
}

bool TitleFeature::on_remote(std::string_view cmd, std::string_view /*args*/,
                             FixedString<512>& out) noexcept {
  if (!iequals(cmd, "title"))
    return false;
  start();
  out.append("returning to title\n");
  return true;
}

}  // namespace gz::features
