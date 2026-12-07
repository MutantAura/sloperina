#include "features/scene/timeofday.hpp"

#include "app/runtime.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "platform/memory.hpp"

namespace gz::features {

namespace {
constinit TimeOfDayFeature g_tod{};
void act_dawn(void*) noexcept { (void)g_tod.set_seconds(6.0f * 3600.0f); }
void act_noon(void*) noexcept { (void)g_tod.set_seconds(12.0f * 3600.0f); }
void act_dusk(void*) noexcept { (void)g_tod.set_seconds(18.0f * 3600.0f); }
void act_midnight(void*) noexcept { (void)g_tod.set_seconds(0.0f); }
}  // namespace

TimeOfDayFeature& timeofday_feature() noexcept { return g_tod; }

bool TimeOfDayFeature::set_seconds(f32 seconds) noexcept {
  const auto& rt = app::runtime_state();
  if (!rt.build || !rt.main_base || !rt.build->wm_ptr || !rt.build->wm_set_time)
    return false;
  auto& mem = platform::safe_mem();
  auto holder = mem.read_ptr(rt.main_base + rt.build->wm_ptr);
  if (!holder.has_value() || *holder < 0x1000u)
    return false;
  auto wm = mem.read_ptr(*holder);
  if (!wm.has_value() || *wm < 0x1000u)
    return false;
  using SetTimeFn = void (*)(uptr, f32);
  reinterpret_cast<SetTimeFn>(rt.main_base + rt.build->wm_set_time)(*wm, seconds);
  return true;
}

void TimeOfDayFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("scene", [](app::MenuBuilder& scene) {
    scene.submenu("time of day", [](app::MenuBuilder& sub) {
      sub.action("dawn (06:00)", act_dawn)
          .action("noon (12:00)", act_noon)
          .action("dusk (18:00)", act_dusk)
          .action("midnight (00:00)", act_midnight);
    });
  });
}

bool TimeOfDayFeature::on_remote(std::string_view cmd, std::string_view args,
                                 FixedString<512>& out) noexcept {
  if (!iequals(cmd, "time"))
    return false;
  if (auto secs = parse_u64(args, 10); secs.has_value()) {
    out.append(set_seconds(static_cast<f32>(*secs % 86400u)) ? "time ok\n" : "time failed\n");
    return true;
  }
  out.append("err: time <seconds 0..86399>\n");
  return true;
}

}  // namespace gz::features
