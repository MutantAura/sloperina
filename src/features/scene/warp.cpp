#include "features/scene/warp.hpp"

#include <array>

#include "app/remote_args.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "core/string.hpp"
#include "features/link/age.hpp"
#include "game/data_lookup.hpp"
#include "game/events.hpp"
#include "game/gamedata.hpp"
#include "game/generated/data.h"
#include "game/link.hpp"
#include "platform/log.hpp"
#include "render/ui_frame.hpp"

namespace gz::features {

namespace {

constexpr std::string_view kStandardArrival = "Dm_SY_BancChangeArrive";
constexpr std::string_view kNoStarterArrival = "OcarinaWarp_Arrive";
constexpr u32 kWarpTimeoutFrames = 300 * kGameFps;    // how long an armed fallback waits for an exit
constexpr u32 kRequestTimeoutFrames = 3 * kGameFps;   // the event reserves the map within this

bool is_dungeon_map(std::string_view map_name) noexcept {
  const warp_map_t* m = game::data::find_warp_map(map_name);
  return m && m->dungeon;
}

void trigger_spawn_warp(int map_idx, int spawn_idx) noexcept {
  if (map_idx < 0 || map_idx >= data_n_warp_maps || spawn_idx < 0 || spawn_idx >= data_n_spawns)
    return;
  const auto& m = data_warp_maps[map_idx];
  const auto& s = data_spawns[spawn_idx];
  render::post_noticef("warp to %s", static_cast<const char*>(m.label));
  age_feature().prepare_warp();
  (void)g_warp.start_warp(m.name, s.pos, s.starter != 0,
                          s.event ? std::string_view(s.event) : std::string_view{}, false);
  app::menu_system().set_open(false);
}

}  // namespace

constinit WarpFeature g_warp{};

bool WarpFeature::event_running() const noexcept { return game::event_running(); }

void WarpFeature::format_state(StringSink& out) const noexcept {
  static constexpr std::array<std::string_view, 7> kNames{
      "none", "armed", "done", "skipped (dungeon door)", "cancelled", "timed out", "starting"};
  if (state_ == State::None) {
    out.cat("none");
    return;
  }
  out.cat(kNames[static_cast<usize>(state_)], ": ");
  const warp_map_t* m = game::data::find_warp_map(target_.map.view());
  out.cat(m ? std::string_view(m->label) : target_.map.view());
}

bool WarpFeature::deadline_passed() const noexcept {
  return static_cast<i32>(game::frame_counter() - deadline_frame_) > 0;
}

std::string_view WarpFeature::arrival_event(const Target& t) const noexcept {
  if (!t.starter)
    return kNoStarterArrival;
  return arrival_cutscenes && !t.event.empty() ? t.event.view() : kStandardArrival;
}

// After the game has reserved our map: what the event's own reservation got wrong for spawns
// without a starter (Dm_SY_BancChangeGo always names the spawn as the starter), or a silent
// arrival (no arrival event or camera).
void WarpFeature::fix_reservation() noexcept {
  if (!silent_arrival_ && target_.starter)
    return;
  (void)game::gd_set_str(game::field::kReservedStarter.hash, "");
  (void)game::gd_set_str(game::field::kReservedEvent.hash,
                         silent_arrival_ ? std::string_view{} : kNoStarterArrival);
}

// Fallback: clear the reserved map and wait for an exit to fill it in.
void WarpFeature::arm_exit_swap(const Target& t) noexcept {
  if (!game::gd_set_str(game::field::kReservedNextMap.hash, "")) {
    render::post_notice("can't warp: game data not found");
    return;
  }
  target_ = t;
  state_ = State::Armed;
  deadline_frame_ = game::frame_counter() + kWarpTimeoutFrames;
  platform::log_printf("warp armed: %s / %s", t.map.c_str(), t.spawn.c_str());
  render::post_notice("warp ready: walk through any exit or loading zone");
}

bool WarpFeature::start_warp(std::string_view map, std::string_view spawn, bool has_starter,
                             std::string_view custom_event, bool silent) noexcept {
  Target t{};
  t.map.assign(map);
  t.spawn.assign(spawn);
  const warp_map_t* wm = game::data::find_warp_map(map);
  if (const spawn_t* listed = wm ? game::data::find_spawn(*wm, spawn) : nullptr) {
    t.starter = listed->starter != 0;
    t.event.assign(listed->event ? std::string_view(listed->event) : kStandardArrival);
  } else {
    t.starter = has_starter;
    t.event.assign(custom_event.empty() ? kStandardArrival : custom_event);
  }
  if (state_ == State::Armed)
    state_ = State::Cancelled;
  silent_arrival_ = silent;
  if (game::request_banc_change(map, spawn, arrival_event(t))) {
    (void)game::gd_set_str(game::field::kReservedNextMap.hash, "");
    target_ = t;
    state_ = State::Requested;
    deadline_frame_ = game::frame_counter() + kRequestTimeoutFrames;
    platform::log_printf("warp: requested Dm_SY_BancChangeGo to %s / %s%s", t.map.c_str(),
                         t.spawn.c_str(), silent ? " (silent)" : "");
    return true;
  }
  if (silent) {
    silent_arrival_ = false;
    return false;
  }
  platform::log_printf("warp: the game refused the event request; falling back to the next exit");
  arm_exit_swap(t);
  return state_ == State::Armed;
}

void WarpFeature::cancel() noexcept {
  if (state_ == State::Armed || state_ == State::Requested) {
    state_ = State::Cancelled;
    silent_arrival_ = false;
    render::post_notice("warp cancelled");
  } else {
    render::post_notice("no warp armed");
  }
}

// Instant warp: wait for the event's EventReserveBancChange to write our map into
// Sequence_ReservedNextBanc.
void WarpFeature::wait_for_reservation() noexcept {
  const auto next = game::gd_get<FixedString<64>>(game::field::kReservedNextMap.hash);
  if (next && next->view() == target_.map.view()) {
    fix_reservation();
    state_ = State::Done;
    platform::log_printf("warp: the game reserved %s%s", next->c_str(),
                         silent_arrival_     ? " (silent arrival)"
                         : target_.starter ? ""
                                           : " (no starter: warp-song arrival)");
    silent_arrival_ = false;
  } else if (deadline_passed()) {
    if (silent_arrival_) {
      silent_arrival_ = false;
      state_ = State::TimedOut;
      platform::log_printf("warp: silent reservation timed out");
    } else {
      platform::log_printf("warp: the event didn't start; falling back to the next exit");
      const Target t = target_;
      arm_exit_swap(t);
      if (state_ == State::Requested) {  // not armed (no game data): given up, once
        state_ = State::TimedOut;
        platform::log_printf("warp: timed out");
      }
    }
  }
}

// Fallback: once Link takes an exit (the game fills the next map in), put our destination there.
// Exits into a dungeon are left alone: swapping the map under their door transition left the
// screen black for good.
void WarpFeature::swap_exit_destination() noexcept {
  if (deadline_passed()) {
    state_ = State::TimedOut;
    render::post_notice("warp timed out");
    return;
  }
  const auto next = game::gd_get<FixedString<64>>(game::field::kReservedNextMap.hash);
  if (!next || next->empty())
    return;
  if (is_dungeon_map(next->view())) {
    state_ = State::Skipped;
    platform::log_printf("warp skipped: the exit leads into %s", next->c_str());
    render::post_notice("warp skipped: that exit is a dungeon door; warp again from there");
    return;
  }
  const FixedString<64> was = *next;
  (void)game::gd_set_str(game::field::kReservedNextMap.hash, target_.map.view());
  (void)game::gd_set_str(game::field::kReservedSpawn.hash, target_.spawn.view());
  (void)game::gd_set_str(game::field::kReservedStarter.hash,
                         target_.starter ? target_.spawn.view() : std::string_view{});
  (void)game::gd_set_str(game::field::kReservedEvent.hash, arrival_event(target_));
  state_ = State::Done;
  platform::log_printf("warp: %s replaced by %s / %s", was.c_str(), target_.map.c_str(),
                       target_.spawn.c_str());
}

void WarpFeature::on_frame(bool /*menu_open*/) noexcept {
  if (state_ == State::Requested)
    wait_for_reservation();
  else if (state_ == State::Armed)
    swap_exit_destination();
}

void WarpFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("warps", [&](app::MenuBuilder& sub) {
    sub.submenu("places", [&](app::MenuBuilder& places) {
      for (int cat = 0; cat < WC_COUNT; ++cat) {
        bool has_maps = false;
        for (int m = 0; m < data_n_warp_maps && !has_maps; ++m)
          has_maps = data_warp_maps[m].category == cat;
        if (!has_maps)
          continue;
        places.submenu(data_warp_categories[cat], [&](app::MenuBuilder& cat_menu) {
          for (int m = 0; m < data_n_warp_maps; ++m) {
            if (data_warp_maps[m].category != cat)
              continue;
            const auto& wm = data_warp_maps[m];
            cat_menu.submenu(wm.label, [&](app::MenuBuilder& sp_menu) {
              for (int k = 0; k < wm.n; ++k) {
                const int si = wm.first + k;
                sp_menu.action(data_spawns[si].label,
                               [m, si]() noexcept { trigger_spawn_warp(m, si); });
              }
            });
          }
        });
      }
    });
  });
}

void WarpFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit("arrival_cutscenes", arrival_cutscenes);
}

bool WarpFeature::remote_warp(std::string_view args, StringSink& out) noexcept {
  if (iequals(args, "cancel")) {
    cancel();
    out.cat("warp cancelled\n");
    return true;
  }
  if (iequals(args, "status")) {
    format_state(out);
    out.cat("\n");
    return true;
  }
  const usize sp = args.find(' ');
  if (sp == std::string_view::npos) {
    out.cat("err: warp <map> <spawn>\n");
    return true;
  }
  const std::string_view map = sv_slice(args, 0, sp);
  const std::string_view spawn = trim_ascii(sv_slice(args, sp + 1));
  if (!game::data::find_warp_map(map))
    return app::reply_printf(out, false, "warp: %.*s isn't a map of the warp list", app::pf_len(map), map.data());
  age_feature().prepare_warp();
  if (!start_warp(map, spawn, true, {}, false))
    return app::reply_err(out, "warp ", map, " ", spawn, ": not started (game data not found)");
  // The game refused the warp's event: it waits for an exit instead.
  out.cat("warp ", map, " ", spawn, requested() ? "\n" : " armed: the next exit Link takes leads there\n");
  return true;
}

}  // namespace gz::features
