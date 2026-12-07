#include "features/link/link_menu.hpp"

#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/gamedata.hpp"
#include "game/generated/data.h"
#include "game/pouch.hpp"

namespace gz::features {

namespace {
constinit InventoryFeature g_inventory{};

void toggle_flag_item(const flag_t* fl) noexcept {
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

void toggle_inv_item(const inv_item_t* it) noexcept {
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

void refill_ammo_item(const ammo_t* am) noexcept {
  auto gd = game::active_gamedata();
  if (!am || !gd.has_value())
    return;
  const i32 cap = am->cap ? gd->get_int(am->cap).value_or(am->fixed) : am->fixed;
  gd->set_int(am->count, cap > 0 ? cap : 20);
  if (am->acquired)
    (void)gd->set_bool(am->acquired, true);
  game::pouch_refresh_ui();
}

void toggle_bottle(const bottle_t* b) noexcept {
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

void give_pouch_one(const pouch_one_t* po) noexcept {
  if (!po || !po->item)
    return;
  if (game::pouch_stock(po->item) > 0)
    (void)game::pouch_remove_now(po->item);
  else
    (void)game::pouch_add_now(po->item, false);
  game::pouch_refresh_ui();
}

void give_small_key(const number_t* num) noexcept {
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
      for (int i = 0; i < data_n_items; ++i) {
        const auto* p = &data_items[i];
        sub.action(p->label, [p]() noexcept { toggle_inv_item(p); });
      }
    });
    inv.submenu("gear", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_gear; ++i) {
        const auto* p = &data_gear[i];
        sub.action(p->label, [p]() noexcept { toggle_inv_item(p); });
      }
    });
    inv.submenu("ammo", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_ammo; ++i) {
        const auto* p = &data_ammo[i];
        sub.action(p->label, [p]() noexcept { refill_ammo_item(p); });
      }
    });
    inv.submenu("bottles", [](app::MenuBuilder& sub) {
      static constexpr const char* kBottleLabels[5] = {
          "bottle 1", "bottle 2", "bottle 3", "bottle 4", "bottle 5"};
      for (int i = 0; i < 5; ++i) {
        const auto* p = &data_bottles[i];
        sub.action(kBottleLabels[i], [p]() noexcept { toggle_bottle(p); });
      }
    });
    inv.submenu("quest items", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_quest_items; ++i) {
        const auto* p = &data_quest_items[i];
        sub.action(p->label, [p]() noexcept { toggle_flag_item(p); });
      }
      sub.action(data_double_defense.label,
                 []() noexcept { toggle_flag_item(&data_double_defense); })
          .action(data_agony.label, []() noexcept { toggle_flag_item(&data_agony); });
    });
    inv.submenu("songs", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_songs; ++i) {
        const auto* p = &data_songs[i];
        sub.action(p->label, [p]() noexcept { toggle_flag_item(p); });
      }
    });
    inv.submenu("dungeons", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_dungeons; ++i) {
        const auto& d = data_dungeons[i];
        sub.submenu(d.label, [&](app::MenuBuilder& dm) {
          for (int k = 0; k < 3; ++k) {
            if (d.items[k].label) {
              const auto* p = &d.items[k];
              dm.action(p->label, [p]() noexcept { toggle_flag_item(p); });
            }
          }
        });
      }
    });
    inv.submenu("masks", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_masks; ++i) {
        const auto* p = &data_masks[i];
        sub.action(p->label, [p]() noexcept { give_pouch_one(p); });
      }
      for (int i = 0; i < data_n_amiibo_masks; ++i) {
        const auto* p = &data_amiibo_masks[i];
        sub.action(p->label, [p]() noexcept { give_pouch_one(p); });
      }
    });
    inv.submenu("trade items", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_trade_child; ++i) {
        const auto* p = &data_trade_child[i];
        sub.action(p->label, [p]() noexcept { give_pouch_one(p); });
      }
      for (int i = 0; i < data_n_trade_adult; ++i) {
        const auto* p = &data_trade_adult[i];
        sub.action(p->label, [p]() noexcept { give_pouch_one(p); });
      }
    });
    inv.submenu("small keys", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_small_keys; ++i) {
        const auto* p = &data_small_keys[i];
        sub.action(p->label, [p]() noexcept { give_small_key(p); });
      }
    });
  });
}

bool InventoryFeature::on_remote(std::string_view cmd, std::string_view args,
                                 StringSink& out) noexcept {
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
