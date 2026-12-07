#include "features/link/lock.hpp"

#include "app/runtime.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "platform/memory.hpp"

namespace gz::features {

namespace {
constinit LockFeature g_lock{};
void mark_dirty(void*) noexcept { app::core_settings().dirty = true; }
}  // namespace

LockFeature& lock_feature() noexcept { return g_lock; }

void LockFeature::on_frame(bool /*menu_open*/) noexcept {
  const auto& rt = app::runtime_state();
  if (!rt.build || !rt.main_base || !rt.build->lock_slot)
    return;
  (void)platform::safe_mem().write<u64>(rt.main_base + rt.build->lock_slot, compute_mask());
}

void LockFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("link", [&](app::MenuBuilder& link) {
    link.submenu("scene interaction", [&](app::MenuBuilder& sub) {
      sub.toggle("no void outs", no_void_outs, mark_dirty);
    });
    link.submenu("position", [&](app::MenuBuilder& sub) {
      sub.heading("axis locks")
          .toggle("lock x", lock_x, mark_dirty)
          .toggle("lock y", lock_y, mark_dirty)
          .toggle("lock z", lock_z, mark_dirty)
          .end_group();
    });
  });
}

void LockFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit_bool("no_void_outs", no_void_outs);
}

bool LockFeature::on_remote(std::string_view cmd, std::string_view args,
                            FixedString<512>& out) noexcept {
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
  out.append("lock ok\n");
  return true;
}

}  // namespace gz::features
