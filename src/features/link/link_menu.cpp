#include "features/link/link_menu.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <utility>

#include "app/lang.hpp"
#include "app/job_queue.hpp"
#include "app/remote_args.hpp"
#include "app/ui/builder.hpp"
#include "core/containers.hpp"
#include "core/hash.hpp"
#include "core/string.hpp"
#include "features/link/age.hpp"
#include "features/link/hsstore.hpp"
#include "features/views/watches.hpp"
#include "game/data_lookup.hpp"
#include "game/env.hpp"
#include "game/gamedata.hpp"
#include "game/generated/data.h"
#include "game/link.hpp"
#include "game/pouch.hpp"
#include "platform/log.hpp"
#include "render/ui_frame.hpp"

namespace gz::features {

namespace {

using render::GamePic;

constexpr i32 kUnknown = std::numeric_limits<i32>::min();

constexpr std::string_view kOptionHint = "d-left/right or L: change";

// --- field helpers ------------------------------------------------------------------------------

// A field of any of the simple types, as a number (a bool is 0 or 1).
std::optional<i32> field_get(const field_t& f) noexcept {
  const auto gd = game::active_gamedata();
  if (!gd.has_value())
    return std::nullopt;
  switch (f.type) {
    case FT_INT:
      return gd->get_int(f.hash);
    case FT_BOOL:
      return gd->get_bool(f.hash).transform([](bool b) { return b ? 1 : 0; });
    case FT_ENUM:
      return gd->get_enum(f.hash).transform([](u32 v) { return static_cast<i32>(v); });
    default:
      return std::nullopt;
  }
}

void field_set(const field_t& f, i32 value) noexcept {
  const auto gd = game::active_gamedata();
  if (!gd.has_value())
    return;
  switch (f.type) {
    case FT_INT:
      gd->set_int(f.hash, value);
      break;
    case FT_BOOL:
      (void)gd->set_bool(f.hash, value != 0);
      break;
    case FT_ENUM:
      (void)gd->set_enum(f.hash, static_cast<u32>(value));
      break;
    default:
      break;
  }
}

void set_int(u32 hash, i32 value) noexcept { (void)game::gd_set<i32>(hash, value); }
void set_bool(u32 hash, bool value) noexcept { (void)game::gd_set<bool>(hash, value); }
std::optional<bool> get_bool(u32 hash) noexcept { return game::gd_get<bool>(hash); }
std::optional<u32> get_enum(u32 hash) noexcept { return game::gd_get<u32>(hash); }

// Sets an item's IsGet flag (0: it has none).
void mark_acquired(u32 is_get) noexcept {
  if (is_get)
    set_bool(is_get, true);
}

i32 int_or_unknown(u32 hash) noexcept { return game::gd_get<i32>(hash).value_or(kUnknown); }

u32 prefixed_hash(std::string_view prefix, std::string_view item, std::string_view suffix) noexcept {
  FixedString<160> name(prefix);
  name.cat(item, suffix);
  return murmur3(name.view());
}

u32 stock_hash(std::string_view item) noexcept {
  return prefixed_hash("PouchData.", item, ".StockNum");
}
u32 is_get_hash(std::string_view item) noexcept { return prefixed_hash("IsGet.", item, ""); }

// --- queued pouch work (one game call a frame, as the game's own event nodes) -----------------

enum class JobKind : u8 { Gear = 2, Unequip, Refresh, Upgrade, Ocarina, Containers = 0x20 };

app::JobKey job_key(JobKind kind, u32 n) noexcept { return app::make_job_key(std::to_underlying(kind), n); }

constexpr i32 kEquipSlotOcarina = 0xD;  // EquipOcarina

const char* job_item(const app::JobState& st, usize arg) noexcept {
  return reinterpret_cast<const char*>(static_cast<uptr>(st.args[arg]));
}

u64 job_arg(const char* item) noexcept { return static_cast<u64>(reinterpret_cast<uptr>(item)); }

app::JobStatus job_refresh(app::JobState& st) noexcept {
  (void)game::ui_refresh_now(static_cast<u32>(st.args[0]));
  return app::JobStatus::Done;
}

void refresh_screen(u32 vtable_off) noexcept {
  (void)app::job_queue().submit(job_key(JobKind::Refresh, vtable_off), job_refresh, {vtable_off, 0, 0, 0});
}

void refresh_hud_screen() noexcept {
  if (const auto& env = game::active_env(); env)
    refresh_screen(env.build->vt_hud);
}

// The pouch and PlayerStatus.Equip* are only data: Link's usable gear is created by the game's
// EquipSlot(component, slot) and taken off by the full re-apply once the slot is empty. Only
// ocarinas use this. Steps: 0 change the data, 1 create / take off the gear, 2 tidy up and
// redraw the HUD. args: item, remove.
app::JobStatus job_gear(app::JobState& st) noexcept {
  const char* item = job_item(st, 0);
  const bool remove = st.args[1] != 0;
  const auto gd = game::active_gamedata();
  switch (st.step) {
    case 0: {
      if (gd.has_value()) {
        const auto equipped = gd->get_str(GD_STR_OCARINA);
        if (!remove)
          (void)gd->set_str(GD_STR_OCARINA, item);
        else if (equipped.has_value() && equipped->view() == std::string_view(item))
          (void)gd->set_str(GD_STR_OCARINA, "");
      }
      if (remove)
        (void)game::pouch_remove_now(item);
      else
        (void)game::pouch_add_now(item, false);
      return app::JobStatus::Continue;
    }
    case 1:
      if (remove) {
        const uptr owner = game::link_equip_owner();
        if (!owner) {
          platform::log_printf("%s: owner of Link's equipment not found", item);
          return app::JobStatus::Done;
        }
        game::equip_all_now(owner);
      } else {
        const uptr component = game::link_equip_component();
        if (!component) {
          platform::log_printf("%s: Link's equipment component not found", item);
          return app::JobStatus::Done;
        }
        game::equip_slot_now(component, kEquipSlotOcarina);
      }
      return app::JobStatus::Continue;
    default:
      if (remove)
        set_bool(is_get_hash(item), false);
      (void)game::hud_refresh_now();
      platform::log_printf("%s %s: done", remove ? "remove" : "give", item);
      return app::JobStatus::Done;
  }
}

void pouch_gear(const char* item, bool remove) noexcept {
  (void)app::job_queue().submit(job_key(JobKind::Gear, murmur3(item)), job_gear,
                                {job_arg(item), remove ? 1u : 0u, 0, 0});
}

// --- the ocarina choice ---------------------------------------------------------------------------

enum : i32 { kOcarinaNone, kOcarinaFairy, kOcarinaTime };
constexpr std::array<const char*, 3> kOcarinaItems = {nullptr, "Item_Ocarina_Fairy",
                                                      "Item_Ocarina_Time"};
constexpr std::array<std::string_view, 3> kOcarinaNames = {"none", "fairy ocarina",
                                                           "ocarina of time"};
constinit i32 g_ocarina_wanted = 0;

bool ocarina_busy() noexcept {
  const auto& q = app::job_queue();
  return q.is_pending(job_key(JobKind::Ocarina, 0)) ||
         q.is_pending(job_key(JobKind::Gear, murmur3(kOcarinaItems[kOcarinaFairy]))) ||
         q.is_pending(job_key(JobKind::Gear, murmur3(kOcarinaItems[kOcarinaTime])));
}

i32 pouch_ocarina() noexcept {
  if (ocarina_busy())
    return g_ocarina_wanted;
  if (game::pouch_stock(kOcarinaItems[kOcarinaTime]) > 0)
    return kOcarinaTime;
  return game::pouch_stock(kOcarinaItems[kOcarinaFairy]) > 0 ? kOcarinaFairy : kOcarinaNone;
}

// Decided when it runs (not when chosen), so it starts from what Link holds by then: it queues
// the removal of the other ocarina and then the give, each the full gear sequence.
app::JobStatus job_ocarina(app::JobState& st) noexcept {
  const i32 wanted = static_cast<i32>(st.args[0]);
  for (i32 o = kOcarinaFairy; o <= kOcarinaTime; ++o) {
    if (o != wanted && game::pouch_stock(kOcarinaItems[static_cast<usize>(o)]) > 0)
      pouch_gear(kOcarinaItems[static_cast<usize>(o)], true);
  }
  if (wanted && game::pouch_stock(kOcarinaItems[static_cast<usize>(wanted)]) <= 0)
    pouch_gear(kOcarinaItems[static_cast<usize>(wanted)], false);
  return app::JobStatus::Done;
}

void set_ocarina(i32 choice) noexcept {
  if (choice < kOcarinaNone || choice > kOcarinaTime)
    return;
  // The D-pad (where the ocarina goes) only exists once the Navi tutorial has been seen.
  if (choice > 0)
    set_bool(data_action_guide_navi, true);
  g_ocarina_wanted = choice;
  (void)app::job_queue().submit(job_key(JobKind::Ocarina, 0), job_ocarina,
                                {static_cast<u64>(choice), 0, 0, 0});
}

// --- taking worn gear off -----------------------------------------------------------------------

// Steps: 0 empty the slot and re-apply Link's gear, 1 redraw the HUD. args: slot, item.
app::JobStatus job_unequip(app::JobState& st) noexcept {
  const u32 slot = static_cast<u32>(st.args[0]);
  const char* item = job_item(st, 1);
  if (st.step == 0) {
    const auto gd = game::active_gamedata();
    const auto worn = gd.has_value() ? gd->get_str(slot) : std::nullopt;
    if (!worn.has_value() || worn->view() != std::string_view(item))
      return app::JobStatus::Done;
    (void)gd->set_str(slot, "");
    const uptr owner = game::link_equip_owner();
    if (!owner)
      return app::JobStatus::Done;
    game::equip_all_now(owner);
    return app::JobStatus::Continue;
  }
  (void)game::hud_refresh_now();
  return app::JobStatus::Done;
}

void pouch_unequip(u32 str_slot, const char* item) noexcept {
  (void)app::job_queue().submit(job_key(JobKind::Unequip, murmur3(item)), job_unequip,
                                {str_slot, job_arg(item), 0, 0});
}

// --- item buttons -------------------------------------------------------------------------------

// The item wheel keeps its own copy of the buttons and writes it back when it closes, so a clear
// is repeated for a while.
constexpr u32 kButtonWatchFrames = 120 * kGameFps;
struct ButtonWatch {
  u32 choice = 0;  // murmur3 of the choice to keep off the buttons; 0 = unused
  u32 until = 0;   // game frame counter
};
constinit std::array<ButtonWatch, 8> g_button_watch{};

void pouch_clear_buttons(const char* choice) noexcept {
  const u32 hash = murmur3(choice);
  ButtonWatch* target = nullptr;
  for (auto& w : g_button_watch) {
    if (w.choice == hash) {
      target = &w;
      break;
    }
    if (!w.choice && !target)
      target = &w;
  }
  if (target)
    *target = {hash, game::frame_counter() + kButtonWatchFrames};
}

void pouch_clear_buttons_cancel(const char* choice) noexcept {
  const u32 hash = murmur3(choice);
  for (auto& w : g_button_watch) {
    if (w.choice == hash)
      w.choice = 0;
  }
}

// Every item button holding one of `old_items` (their button names' hashes) gets `replacement`.
// True if any did.
bool replace_on_item_buttons(std::span<const u32> old_items, u32 replacement) noexcept;

void pouch_frame() noexcept {
  const u32 now = game::frame_counter();
  constexpr u32 kEmpty = "Empty"_mmh3;
  bool changed = false;
  for (auto& w : g_button_watch) {
    if (!w.choice)
      continue;
    if (static_cast<i32>(now - w.until) > 0) {
      w.choice = 0;
      continue;
    }
    changed |= replace_on_item_buttons(std::span<const u32>(&w.choice, 1), kEmpty);
  }
  if (changed)
    refresh_hud_screen();
}

// Every item button holding one of `old_items` (their button names' hashes) gets `replacement`.
// True if any did.
bool replace_on_item_buttons(std::span<const u32> old_items, u32 replacement) noexcept {
  bool changed = false;
  for (const u32 slot : game::kButtonSlotHashes) {
    for (const u32 old : old_items) {
      if (get_enum(slot) == old) {
        if (const auto gd = game::active_gamedata(); gd.has_value())
          (void)gd->set_enum(slot, replacement);
        changed = true;
      }
    }
  }
  return changed;
}

// --- upgrades -------------------------------------------------------------------------------------

constexpr usize kUpgradeCount = static_cast<usize>(game::UpgradeKind::Count);
constinit std::array<i32, kUpgradeCount> g_pending_level{};

app::JobKey upgrade_key(game::UpgradeKind u) noexcept {
  return job_key(JobKind::Upgrade, std::to_underlying(u));
}

// The level last asked for if still queued, else the pouch's.
i32 upgrade_now(game::UpgradeKind u) noexcept {
  if (app::job_queue().is_pending(upgrade_key(u)))
    return g_pending_level[std::to_underlying(u)];
  return game::upgrade_level(u);
}

// Removes the upgrade's other items, then adds the missing ones, one per frame; then writes the
// capacity and redraws the HUD. args: upgrade, level, the item counter (two passes: remove, add).
app::JobStatus job_upgrade(app::JobState& st) noexcept {
  const auto upgrade = static_cast<game::UpgradeKind>(st.args[0]);
  const usize level = static_cast<usize>(st.args[1]);
  const auto& def = game::kUpgrades[std::to_underlying(upgrade)];
  std::array<std::string_view, 8> items{};
  const usize n_items = game::upgrade_pouch_items(upgrade, items);
  while (st.args[2] < 2 * n_items) {
    const usize k = static_cast<usize>(st.args[2]++);
    const bool removing_pass = k < n_items;
    const std::string_view item = items[k % n_items];
    const bool wanted = game::upgrade_level_has(upgrade, level, item);
    const i32 stock = game::pouch_stock(item);
    if (removing_pass && !wanted && stock > 0) {
      (void)game::pouch_remove_now(item);
      set_bool(is_get_hash(item), false);
      return app::JobStatus::Continue;
    }
    if (!removing_pass && wanted && stock == 0) {
      (void)game::pouch_add_now(item, false);
      return app::JobStatus::Continue;
    }
  }
  if (def.capacity_hash)
    set_int(def.capacity_hash, def.capacity[level]);
  (void)game::hud_refresh_now();
  platform::log_printf("%.*s = %.*s", static_cast<int>(def.name.size()), def.name.data(),
                       static_cast<int>(def.level_names[level].size()),
                       def.level_names[level].data());
  return app::JobStatus::Done;
}

void upgrade_set(game::UpgradeKind u, i32 level) noexcept {
  const usize idx = std::to_underlying(u);
  if (idx >= kUpgradeCount || level < 0 || level >= static_cast<i32>(game::kUpgrades[idx].n_levels))
    return;
  g_pending_level[idx] = level;
  (void)app::job_queue().submit(upgrade_key(u), job_upgrade,
                                {static_cast<u64>(idx), static_cast<u64>(level), 0, 0});
}

// Link/Abilities/Strength (None, Low, Middle, High): the best of the bracelet and the gauntlets.
void write_strength(i32 bracelet, i32 gauntlets) noexcept {
  const i32 strength = gauntlets > 0 ? 1 + gauntlets : (bracelet > 0 ? 1 : 0);
  if (const auto gd = game::active_gamedata(); gd.has_value())
    (void)gd->set_enum(data_strength.hash, data_strength_values[strength]);
}

void set_upgrade(game::UpgradeKind u, i32 level) noexcept {
  upgrade_set(u, level);
  // the ability fields the game's own upgrades write (level < 3: within the data tables)
  if (u == game::UpgradeKind::Gauntlets && level < 3) {
    write_strength(upgrade_now(game::UpgradeKind::Bracelet), level);
  } else if (u == game::UpgradeKind::Scale && level < 3 && level >= 0) {
    if (const auto gd = game::active_gamedata(); gd.has_value())
      (void)gd->set_float(data_diving_depth.hash, data_scale_depths[level]);
  }
}

// --- number rows ----------------------------------------------------------------------------------

// A GameData-backed integer row with optional cap hash / fixed max / IsGet hash / fill notice.
struct GdNumSpec {
  u32 hash = 0;
  u32 cap_hash = 0;
  i32 fixed_max = 0;
  u32 acquired = 0;
};

void add_gd_number(app::MenuBuilder& m, std::string_view label, const GdNumSpec& spec,
                   GamePic pic = GamePic::None, bool has_fill = true) noexcept {
  const u32 h = spec.hash;
  const u32 cap_h = spec.cap_hash;
  const i32 fmax = spec.fixed_max;
  const u32 acq = spec.acquired;
  app::SmallFn<i32(), 16> max{};
  if (cap_h)
    max = [cap_h]() noexcept { return int_or_unknown(cap_h); };
  else if (fmax)
    max = [fmax]() noexcept { return fmax; };
  app::SmallAction<16> fill{};
  if (has_fill) {
    // Capture <= 16 B: u32 + u32 + i32 = 12 B.
    fill = [h, cap_h, fmax]() noexcept {
      const i32 c = cap_h ? int_or_unknown(cap_h) : fmax;
      if (c != kUnknown) {
        set_int(h, c);
        if (h == game::field::kRupees)
          render::post_notice("wallet filled");
      }
    };
  }
  m.number(
      label, [h]() noexcept { return int_or_unknown(h); },
      [h, acq](i32 value) noexcept {
        set_int(h, value);
        if (acq && value > 0)
          mark_acquired(acq);
      },
      0, max, fill);
  if (pic != GamePic::None)
    m.icon(pic);
}

// --- pictures -------------------------------------------------------------------------------------

// Positional picture arrays matching generated data table order (entry 0 is "none").
constexpr std::array<GamePic, 3> kOcarinaPictures = {GamePic::OcarinaFairy, GamePic::OcarinaFairy,
                                                     GamePic::OcarinaTime};
constexpr std::array<GamePic, 3> kHookshotPictures = {GamePic::Hookshot, GamePic::Hookshot,
                                                      GamePic::Longshot};
constexpr std::array<GamePic, 4> kBigSwordPictures = {GamePic::SwordGiant, GamePic::SwordGiant,
                                                      GamePic::SwordBroken, GamePic::SwordBiggoron};
constexpr std::array<GamePic, 3> kGauntletPictures = {GamePic::Gauntlets, GamePic::Gauntlets,
                                                      GamePic::GauntletsGold};
constexpr std::array<GamePic, 3> kScalePictures = {GamePic::Scale, GamePic::Scale,
                                                   GamePic::ScaleGold};
constexpr std::array<GamePic, 3> kMagicPictures = {GamePic::Magic, GamePic::Magic,
                                                   GamePic::MagicDouble};
constexpr std::array<GamePic, 4> kChildTradePictures = {GamePic::None, GamePic::WeirdEgg,
                                                        GamePic::Cucco, GamePic::ZeldaLetter};
constexpr std::array<GamePic, 12> kAdultTradePictures = {
    GamePic::None,         GamePic::PocketEgg,    GamePic::PocketCucco, GamePic::Cojiro,
    GamePic::OddMushroom,  GamePic::OddPotion,    GamePic::PoacherSaw,  GamePic::BrokenSword,
    GamePic::Prescription, GamePic::EyeballFrog,  GamePic::EyeDrops,    GamePic::ClaimCheck};
// data_masks' and data_amiibo_masks' order
constexpr std::array<GamePic, 9> kMaskPictures = {
    GamePic::None,      GamePic::MaskKeaton, GamePic::MaskSkull,  GamePic::MaskSpooky,
    GamePic::MaskBunny, GamePic::MaskGoron,  GamePic::MaskZora,   GamePic::MaskGerudo,
    GamePic::MaskTruth};
constexpr std::array<GamePic, 3> kAmiiboMaskPictures = {GamePic::None, GamePic::MaskFairyKid,
                                                        GamePic::MaskPrincess};
// data_bottle_names' order (entry 0 is "none")
constexpr std::array<GamePic, 14> kBottlePictures = {
    GamePic::Bottle,          GamePic::Bottle,         GamePic::BottleRedPotion,
    GamePic::PotionGreen,     GamePic::BottleBluePotion, GamePic::BottleBlueFire,
    GamePic::BottleFish,      GamePic::BottleLetter,   GamePic::BottleBigPoe,
    GamePic::BottlePoe,       GamePic::BottleBug,      GamePic::BottleFairy,
    GamePic::BottleMilk,      GamePic::BottleHalfMilk};
// data_ammo's order
constexpr std::array<GamePic, 7> kAmmoPictures = {
    GamePic::Stick, GamePic::Nut, GamePic::Seed, GamePic::Bomb, GamePic::Arrow, GamePic::Bombchu,
    GamePic::Bean};

// --- inventory: owned items and gear --------------------------------------------------------------

bool get_owned(const inv_item_t* item) noexcept {
  const auto v = field_get(item->owned);
  return v.has_value() && *v > 0;
}

// Ticked: owned + acquired (the item screen needs both). Unticked: also taken off Link if he wears
// it, and off the item buttons.
void set_owned(const inv_item_t* item, bool on) noexcept {
  field_set(item->owned, on ? 1 : 0);
  if (on) {
    mark_acquired(item->acquired);
    if (item->button)
      pouch_clear_buttons_cancel(item->button);
  } else {
    if (item->worn_slot)
      pouch_unequip(item->worn_slot, item->worn_item);
    if (item->button)
      pouch_clear_buttons(item->button);
  }
}

// The business scrub seed: one in the pouch, StockNum 1 and IsGet, as a trade item.
constexpr std::string_view kScrubSeed = "Item_ScrubBusinessSeed";

// The Stone of Agony is a pouch item here, Item_AgonyStone, held like the lens: its pouch stock
// and IsGet (the "Stone of Agony equipped" flag did nothing).
const inv_item_t* agony_stone() noexcept {
  static constexpr inv_item_t kAgony = {{}, IK_OWNED, {0xF3B14CE2u, FT_INT}, 0xDD587ED8u, {}, 0, {}};
  return &kAgony;
}

// Trade slots and masks: one item at a time; trading switches an item button holding the old one.
// Choice 0 is "none".
constexpr usize kMaxChoices = 16;
struct TradeSlot {
  const pouch_one_t* items = nullptr;
  i32 n = 0;
  std::array<std::string_view, kMaxChoices> names{};
  std::span<const GamePic> pictures{};
};
enum : usize { kSlotChildTrade, kSlotAdultTrade, kSlotMasks, kSlotAmiibo, kSlotCount };
constinit std::array<TradeSlot, kSlotCount> g_slots{};

i32 get_trade(const TradeSlot* s) noexcept {
  for (i32 i = 0; i < s->n; ++i) {
    if (int_or_unknown(stock_hash(s->items[i].item)) > 0)
      return i + 1;
  }
  return 0;
}

void set_trade(const TradeSlot* s, i32 choice) noexcept {
  FixedVec<u32, kMaxChoices> old_buttons{};
  for (i32 i = 0; i < s->n; ++i) {
    const pouch_one_t& it = s->items[i];
    const i32 stock = int_or_unknown(stock_hash(it.item));
    if (i + 1 != choice && stock != kUnknown && stock > 0) {
      set_int(stock_hash(it.item), 0);
      set_bool(is_get_hash(it.item), false);
      if (it.button && !old_buttons.full())
        old_buttons.push_back(murmur3(std::string_view(it.button)));
    }
  }
  const pouch_one_t* chosen = choice > 0 && choice <= s->n ? &s->items[choice - 1] : nullptr;
  if (chosen) {
    set_int(stock_hash(chosen->item), 1);
    set_bool(is_get_hash(chosen->item), true);
  }
  const u32 replacement =
      murmur3(chosen && chosen->button ? std::string_view(chosen->button) : "Empty");
  if (!old_buttons.empty() && replace_on_item_buttons(old_buttons, replacement))
    refresh_hud_screen();
}

// Owned items that are one choice (hookshot / longshot, the big swords). One that goes is also
// taken off Link if he wears it.
struct ItemGroup {
  std::array<const inv_item_t*, 3> items{};
  i32 n = 0;
};
constinit ItemGroup g_hookshots{};
constinit ItemGroup g_big_swords{};
constexpr std::array<std::string_view, 3> kHookshotNames = {"none", "hookshot", "longshot"};
constexpr std::array<std::string_view, 4> kBigSwordNames = {"none", "giant's knife",
                                                            "broken giant's knife",
                                                            "biggoron's sword"};

i32 get_owned_group(const ItemGroup* g) noexcept {
  for (i32 i = g->n - 1; i >= 0; --i) {  // the best one held
    if (get_owned(g->items[static_cast<usize>(i)]))
      return i + 1;
  }
  return 0;
}

void set_owned_group(const ItemGroup* g, i32 choice) noexcept {
  const inv_item_t* chosen = choice > 0 && choice <= g->n ? g->items[static_cast<usize>(choice - 1)]
                                                          : nullptr;
  const u32 replacement =
      murmur3(chosen && chosen->button ? std::string_view(chosen->button) : "Empty");
  bool changed = false;
  for (i32 i = 0; i < g->n; ++i) {
    const inv_item_t* item = g->items[static_cast<usize>(i)];
    const bool had = get_owned(item);
    field_set(item->owned, item == chosen ? 1 : 0);
    if (item == chosen) {
      mark_acquired(item->acquired);
      if (item->button)
        pouch_clear_buttons_cancel(item->button);
      continue;
    }
    if (had && item->worn_slot)
      pouch_unequip(item->worn_slot, item->worn_item);
    if (had && item->button) {
      // an item button holding the old one gets the new one (or nothing), as with trade items
      pouch_clear_buttons_cancel(item->button);
      const u32 old_button = murmur3(std::string_view(item->button));
      if (replace_on_item_buttons({&old_button, 1}, replacement))
        changed = true;
    }
  }
  if (changed)
    refresh_hud_screen();
}

// --- bottles ----------------------------------------------------------------------------------------

constinit std::array<std::string_view, kMaxChoices> g_bottle_choices{};

i32 get_bottle(usize b) noexcept {
  const bottle_t& bottle = data_bottles[b];
  const auto owned = field_get(bottle.own);
  if (!owned.has_value())
    return -1;
  if (!*owned)
    return 0;
  const auto contents = get_enum(bottle.contents);
  if (!contents.has_value())
    return -1;
  for (const auto [i, value] : std::views::enumerate(game::data::bottle_values())) {
    if (value == *contents)
      return static_cast<i32>(i) + 1;
  }
  return -1;
}

void set_bottle(usize b, i32 choice) noexcept {
  const bottle_t& bottle = data_bottles[b];
  field_set(bottle.own, choice ? 1 : 0);
  set_bool(bottle.available, choice != 0);
  if (choice) {
    if (const auto gd = game::active_gamedata(); gd.has_value())
      (void)gd->set_enum(bottle.contents, data_bottle_values[choice - 1]);
    mark_acquired(data_acquired_bottle);
    mark_acquired(data_bottle_acquired[choice - 1]);
  }
}

// --- flags --------------------------------------------------------------------------------------

bool get_flag(const flag_t* flag) noexcept {
  const auto v = field_get(flag->f[0]);
  return v.has_value() && *v;
}

// Ticked or not, every field of the flag; its IsGet only when ticked; `refresh`: a screen to
// redraw afterwards.
void set_flag(const flag_t* flag, bool on, u32 refresh) noexcept {
  for (const field_t& f : flag->f) {
    if (f.type != FT_NONE)
      field_set(f, on ? 1 : 0);
  }
  if (on)
    mark_acquired(flag->acquired);
  if (refresh)
    refresh_screen(refresh);
}

app::MenuBuilder& add_flag(app::MenuBuilder& m, const flag_t* flag, u32 refresh = 0) noexcept {
  return m.check(flag->label, [flag]() noexcept { return get_flag(flag); },
                 [flag, refresh](bool on) noexcept { set_flag(flag, on, refresh); });
}

// --- numbers ----------------------------------------------------------------------------------------

constexpr i32 kQuartersPerHeart = 4;

i32 get_health() noexcept {
  const auto hp = game::link_health();
  return hp.has_value() ? hp->cur.read().value_or(kUnknown) : kUnknown;
}

i32 max_health() noexcept {
  const auto hp = game::link_health();
  return hp.has_value() ? hp->max.read().value_or(kUnknown) : kUnknown;
}

void set_health(i32 value) noexcept {
  if (const auto hp = game::link_health(); hp.has_value())
    (void)hp->cur.write(value);
}

void fill_health() noexcept {
  const auto hp = game::link_health();
  if (!hp.has_value())
    return;
  if (const auto mx = hp->max.read(); mx.has_value()) {
    (void)hp->cur.write(*mx);
    render::post_notice("health refilled");
  }
}

void hearts_text(i32 quarters, StringSink& out) noexcept {
  static constexpr std::array<std::string_view, 4> kFractions = {"", ".25", ".5", ".75"};
  out.cat(quarters / kQuartersPerHeart, kFractions[static_cast<usize>(quarters & 3)]);
}

// Heart containers: Link's max health (his status object), the save fields (max, and current
// health when it's above the new max), then the HUD redrawn. Held for a second in case the game
// puts its own values back, which is logged.
constexpr i32 kMaxContainers = 20;
constexpr u32 kHoldFrames = 30;
constexpr u32 kLogFrames = 4;  // frames on which the game's values are logged if they differ
constexpr u32 kHudFrame = 2;   // the frame (counting from Link found) the HUD is first redrawn
constexpr u32 kMaxHeartsField = 0xFBE01DA1u;  // save field, quarter hearts
constexpr u32 kLifeField = 0x31AB5580u;       // PlayerStatus.Life, quarter hearts
constexpr app::JobKey kContainersJob = app::make_job_key(std::to_underlying(JobKind::Containers), 0);
constinit i32 g_pending_containers = 0;

void log_health_object(const char* what, uptr value) noexcept {
  const auto& env = game::active_env();
  std::array<u32, 6> w{};
  for (usize i = 0; env && i < w.size(); ++i)
    w[i] = env.mem->read<u32>(value - 8 + i * 4).value_or(0);
  platform::log_printf("hearts: %s object %#lx: %08x %08x | %08x %08x %08x %08x", what,
                       static_cast<unsigned long>(value - 8), w[0], w[1], w[2], w[3], w[4], w[5]);
}

// args[0]: target in quarter hearts; args[1]: frames Link was found on.
app::JobStatus job_containers(app::JobState& st) noexcept {
  const i32 target = static_cast<i32>(st.args[0]);
  const auto hp = game::link_health();
  std::optional<i32> cur, mx;
  if (hp) {
    if (const auto v = hp->cur.read())
      cur = *v;
    if (const auto v = hp->max.read())
      mx = *v;
  }
  if (!cur.has_value() || !mx.has_value()) {
    if (st.step == 0)
      platform::log_printf("hearts: Link's health not found; will keep trying for a second");
    return st.step > kHoldFrames ? app::JobStatus::Done : app::JobStatus::Continue;
  }
  const auto gd = game::active_gamedata();
  const auto field_read = gd ? gd->get_int(kMaxHeartsField) : std::nullopt;
  const auto life_read = gd ? gd->get_int(kLifeField) : std::nullopt;
  const i32 field = field_read.value_or(-1);
  const i32 life = life_read.value_or(-1);
  if (st.args[1] == 0) {  // the first frame Link is found
    log_health_object("current", hp->cur.addr());
    log_health_object("max", hp->max.addr());
    platform::log_printf("hearts: containers %d -> %d (save field %d), health %d (save field %d)",
                         *mx / kQuartersPerHeart, target / kQuartersPerHeart, field, *cur, life);
  } else if ((*mx != target || *cur > target || (field_read && field != target) ||
              (life_read && life > target)) &&
             st.args[1] < kLogFrames) {
    platform::log_printf(
        "hearts: frame %u: the game has max %d, field %d, health %d, field %d (we set %d)",
        st.step, *mx, field, *cur, life, target);
  }
  ++st.args[1];
  // written directly (value and its copy), not through the game's SetInt queue: queued sets
  // while scrolling left an earlier value behind
  (void)hp->max.write(target);
  if (*cur > target)
    (void)hp->cur.write(target);
  if (gd && (!field_read || field != target))
    (void)gd->poke_int(kMaxHeartsField, target);
  if (gd && life_read && life > target)
    (void)gd->poke_int(kLifeField, target);
  if (st.args[1] == kHudFrame || st.step == kHoldFrames)
    (void)game::hud_refresh_now();
  return st.step >= kHoldFrames ? app::JobStatus::Done : app::JobStatus::Continue;
}

i32 get_containers() noexcept {
  if (app::job_queue().is_pending(kContainersJob))
    return g_pending_containers;
  const i32 mx = max_health();
  return mx != kUnknown ? mx / kQuartersPerHeart : kUnknown;
}

void set_containers(i32 containers) noexcept {
  containers = std::max(containers, 1);
  g_pending_containers = containers;
  (void)app::job_queue().submit(kContainersJob, job_containers,
                                {static_cast<u64>(containers * kQuartersPerHeart), 0, 0, 0});
}

void magic_set(i32 value) noexcept {
  if (auto meter = game::link_magic_meter(); meter.valid())
    (void)meter.write(value);
  set_int(game::field::kMagic, value);
}

// --- the menus -------------------------------------------------------------------------------------

// An item by its data label (data_items, then data_gear).
const inv_item_t* find_item(std::string_view label) noexcept {
  for (const inv_item_t& item : game::data::items()) {
    if (std::string_view(item.label) == label)
      return &item;
  }
  for (const inv_item_t& item : game::data::gear()) {
    if (std::string_view(item.label) == label)
      return &item;
  }
  platform::log_printf("menus: no item \"%.*s\"", static_cast<int>(label.size()), label.data());
  return nullptr;
}

app::MenuBuilder& add_choice(app::MenuBuilder& m, std::string_view label,
                             app::SmallFn<i32(), 8> get, app::SmallFn<void(i32), 8> set,
                             std::span<const std::string_view> options) noexcept {
  return m.choice(label, get, set, options).hint(kOptionHint);
}

void add_trade(app::MenuBuilder& m, std::string_view shown, const TradeSlot* s,
               GamePic pic = GamePic::None) noexcept {
  add_choice(m, shown, [s]() noexcept { return get_trade(s); },
             [s](i32 c) noexcept { set_trade(s, c); },
             std::span<const std::string_view>(s->names.data(), static_cast<usize>(s->n) + 1))
      .choice_icons(s->pictures.first(std::min(s->pictures.size(), static_cast<usize>(s->n) + 1)));
  if (pic != GamePic::None)
    m.icon(pic);
}

// The item with data label `label`, shown as `shown`: a checkbox (acquired / owned), or a switch
// (trade slot, ocarina).
void add_item(app::MenuBuilder& m, std::string_view shown, std::string_view label,
              GamePic pic = GamePic::None) noexcept {
  const inv_item_t* item = find_item(label);
  if (!item)
    return;
  switch (item->kind) {
    case IK_ACQUIRED:
      m.check(shown, [item]() noexcept { return get_bool(item->acquired).value_or(false); },
              [item](bool on) noexcept { set_bool(item->acquired, on); });
      break;
    case IK_OWNED:
      m.check(shown, [item]() noexcept { return get_owned(item); },
              [item](bool on) noexcept { set_owned(item, on); });
      break;
    case IK_TRADE_CHILD:
    case IK_TRADE_ADULT:
      add_trade(m, shown,
                &g_slots[item->kind == IK_TRADE_ADULT ? kSlotAdultTrade : kSlotChildTrade], pic);
      return;
    case IK_OCARINA:
      add_choice(m, shown, []() noexcept { return pouch_ocarina(); },
                 [](i32 c) noexcept { set_ocarina(c); }, kOcarinaNames)
          .choice_icons(kOcarinaPictures);
      break;
    default:
      return;
  }
  if (pic != GamePic::None)
    m.icon(pic);
}

void add_owned_group(app::MenuBuilder& m, std::string_view label, ItemGroup* g,
                     std::span<const std::string_view> names,
                     std::span<const GamePic> pics, GamePic icon) noexcept {
  add_choice(m, label, [g]() noexcept { return get_owned_group(g); },
             [g](i32 c) noexcept { set_owned_group(g, c); }, names)
      .choice_icons(pics)
      .icon(icon);
}

void add_upgrade(app::MenuBuilder& m, std::string_view label, game::UpgradeKind u,
                 GamePic pic = GamePic::None) noexcept {
  const auto& def = game::kUpgrades[std::to_underlying(u)];
  add_choice(m, label, [u]() noexcept { return upgrade_now(u); },
             [u](i32 level) noexcept { set_upgrade(u, level); },
             std::span<const std::string_view>(def.level_names.data(), def.n_levels));
  if (pic != GamePic::None)
    m.icon(pic);
  if (u == game::UpgradeKind::Gauntlets)
    m.choice_icons(kGauntletPictures);
  else if (u == game::UpgradeKind::Scale)
    m.choice_icons(kScalePictures);
  else if (u == game::UpgradeKind::Magic)
    m.choice_icons(kMagicPictures);
}

void fill_choice_tables() noexcept {
  const std::array<std::span<const pouch_one_t>, kSlotCount> sources = {
      game::data::trade_child(), game::data::trade_adult(), game::data::masks(), game::data::amiibo_masks()};
  const std::array<std::span<const GamePic>, kSlotCount> pics = {
      kChildTradePictures, kAdultTradePictures, kMaskPictures, kAmiiboMaskPictures};
  for (usize k = 0; k < kSlotCount; ++k) {
    TradeSlot& s = g_slots[k];
    s.items = sources[k].data();
    s.n = std::min(static_cast<int>(sources[k].size()), static_cast<int>(kMaxChoices) - 1);
    s.names[0] = "none";
    s.pictures = pics[k];
    for (i32 i = 0; i < s.n; ++i)
      s.names[static_cast<usize>(i) + 1] = s.items[i].label;
  }
  g_bottle_choices[0] = "none";
  for (const auto [i, bottle_name] :
       std::views::enumerate(game::data::bottle_names() | std::views::take(kMaxChoices - 1))) {
    g_bottle_choices[static_cast<usize>(i) + 1] = bottle_name;
  }
}

usize bottle_choice_count() noexcept {
  return std::min(game::data::bottle_names().size() + 1, kMaxChoices);
}

// inventory > items: child, adult and universal items.
void build_items(app::MenuBuilder& items) noexcept {
  items.submenu("child items", [](app::MenuBuilder& m) {
    add_item(m, "deku sticks", "deku sticks", GamePic::Stick);
    add_item(m, "boomerang", "boomerang", GamePic::Boomerang);
    add_item(m, "fairy slingshot", "fairy slingshot", GamePic::Slingshot);
    add_item(m, "magic beans", "magic bean", GamePic::Bean);
    add_item(m, "child trade item", "child trade", GamePic::WeirdEgg);
    m.back("return");
  });
  items.submenu("adult items", [](app::MenuBuilder& m) {
    add_item(m, "fairy bow", "fairy bow", GamePic::Bow);
    add_item(m, "megaton hammer", "hammer", GamePic::Hammer);
    add_item(m, "fire arrow", "arrow fire", GamePic::ArrowFire);
    add_item(m, "ice arrow", "arrow ice", GamePic::ArrowIce);
    add_item(m, "light arrow", "arrow light", GamePic::ArrowLight);
    g_hookshots.items = {find_item("hookshot"), find_item("longshot"), nullptr};
    g_hookshots.n = g_hookshots.items[1] ? 2 : 1;
    if (g_hookshots.items[0])
      add_owned_group(m, "hookshot", &g_hookshots, kHookshotNames, kHookshotPictures, GamePic::Hookshot);
    add_item(m, "adult trade item", "adult trade", GamePic::PocketEgg);
    m.back("return");
  });
  items.submenu("universal", [](app::MenuBuilder& m) {
    add_item(m, "bombs", "bombs", GamePic::Bomb);
    add_item(m, "bombchus", "bombchus", GamePic::Bombchu);
    add_item(m, "deku nuts", "deku nuts", GamePic::Nut);
    add_item(m, "din's fire", "din's fire", GamePic::Din);
    add_item(m, "farore's wind", "farore's wind", GamePic::Farore);
    add_item(m, "nayru's love", "nayru's love", GamePic::Nayru);
    add_item(m, "ocarina", "ocarina", GamePic::OcarinaTime);
    static constexpr std::array<std::string_view, 5> kBottleLabels = {
        "bottle a", "bottle b", "bottle c", "bottle d", "bottle e"};
    const std::span<const std::string_view> choices(g_bottle_choices.data(),
                                                    bottle_choice_count());
    for (usize b = 0; b < kBottleLabels.size(); ++b) {
      add_choice(m, kBottleLabels[b], [b]() noexcept { return get_bottle(b); },
                 [b](i32 c) noexcept { set_bottle(b, c); }, choices)
          .choice_icons(std::span<const GamePic>(kBottlePictures.data(), choices.size()))
          .icon(GamePic::Bottle);
    }
    m.check("business scrub seed",
            []() noexcept { return int_or_unknown(stock_hash(kScrubSeed)) > 0; },
            [](bool on) noexcept {
              set_int(stock_hash(kScrubSeed), on ? 1 : 0);
              set_bool(is_get_hash(kScrubSeed), on);
            })
        .log_label("business scrub seed:")
        .icon(GamePic::ScrubSeed);
    m.back("return");
  });
  items.back("return");
}

// inventory > ammo.
void build_ammo(app::MenuBuilder& m) noexcept {
  for (const auto [i, ammo] : std::views::enumerate(game::data::ammo())) {
    const GamePic pic =
        static_cast<usize>(i) < kAmmoPictures.size() ? kAmmoPictures[static_cast<usize>(i)] : GamePic::None;
    add_gd_number(m, ammo.label, {ammo.count, ammo.cap, ammo.fixed, ammo.acquired}, pic);
  }
  m.back("return");
}

// inventory > equipment items.
void build_equipment(app::MenuBuilder& m) noexcept {
  m.heading("swords");
  add_item(m, "kokiri sword", "kokiri sword", GamePic::SwordKokiri);
  add_item(m, "master sword", "master sword", GamePic::SwordMaster);
  g_big_swords.items = {find_item("giant's knife"), find_item("broken giant's knife"),
                        find_item("biggoron's sword")};
  g_big_swords.n = 3;
  if (g_big_swords.items[0] && g_big_swords.items[1] && g_big_swords.items[2])
    add_owned_group(m, "big sword", &g_big_swords, kBigSwordNames, kBigSwordPictures, GamePic::SwordGiant);
  m.heading("shields");
  add_item(m, "deku shield", "deku shield", GamePic::ShieldDeku);
  add_item(m, "hylian shield", "hylian shield", GamePic::ShieldHylian);
  add_item(m, "mirror shield", "mirror shield", GamePic::ShieldMirror);
  m.heading("tunics");
  add_item(m, "goron tunic", "goron tunic", GamePic::TunicGoron);
  add_item(m, "zora tunic", "zora tunic", GamePic::TunicZora);
  m.heading("boots");
  add_item(m, "iron boots", "iron boots", GamePic::BootsIron);
  add_item(m, "hover boots", "hover boots", GamePic::BootsHover);
  m.heading("other");
  add_item(m, "lenses of truth", "lens of truth", GamePic::Lens);
  const inv_item_t* agony = agony_stone();
  m.check("echo gem", [agony]() noexcept { return get_owned(agony); },
          [agony](bool on) noexcept { set_owned(agony, on); })
      .icon(GamePic::Agony);
  // one mask at a time, like the trade slots; the amiibo masks have a slot of their own
  add_trade(m, "mask slot", &g_slots[kSlotMasks], GamePic::MaskKeaton);
  add_trade(m, "amiibo mask", &g_slots[kSlotAmiibo], GamePic::MaskFairyKid);
  m.back("return");
}

// inventory > collection.
void build_collection(app::MenuBuilder& m) noexcept {
  using game::UpgradeKind;
  m.heading("quest rewards");
  add_item(m, "fairy ocarina", "fairy ocarina", GamePic::OcarinaFairy);
  add_item(m, "ocarina of time", "ocarina of time", GamePic::OcarinaTime);
  add_item(m, "gerudo card", "gerudo membership card", GamePic::GerudoCard);
  m.heading("strength upgrades");
  m.check("goron's bracelet",
          []() noexcept { return upgrade_now(UpgradeKind::Bracelet) > 0; },
          [](bool on) noexcept {
            upgrade_set(UpgradeKind::Bracelet, on ? 1 : 0);
            write_strength(on ? 1 : 0, upgrade_now(UpgradeKind::Gauntlets));
          })
      .icon(GamePic::Bracelet);
  add_upgrade(m, "gauntlets", UpgradeKind::Gauntlets, GamePic::Gauntlets);
  m.heading("capacity upgrades");
  add_upgrade(m, "scale", UpgradeKind::Scale, GamePic::Scale);
  static constexpr std::array<GamePic, 6> kCapPics = {
      GamePic::StickBag, GamePic::NutBag, GamePic::BulletBag,
      GamePic::BombBag,  GamePic::Quiver, GamePic::Wallet};
  for (auto u = std::to_underlying(UpgradeKind::Stick); u <= std::to_underlying(UpgradeKind::Wallet);
       ++u) {
    const auto kind = static_cast<UpgradeKind>(u);
    add_upgrade(m, game::kUpgrades[u].name, kind,
                kCapPics[u - std::to_underlying(UpgradeKind::Stick)]);
  }
  m.heading("fairy upgrades");
  m.check("double defense", []() noexcept { return upgrade_now(UpgradeKind::Defense) > 0; },
          [](bool on) noexcept {
            field_set(data_double_defense.f[0], on ? 1 : 0);
            upgrade_set(UpgradeKind::Defense, on ? 1 : 0);
          })
      .icon(GamePic::Defense);
  // The Great Fairy of Power's stronger spin attack: her event gives no item, and the only thing
  // it leaves in the save is that it was played.
  constexpr u32 kSpinAttack = 0x8FA2608Eu;  // HavePlayedEvent.Dm_FairyFountain_Power
  m.check("spin attack", []() noexcept { return get_bool(kSpinAttack).value_or(false); },
          [](bool on) noexcept { set_bool(kSpinAttack, on); })
      .hint("the great fairy of power's: a stronger spin attack");
  m.submenu("magic", [](app::MenuBuilder& mg) {
    mg.number(
          "magic", []() noexcept { return int_or_unknown(game::field::kMagic); },
          [](i32 v) noexcept { magic_set(v); }, 0,
          []() noexcept { return int_or_unknown(game::field::kMagicCap); },
          []() noexcept {
            const i32 cap = int_or_unknown(game::field::kMagicCap);
            if (cap != kUnknown && cap > 0)
              magic_set(cap);
          })
        .hint("d-left/right: change   L: fill (set the meter first)")
        .icon(GamePic::PotionGreen);
    add_upgrade(mg, game::kUpgrades[std::to_underlying(UpgradeKind::Magic)].name,
                UpgradeKind::Magic, GamePic::Magic);
    mg.back("return");
  }).icon(GamePic::PotionGreen);
  m.heading("collectibles");
  add_gd_number(m, "skulltulas", {data_skulltulas.hash, 0, 100, "IsGet.Item_Token_Gold"_mmh3},
                GamePic::Skulltula, false);
  m.end_group();
  m.back("return");
}

// inventory > quest items and songs.
void build_quest_items(app::MenuBuilder& m) noexcept {
  constexpr int kSpiritualStones = 3;  // data_quest_items: the stones, then the medallions
  for (const auto [i, item] : std::views::enumerate(game::data::quest_items())) {
    if (i == 0)
      m.heading("spiritual stones");
    else if (i == kSpiritualStones)
      m.heading("medallions");
    add_flag(m, &item);
  }
  m.back("return");
}

void build_songs(app::MenuBuilder& m) noexcept {
  m.heading("normal songs");
  for (const flag_t& song : game::data::songs()) {
    if (std::string_view(song.label) == "minuet of forest")  // the warp songs follow
      m.heading("warp songs");
    add_flag(m, &song);
  }
  m.back("return");
}

// The dungeon's small keys, if it has any. Only 3 names differ from their dungeon's label.
void add_small_keys(app::MenuBuilder& m, std::string_view dungeon) noexcept {
  if (dungeon == "bottom of well")
    dungeon = "bottom of the well";
  else if (dungeon == "gerudo training")
    dungeon = "gerudo training ground";
  else if (dungeon == "ganon's castle")
    dungeon = "inside ganon's castle";
  for (const number_t& keys : game::data::small_keys()) {
    if (std::string_view(keys.label) == dungeon)
      add_gd_number(m, "small keys", {keys.hash, 0, 9}, GamePic::None, false);
  }
}

// A menu for each dungeon: its map, compass and boss key, then its small keys.
void build_dungeons(app::MenuBuilder& m) noexcept {
  const auto& env = game::active_env();
  const u32 map_screen = env ? static_cast<u32>(env.build->vt_map_screen) : 0;
  for (const dungeon_t& dg : game::data::dungeons()) {
    m.submenu(dg.label, [&](app::MenuBuilder& dm) {
      for (const flag_t& f : dg.items)
        add_flag(dm, &f, map_screen);
      add_small_keys(dm, dg.label);
      dm.back("return");
    });
  }
  m.back("return");
}

// --- link -----------------------------------------------------------------------------------------

void act_reset_js_height() noexcept {
  auto p = game::link_js_height_ptr();
  const bool ok = p.valid() && p.write(std::numeric_limits<f32>::max()).has_value();
  render::post_notice(ok ? "jump height reset to maximum" : "jump height unavailable or read-only");
}

template <usize Axis>
void text_axis(StringSink& out) noexcept {
  static constexpr char kNames[] = "xyz";
  out.push_back(kNames[Axis]);
  out.cat(": ");
  if (const auto p = game::link_drawn_pos(); p.has_value())
    out.cat(Fixed{Axis == 0 ? p->x : (Axis == 1 ? p->y : p->z), 2});
  else
    out.cat("-");
}

void text_js_height(StringSink& out) noexcept {
  auto p = game::link_js_height_ptr();
  std::optional<f32> h;
  if (p.valid()) {
    if (const auto v = p.read(); v.has_value())
      h = *v;
  }
  FixedString<32> value;
  auto vs = value.sink();
  WatchesFeature::format_js_height(h, vs);
  app::trf(out, "jump height: %s", value.c_str());
}

void text_age(StringSink& out) noexcept {
  const int a = age_feature().current();
  const FixedString<16> age(app::tr(a == kAgeAdult ? "adult" : (a == kAgeChild ? "child" : "-")));
  app::trf(out, "current age: %s", age.c_str());
}

// The map as the warps menu names it, with its age.
void text_map(StringSink& out) noexcept {
  const auto map = game::current_map();
  if (map.empty()) {
    out.cat(app::tr("map: -"));
    return;
  }
  if (const warp_map_t* wm = game::data::find_warp_map(map.view())) {
    app::trf(out, "map: %s%s", FixedString<64>(app::tr(std::string_view(wm->label))).c_str(),
             wm->category == WC_CHILD ? " (child)" : (wm->category == WC_ADULT ? " (adult)" : ""));
    return;
  }
  app::trf(out, "map: %s", map.c_str());
}

void text_hs_storage(StringSink& out) noexcept {
  const auto hs = hsstore_feature().read_state();
  const FixedString<16> have(app::tr(hs.has_value() ? (hs->stored ? "yes" : "no") : "-"));
  app::trf(out, "hookshot storage: %s", have.c_str());
}

// The game's item names as the inventory menus call them.
void format_worn_name(std::string_view game_name, StringSink& out) noexcept {
  if (game_name.empty()) {
    out.cat("none");
    return;
  }
  for (const inv_item_t& g : game::data::gear()) {
    if (g.worn_item && game_name == std::string_view(g.worn_item)) {
      out.cat(g.label);
      return;
    }
  }
  struct WornMap {
    std::string_view game;
    std::string_view shown;
  };
  static constexpr auto kExtraWornNames = std::to_array<WornMap>({
      {"Item_Ocarina_Fairy", "fairy ocarina"},
      {"Item_Ocarina_Time", "ocarina of time"},
      {"Item_Arrow_Fire", "fire arrow"},
      {"Item_Arrow_Ice", "ice arrow"},
      {"Item_Arrow_Light", "light arrow"},
  });
  for (const auto& w : kExtraWornNames) {
    if (game_name == w.game) {
      out.cat(w.shown);
      return;
    }
  }
  // Anything else: drop the Weapon_/Armor_/Item_ prefix and its category, split the words, lower
  // case.
  static constexpr auto kPrefixes = std::to_array<std::string_view>({
      "Weapon_Sword_", "Weapon_Shield_", "Weapon_", "Armor_Adult_", "Armor_Child_", "Armor_", "Item_",
  });
  for (const auto p : kPrefixes) {
    if (game_name.starts_with(p)) {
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
      out.push_back(ascii_lower(c));
      prev_space = false;
    } else {
      out.push_back(c);
      prev_space = (c == ' ');
    }
  }
}

// link > equips: what Link wears in each slot, as "slot      item".
void build_equips(app::MenuBuilder& eq) noexcept {
  struct Slot {
    std::string_view name;
    u32 field;
  };
  static constexpr std::array<Slot, 6> kSlots = {{
      {"sword", GD_STR_SWORD},
      {"shield", GD_STR_SHIELD},
      {"tunic", GD_STR_TUNIC},
      {"boots", GD_STR_BOOTS},
      {"arrow", GD_STR_ARROW},
      {"ocarina", GD_STR_OCARINA},
  }};
  for (const Slot& s : kSlots) {
    const Slot* sp = &s;
    eq.dynamic_value("", [sp](StringSink& out) noexcept {
      out.cat(sp->name);
      for (usize n = sp->name.size(); n < 9; ++n)
        out.push_back(' ');
      out.push_back(' ');
      const auto worn = game::gd_get<FixedString<64>>(sp->field);
      format_worn_name(worn.has_value() ? worn->view() : std::string_view(), out);
    });
  }
  eq.back("return");
}

// link > status: health, heart containers and rupees (the age row is the age feature's).
void build_status(app::MenuBuilder& m) noexcept {
  m.number("current health", get_health, set_health, 0, max_health, fill_health)
      .number_format(hearts_text)
      .hint("d-left/right: change by a quarter heart   L: fill");
  m.number("heart containers", get_containers, set_containers, 1,
           []() noexcept { return kMaxContainers; });
  add_gd_number(m, "rupees", {game::field::kRupees, game::field::kWalletCap});
}

// link: its pages, then what can only be read, under return after a blank line.
void build_link(app::MenuBuilder& link) noexcept {
  link.submenu("status", build_status);
  link.submenu("equips", build_equips);
  link.action("reset jump height", act_reset_js_height)
      .hint("L: set the threshold to maximum once (also {reset_jump})")
      .back("return")
      .dynamic_value("", [](StringSink&) noexcept {})
      .heading("position")
      .dynamic_value("", text_axis<0>)
      .dynamic_value("", text_axis<1>)
      .dynamic_value("", text_axis<2>)
      .dynamic_value("", text_js_height)
      .end_group()
      .dynamic_value("", text_age)
      .dynamic_value("", text_map)
      .dynamic_value("", text_hs_storage);
}

}  // namespace

constinit InventoryFeature g_inventory{};

void InventoryFeature::on_frame(bool /*menu_open*/) noexcept {
  pouch_frame();
}

void InventoryFeature::on_menu(app::MenuBuilder& root) noexcept {
  fill_choice_tables();
  root.submenu("link", build_link);
  root.submenu("inventory", [](app::MenuBuilder& inv) {
    inv.submenu("items", build_items).hint("the game's L/R quick menus need 2+ items");
    inv.submenu("ammo", build_ammo)
        .submenu("equipment items", build_equipment)
        .submenu("collection", build_collection)
        .submenu("quest items", build_quest_items)
        .submenu("songs", build_songs)
        .submenu("dungeon items", build_dungeons)
        .back("return");
  });
}

namespace {

bool remote_pouch_op(bool give, std::string_view args, StringSink& out) noexcept {
  const std::string_view verb = give ? "give" : "remove";
  if (args.empty()) {
    out.cat("err: ", verb, " <item_name>\n");
    return false;
  }
  const bool ok = give ? game::pouch_add_now(args, false) : game::pouch_remove_now(args);
  game::pouch_refresh_ui();
  out.cat(ok ? "" : "err: ", verb, ok ? " ok\n" : " refused\n");
  return ok;
}

}  // namespace

bool InventoryFeature::remote_give(std::string_view args, StringSink& out) noexcept {
  return remote_pouch_op(true, args, out);
}

bool InventoryFeature::remote_remove(std::string_view args, StringSink& out) noexcept {
  return remote_pouch_op(false, args, out);
}

// "equip shield <actor>": the shield Link wears, at once (debugging).
bool InventoryFeature::remote_equip(std::string_view args, StringSink& out) noexcept {
  std::string_view rest = args;
  const std::string_view slot = next_token(rest);
  const std::string_view item = sv_slice(next_token(rest), 0, 63);
  if (!iequals(slot, "shield") || item.empty() || !game::pouch_equip_shield_now(item))
    return app::reply_err(out, "equip: shield <actor name> (Weapon_Shield_Deku, _Hylian, _Mirror), "
                               "Link's gear found");
  return app::reply_printf(out, true, "equip shield %.*s", app::pf_len(item), item.data());
}

// "button <0..3> [<item>]": an item button's choice, or put an item on it.
bool InventoryFeature::remote_button(std::string_view args, StringSink& out) noexcept {
  std::string_view rest = args;
  const i32 slot = app::parse_int(next_token(rest)).value_or(-1);
  const std::string_view item = next_token(rest);
  u32 was = 0;
  const bool ok = slot >= 0 && game::pouch_button(static_cast<usize>(slot), item, &was);
  if (ok && !item.empty())
    refresh_hud_screen();
  return app::reply_printf(out, ok, "button %d: was %#x%s%.*s", slot, was,
                           item.empty() ? "" : ", now ", app::pf_len(item), item.data());
}

}  // namespace gz::features
