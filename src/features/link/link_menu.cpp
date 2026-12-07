#include "features/link/link_menu.hpp"

#include <cstdio>

#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "features/link/age.hpp"
#include "features/link/hsstore.hpp"
#include "game/gamedata.hpp"
#include "game/generated/data.h"
#include "game/link.hpp"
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

void act_reset_js_height(void*) noexcept {
  if (auto p = game::link_js_height_ptr(); p.valid())
    (void)p.write(0.0f);
}

}  // namespace

InventoryFeature& inventory_feature() noexcept { return g_inventory; }

void InventoryFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("link", [](app::MenuBuilder& link) {
    link.submenu("status", [](app::MenuBuilder& sub) {
      sub.dynamic_value("health", [](void*, StringSink& out) noexcept {
           if (auto hp = game::link_health(); hp.has_value()) {
             const i32 cur = hp->cur.read().value_or(0);
             const i32 mx = hp->max.read().value_or(0);
             char buf[32]{};
             std::snprintf(buf, sizeof(buf), "%d / %d", cur, mx);
             out.append(buf);
           } else {
             out.append("N/A");
           }
         })
          .dynamic_value("rupees", [](void*, StringSink& out) noexcept {
            if (auto gd = game::active_gamedata(); gd.has_value()) {
              char buf[32]{};
              std::snprintf(buf, sizeof(buf), "%d / %d",
                            gd->get_int(game::field::kRupees).value_or(0),
                            gd->get_int(game::field::kWalletCap).value_or(0));
              out.append(buf);
            } else {
              out.append("N/A");
            }
          })
          .dynamic_value("age", [](void*, StringSink& out) noexcept {
            const int a = age_feature().current();
            out.append(a == kAgeChild ? "child" : (a == kAgeAdult ? "adult" : "N/A"));
          })
          .dynamic_value("hookshot", [](void*, StringSink& out) noexcept {
            if (auto hs = hsstore_feature().read_state(); hs.has_value())
              out.append(hs->stored ? "stored" : (hs->active ? "active" : "ready"));
            else
              out.append("N/A");
          })
          .dynamic_value("map", [](void*, StringSink& out) noexcept {
            if (auto gd = game::active_gamedata(); gd.has_value()) {
              if (auto m = gd->get_str(game::field::kCurrentMap); m.has_value() && !m->empty()) {
                out.append(m->view());
                return;
              }
            }
            out.append("N/A");
          })
          .dynamic_value("weapon", [](void*, StringSink& out) noexcept {
            if (auto gd = game::active_gamedata(); gd.has_value()) {
              if (auto s = gd->get_str(game::field::kEquipWeapon); s.has_value() && !s->empty()) {
                out.append(s->view());
                return;
              }
            }
            out.append("-");
          })
          .dynamic_value("shield", [](void*, StringSink& out) noexcept {
            if (auto gd = game::active_gamedata(); gd.has_value()) {
              if (auto s = gd->get_str(game::field::kEquipShield); s.has_value() && !s->empty()) {
                out.append(s->view());
                return;
              }
            }
            out.append("-");
          })
          .dynamic_value("tunic", [](void*, StringSink& out) noexcept {
            if (auto gd = game::active_gamedata(); gd.has_value()) {
              if (auto s = gd->get_str(game::field::kEquipTunic); s.has_value() && !s->empty()) {
                out.append(s->view());
                return;
              }
            }
            out.append("-");
          })
          .dynamic_value("boots", [](void*, StringSink& out) noexcept {
            if (auto gd = game::active_gamedata(); gd.has_value()) {
              if (auto s = gd->get_str(game::field::kEquipBoots); s.has_value() && !s->empty()) {
                out.append(s->view());
                return;
              }
            }
            out.append("-");
          })
          .action("reset jump height", act_reset_js_height);
    });
  });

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
    inv.submenu("upgrades", [](app::MenuBuilder& sub) {
      for (usize i = 0; i < game::kUpgrades.size(); ++i) {
        const auto kind = static_cast<game::UpgradeKind>(i);
        const auto* u = &game::kUpgrades[i];
        sub.dynamic_value(
            u->name,
            [](void* ctx, StringSink& out) noexcept {
              const auto k = static_cast<game::UpgradeKind>(reinterpret_cast<uptr>(ctx));
              const auto& def = game::kUpgrades[static_cast<usize>(k)];
              const i32 lvl = game::upgrade_level(k);
              if (lvl >= 0 && lvl < static_cast<i32>(def.n_levels))
                out.append(def.level_names[static_cast<usize>(lvl)]);
              else
                out.append("?");
            },
            reinterpret_cast<void*>(static_cast<uptr>(i)), true,
            [kind, u]() noexcept {
              const i32 cur = game::upgrade_level(kind);
              const i32 next = (cur + 1) % static_cast<i32>(u->n_levels);
              if (u->capacity_hash) {
                if (auto gd = game::active_gamedata(); gd.has_value())
                  gd->set_int(u->capacity_hash, u->capacity[static_cast<usize>(next)]);
              }
              game::pouch_refresh_ui();
            });
      }
    });
    inv.submenu("ammo", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_ammo; ++i) {
        const auto* p = &data_ammo[i];
        sub.dynamic_value(
            p->label,
            [](void* ctx, StringSink& out) noexcept {
              const auto* am = static_cast<const ammo_t*>(ctx);
              auto gd = game::active_gamedata();
              const i32 cur = gd.has_value() ? gd->get_int(am->count).value_or(0) : 0;
              char buf[16]{};
              std::snprintf(buf, sizeof(buf), "%d", cur);
              out.append(buf);
            },
            const_cast<ammo_t*>(p), true,
            [p]() noexcept {
              if (auto gd = game::active_gamedata(); gd.has_value()) {
                const i32 cap = p->cap ? gd->get_int(p->cap).value_or(p->fixed) : p->fixed;
                gd->set_int(p->count, cap > 0 ? cap : 20);
                if (p->acquired)
                  (void)gd->set_bool(p->acquired, true);
                game::pouch_refresh_ui();
              }
            });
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
        sub.dynamic_value(
            p->label,
            [](void* ctx, StringSink& out) noexcept {
              const auto* num = static_cast<const number_t*>(ctx);
              auto gd = game::active_gamedata();
              const i32 cur = gd.has_value() ? gd->get_int(num->hash).value_or(0) : 0;
              char buf[16]{};
              std::snprintf(buf, sizeof(buf), "%d", cur);
              out.append(buf);
            },
            const_cast<number_t*>(p), true,
            [p]() noexcept {
              if (auto gd = game::active_gamedata(); gd.has_value()) {
                const i32 cur = gd->get_int(p->hash).value_or(0);
                gd->set_int(p->hash, (cur + 1) % 10);
              }
            });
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
  if (iequals(cmd, "equip")) {
    const usize sp = args.find(' ');
    if (sp == std::string_view::npos) {
      out.append("err: equip <weapon|shield|tunic|boots> <item>\n");
      return true;
    }
    const std::string_view slot = sv_slice(args, 0, sp);
    const std::string_view item = trim_ascii(sv_slice(args, sp + 1));
    auto gd = game::active_gamedata();
    if (!gd.has_value()) {
      out.append("err: gamedata unavailable\n");
      return true;
    }
    u32 hash = 0;
    if (iequals(slot, "weapon") || iequals(slot, "sword")) hash = game::field::kEquipWeapon;
    else if (iequals(slot, "shield")) hash = game::field::kEquipShield;
    else if (iequals(slot, "tunic")) hash = game::field::kEquipTunic;
    else if (iequals(slot, "boots")) hash = game::field::kEquipBoots;
    if (!hash) {
      out.append("err: unknown slot\n");
      return true;
    }
    (void)gd->set_str(hash, item);
    if (hash == game::field::kEquipShield)
      (void)game::pouch_equip_shield_now(item);
    game::gear_reapply_now();
    game::pouch_refresh_ui();
    out.append("equip ok\n");
    return true;
  }
  if (iequals(cmd, "button")) {
    const usize sp = args.find(' ');
    if (sp == std::string_view::npos) {
      out.append("err: button <0..3> <item>\n");
      return true;
    }
    auto idx = parse_u64(sv_slice(args, 0, sp), 10);
    const std::string_view item = trim_ascii(sv_slice(args, sp + 1));
    if (!idx || *idx > 3u) {
      out.append("err: button index 0..3\n");
      return true;
    }
    game::pouch_button(static_cast<int>(*idx), item);
    game::hud_refresh_now();
    out.append("button ok\n");
    return true;
  }
  return false;
}

}  // namespace gz::features
