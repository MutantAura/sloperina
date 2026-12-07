#include "features/scene/warp.hpp"

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "core/string.hpp"
#include "features/link/age.hpp"
#include "game/events.hpp"
#include "game/gamedata.hpp"
#include "game/generated/data.h"

namespace gz::features {

namespace {

constexpr std::string_view kStandardArrival = "Dm_SY_BancChangeArrive";
constexpr std::string_view kNoStarterArrival = "OcarinaWarp_Arrive";
constexpr u32 kRequestTimeoutFrames = 3 * kGameFps;
constexpr u32 kArmedTimeoutFrames = 300 * kGameFps;

constinit WarpFeature g_warp{};

bool is_dungeon_map(std::string_view map_name) noexcept {
  for (int i = 0; i < data_n_warp_maps; ++i) {
    if (data_warp_maps[i].dungeon && map_name == data_warp_maps[i].name)
      return true;
  }
  return false;
}

void trigger_spawn_warp(int map_idx, int spawn_idx) noexcept {
  if (map_idx < 0 || map_idx >= data_n_warp_maps || spawn_idx < 0 || spawn_idx >= data_n_spawns)
    return;
  const auto& m = data_warp_maps[map_idx];
  const auto& s = data_spawns[spawn_idx];
  age_feature().prepare_warp();
  g_warp.start_warp(m.name, s.pos, s.starter != 0,
                    s.event ? std::string_view(s.event) : std::string_view{}, false);
  app::menu_system().set_open(false);
}

}  // namespace

WarpFeature& warp_feature() noexcept { return g_warp; }

bool WarpFeature::event_running() const noexcept { return game::event_running(); }

bool WarpFeature::request_event(std::string_view event_name) noexcept {
  return game::request_event(event_name);
}

bool WarpFeature::request_event_from(std::string_view event_name, const Mat34& starter_mtx,
                                     uptr actor) noexcept {
  return game::request_event_from(event_name, starter_mtx, actor);
}

std::string_view WarpFeature::state_text() const noexcept {
  if (std::holds_alternative<Requested>(state_))
    return "warping...";
  if (std::holds_alternative<ArmedFallback>(state_))
    return "armed (take an exit)";
  if (last_abandoned_)
    return "cancelled";
  return "idle";
}

void WarpFeature::start_warp(std::string_view map, std::string_view spawn, bool has_starter,
                             std::string_view custom_event, bool silent) noexcept {
  last_map_.assign(map);
  last_spawn_.assign(spawn);
  last_requested_ = false;
  last_abandoned_ = false;

  std::string_view arrival = kStandardArrival;
  if (!has_starter)
    arrival = kNoStarterArrival;
  else if (arrival_cutscenes && !custom_event.empty())
    arrival = custom_event;

  if (game::request_banc_change(map, spawn, arrival)) {
    Requested r{};
    r.map.assign(map);
    r.spawn.assign(spawn);
    r.has_starter = has_starter;
    r.silent = silent;
    r.timeout.start(kRequestTimeoutFrames);
    state_ = r;
  } else {
    if (auto gd = game::active_gamedata(); gd.has_value())
      (void)gd->set_str(game::field::kReservedNextMap, "");
    ArmedFallback a{};
    a.map.assign(map);
    a.spawn.assign(spawn);
    a.has_starter = has_starter;
    a.silent = silent;
    a.timeout.start(kArmedTimeoutFrames);
    state_ = a;
  }
}

void WarpFeature::cancel() noexcept {
  if (pending())
    last_abandoned_ = true;
  state_ = Idle{};
}

void WarpFeature::on_frame(bool /*menu_open*/) noexcept {
  auto gd = game::active_gamedata();
  if (!gd.has_value())
    return;

  auto fix_reservation = [&](bool has_starter, bool silent) {
    if (silent) {
      (void)gd->set_str(game::field::kReservedStarter, "");
      (void)gd->set_str(game::field::kReservedEvent, "");
      return;
    }
    if (!has_starter) {
      (void)gd->set_str(game::field::kReservedStarter, "");
      (void)gd->set_str(game::field::kReservedEvent, kNoStarterArrival);
    }
  };

  std::visit(
      Overloaded{
          [](Idle&) {},
          [&](Requested& req) {
            auto reserved = gd->get_str(game::field::kReservedNextMap);
            if (reserved.has_value() && *reserved == req.map.view()) {
              fix_reservation(req.has_starter, req.silent);
              last_requested_ = true;
              state_ = Idle{};
              return;
            }
            if (req.timeout.tick()) {
              (void)gd->set_str(game::field::kReservedNextMap, "");
              ArmedFallback a{};
              a.map = req.map;
              a.spawn = req.spawn;
              a.has_starter = req.has_starter;
              a.silent = req.silent;
              a.timeout.start(kArmedTimeoutFrames);
              state_ = a;
            }
          },
          [&](ArmedFallback& armed) {
            auto reserved = gd->get_str(game::field::kReservedNextMap);
            if (reserved.has_value() && !reserved->empty()) {
              // Skip dungeon entrance transitions (swapping under door transition black-screens).
              if (is_dungeon_map(reserved->view()))
                return;
              (void)gd->set_str(game::field::kReservedNextMap, armed.map.view());
              (void)gd->set_str(game::field::kReservedSpawn, armed.spawn.view());
              fix_reservation(armed.has_starter, armed.silent);
              last_requested_ = true;
              state_ = Idle{};
              return;
            }
            if (armed.timeout.tick()) {
              last_abandoned_ = true;
              state_ = Idle{};
            }
          },
      },
      state_);
}

void WarpFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("warps", [&](app::MenuBuilder& sub) {
    sub.dynamic_value("status", [](void*, StringSink& out) noexcept {
      out.append(g_warp.state_text());
    });
    for (int cat = 0; cat < WC_COUNT; ++cat) {
      sub.submenu(data_warp_categories[cat], [&](app::MenuBuilder& cat_menu) {
        for (int m = 0; m < data_n_warp_maps; ++m) {
          if (data_warp_maps[m].category != cat)
            continue;
          const auto& wm = data_warp_maps[m];
          if (wm.n == 1) {
            const int si = wm.first;
            cat_menu.action(wm.label, [m, si]() noexcept { trigger_spawn_warp(m, si); });
          } else {
            cat_menu.submenu(wm.label, [&](app::MenuBuilder& sp_menu) {
              for (int k = 0; k < wm.n; ++k) {
                const int si = wm.first + k;
                sp_menu.action(data_spawns[si].label,
                               [m, si]() noexcept { trigger_spawn_warp(m, si); });
              }
            });
          }
        }
      });
    }
    sub.setting_toggle("arrival cutscenes", arrival_cutscenes)
        .action("cancel warp", []() noexcept { g_warp.cancel(); });
  });
}

void WarpFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit("warp_arrival_cutscenes", arrival_cutscenes);
}

bool WarpFeature::on_remote(std::string_view cmd, std::string_view args,
                            StringSink& out) noexcept {
  if (!iequals(cmd, "warp"))
    return false;
  if (iequals(args, "cancel")) {
    cancel();
    out.append("warp cancelled\n");
    return true;
  }
  if (iequals(args, "status")) {
    out.append(state_text());
    out.append("\n");
    return true;
  }
  const usize sp = args.find(' ');
  if (sp == std::string_view::npos) {
    out.append("err: warp <map> <spawn>\n");
    return true;
  }
  const std::string_view map = sv_slice(args, 0, sp);
  const std::string_view spawn = trim_ascii(sv_slice(args, sp + 1));
  age_feature().prepare_warp();
  start_warp(map, spawn, true, {}, false);
  out.append("warp ");
  out.append(map);
  out.append(" ");
  out.append(spawn);
  out.append("\n");
  return true;
}

}  // namespace gz::features
