#include "features/link/link_menu.hpp"

#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/gamedata.hpp"
#include "game/generated/data.h"
#include "game/pouch.hpp"

namespace gz::features {

namespace {
constinit InventoryFeature g_inventory{};

void toggle_flag_item(void* ctx) noexcept {
  const auto* fl = static_cast<const flag_t*>(ctx);
  auto gd = game::active_gamedata();
  if (!fl || !gd.has_value())
    return;
  const bool cur = fl->f[0].type == FT_BOOL ? gd->get_bool(fl->f[0].hash).value_or(false)
                                            : (gd->get_int(fl->f[0].hash).value_or(0) != 0);
  const bool next = !cur;
  for (int k = 0; k < 2; ++k) {
    if (fl->f[k].type == FT_BOOL)
      (void)gd->set_bool(fl->f[k].hash, next);
    else if (fl->f[k].type == FT_INT)
      gd->set_int(fl->f[k].hash, next ? 1 : 0);
  }
  if (fl->acquired)
    (void)gd->set_bool(fl->acquired, next);
  game::pouch_refresh_ui();
}

void give_pouch_one(void* ctx) noexcept {
  const auto* po = static_cast<const pouch_one_t*>(ctx);
  if (!po || !po->item)
    return;
  if (game::pouch_stock(po->item) > 0)
    (void)game::pouch_remove_now(po->item);
  else
    (void)game::pouch_add_now(po->item, false);
  game::pouch_refresh_ui();
}

void give_small_key(void* ctx) noexcept {
  const auto* num = static_cast<const number_t*>(ctx);
  auto gd = game::active_gamedata();
  if (!num || !gd.has_value())
    return;
  const i32 cur = gd->get_int(num->hash).value_or(0);
  gd->set_int(num->hash, (cur + 1) % 10);
}
}  // namespace

InventoryFeature& inventory_feature() noexcept { return g_inventory; }

void InventoryFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("inventory", [](app::MenuBuilder& inv) {
    inv.submenu("quest items", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_quest_items; ++i)
        sub.action(data_quest_items[i].label, toggle_flag_item,
                   const_cast<flag_t*>(&data_quest_items[i]));
    });
    inv.submenu("songs", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_songs; ++i)
        sub.action(data_songs[i].label, toggle_flag_item, const_cast<flag_t*>(&data_songs[i]));
    });
    inv.submenu("masks", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_masks; ++i)
        sub.action(data_masks[i].label, give_pouch_one, const_cast<pouch_one_t*>(&data_masks[i]));
    });
    inv.submenu("small keys", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_small_keys; ++i)
        sub.action(data_small_keys[i].label, give_small_key,
                   const_cast<number_t*>(&data_small_keys[i]));
    });
  });
}

bool InventoryFeature::on_remote(std::string_view cmd, std::string_view args,
                                 FixedString<512>& out) noexcept {
  if (iequals(cmd, "give")) {
    if (args.empty()) {
      out.append("err: give <item_name>\n");
      return true;
    }
    const bool ok = game::pouch_add_now(args, false);
    game::pouch_refresh_ui();
    out.append(ok ? "give ok\n" : "give refused\n");
    return true;
  }
  if (iequals(cmd, "remove")) {
    if (args.empty()) {
      out.append("err: remove <item_name>\n");
      return true;
    }
    (void)game::pouch_remove_now(args);
    game::pouch_refresh_ui();
    out.append("remove ok\n");
    return true;
  }
  return false;
}

}  // namespace gz::features
