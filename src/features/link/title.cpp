#include "features/link/title.hpp"

#include "app/binds.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "core/string.hpp"
#include "features/debug/freecam.hpp"
#include "features/saves/memfile.hpp"
#include "features/scene/eventskip.hpp"
#include "features/scene/warp.hpp"
#include "game/env.hpp"
#include "game/events.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "platform/input.hpp"
#include "platform/log.hpp"
#include "render/cpu_ui.hpp"

namespace gz::features {

namespace {

constexpr u32 kFieldEventResult = 0x6000F875u;   // Sequence_EventResult (String16)
constexpr u32 kFieldIsLoadingBanc = 0xEF2B60C2u; // Sequence_IsLoadingBanc
constexpr u32 kFieldIsSaveLoading = 0xF5DEEF0Au; // System_IsSaveLoading
constexpr u32 kFieldFromGameOver = 0x53F4FC89u;  // Sequence_ToTitleFromGameOver

constexpr std::string_view kCarrierEvent = "DefaultParentEvent";
constexpr std::string_view kCarrierAnyway = "DefaultBootEvent";
constexpr u32 kWriteFrames = 2;
constexpr u32 kEndAgainFrames = 20;
constexpr u32 kRequestAgainFrames = 30;
constexpr u32 kBDownFrames = 3;
constexpr u32 kLinkGoneFrames = 10;
constexpr u32 kReservedWaitFrames = 10 * kGameFps;
constexpr u32 kGiveUpFrames = 60 * kGameFps;

constinit TitleFeature g_title{};

void act_title(void*) noexcept {
  g_title.start();
  app::menu_system().set_open(false);
}

bool gd_flag(u32 hash) noexcept {
  auto gd = game::active_gamedata();
  return gd.has_value() && gd->get_bool(hash).value_or(false);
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

void TitleFeature::stop(bool ok, std::string_view reason) noexcept {
  going_ = false;
  set_event_result("");
  if (!ok && set_game_over_) {
    if (auto gd = game::active_gamedata(); gd.has_value())
      (void)gd->set_bool(kFieldFromGameOver, false);
  }
  set_game_over_ = false;
  platform::log_printf("title: %.*s (%u frames, %u requests)", static_cast<int>(reason.size()),
                       reason.data(), static_cast<unsigned>(frames_),
                       static_cast<unsigned>(requests_));
  if (!ok)
    render::post_notice(reason);
}

void TitleFeature::start() noexcept {
  const auto env = game::active_env();
  if (!env.valid() || !env.build->gd_set_string16 || !env.build->event_req_submit) {
    render::post_notice("return to title screen: not known for this game version");
    return;
  }
  if (going_) {
    render::post_notice("already on the way to the title screen");
    return;
  }
  auto gd = game::active_gamedata();
  if (!gd.has_value() || !gd->manager()) {
    render::post_notice("can't return to title screen: game data not found");
    return;
  }
  if (!game::link_actor() && !gd_flag(kFieldIsLoadingBanc) && !warp_feature().pending() &&
      !memfile_feature().busy()) {
    render::post_notice("already at the title screen");
    return;
  }
  going_ = true;
  frames_ = 0;
  event_frames_ = 0;
  menu_frames_ = 0;
  gone_frames_ = 0;
  requests_ = 0;
  idle_frames_ = kRequestAgainFrames;  // request immediately
  ended_one_ = false;
  loaded_ = false;
  reserved_frames_ = 0;
  set_game_over_ = false;
  if (freecam_feature().enabled)
    freecam_feature().set_enabled(false);
  if (warp_feature().pending())
    warp_feature().cancel();
  platform::log_raw("title: going");
}

void TitleFeature::on_input(platform::InputArbitrator& arb) noexcept {
  if (!going_)
    return;
  auto gd = game::active_gamedata();
  const bool in_menu = gd.has_value() && (gd->game_menu_screen() || gd->game_paused());
  if (in_menu && (menu_frames_ % (2u * kBDownFrames)) < kBDownFrames)
    arb.title_buttons |= app::btn::B;
}

void TitleFeature::on_frame(bool menu_open) noexcept {
  if (!menu_open && !going_ && app::binds().triggered(app::Command::Title))
    start();
  if (!going_)
    return;

  if (++frames_ > kGiveUpFrames) {
    stop(false, "can't return to title screen: the game didn't leave play within a minute");
    return;
  }

  auto gd = game::active_gamedata();
  bool loading = gd_flag(kFieldIsLoadingBanc) || gd_flag(kFieldIsSaveLoading) ||
                 warp_feature().pending() || memfile_feature().busy();
  if (gd_flag(kFieldIsLoadingBanc))
    loaded_ = true;

  if (!loading && !loaded_ && gd.has_value() && reserved_frames_ < kReservedWaitFrames) {
    if (auto next = gd->get_str(game::field::kReservedNextMap); next.has_value() && !next->empty()) {
      ++reserved_frames_;
      loading = true;
    }
  }

  if (!game::link_actor() && !loading) {
    if (++gone_frames_ >= kLinkGoneFrames)
      stop(true, ended_one_ ? "at the title screen" : "Link is gone: at the title screen");
    return;
  }
  gone_frames_ = 0;

  if (loading) {
    event_frames_ = 0;
    idle_frames_ = 0;
    return;
  }

  bool busy = false;
  if (gd.has_value() && (gd->game_menu_screen() || gd->game_paused())) {
    busy = true;
    ++menu_frames_;
  } else {
    menu_frames_ = 0;
  }

  if (game::event_running()) {
    busy = true;
    if (event_frames_ == 0) {
      const auto flow = eventskip_feature().flow_name();
      if (!flow.empty()) {
        platform::log_printf("title: event %s running", flow.c_str());
        if (flow.view().find("GameOver") != std::string_view::npos && gd.has_value())
          set_game_over_ = gd->set_bool(kFieldFromGameOver, true) || set_game_over_;
      }
    }
    set_event_result("Title");
    if (event_frames_ >= kWriteFrames &&
        ((event_frames_ - kWriteFrames) % kEndAgainFrames) == 0) {
      if (eventskip_feature().end_now())
        ended_one_ = true;
    }
    ++event_frames_;
  } else {
    event_frames_ = 0;
  }

  if (busy) {
    idle_frames_ = 0;
    return;
  }

  if (++idle_frames_ >= kRequestAgainFrames) {
    idle_frames_ = 0;
    const std::string_view carrier = (requests_ % 2u == 0u) ? kCarrierEvent : kCarrierAnyway;
    const bool taken = game::request_event(carrier);
    ++requests_;
    platform::log_printf("title: requested %.*s: %s", static_cast<int>(carrier.size()),
                         carrier.data(), taken ? "taken" : "refused");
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
