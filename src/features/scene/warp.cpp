#include "features/scene/warp.hpp"

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "core/string.hpp"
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

void mark_dirty(void*) noexcept { app::core_settings().dirty = true; }
void cancel_action(void*) noexcept { g_warp.cancel(); }

bool is_dungeon_map(std::string_view map_name) noexcept {
  for (int i = 0; i < data_n_warp_maps; ++i) {
    if (data_warp_maps[i].dungeon && map_name == data_warp_maps[i].name)
      return true;
  }
  return false;
}

// Encodes (map_idx, spawn_idx) inside a uintptr_t context for zero-allocation MenuBuilder actions.
// TODO(PORT_TODO PT-12): Replace void* index bit-packing & cancel_action/mark_dirty trampolines
// with MenuBuilder SmallAction<16> lambdas (e.g. [m, si] { g_warp.start_warp(...); }).
void spawn_action(void* ctx) noexcept {
  const uptr packed = reinterpret_cast<uptr>(ctx);
  const int map_idx = static_cast<int>(packed >> 16);
  const int spawn_idx = static_cast<int>(packed & 0xFFFFu);
  if (map_idx < 0 || map_idx >= data_n_warp_maps || spawn_idx < 0 || spawn_idx >= data_n_spawns)
    return;
  const auto& m = data_warp_maps[map_idx];
  const auto& s = data_spawns[spawn_idx];
  g_warp.start_warp(m.name, s.pos, s.starter != 0, s.event ? std::string_view(s.event) : std::string_view{}, false);
  app::menu_system().set_open(false);
}

}  // namespace

WarpFeature& warp_feature() noexcept { return g_warp; }

void WarpFeature::start_warp(std::string_view map, std::string_view spawn, bool has_starter,
                             std::string_view custom_event, bool silent) noexcept {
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

void WarpFeature::cancel() noexcept { state_ = Idle{}; }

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
              state_ = Idle{};
              return;
            }
            if (armed.timeout.tick())
              state_ = Idle{};
          },
      },
      state_);
}

void WarpFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("warps", [&](app::MenuBuilder& sub) {
    for (int cat = 0; cat < WC_COUNT; ++cat) {
      sub.submenu(data_warp_categories[cat], [&](app::MenuBuilder& cat_menu) {
        for (int m = 0; m < data_n_warp_maps; ++m) {
          if (data_warp_maps[m].category != cat)
            continue;
          const auto& wm = data_warp_maps[m];
          if (wm.n == 1) {
            const uptr packed = (static_cast<uptr>(m) << 16) | static_cast<uptr>(wm.first);
            cat_menu.action(wm.label, spawn_action, reinterpret_cast<void*>(packed));
          } else {
            cat_menu.submenu(wm.label, [&](app::MenuBuilder& sp_menu) {
              for (int k = 0; k < wm.n; ++k) {
                const int si = wm.first + k;
                const uptr packed = (static_cast<uptr>(m) << 16) | static_cast<uptr>(si);
                sp_menu.action(data_spawns[si].label, spawn_action, reinterpret_cast<void*>(packed));
              }
            });
          }
        }
      });
    }
    sub.toggle("arrival cutscenes", arrival_cutscenes, mark_dirty)
        .action("cancel warp", cancel_action);
  });
}

void WarpFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit_bool("warp_arrival_cutscenes", arrival_cutscenes);
}

bool WarpFeature::on_remote(std::string_view cmd, std::string_view args,
                            FixedString<512>& out) noexcept {
  if (!iequals(cmd, "warp"))
    return false;
  if (iequals(args, "cancel")) {
    cancel();
    out.append("warp cancelled\n");
    return true;
  }
  const usize sp = args.find(' ');
  if (sp == std::string_view::npos) {
    out.append("err: warp <map> <spawn>\n");
    return true;
  }
  // TODO(PORT_TODO PT-02): Replace .substr() with non-throwing sv_slice.
  const std::string_view map = args.substr(0, sp);
  const std::string_view spawn = trim_ascii(args.substr(sp + 1));
  start_warp(map, spawn, true, {}, false);
  out.append("warp ");
  out.append(map);
  out.append(" ");
  out.append(spawn);
  out.append("\n");
  return true;
}

}  // namespace gz::features
