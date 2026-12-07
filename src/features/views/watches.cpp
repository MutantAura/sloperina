#include "features/views/watches.hpp"

#include <array>

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "platform/libc_imports.hpp"
#include "render/cpu_ui.hpp"

namespace gz::features {

namespace {
constinit WatchesFeature g_watches{};
void mark_dirty(void*) noexcept { app::core_settings().dirty = true; }
}  // namespace

WatchesFeature& watches_feature() noexcept { return g_watches; }

void WatchesFeature::on_frame(bool /*menu_open*/) noexcept {
  if (!show_hud)
    return;

  game_frame_ = game::frame_counter();

  if (auto gd = game::active_gamedata(); gd.has_value()) {
    if (auto map = gd->get_str(game::field::kCurrentMap); map.has_value() && !map->empty())
      map_name_ = *map;
  }

  if (auto p = game::link_drawn_pos(); p.has_value()) {
    pos_ = *p;
    has_pos_ = true;
  } else {
    has_pos_ = false;
  }

  if (auto hp = game::link_health(); hp.has_value() && hp->cur && hp->max) {
    hp_cur_ = *hp->cur;
    hp_max_ = *hp->max;
    has_hp_ = true;
  } else {
    has_hp_ = false;
  }
}

void WatchesFeature::on_hud(render::TextPanel& hud) noexcept {
  if (!show_hud)
    return;
  hud.clear(0x10141Cu);
  hud.visible = true;
  hud.x = 24;
  hud.y = 540;
  hud.scale = 2;

  std::array<char, 80> line{};
  snprintf(line.data(), line.size(), "map: %s", map_name_.c_str());
  hud.put_text(0, 0, line.data(), 0x7DD3FCu);

  if (has_pos_) {
    snprintf(line.data(), line.size(), "pos: %.1f %.1f %.1f", pos_.x, pos_.y, pos_.z);
    hud.put_text(0, 1, line.data(), 0xE2E8F0u);
  }
  if (has_hp_) {
    snprintf(line.data(), line.size(), "hp: %d/%d  f:%u", hp_cur_, hp_max_, game_frame_);
    hud.put_text(0, 2, line.data(), 0x4ADE80u);
  } else {
    snprintf(line.data(), line.size(), "f: %u", game_frame_);
    hud.put_text(0, 2, line.data(), 0x94A3B8u);
  }
}

void WatchesFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("watches", [&](app::MenuBuilder& sub) {
    sub.toggle("show hud", show_hud, mark_dirty);
  });
}

void WatchesFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit_bool("watches_hud", show_hud);
}

bool WatchesFeature::on_remote(std::string_view cmd, std::string_view args,
                               FixedString<512>& out) noexcept {
  if (!iequals(cmd, "watch"))
    return false;
  if (iequals(args, "on"))
    show_hud = true;
  else if (iequals(args, "off"))
    show_hud = false;

  std::array<char, 128> line{};
  snprintf(line.data(), line.size(), "map=%s hp=%d/%d pos=%.1f,%.1f,%.1f f=%u\n",
           map_name_.c_str(), hp_cur_, hp_max_, pos_.x, pos_.y, pos_.z, game_frame_);
  out.append(line.data());
  return true;
}

}  // namespace gz::features
