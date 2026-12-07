#include "features/link/lock.hpp"

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/env.hpp"
#include "game/gamedata.hpp"

namespace gz::features {

namespace {
constinit LockFeature g_lock{};
}  // namespace

LockFeature& lock_feature() noexcept { return g_lock; }

bool LockFeature::available() const noexcept {
  const auto env = game::active_env();
  return env.valid() && env.build->lock_slot != 0;
}

void LockFeature::sync_slot() noexcept {
  const auto env = game::active_env();
  if (!env.valid() || !env.build->lock_slot)
    return;
  (void)env.main_ptr<u64>(env.build->lock_slot).write(compute_mask());
}

void LockFeature::hold_set(bool on) noexcept {
  hold_ = on;
  sync_slot();
}

void LockFeature::on_frame(bool /*menu_open*/) noexcept {
  // Auto-unlock manual axis locks on map change so Link isn't pinned in a new scene.
  if (auto gd = game::active_gamedata(); gd.has_value()) {
    if (auto cur_map = gd->get_str(game::field::kCurrentMap);
        cur_map.has_value() && !cur_map->empty()) {
      if (!last_map_.empty() && last_map_.view() != cur_map->view()) {
        lock_x = false;
        lock_y = false;
        lock_z = false;
      }
      last_map_.assign(cur_map->view());
    }
  }
  sync_slot();
}

void LockFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("link", [&](app::MenuBuilder& link) {
    link.submenu("scene interaction", [&](app::MenuBuilder& sub) {
      sub.setting_toggle("no void outs", no_void_outs);
    });
    link.submenu("position", [&](app::MenuBuilder& sub) {
      sub.heading("axis locks")
          .setting_toggle("lock x", lock_x)
          .setting_toggle("lock y", lock_y)
          .setting_toggle("lock z", lock_z)
          .end_group();
    });
  });
}

void LockFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit("no_void_outs", no_void_outs);
}

bool LockFeature::on_remote(std::string_view cmd, std::string_view args,
                            StringSink& out) noexcept {
  if (!iequals(cmd, "lock"))
    return false;
  if (iequals(args, "x")) lock_x = !lock_x;
  else if (iequals(args, "y")) lock_y = !lock_y;
  else if (iequals(args, "z")) lock_z = !lock_z;
  else if (iequals(args, "novoid")) no_void_outs = !no_void_outs;
  else if (iequals(args, "clear")) lock_x = lock_y = lock_z = false;
  else {
    out.append("err: lock <x|y|z|novoid|clear>\n");
    return true;
  }
  sync_slot();
  out.append("lock ok\n");
  return true;
}

}  // namespace gz::features
