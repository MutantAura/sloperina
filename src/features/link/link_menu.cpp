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
#include "render/cpu_ui.hpp"

namespace gz::features {

namespace {

constinit InventoryFeature g_inventory{};

bool get_flag_item(void* ctx) noexcept {
  const auto* fl = static_cast<const flag_t*>(ctx);
  auto gd = game::active_gamedata();
  if (!fl || !gd.has_value())
    return false;
  return fl->f[0].type == FT_BOOL ? gd->get_bool(fl->f[0].hash).value_or(false)
                                  : (gd->get_int(fl->f[0].hash).value_or(0) != 0);
}

void set_flag_item(void* ctx, bool next) noexcept {
  const auto* fl = static_cast<const flag_t*>(ctx);
  auto gd = game::active_gamedata();
  if (!fl || !gd.has_value())
    return;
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

bool get_inv_item(void* ctx) noexcept {
  const auto* it = static_cast<const inv_item_t*>(ctx);
  auto gd = game::active_gamedata();
  if (!it || !gd.has_value())
    return false;
  if (it->owned.type == FT_INT)
    return gd->get_int(it->owned.hash).value_or(0) != 0;
  if (it->owned.type == FT_BOOL)
    return gd->get_bool(it->owned.hash).value_or(false);
  if (it->acquired)
    return gd->get_bool(it->acquired).value_or(false);
  return false;
}

void set_inv_item(void* ctx, bool next) noexcept {
  const auto* it = static_cast<const inv_item_t*>(ctx);
  auto gd = game::active_gamedata();
  if (!it || !gd.has_value())
    return;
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

bool get_bottle(void* ctx) noexcept {
  const auto* b = static_cast<const bottle_t*>(ctx);
  auto gd = game::active_gamedata();
  if (!b || !gd.has_value())
    return false;
  return b->own.type == FT_BOOL ? gd->get_bool(b->own.hash).value_or(false)
                                : (gd->get_int(b->own.hash).value_or(0) != 0);
}

void set_bottle(void* ctx, bool next) noexcept {
  const auto* b = static_cast<const bottle_t*>(ctx);
  auto gd = game::active_gamedata();
  if (!b || !gd.has_value())
    return;
  if (b->own.type == FT_BOOL)
    (void)gd->set_bool(b->own.hash, next);
  else if (b->own.type == FT_INT)
    gd->set_int(b->own.hash, next ? 1 : 0);
  if (b->available)
    (void)gd->set_bool(b->available, next);
  game::pouch_refresh_ui();
}

bool get_pouch_one(void* ctx) noexcept {
  const auto* po = static_cast<const pouch_one_t*>(ctx);
  return po && po->item && game::pouch_stock(po->item) > 0;
}

void set_pouch_one(void* ctx, bool next) noexcept {
  const auto* po = static_cast<const pouch_one_t*>(ctx);
  if (!po || !po->item)
    return;
  if (next)
    (void)game::pouch_add_now(po->item, false);
  else
    (void)game::pouch_remove_now(po->item);
  game::pouch_refresh_ui();
}

render::GamePic icon_for_label(std::string_view l) noexcept {
  using P = render::GamePic;
  if (l.find("stick") != std::string_view::npos) return P::Stick;
  if (l.find("nut") != std::string_view::npos) return P::Nut;
  if (l.find("slingshot") != std::string_view::npos) return P::Slingshot;
  if (l.find("boomerang") != std::string_view::npos) return P::Boomerang;
  if (l.find("bean") != std::string_view::npos) return P::Bean;
  if (l.find("bombchu") != std::string_view::npos) return P::Bombchu;
  if (l.find("bomb") != std::string_view::npos) return P::Bomb;
  if (l.find("fire arrow") != std::string_view::npos || l.find("arrow fire") != std::string_view::npos) return P::ArrowFire;
  if (l.find("ice arrow") != std::string_view::npos || l.find("arrow ice") != std::string_view::npos) return P::ArrowIce;
  if (l.find("light arrow") != std::string_view::npos || l.find("arrow light") != std::string_view::npos) return P::ArrowLight;
  if (l.find("bow") != std::string_view::npos) return P::Bow;
  if (l.find("hammer") != std::string_view::npos) return P::Hammer;
  if (l.find("longshot") != std::string_view::npos) return P::Longshot;
  if (l.find("hookshot") != std::string_view::npos) return P::Hookshot;
  if (l.find("din") != std::string_view::npos) return P::Din;
  if (l.find("farore") != std::string_view::npos) return P::Farore;
  if (l.find("nayru") != std::string_view::npos) return P::Nayru;
  if (l.find("ocarina of time") != std::string_view::npos) return P::OcarinaTime;
  if (l.find("ocarina") != std::string_view::npos) return P::OcarinaFairy;
  if (l.find("kokiri sword") != std::string_view::npos) return P::SwordKokiri;
  if (l.find("master sword") != std::string_view::npos) return P::SwordMaster;
  if (l.find("broken") != std::string_view::npos) return P::SwordBroken;
  if (l.find("biggoron") != std::string_view::npos) return P::SwordBiggoron;
  if (l.find("knife") != std::string_view::npos) return P::SwordGiant;
  if (l.find("deku shield") != std::string_view::npos) return P::ShieldDeku;
  if (l.find("hylian shield") != std::string_view::npos) return P::ShieldHylian;
  if (l.find("mirror shield") != std::string_view::npos) return P::ShieldMirror;
  if (l.find("goron tunic") != std::string_view::npos) return P::TunicGoron;
  if (l.find("zora tunic") != std::string_view::npos) return P::TunicZora;
  if (l.find("iron boots") != std::string_view::npos) return P::BootsIron;
  if (l.find("hover boots") != std::string_view::npos) return P::BootsHover;
  if (l.find("lens") != std::string_view::npos) return P::Lens;
  if (l.find("keaton") != std::string_view::npos) return P::MaskKeaton;
  if (l.find("skull mask") != std::string_view::npos) return P::MaskSkull;
  if (l.find("spooky") != std::string_view::npos) return P::MaskSpooky;
  if (l.find("bunny") != std::string_view::npos) return P::MaskBunny;
  if (l.find("goron mask") != std::string_view::npos) return P::MaskGoron;
  if (l.find("zora mask") != std::string_view::npos) return P::MaskZora;
  if (l.find("gerudo mask") != std::string_view::npos) return P::MaskGerudo;
  if (l.find("mask of truth") != std::string_view::npos) return P::MaskTruth;
  if (l.find("weird egg") != std::string_view::npos) return P::WeirdEgg;
  if (l.find("pocket egg") != std::string_view::npos) return P::PocketEgg;
  if (l.find("pocket cucco") != std::string_view::npos) return P::PocketCucco;
  if (l.find("cucco") != std::string_view::npos) return P::Cucco;
  if (l.find("zelda") != std::string_view::npos && l.find("letter") != std::string_view::npos) return P::ZeldaLetter;
  if (l.find("cojiro") != std::string_view::npos) return P::Cojiro;
  if (l.find("mushroom") != std::string_view::npos) return P::OddMushroom;
  if (l.find("odd potion") != std::string_view::npos) return P::OddPotion;
  if (l.find("saw") != std::string_view::npos) return P::PoacherSaw;
  if (l.find("prescription") != std::string_view::npos) return P::Prescription;
  if (l.find("frog") != std::string_view::npos) return P::EyeballFrog;
  if (l.find("eye drops") != std::string_view::npos) return P::EyeDrops;
  if (l.find("claim") != std::string_view::npos) return P::ClaimCheck;
  return P::None;
}

void act_reset_js_height(void*) noexcept {
  if (auto p = game::link_js_height_ptr(); p.valid()) {
    (void)p.write(0.0f);
    render::post_notice("jump height reset");
  } else {
    render::post_notice("jump height: Link not found");
  }
}

void format_worn_name(std::string_view game_name, StringSink& out) noexcept {
  if (game_name.empty()) {
    out.append("none");
    return;
  }
  struct WornMap {
    std::string_view game;
    std::string_view shown;
  };
  static constexpr WornMap kWornNames[] = {
      {"Weapon_Sword_Kokiri", "kokiri sword"},
      {"Weapon_Sword_Master", "master sword"},
      {"Weapon_Sword_Giant", "giant's knife"},
      {"Weapon_Sword_BrokenGiant", "broken giant's knife"},
      {"Weapon_Sword_Biggoron", "biggoron's sword"},
      {"Weapon_Shield_Deku", "deku shield"},
      {"Weapon_Shield_Hylian", "hylian shield"},
      {"Weapon_Shield_Mirror", "mirror shield"},
      {"Armor_Adult_Goron", "goron tunic"},
      {"Armor_Adult_Zora", "zora tunic"},
      {"Armor_Adult_HeavyBoot", "iron boots"},
      {"Armor_Adult_HoverBoot", "hover boots"},
      {"Item_Ocarina_Fairy", "fairy ocarina"},
      {"Item_Ocarina_Time", "ocarina of time"},
      {"Item_Arrow_Fire", "fire arrow"},
      {"Item_Arrow_Ice", "ice arrow"},
      {"Item_Arrow_Light", "light arrow"},
  };
  for (const auto& w : kWornNames) {
    if (game_name == w.game) {
      out.append(w.shown);
      return;
    }
  }
  // Fallback (master tidy_name): strip known prefix, split CamelCase/underscores, lowercase.
  static constexpr std::string_view kPrefixes[] = {
      "Weapon_Sword_", "Weapon_Shield_", "Weapon_",
      "Armor_Adult_",  "Armor_Child_",   "Armor_",  "Item_",
  };
  for (const auto p : kPrefixes) {
    if (game_name.size() > p.size() && std::string_view(game_name.data(), p.size()) == p) {
      game_name.remove_prefix(p.size());
      break;
    }
  }
  bool prev_space = true;
  for (usize i = 0; i < game_name.size(); ++i) {
    char c = game_name[i];
    if (c == '_') {
      out.push_back(' ');
      prev_space = true;
    } else if (c >= 'A' && c <= 'Z') {
      if (i > 0 && !prev_space)
        out.push_back(' ');
      out.push_back(static_cast<char>(c + ('a' - 'A')));
      prev_space = false;
    } else {
      out.push_back(c);
      prev_space = (c == ' ');
    }
  }
}

}  // namespace

InventoryFeature& inventory_feature() noexcept { return g_inventory; }

void InventoryFeature::on_menu(app::MenuBuilder& root) noexcept {
  // 1. link > status, link > equips, and link root items/footer.
  root.submenu("link", [](app::MenuBuilder& link) {
    link.submenu("status", [](app::MenuBuilder& sub) {
      sub.dynamic_value(
             "current health",
             [](void*, StringSink& out) noexcept {
               if (auto hp = game::link_health(); hp.has_value()) {
                 const i32 cur = hp->cur.read().value_or(0);
                 char buf[24]{};
                 const i32 whole = cur / 4;
                 const i32 frac = cur % 4;
                 if (frac == 0) std::snprintf(buf, sizeof(buf), "%d", whole);
                 else if (frac == 1) std::snprintf(buf, sizeof(buf), "%d.25", whole);
                 else if (frac == 2) std::snprintf(buf, sizeof(buf), "%d.5", whole);
                 else std::snprintf(buf, sizeof(buf), "%d.75", whole);
                 out.append(buf);
               } else {
                 out.append("N/A");
               }
             },
             nullptr, true,
             []() noexcept {
               if (auto hp = game::link_health(); hp.has_value()) {
                 const i32 mx = hp->max.read().value_or(12);
                 (void)hp->cur.write(mx);
                 render::post_notice("health refilled");
               }
             })
          .hint("d-left/right: adjust   {bind_select}: fill");
      if (auto* p = app::menu_system().page(sub.page_id()); p && !p->items.empty()) {
        if (auto* dv = std::get_if<app::DynamicValueData>(&p->items.back().data)) {
          dv->on_change = [](int delta, void*) noexcept {
            if (auto hp = game::link_health(); hp.has_value()) {
              const i32 cur = hp->cur.read().value_or(0);
              const i32 mx = hp->max.read().value_or(12);
              i32 next = cur + delta;
              if (next < 0) next = mx;
              if (next > mx) next = 0;
              (void)hp->cur.write(next);
            }
          };
        }
      }
      sub.dynamic_value(
             "heart containers",
             [](void*, StringSink& out) noexcept {
               if (auto hp = game::link_health(); hp.has_value()) {
                 out.append_int(hp->max.read().value_or(12) / 4);
               } else {
                 out.append("N/A");
               }
             },
             nullptr, true)
          .hint("d-left/right: change max hearts");
      if (auto* p = app::menu_system().page(sub.page_id()); p && !p->items.empty()) {
        if (auto* dv = std::get_if<app::DynamicValueData>(&p->items.back().data)) {
          dv->on_change = [](int delta, void*) noexcept {
            if (auto hp = game::link_health(); hp.has_value()) {
              i32 hc = hp->max.read().value_or(12) / 4 + delta;
              if (hc < 1) hc = 20;
              if (hc > 20) hc = 1;
              (void)hp->max.write(hc * 4);
              if (hp->cur.read().value_or(0) > hc * 4)
                (void)hp->cur.write(hc * 4);
            }
          };
        }
      }
      sub.dynamic_value(
             "rupees",
             [](void*, StringSink& out) noexcept {
               if (auto gd = game::active_gamedata(); gd.has_value())
                 out.append_int(gd->get_int(game::field::kRupees).value_or(0));
               else
                 out.append("N/A");
             },
             nullptr, true,
             []() noexcept {
               if (auto gd = game::active_gamedata(); gd.has_value()) {
                 const i32 cap = gd->get_int(game::field::kWalletCap).value_or(99);
                 gd->set_int(game::field::kRupees, cap > 0 ? cap : 99);
               }
             })
          .hint("d-left/right: adjust   {bind_select}: fill");
      if (auto* p = app::menu_system().page(sub.page_id()); p && !p->items.empty()) {
        if (auto* dv = std::get_if<app::DynamicValueData>(&p->items.back().data)) {
          dv->on_change = [](int delta, void*) noexcept {
            if (auto gd = game::active_gamedata(); gd.has_value()) {
              const i32 cap = gd->get_int(game::field::kWalletCap).value_or(99);
              i32 v = gd->get_int(game::field::kRupees).value_or(0) + delta;
              if (v < 0) v = cap;
              if (v > cap) v = 0;
              gd->set_int(game::field::kRupees, v);
            }
          };
        }
      }
    });

    link.submenu("equips", [](app::MenuBuilder& eq) {
      auto add_slot = [&](std::string_view name, u32 field_hash) {
        eq.dynamic_value(
            name,
            [](void* ctx, StringSink& out) noexcept {
              const u32 h = static_cast<u32>(reinterpret_cast<uptr>(ctx));
              if (auto gd = game::active_gamedata(); gd.has_value()) {
                if (auto s = gd->get_str(h); s.has_value()) {
                  format_worn_name(s->view(), out);
                  return;
                }
              }
              out.append("none");
            },
            reinterpret_cast<void*>(static_cast<uptr>(field_hash)), false);
      };
      add_slot("sword", game::field::kEquipWeapon);
      add_slot("shield", game::field::kEquipShield);
      add_slot("tunic", game::field::kEquipTunic);
      add_slot("boots", game::field::kEquipBoots);
      add_slot("arrow", game::field::kEquipArrow);
      add_slot("ocarina", game::field::kEquipOcarina);
      eq.back("return");
    });

    link.action("reset jump height", act_reset_js_height)
        .hint("{bind_reset_jump}: reset jump-slash height storage")
        .back("return")
        .heading("position")
        .dynamic_value("x",
                       [](void*, StringSink& out) noexcept {
                         if (auto p = game::link_drawn_pos(); p.has_value()) {
                           char b[24]{};
                           std::snprintf(b, sizeof(b), "%.2f", p->x);
                           out.append(b);
                         } else {
                           out.append("N/A");
                         }
                       })
        .dynamic_value("y",
                       [](void*, StringSink& out) noexcept {
                         if (auto p = game::link_drawn_pos(); p.has_value()) {
                           char b[24]{};
                           std::snprintf(b, sizeof(b), "%.2f", p->y);
                           out.append(b);
                         } else {
                           out.append("N/A");
                         }
                       })
        .dynamic_value("z",
                       [](void*, StringSink& out) noexcept {
                         if (auto p = game::link_drawn_pos(); p.has_value()) {
                           char b[24]{};
                           std::snprintf(b, sizeof(b), "%.2f", p->z);
                           out.append(b);
                         } else {
                           out.append("N/A");
                         }
                       })
        .dynamic_value("jump height",
                       [](void*, StringSink& out) noexcept {
                         if (auto p = game::link_js_height_ptr(); p.valid()) {
                           char b[24]{};
                           std::snprintf(b, sizeof(b), "%.2f", p.read().value_or(0.0f));
                           out.append(b);
                         } else {
                           out.append("N/A");
                         }
                       })
        .end_group()
        .dynamic_value("current age",
                       [](void*, StringSink& out) noexcept {
                         const int a = age_feature().current();
                         out.append(a == kAgeChild ? "child" : (a == kAgeAdult ? "adult" : "N/A"));
                       })
        .dynamic_value("map",
                       [](void*, StringSink& out) noexcept {
                         if (auto gd = game::active_gamedata(); gd.has_value()) {
                           if (auto m = gd->get_str(game::field::kCurrentMap);
                               m.has_value() && !m->empty()) {
                             out.append(m->view());
                             return;
                           }
                         }
                         out.append("N/A");
                       })
        .dynamic_value("hookshot storage",
                       [](void*, StringSink& out) noexcept {
                         if (auto hs = hsstore_feature().read_state(); hs.has_value())
                           out.append(hs->stored ? "stored" : (hs->active ? "active" : "no"));
                         else
                           out.append("N/A");
                       })
        .footer_rows(8);
  });

  // 2. inventory (exact master 7 top-level submenus).
  root.submenu("inventory", [](app::MenuBuilder& inv) {
    auto add_inv_check = [](app::MenuBuilder& m, const inv_item_t* p,
                            std::string_view override_lbl = {}) {
      const std::string_view lbl = override_lbl.empty() ? std::string_view(p->label) : override_lbl;
      m.check(lbl, get_inv_item, set_inv_item, const_cast<inv_item_t*>(p));
      if (const auto pic = icon_for_label(p->label); pic != render::GamePic::None)
        m.icon(pic);
    };
    auto add_flag_check = [](app::MenuBuilder& m, const flag_t* p,
                             std::string_view override_lbl = {},
                             render::GamePic pic = render::GamePic::None) {
      const std::string_view lbl = override_lbl.empty() ? std::string_view(p->label) : override_lbl;
      m.check(lbl, get_flag_item, set_flag_item, const_cast<flag_t*>(p));
      if (pic != render::GamePic::None)
        m.icon(pic);
    };
    auto add_pouch_check = [](app::MenuBuilder& m, const pouch_one_t* p) {
      m.check(p->label, get_pouch_one, set_pouch_one, const_cast<pouch_one_t*>(p));
      if (const auto pic = icon_for_label(p->label); pic != render::GamePic::None)
        m.icon(pic);
    };

    inv.submenu("items", [&](app::MenuBuilder& items) {
      items.submenu("child items", [&](app::MenuBuilder& sub) {
        for (int i = 0; i < data_n_items; ++i) {
          const auto* p = &data_items[i];
          const std::string_view lbl(p->label);
          if (lbl == "deku sticks" || lbl == "boomerang" || lbl == "fairy slingshot" ||
              lbl == "slingshot" || lbl == "magic beans" || lbl == "magic bean") {
            add_inv_check(sub, p);
          }
        }
        sub.submenu("child trade item", [&](app::MenuBuilder& tr) {
          for (int i = 0; i < data_n_trade_child; ++i)
            add_pouch_check(tr, &data_trade_child[i]);
        });
      });
      items.submenu("adult items", [&](app::MenuBuilder& sub) {
        for (int i = 0; i < data_n_items; ++i) {
          const auto* p = &data_items[i];
          const std::string_view lbl(p->label);
          if (lbl == "fairy bow" || lbl == "bow" || lbl == "megaton hammer" || lbl == "hammer" ||
              lbl == "fire arrow" || lbl == "arrow fire" || lbl == "ice arrow" ||
              lbl == "arrow ice" || lbl == "light arrow" || lbl == "arrow light" ||
              lbl == "hookshot" || lbl == "longshot") {
            add_inv_check(sub, p);
          }
        }
        sub.submenu("adult trade item", [&](app::MenuBuilder& tr) {
          for (int i = 0; i < data_n_trade_adult; ++i)
            add_pouch_check(tr, &data_trade_adult[i]);
        });
      });
      items.submenu("universal", [&](app::MenuBuilder& sub) {
        for (int i = 0; i < data_n_items; ++i) {
          const auto* p = &data_items[i];
          const std::string_view lbl(p->label);
          if (lbl == "bombs" || lbl == "bombchus" || lbl == "deku nuts" || lbl == "din's fire" ||
              lbl == "farore's wind" || lbl == "nayru's love" || lbl == "ocarina") {
            add_inv_check(sub, p);
          }
        }
        static constexpr std::string_view kBottleLabels[5] = {
            "bottle a", "bottle b", "bottle c", "bottle d", "bottle e"};
        for (int i = 0; i < 5; ++i) {
          const auto* p = &data_bottles[i];
          sub.check(kBottleLabels[i], get_bottle, set_bottle, const_cast<bottle_t*>(p))
              .icon(render::GamePic::Bottle);
        }
      });
    });

    inv.submenu("ammo", [](app::MenuBuilder& sub) {
      constexpr std::array<render::GamePic, 7> kAmmoIcons = {
          render::GamePic::Stick, render::GamePic::Nut,     render::GamePic::Seed,
          render::GamePic::Bomb,  render::GamePic::Arrow,   render::GamePic::Bombchu,
          render::GamePic::Bean,
      };
      for (int i = 0; i < data_n_ammo; ++i) {
        const auto* p = &data_ammo[i];
        sub.dynamic_value(
               p->label,
               [](void* ctx, StringSink& out) noexcept {
                 const auto* am = static_cast<const ammo_t*>(ctx);
                 auto gd = game::active_gamedata();
                 const i32 cur = gd.has_value() ? gd->get_int(am->count).value_or(0) : 0;
                 out.append_int(cur);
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
               })
            .hint("d-left/right: adjust   {bind_select}: fill");
        if (i < static_cast<int>(kAmmoIcons.size()))
          sub.icon(kAmmoIcons[static_cast<usize>(i)]);
        if (auto* pg = app::menu_system().page(sub.page_id()); pg && !pg->items.empty()) {
          if (auto* dv = std::get_if<app::DynamicValueData>(&pg->items.back().data)) {
            dv->on_change = [](int delta, void* ctx) noexcept {
              const auto* am = static_cast<const ammo_t*>(ctx);
              if (auto gd = game::active_gamedata(); gd.has_value()) {
                const i32 cap = am->cap ? gd->get_int(am->cap).value_or(am->fixed) : am->fixed;
                const i32 hi = cap > 0 ? cap : 99;
                i32 v = gd->get_int(am->count).value_or(0) + delta;
                if (v < 0) v = hi;
                if (v > hi) v = 0;
                gd->set_int(am->count, v);
                if (v > 0 && am->acquired)
                  (void)gd->set_bool(am->acquired, true);
                game::pouch_refresh_ui();
              }
            };
          }
        }
      }
    });

    inv.submenu("equipment items", [&](app::MenuBuilder& sub) {
      sub.heading("swords");
      for (int i = 0; i < data_n_gear; ++i) {
        const auto* p = &data_gear[i];
        const std::string_view l(p->label);
        if (l.find("sword") != std::string_view::npos || l.find("knife") != std::string_view::npos)
          add_inv_check(sub, p);
      }
      sub.heading("shields");
      for (int i = 0; i < data_n_gear; ++i) {
        const auto* p = &data_gear[i];
        if (std::string_view(p->label).find("shield") != std::string_view::npos)
          add_inv_check(sub, p);
      }
      sub.heading("tunics");
      for (int i = 0; i < data_n_gear; ++i) {
        const auto* p = &data_gear[i];
        if (std::string_view(p->label).find("tunic") != std::string_view::npos)
          add_inv_check(sub, p);
      }
      sub.heading("boots");
      for (int i = 0; i < data_n_gear; ++i) {
        const auto* p = &data_gear[i];
        if (std::string_view(p->label).find("boots") != std::string_view::npos)
          add_inv_check(sub, p);
      }
      sub.heading("other");
      for (int i = 0; i < data_n_gear; ++i) {
        const auto* p = &data_gear[i];
        const std::string_view l(p->label);
        if (l.find("lens") != std::string_view::npos)
          add_inv_check(sub, p, "lenses of truth");
      }
      add_flag_check(sub, &data_agony, "echo gem", render::GamePic::Agony);
      sub.submenu("mask slot", [&](app::MenuBuilder& ms) {
            for (int i = 0; i < data_n_masks; ++i)
              add_pouch_check(ms, &data_masks[i]);
          })
          .submenu("amiibo mask", [&](app::MenuBuilder& am) {
            for (int i = 0; i < data_n_amiibo_masks; ++i)
              add_pouch_check(am, &data_amiibo_masks[i]);
          })
          .end_group();
    });

    inv.submenu("collection", [&](app::MenuBuilder& sub) {
      sub.heading("quest rewards");
      for (int i = 0; i < data_n_gear; ++i) {
        const auto* p = &data_gear[i];
        if (std::string_view(p->label).find("ocarina") != std::string_view::npos)
          add_inv_check(sub, p);
      }
      sub.heading("strength upgrades");
      for (usize i = 0; i < game::kUpgrades.size(); ++i) {
        const auto kind = static_cast<game::UpgradeKind>(i);
        const auto* u = &game::kUpgrades[i];
        if (u->name == "strength" || u->name == "gauntlets" || u->name == "bracelet") {
          sub.dynamic_value(
              u->name,
              [](void* ctx, StringSink& out) noexcept {
                const auto k = static_cast<game::UpgradeKind>(reinterpret_cast<uptr>(ctx));
                const auto& def = game::kUpgrades[static_cast<usize>(k)];
                const i32 lvl = game::upgrade_level(k);
                out.append((lvl >= 0 && lvl < static_cast<i32>(def.n_levels))
                               ? def.level_names[static_cast<usize>(lvl)]
                               : "?");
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
              }).icon(render::GamePic::Gauntlets);
        }
      }
      sub.heading("capacity upgrades");
      for (usize i = 0; i < game::kUpgrades.size(); ++i) {
        const auto kind = static_cast<game::UpgradeKind>(i);
        const auto* u = &game::kUpgrades[i];
        if (u->name != "strength" && u->name != "gauntlets" && u->name != "bracelet") {
          sub.dynamic_value(
              u->name,
              [](void* ctx, StringSink& out) noexcept {
                const auto k = static_cast<game::UpgradeKind>(reinterpret_cast<uptr>(ctx));
                const auto& def = game::kUpgrades[static_cast<usize>(k)];
                const i32 lvl = game::upgrade_level(k);
                out.append((lvl >= 0 && lvl < static_cast<i32>(def.n_levels))
                               ? def.level_names[static_cast<usize>(lvl)]
                               : "?");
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
          if (u->name == "wallet") sub.icon(render::GamePic::Wallet);
          else if (u->name == "bomb bag") sub.icon(render::GamePic::BombBag);
          else if (u->name == "quiver") sub.icon(render::GamePic::Quiver);
          else if (u->name == "bullet bag") sub.icon(render::GamePic::BulletBag);
          else if (u->name == "stick bag") sub.icon(render::GamePic::StickBag);
          else if (u->name == "nut bag") sub.icon(render::GamePic::NutBag);
          else if (u->name == "scale") sub.icon(render::GamePic::Scale);
        }
      }
      sub.heading("fairy upgrades");
      add_flag_check(sub, &data_double_defense, "double defense", render::GamePic::Defense);
      sub.end_group();
    });

    inv.submenu("quest items", [&](app::MenuBuilder& sub) {
      sub.heading("spiritual stones");
      for (int i = 0; i < 3 && i < data_n_quest_items; ++i)
        add_flag_check(sub, &data_quest_items[i]);
      sub.heading("medallions");
      for (int i = 3; i < data_n_quest_items; ++i)
        add_flag_check(sub, &data_quest_items[i]);
      sub.end_group();
    });

    inv.submenu("songs", [&](app::MenuBuilder& sub) {
      sub.heading("normal songs");
      for (int i = 0; i < 7 && i < data_n_songs; ++i)
        add_flag_check(sub, &data_songs[i]);
      sub.heading("warp songs");
      for (int i = 7; i < data_n_songs; ++i)
        add_flag_check(sub, &data_songs[i]);
      sub.end_group();
    });

    inv.submenu("dungeon items", [&](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_dungeons; ++i) {
        const auto& d = data_dungeons[i];
        sub.submenu(d.label, [&](app::MenuBuilder& dm) {
          for (int k = 0; k < 3; ++k) {
            if (d.items[k].label)
              add_flag_check(dm, &d.items[k]);
          }
          // Attach matching dungeon small keys inside its own dungeon submenu (master layout).
          for (int sk = 0; sk < data_n_small_keys; ++sk) {
            if (std::string_view(data_small_keys[sk].label) == std::string_view(d.label)) {
              const auto* kp = &data_small_keys[sk];
              dm.dynamic_value(
                  "small keys",
                  [](void* ctx, StringSink& out) noexcept {
                    const auto* num = static_cast<const number_t*>(ctx);
                    auto gd = game::active_gamedata();
                    out.append_int(gd.has_value() ? gd->get_int(num->hash).value_or(0) : 0);
                  },
                  const_cast<number_t*>(kp), true,
                  [kp]() noexcept {
                    if (auto gd = game::active_gamedata(); gd.has_value())
                      gd->set_int(kp->hash, (gd->get_int(kp->hash).value_or(0) + 1) % 10);
                  });
              if (auto* pg = app::menu_system().page(dm.page_id()); pg && !pg->items.empty()) {
                if (auto* dv = std::get_if<app::DynamicValueData>(&pg->items.back().data)) {
                  dv->on_change = [](int delta, void* ctx) noexcept {
                    const auto* num = static_cast<const number_t*>(ctx);
                    if (auto gd = game::active_gamedata(); gd.has_value()) {
                      i32 v = gd->get_int(num->hash).value_or(0) + delta;
                      if (v < 0) v = 9;
                      if (v > 9) v = 0;
                      gd->set_int(num->hash, v);
                    }
                  };
                }
              }
              break;
            }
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
