#include "features/link/cheats.hpp"

#include <array>

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/hash.hpp"
#include "core/string.hpp"
#include "game/env.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"

namespace gz::features {

namespace {

struct AmmoField {
  Cheat cheat;
  u32 count_hash;
  u32 cap_hash;
  i32 fixed_max;
};

constexpr std::array<AmmoField, 7> kAmmoFields = {{
    {Cheat::DekuSticks, 0xB9494411u, 0x457616B0u, 0},
    {Cheat::DekuNuts, 0xF30D9F54u, 0x735B00F7u, 0},
    {Cheat::DekuSeeds, 0x5FADF7FCu, 0xAE8CC742u, 0},
    {Cheat::Bombs, 0xDB1BCD4Fu, 0xE753508Bu, 0},
    {Cheat::Arrows, 0x518EC74Bu, 0x418DB791u, 0},
    {Cheat::Bombchus, 0xDF7C517Au, 0, 50},
    {Cheat::MagicBeans, 0xB003124Du, 0, 10},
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

constinit CheatsFeature g_cheats{};
uptr find_bgm_group(platform::IMemory& mem, uptr group_mgr, u32 crc) noexcept {
  auto count = mem.read<u32>(group_mgr + kGroupMgrTableCount);
  if (!count || *count == 0 || *count > 512)
    return 0;
  auto entries = mem.read_ptr(group_mgr + kGroupMgrTableEntries);
  if (!entries || *entries < 0x1000u || (*entries & 7u) != 0)
    return 0;

  u32 lo = 0;
  u32 hi = *count;
  while (lo < hi) {
    const u32 mid = lo + (hi - lo) / 2u;
    const uptr e = *entries + static_cast<usize>(mid) * 16u;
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

CheatsFeature& cheats_feature() noexcept { return g_cheats; }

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
  auto aal_sys = env.main_ptr<uptr>(env.build->aal_system_ptr).read();
  if (!aal_sys || *aal_sys < 0x1000u)
    return;
  auto group_mgr = mem.read_ptr(*aal_sys + kAalSysGroupMgr);
  if (!group_mgr || *group_mgr < 0x1000u || (*group_mgr & 7u) != 0 ||
      !mem.is_mapped(*group_mgr, kGroupMgrSize, platform::MemPerm::Read)) {
    return;
  }
  auto ready = mem.read<u8>(*group_mgr + kGroupMgrReady);
  if (!ready || *ready != 1)
    return;

  bool any = false;
  for (u32 crc : kBgmGroupCrcs) {
    const uptr grp = find_bgm_group(mem, *group_mgr, crc);
    if (!grp)
      continue;
    auto vt = mem.read_ptr(grp);
    if (!vt || *vt < 0x1000u)
      continue;
    auto fn = mem.read_ptr(*vt + kGroupVtSetMute);
    if (!fn || !mem.is_mapped(*fn, 4, platform::MemPerm::Read | platform::MemPerm::Exec))
      continue;
    using SetMuteFn = void (*)(uptr, bool, f32);
    reinterpret_cast<SetMuteFn>(*fn)(grp, want != 0, kBgmMuteFadeSec);
    any = true;
  }
  if (any)
    bgm_applied_ = want;
}

void CheatsFeature::on_frame(bool /*menu_open*/) noexcept {
  apply_bgm_mute();

  // Note: Cheat::Speed2x and Cheat::WalkThroughWalls are executed by LevitateFeature
  // on the shared hknpMotion record so they coordinate cleanly with levitation & exit zones.

  auto gd = game::active_gamedata();
  if (!gd.has_value() || !gd->ready())
    return;

  auto fill_to = [&](u32 hash, i32 target) {
    auto cur = gd->get_int(hash);
    if (!cur.has_value() || *cur != target)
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
    if (auto cap = gd->get_int(game::field::kWalletCap); cap.has_value() && *cap > 0)
      fill_to(game::field::kRupees, *cap);
  }

  if (enabled(Cheat::Magic)) {
    if (auto cap = gd->get_int(game::field::kMagicCap); cap.has_value() && *cap > 0) {
      if (auto meter = game::link_magic_meter(); meter.valid())
        (void)meter.write(*cap);
      fill_to(game::field::kMagic, *cap);
    }
  }

  for (const auto& a : kAmmoFields) {
    if (!enabled(a.cheat))
      continue;
    i32 target = a.fixed_max;
    if (a.cap_hash) {
      auto cap = gd->get_int(a.cap_hash);
      if (!cap.has_value())
        continue;
      target = *cap;
    }
    fill_to(a.count_hash, target);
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
      render::GamePic::Heart,   render::GamePic::Rupee,   render::GamePic::Magic,
      render::GamePic::Stick,   render::GamePic::Nut,     render::GamePic::Seed,
      render::GamePic::Bomb,    render::GamePic::Arrow,   render::GamePic::Bombchu,
      render::GamePic::Bean,
  };
  root.submenu("cheats", [&](app::MenuBuilder& sub) {
    sub.heading("infinite");
    for (usize i = 0; i <= static_cast<usize>(Cheat::MagicBeans); ++i) {
      sub.setting_toggle(kCheatMeta[i].label, flags_[i]).icon(kInfIcons[i]);
    }
    sub.setting_toggle(kCheatMeta[static_cast<usize>(Cheat::ScrubSeeds)].label,
                       flags_[static_cast<usize>(Cheat::ScrubSeeds)])
        .icon(render::GamePic::ScrubSeed)
        .heading("player")
        .setting_toggle(kCheatMeta[static_cast<usize>(Cheat::Speed2x)].label,
                        flags_[static_cast<usize>(Cheat::Speed2x)])
        .setting_toggle(kCheatMeta[static_cast<usize>(Cheat::WalkThroughWalls)].label,
                        flags_[static_cast<usize>(Cheat::WalkThroughWalls)])
        .heading("misc.")
        .setting_toggle(kCheatMeta[static_cast<usize>(Cheat::MuteBgm)].label,
                        flags_[static_cast<usize>(Cheat::MuteBgm)])
        .end_group();
  });
}

void CheatsFeature::on_settings(app::SettingsVisitor& v) noexcept {
  for (usize i = 0; i < kCheatCount; ++i)
    v.visit(kCheatMeta[i].key, flags_[i]);
}

bool CheatsFeature::on_remote(std::string_view cmd, std::string_view args,
                              StringSink& out) noexcept {
  if (!iequals(cmd, "cheat"))
    return false;

  const usize sp = args.find(' ');
  const std::string_view which = (sp == std::string_view::npos) ? args : sv_slice(args, 0, sp);
  const std::string_view mode =
      (sp == std::string_view::npos) ? std::string_view{} : trim_ascii(sv_slice(args, sp + 1));

  bool* target = nullptr;
  for (usize i = 0; i < kCheatCount; ++i) {
    if (iequals(which, kCheatMeta[i].label) || iequals(which, sv_slice(kCheatMeta[i].key, 6))) {
      target = &flags_[i];
      break;
    }
  }
  if (!target) {
    out.append("err: unknown cheat\n");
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
