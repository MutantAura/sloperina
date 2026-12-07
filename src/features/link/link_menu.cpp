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

void toggle_inv_item(void* ctx) noexcept {
  const auto* it = static_cast<const inv_item_t*>(ctx);
  auto gd = game::active_gamedata();
  if (!it || !gd.has_value())
    return;
  bool cur = false;
  if (it->owned.type == FT_INT)
    cur = gd->get_int(it->owned.hash).value_or(0) != 0;
  else if (it->owned.type == FT_BOOL)
    cur = gd->get_bool(it->owned.hash).value_or(false);
  else if (it->acquired)
    cur = gd->get_bool(it->acquired).value_or(false);

  const bool next = !cur;
  if (it->owned.type == FT_INT)
    gd->set_int(it->owned.hash, next ? 1 : 0);
  else if (it->owned.type == FT_BOOL)
    (void)gd->set_bool(it->owned.hash, next);
  if (it->acquired)
    (void)gd->set_bool(it->acquired, next);
  if (next && it->worn_slot && it->worn_item)
    (void)gd->set_str(it->worn_slot, it->worn_item);
  game::pouch_refresh_ui();
}

void refill_ammo_item(void* ctx) noexcept {
  const auto* am = static_cast<const ammo_t*>(ctx);
  auto gd = game::active_gamedata();
  if (!am || !gd.has_value())
    return;
  const i32 cap = am->cap ? gd->get_int(am->cap).value_or(am->fixed) : am->fixed;
  gd->set_int(am->count, cap > 0 ? cap : 20);
  if (am->acquired)
    (void)gd->set_bool(am->acquired, true);
  game::pouch_refresh_ui();
}

void toggle_bottle(void* ctx) noexcept {
  const auto* b = static_cast<const bottle_t*>(ctx);
  auto gd = game::active_gamedata();
  if (!b || !gd.has_value())
    return;
  const bool cur = b->own.type == FT_BOOL ? gd->get_bool(b->own.hash).value_or(false)
                                          : (gd->get_int(b->own.hash).value_or(0) != 0);
  const bool next = !cur;
  if (b->own.type == FT_BOOL)
    (void)gd->set_bool(b->own.hash, next);
  else if (b->own.type == FT_INT)
    gd->set_int(b->own.hash, next ? 1 : 0);
  if (b->available)
    (void)gd->set_bool(b->available, next);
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
    inv.submenu("items", [](app::MenuBuilder& sub) {
      // TODO(PORT_TODO PT-12): Replace void* ctx + const_cast with MenuBuilder SmallAction lambdas.
      for (int i = 0; i < data_n_items; ++i)
        sub.action(data_items[i].label, toggle_inv_item, const_cast<inv_item_t*>(&data_items[i]));
    });
    inv.submenu("gear", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_gear; ++i)
        sub.action(data_gear[i].label, toggle_inv_item, const_cast<inv_item_t*>(&data_gear[i]));
    });
    inv.submenu("ammo", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_ammo; ++i)
        sub.action(data_ammo[i].label, refill_ammo_item, const_cast<ammo_t*>(&data_ammo[i]));
    });
    inv.submenu("bottles", [](app::MenuBuilder& sub) {
      static constexpr const char* kBottleLabels[5] = {
          "bottle 1", "bottle 2", "bottle 3", "bottle 4", "bottle 5"};
      for (int i = 0; i < 5; ++i)
        sub.action(kBottleLabels[i], toggle_bottle, const_cast<bottle_t*>(&data_bottles[i]));
    });
    inv.submenu("quest items", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_quest_items; ++i)
        sub.action(data_quest_items[i].label, toggle_flag_item,
                   const_cast<flag_t*>(&data_quest_items[i]));
      sub.action(data_double_defense.label, toggle_flag_item,
                 const_cast<flag_t*>(&data_double_defense))
          .action(data_agony.label, toggle_flag_item, const_cast<flag_t*>(&data_agony));
    });
    inv.submenu("songs", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_songs; ++i)
        sub.action(data_songs[i].label, toggle_flag_item, const_cast<flag_t*>(&data_songs[i]));
    });
    inv.submenu("dungeons", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_dungeons; ++i) {
        const auto& d = data_dungeons[i];
        sub.submenu(d.label, [&](app::MenuBuilder& dm) {
          for (int k = 0; k < 3; ++k) {
            if (d.items[k].label)
              dm.action(d.items[k].label, toggle_flag_item, const_cast<flag_t*>(&d.items[k]));
          }
        });
      }
    });
    inv.submenu("masks", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_masks; ++i)
        sub.action(data_masks[i].label, give_pouch_one, const_cast<pouch_one_t*>(&data_masks[i]));
      for (int i = 0; i < data_n_amiibo_masks; ++i)
        sub.action(data_amiibo_masks[i].label, give_pouch_one,
                   const_cast<pouch_one_t*>(&data_amiibo_masks[i]));
    });
    inv.submenu("trade items", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_trade_child; ++i)
        sub.action(data_trade_child[i].label, give_pouch_one,
                   const_cast<pouch_one_t*>(&data_trade_child[i]));
      for (int i = 0; i < data_n_trade_adult; ++i)
        sub.action(data_trade_adult[i].label, give_pouch_one,
                   const_cast<pouch_one_t*>(&data_trade_adult[i]));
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
