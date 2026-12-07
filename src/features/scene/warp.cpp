#include "features/scene/warp.hpp"

#include <array>

#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "core/string.hpp"
#include "game/events.hpp"
#include "game/gamedata.hpp"

namespace gz::features {

namespace {

constexpr std::string_view kStandardArrival = "Dm_SY_BancChangeArrive";
constexpr std::string_view kNoStarterArrival = "OcarinaWarp_Arrive";
constexpr u32 kRequestTimeoutFrames = 3 * kGameFps;
constexpr u32 kArmedTimeoutFrames = 300 * kGameFps;

constexpr std::array<WarpTarget, 8> kQuickWarps = {{
    {"kokiri forest", "KokiriForest", "StartPos_FromLinkHouse", true},
    {"hyrule field", "HyruleField", "StartPos_FromKokiriForest", true},
    {"market (child)", "Market_Child", "StartPos_FromHyruleField", true},
    {"temple of time", "TempleOfTime", "StartPos_FromMarket", true},
    {"kakariko village", "KakarikoVillage", "StartPos_FromHyruleField", true},
    {"lake hylia", "LakeHylia", "StartPos_FromHyruleField", true},
    {"lost woods", "LostWoods", "StartPos_FromKokiriForest", true},
    {"deku tree", "DekuTree", "StartPos_FromKokiriForest", true},
}};

constinit WarpFeature g_warp{};

void warp_action(void* ctx) noexcept {
  const auto* target = static_cast<const WarpTarget*>(ctx);
  if (!target)
    return;
  g_warp.start_warp(target->map, target->spawn, target->has_starter);
  app::menu_system().set_open(false);
}

void cancel_action(void*) noexcept { g_warp.cancel(); }

}  // namespace

WarpFeature& warp_feature() noexcept { return g_warp; }

void WarpFeature::start_warp(std::string_view map, std::string_view spawn,
                             bool has_starter) noexcept {
  const std::string_view arrival = has_starter ? kStandardArrival : kNoStarterArrival;
  if (game::request_banc_change(map, spawn, arrival)) {
    Requested r{};
    r.map.assign(map);
    r.spawn.assign(spawn);
    r.has_starter = has_starter;
    r.timeout.start(kRequestTimeoutFrames);
    state_ = r;
  } else {
    // Fallback: arm exit override.
    if (auto gd = game::active_gamedata(); gd.has_value())
      (void)gd->set_str(game::field::kReservedNextMap, "");
    ArmedFallback a{};
    a.map.assign(map);
    a.spawn.assign(spawn);
    a.has_starter = has_starter;
    a.timeout.start(kArmedTimeoutFrames);
    state_ = a;
  }
}

void WarpFeature::cancel() noexcept { state_ = Idle{}; }

void WarpFeature::on_frame(bool /*menu_open*/) noexcept {
  auto gd = game::active_gamedata();
  if (!gd.has_value())
    return;

  std::visit(
      Overloaded{
          [](Idle&) {},
          [&](Requested& req) {
            auto reserved = gd->get_str(game::field::kReservedNextMap);
            if (reserved.has_value() && *reserved == req.map.view()) {
              if (!req.has_starter) {
                (void)gd->set_str(game::field::kReservedStarter, "");
                (void)gd->set_str(game::field::kReservedEvent, kNoStarterArrival);
              }
              state_ = Idle{};
              return;
            }
            if (req.timeout.tick()) {
              // Fall back to armed exit override if event didn't reserve in time.
              (void)gd->set_str(game::field::kReservedNextMap, "");
              ArmedFallback a{};
              a.map = req.map;
              a.spawn = req.spawn;
              a.has_starter = req.has_starter;
              a.timeout.start(kArmedTimeoutFrames);
              state_ = a;
            }
          },
          [&](ArmedFallback& armed) {
            auto reserved = gd->get_str(game::field::kReservedNextMap);
            if (reserved.has_value() && !reserved->empty()) {
              (void)gd->set_str(game::field::kReservedNextMap, armed.map.view());
              (void)gd->set_str(game::field::kReservedSpawn, armed.spawn.view());
              if (!armed.has_starter) {
                (void)gd->set_str(game::field::kReservedStarter, "");
                (void)gd->set_str(game::field::kReservedEvent, kNoStarterArrival);
              }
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
    for (const auto& w : kQuickWarps)
      sub.action(w.label, warp_action, const_cast<WarpTarget*>(&w));
    sub.action("cancel warp", cancel_action);
  });
}

void WarpFeature::on_settings(app::SettingsVisitor& /*v*/) noexcept {}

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
  const std::string_view map = args.substr(0, sp);
  const std::string_view spawn = trim_ascii(args.substr(sp + 1));
  start_warp(map, spawn, true);
  out.append("warp ");
  out.append(map);
  out.append(" ");
  out.append(spawn);
  out.append("\n");
  return true;
}

}  // namespace gz::features
