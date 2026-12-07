#include "features/debug/debug_tools.hpp"

#include <array>

#include "app/runtime.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/actors.hpp"
#include "game/safety_mgr.hpp"
#include "platform/libc_imports.hpp"
#include "platform/memory.hpp"

namespace gz::features {

namespace {
constinit DebugToolsFeature g_debug{};
void mark_dirty(void*) noexcept { app::core_settings().dirty = true; }
}  // namespace

DebugToolsFeature& debug_tools_feature() noexcept { return g_debug; }

void DebugToolsFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("debug", [&](app::MenuBuilder& sub) {
    sub.toggle("free camera", freecam_enabled, mark_dirty)
        .toggle("flag log", flag_log_enabled, mark_dirty);
  });
}

void DebugToolsFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit_bool("flag_log", flag_log_enabled);
}

bool DebugToolsFeature::on_remote(std::string_view cmd, std::string_view args,
                                  FixedString<512>& out) noexcept {
  if (iequals(cmd, "peek")) {
    auto addr = parse_u64(args, 0);
    if (!addr.has_value()) {
      out.append("err: peek <hex_addr>\n");
      return true;
    }
    auto val = platform::safe_mem().read<u32>(static_cast<uptr>(*addr));
    std::array<char, 64> line{};
    if (val.has_value())
      snprintf(line.data(), line.size(), "0x%llx=0x%08x\n",
               static_cast<unsigned long long>(*addr), *val);
    else
      snprintf(line.data(), line.size(), "err: unmapped 0x%llx\n",
               static_cast<unsigned long long>(*addr));
    out.append(line.data());
    return true;
  }

  if (iequals(cmd, "actors")) {
    FixedVec<game::ActorInfo, 128> list{};
    const usize n = game::collect_actors(list);
    std::array<char, 48> line{};
    snprintf(line.data(), line.size(), "actors=%u\n", static_cast<unsigned>(n));
    out.append(line.data());
    return true;
  }

  if (iequals(cmd, "safety")) {
    const auto& rt = app::runtime_state();
    if (!rt.build || !rt.main_base) {
      out.append("safety=N/A\n");
      return true;
    }
    auto st = game::read_safety_state(platform::safe_mem(), rt.main_base, *rt.build);
    std::array<char, 64> line{};
    if (st.has_value())
      snprintf(line.data(), line.size(), "safety hash=0x%08x flags=0x%08x_%08x\n",
               st->setting_hash, st->flags_hi, st->flags_lo);
    else
      snprintf(line.data(), line.size(), "safety=N/A\n");
    out.append(line.data());
    return true;
  }

  return false;
}

}  // namespace gz::features
