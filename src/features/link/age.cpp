#include "features/link/age.hpp"

#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "core/string.hpp"
#include "features/scene/warp.hpp"
#include "game/gamedata.hpp"

namespace gz::features {

namespace {
constinit AgeFeature g_age{};
void act_child(void*) noexcept { g_age.set_child(true); g_age.reload_scene(); }
void act_adult(void*) noexcept { g_age.set_child(false); g_age.reload_scene(); }
void act_reload(void*) noexcept { g_age.reload_scene(); }
}  // namespace

AgeFeature& age_feature() noexcept { return g_age; }

void AgeFeature::set_child(bool child) noexcept {
  if (auto gd = game::active_gamedata(); gd.has_value())
    (void)gd->set_bool(game::field::kIsChildhood, child);
}

void AgeFeature::reload_scene() noexcept {
  auto gd = game::active_gamedata();
  if (!gd.has_value())
    return;
  auto map = gd->get_str(game::field::kCurrentMap);
  if (!map.has_value() || map->empty())
    return;
  warp_feature().start_warp(map->view(), "StartPos_Default", false);
  app::menu_system().set_open(false);
}

void AgeFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("link", [](app::MenuBuilder& link) {
    link.submenu("age & reload", [](app::MenuBuilder& sub) {
      sub.action("child + reload", act_child)
          .action("adult + reload", act_adult)
          .action("reload current map", act_reload);
    });
  });
}

bool AgeFeature::on_remote(std::string_view cmd, std::string_view args,
                           FixedString<512>& out) noexcept {
  if (iequals(cmd, "age")) {
    if (iequals(args, "child")) {
      set_child(true);
      out.append("age=child\n");
    } else if (iequals(args, "adult")) {
      set_child(false);
      out.append("age=adult\n");
    } else {
      out.append("err: age <child|adult>\n");
    }
    return true;
  }
  if (iequals(cmd, "reload")) {
    reload_scene();
    out.append("reload ok\n");
    return true;
  }
  return false;
}

}  // namespace gz::features
