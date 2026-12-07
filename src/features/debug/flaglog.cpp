#include "features/debug/flaglog.hpp"

#include <cstdio>

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "game/gamedata.hpp"
#include "platform/fs.hpp"
#include "platform/log.hpp"
#include "platform/time.hpp"

extern "C" {
#include "game/generated/flagnames.h"
}

namespace gz::features {

namespace {

constinit FlagLogFeature g_flaglog{};
constexpr std::string_view kFlagLogDir = "ootgz:/sloperinaGZ/flaglog";

}  // namespace

FlagLogFeature& flaglog_feature() noexcept { return g_flaglog; }

void FlagLogFeature::diff_and_log(std::string_view source) noexcept {
  if (!enabled && !log_player_status && !log_story)
    return;
  auto gd = game::active_gamedata();
  if (!gd.has_value())
    return;

  if (auto m = gd->get_str(game::field::kCurrentMap); m.has_value())
    last_map_ = *m;

  const usize limit = static_cast<usize>(flagnames_count) < last_vals_.size()
                          ? static_cast<usize>(flagnames_count)
                          : last_vals_.size();
  for (usize i = 0; i < limit; ++i) {
    u32 cur = 0;
    if (auto b = gd->get_bool(flagnames[i].hash); b.has_value())
      cur = *b ? 1u : 0u;
    else if (auto v = gd->get_int(flagnames[i].hash); v.has_value())
      cur = static_cast<u32>(*v);
    else
      continue;

    if (primed_ && cur != last_vals_[i]) {
      platform::log_printf("flaglog[%.*s]: %s %u -> %u (%s)", static_cast<int>(source.size()),
                           source.data(), flagnames[i].name, last_vals_[i], cur,
                           last_map_.c_str());
    }
    last_vals_[i] = cur;
  }
  primed_ = true;
}

void FlagLogFeature::on_frame(bool /*menu_open*/) noexcept { diff_and_log("game"); }

void FlagLogFeature::on_frame_end() noexcept { diff_and_log("sloperinaGZ"); }

void FlagLogFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("debug", [this](app::MenuBuilder& d) {
    d.submenu("flag logging", [this](app::MenuBuilder& m) {
      m.toggle("record flag changes", enabled)
          .hint("log GameData flag changes to the SD card")
          .toggle("record player status", log_player_status)
          .hint("log player status changes")
          .toggle("record story events", log_story)
          .hint("log story event flag changes");
    });
  });
}

void FlagLogFeature::on_settings(app::SettingsVisitor& s) noexcept {
  s.visit("flag_log", enabled);
  s.visit("flag_log_player_status", log_player_status);
  s.visit("flag_log_story", log_story);
}

bool FlagLogFeature::on_remote(std::string_view cmd, std::string_view args,
                               StringSink& out) noexcept {
  if (cmd != "flaglog")
    return false;
  if (args == "on" || args == "1")
    enabled = true;
  else if (args == "off" || args == "0")
    enabled = false;
  else if (args.empty())
    enabled = !enabled;
  out.append(enabled ? "flaglog=on" : "flaglog=off");
  return true;
}

}  // namespace gz::features
