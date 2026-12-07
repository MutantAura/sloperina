#include "features/link/cheats.hpp"

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"

namespace gz::features {

namespace {
constinit CheatsFeature g_cheats{};
void mark_dirty(void*) noexcept { app::core_settings().dirty = true; }
}  // namespace

CheatsFeature& cheats_feature() noexcept { return g_cheats; }

void CheatsFeature::on_frame(bool /*menu_open*/) noexcept {
  if (inf_energy) {
    if (auto hp = game::link_health(); hp.has_value() && hp->cur && hp->max) {
      if (*hp->cur < *hp->max)
        *hp->cur = *hp->max;
    }
  }

  auto gd = game::active_gamedata();
  if (!gd.has_value())
    return;

  if (inf_rupees) {
    auto cap = gd->get_int(game::field::kWalletCap);
    auto cur = gd->get_int(game::field::kRupees);
    if (cap.has_value() && *cap > 0 && (!cur.has_value() || *cur != *cap))
      gd->set_int(game::field::kRupees, *cap);
  }

  if (inf_magic) {
    auto cap = gd->get_int(game::field::kMagicCap);
    if (cap.has_value() && *cap > 0) {
      if (i32* meter = game::link_magic_meter())
        *meter = *cap;
      auto cur = gd->get_int(game::field::kMagic);
      if (!cur.has_value() || *cur != *cap)
        gd->set_int(game::field::kMagic, *cap);
    }
  }
}

void CheatsFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("cheats", [&](app::MenuBuilder& sub) {
    sub.toggle("infinite energy", inf_energy, mark_dirty)
        .toggle("infinite rupees", inf_rupees, mark_dirty)
        .toggle("infinite magic", inf_magic, mark_dirty);
  });
}

void CheatsFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit_bool("cheat_energy", inf_energy);
  v.visit_bool("cheat_rupees", inf_rupees);
  v.visit_bool("cheat_magic", inf_magic);
}

bool CheatsFeature::on_remote(std::string_view cmd, std::string_view args,
                              FixedString<512>& out) noexcept {
  if (!iequals(cmd, "cheat"))
    return false;

  const usize sp = args.find(' ');
  const std::string_view which = (sp == std::string_view::npos) ? args : args.substr(0, sp);
  const std::string_view mode =
      (sp == std::string_view::npos) ? std::string_view{} : trim_ascii(args.substr(sp + 1));

  bool* target = nullptr;
  if (iequals(which, "energy"))
    target = &inf_energy;
  else if (iequals(which, "rupees"))
    target = &inf_rupees;
  else if (iequals(which, "magic"))
    target = &inf_magic;

  if (!target) {
    out.append("err: cheat <energy|rupees|magic> [on|off]\n");
    return true;
  }

  if (iequals(mode, "on") || mode == "1")
    *target = true;
  else if (iequals(mode, "off") || mode == "0")
    *target = false;
  else
    *target = !(*target);

  out.append("cheat ");
  out.append(which);
  out.append(*target ? "=on\n" : "=off\n");
  return true;
}

}  // namespace gz::features
