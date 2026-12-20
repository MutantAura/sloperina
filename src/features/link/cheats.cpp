#include "features/link/cheats.hpp"

#include <array>

#include "app/remote.hpp"
#include "app/remote_args.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/hash.hpp"
#include "core/string.hpp"
#include "game/env.hpp"
#include "game/gamedata.hpp"
#include "game/generated/data.h"
#include "game/link.hpp"

namespace gz::features {

namespace {

struct CheatMeta {
  std::string_view key;
  std::string_view label;
};

constexpr std::array<CheatMeta, kCheatCount> kCheatMeta = {{
    {"energy", "energy"},
    {"rupees", "rupees"},
    {"magic", "magic"},
    {"sticks", "deku sticks"},
    {"nuts", "deku nuts"},
    {"seeds", "deku seeds"},
    {"bombs", "bombs"},
    {"arrows", "arrows"},
    {"bombchus", "bombchus"},
    {"beans", "magic beans"},
    {"speed2x", "2x movement speed"},
    {"wtw", "walk through walls"},
    {"scrub_seeds", "business scrub seeds"},
    {"mute_bgm", "mute bgm"},
}};

constexpr u32 kHashScrubSeeds = "PouchData.Item_ScrubBusinessSeed.StockNum"_mmh3;
constexpr u32 kHashScrubSeedGot = "IsGet.Item_ScrubBusinessSeed"_mmh3;
constexpr i32 kScrubSeedsMax = 30;

// aal::System -> GroupMgr BGM mute layout (1.0.0 & 1.1.1).
constexpr u32 kAalSysGroupMgr = 0x18;
constexpr u32 kGroupMgrReady = 0x08;
constexpr u32 kGroupMgrTableCount = 0x840;
constexpr u32 kGroupMgrTableEntries = 0x848;
constexpr u32 kGroupMgrSize = 0x850;
constexpr u32 kGroupVtSetMute = 0x68;
constexpr f32 kBgmMuteFadeSec = 0.05f;

constexpr std::array<u32, 3> kBgmGroupCrcs = {{
    0x95E06039u,  // Bgm
    0xA65EA6E1u,  // BgmInsideWorldFolder
    0xB78F0FDFu,  // DemoBgmDefault
}};

uptr find_bgm_group(platform::IMemory& mem, uptr group_mgr, u32 crc) noexcept {
  auto count = mem.read<u32>(group_mgr + kGroupMgrTableCount);
  if (!count || *count == 0 || *count > 512)
    return 0;
  const uptr entries = game::read_ptr(&mem, group_mgr + kGroupMgrTableEntries);
  if (!game::aligned_ptr(entries) ||
      !mem.is_mapped(entries, static_cast<usize>(*count) * 16u, platform::MemPerm::Read))
    return 0;

  u32 lo = 0;
  u32 hi = *count;
  while (lo < hi) {
    const u32 mid = lo + (hi - lo) / 2u;
    const uptr e = entries + static_cast<usize>(mid) * 16u;
    auto h = mem.read<u32>(e);
    if (!h)
      return 0;
    if (*h == crc)
      return mem.read_ptr(e + 8u).value_or(0);
    if (*h < crc)
      lo = mid + 1u;
    else
      hi = mid;
  }
  return 0;
}

}  // namespace

constinit CheatsFeature g_cheats{};

void CheatsFeature::apply_bgm_mute() noexcept {
  const i8 want = enabled(Cheat::MuteBgm) ? 1 : 0;
  if (want == bgm_applied_)
    return;
  if (bgm_applied_ < 0 && want == 0) {
    bgm_applied_ = 0;
    return;
  }

  const auto env = game::active_env();
  if (!env.valid() || !env.build->aal_system_ptr)
    return;
  auto& mem = *env.mem;
  const uptr aal_sys = env.read_ptr(env.main_base + env.build->aal_system_ptr);
  if (aal_sys < 0x1000u)
    return;
  const uptr group_mgr = env.read_ptr(aal_sys + kAalSysGroupMgr);
  if (!game::aligned_ptr(group_mgr) ||
      !mem.is_mapped(group_mgr, kGroupMgrSize, platform::MemPerm::Read)) {
    return;
  }
  auto ready = mem.read<u8>(group_mgr + kGroupMgrReady);
  if (!ready || *ready != 1)
    return;

  bool any = false;
  for (u32 crc : kBgmGroupCrcs) {
    const uptr grp = find_bgm_group(mem, group_mgr, crc);
    if (!grp)
      continue;
    auto* fn = env.virtual_fn<void(uptr, bool, f32)>(grp, kGroupVtSetMute);
    if (!fn)
      continue;
    fn(grp, want != 0, kBgmMuteFadeSec);
    any = true;
  }
  if (any)
    bgm_applied_ = want;
}

void CheatsFeature::on_frame(bool /*menu_open*/) noexcept {
  apply_bgm_mute();

  // Cheat::Speed2x and Cheat::WalkThroughWalls run in LevitateFeature (shared hknpMotion record).

  auto gd = game::active_gamedata();
  if (!gd.has_value() || !gd->ready())
    return;

  // SetInt is queued: only when the value was read and differs.
  auto fill_to = [&](u32 hash, i32 target) {
    auto cur = gd->get_int(hash);
    if (cur.has_value() && *cur != target)
      gd->set_int(hash, target);
  };

  if (enabled(Cheat::Energy)) {
    if (auto hp = game::link_health(); hp.has_value()) {
      auto cur = hp->cur.read();
      auto mx = hp->max.read();
      if (cur.has_value() && mx.has_value() && *cur < *mx)
        (void)hp->cur.write(*mx);
    }
  }

  if (enabled(Cheat::Rupees)) {
    if (auto cap = gd->get_int(game::field::kWalletCap); cap.has_value())
      fill_to(game::field::kRupees, *cap);
  }

  if (enabled(Cheat::Magic)) {
    const auto cap = gd->get_int(game::field::kMagicCap);
    const auto cur = gd->get_int(game::field::kMagic);
    if (cap.has_value() && *cap > 0 && cur.has_value() && *cur != *cap) {
      if (auto meter = game::link_magic_meter(); meter.valid())
        (void)meter.write(*cap);
      gd->set_int(game::field::kMagic, *cap);
    }
  }

  const auto ammo = game::data::ammo();
  for (usize i = 0; i < ammo.size(); ++i) {
    const auto cheat = static_cast<Cheat>(std::to_underlying(Cheat::DekuSticks) + i);
    if (!enabled(cheat))
      continue;
    const auto& a = ammo[i];
    i32 target = a.fixed;
    if (a.cap) {
      auto cap = gd->get_int(a.cap);
      if (!cap.has_value())
        continue;
      target = *cap;
    }
    fill_to(a.count, target);
  }

  if (enabled(Cheat::ScrubSeeds)) {
    fill_to(kHashScrubSeeds, kScrubSeedsMax);
    auto got = gd->get_bool(kHashScrubSeedGot);
    if (got.has_value() && !*got)
      (void)gd->set_bool(kHashScrubSeedGot, true);
  }
}

void CheatsFeature::on_menu(app::MenuBuilder& root) noexcept {
  constexpr std::array<render::GamePic, 10> kInfIcons = {
      render::GamePic::Heart,   render::GamePic::Rupee,   render::GamePic::PotionGreen,
      render::GamePic::Stick,   render::GamePic::Nut,     render::GamePic::Seed,
      render::GamePic::Bomb,    render::GamePic::Arrow,   render::GamePic::Bombchu,
      render::GamePic::Bean,
  };
  root.submenu("cheats", [&](app::MenuBuilder& sub) {
    const auto toggle = [&](Cheat c) -> app::MenuBuilder& {
      const usize i = std::to_underlying(c);
      return sub.setting_toggle(kCheatMeta[i].label, flags_[i]);
    };
    sub.heading("infinite");
    for (usize i = 0; i <= std::to_underlying(Cheat::MagicBeans); ++i)
      toggle(static_cast<Cheat>(i)).icon(kInfIcons[i]);
    toggle(Cheat::ScrubSeeds).icon(render::GamePic::ScrubSeed);
    sub.heading("player");
    toggle(Cheat::Speed2x);
    toggle(Cheat::WalkThroughWalls);
    sub.heading("misc.");
    toggle(Cheat::MuteBgm);
    sub.end_group();
  });
}

void CheatsFeature::on_settings(app::SettingsVisitor& v) noexcept {
  u32 bits = 0;  // a bit per Cheat, in its order (append only)
  for (usize i = 0; i < kCheatCount; ++i)
    bits |= static_cast<u32>(flags_[i]) << i;
  v.visit("cheats", bits);
  for (usize i = 0; i < kCheatCount; ++i)
    flags_[i] = (bits >> i & 1u) != 0;
}

bool CheatsFeature::remote_cheat(std::string_view args, StringSink& out) noexcept {
  app::ArgReader r(args);
  const std::string_view which = r.word();
  const std::string_view mode = trim_ascii(r.rest());

  bool* target = nullptr;
  for (usize i = 0; i < kCheatCount; ++i) {
    if (iequals(which, kCheatMeta[i].label) || iequals(which, kCheatMeta[i].key)) {
      target = &flags_[i];
      break;
    }
  }
  if (!target) {
    out.cat("err: unknown cheat\n");
    return true;
  }

  *target = app::remote_toggle(mode, *target).value_or(!*target);
  out.cat("cheat ", which, *target ? "=on\n" : "=off\n");
  return true;
}

}  // namespace gz::features
