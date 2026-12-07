#include "features/link/position.hpp"

#include "app/binds.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/link.hpp"
#include "game/phive.hpp"

namespace gz::features {

namespace {
constinit PositionFeature g_position{};
void act_save(void*) noexcept { g_position.save_now(); }
void act_load(void*) noexcept { (void)g_position.load_now(); }
}  // namespace

PositionFeature& position_feature() noexcept { return g_position; }

void PositionFeature::save_now() noexcept {
  if (auto p = game::link_drawn_pos(); p.has_value()) {
    saved_pos_ = *p;
    saved_ = true;
  }
}

bool PositionFeature::load_now() noexcept {
  if (!saved_)
    return false;
  auto cct = game::link_cct();
  if (!cct.has_value())
    return false;
  (void)game::cct_set_velocity(*cct, {0.0f, 0.0f, 0.0f});
  return game::cct_set_position(*cct, saved_pos_);
}

void PositionFeature::on_frame(bool menu_open) noexcept {
  if (menu_open)
    return;
  if (app::binds().triggered(app::Command::SavePos))
    save_now();
  if (app::binds().triggered(app::Command::LoadPos))
    (void)load_now();
}

void PositionFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("link", [](app::MenuBuilder& link) {
    link.submenu("position", [](app::MenuBuilder& sub) {
      sub.action("save position", act_save)
          .hint("R + d-up: save Link's position")
          .action("load position", act_load)
          .hint("R + d-down: restore saved position");
    });
  });
}

bool PositionFeature::on_remote(std::string_view cmd, std::string_view args,
                                FixedString<512>& out) noexcept {
  if (!iequals(cmd, "pos"))
    return false;
  if (iequals(args, "save")) {
    save_now();
    out.append(saved_ ? "pos saved\n" : "pos save failed\n");
    return true;
  }
  if (iequals(args, "load")) {
    out.append(load_now() ? "pos loaded\n" : "pos load failed\n");
    return true;
  }
  out.append("err: pos <save|load>\n");
  return true;
}

}  // namespace gz::features
