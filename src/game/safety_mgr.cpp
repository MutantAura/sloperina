#include "game/safety_mgr.hpp"

#include <array>

#include "game/env.hpp"

namespace gz::game {

namespace {

constexpr u32 kSceneCurrentOff = 0x1F0;
constexpr u32 kSceneCountOff = 0x50;
constexpr u32 kSceneComponentsOff = 0x58;
constexpr u32 kSceneComponentsMax = 64;
constexpr u32 kSafetyEntryHint = 28;
constexpr u32 kMgrFlagsOff = 0x50;
constexpr u32 kMgrNameHashOff = 0x54;

struct SettingName {
  u32 hash;
  std::string_view name;
};

constexpr std::array<SettingName, 28> kSafetySettings = {{
    {0xEDB12E71u, "Common_DisableWarp"},
    {0x59F280ECu, "Common_ShutterEnemy"},
    {0x48DB8265u, "Default"},
    {0xE5D9EDDFu, "Defeat_Ganon"},
    {0x66E4A71Eu, "Defeat_Ganon_InBattle"},
    {0xE8DAFE6Cu, "DoorOfTime"},
    {0xE873CE22u, "Get_Epona"},
    {0xE4C584E6u, "Get_StoneOfFire"},
    {0x628DE7A6u, "Get_StoneOfForest"},
    {0x0AA38424u, "Get_StoneOfWater"},
    {0xDE5C4369u, "Get_StoneOfWater_MiddleBoss"},
    {0x900CA0A5u, "Market_Item_Bottle_TutorialEvent"},
    {0x3408E01Bu, "MiniGame"},
    {0xBC5CF193u, "MiniGame_PossibleWarp"},
    {0x6DD278F5u, "MiniGame_PossibleWarp_DiggingHole"},
    {0xFAE899F0u, "MiniGame_TimeStop"},
    {0x533999F4u, "SageOfFire"},
    {0x5A2BE4B5u, "SageOfForest"},
    {0x4A5C7197u, "SageOfForest_Step06"},
    {0x408DE331u, "SageOfShadow"},
    {0x96F9FB4Eu, "SageOfShadow_BattleOnShip"},
    {0xD7709AE7u, "SageOfShadow_BeforeBossRoom"},
    {0x6371358Du, "SageOfSpirit"},
    {0x5CDFDEBAu, "SageOfWater"},
    {0x9D4AD373u, "SageOfWater_MiddleBoss"},
    {0x81FBC769u, "SubEvent_AllBossBattle"},
    {0x7CAEC227u, "SubEvent_GetStormSong"},
    {0xBF657439u, "SubEvent_GetStormSong_BeforeBossRoom"},
}};

struct FlagWord {
  SafetyFlag bit;
  std::string_view word;
};

constexpr std::array<FlagWord, 13> kFlagWords = {{
    {SafetyFlag::Minigame, "mini"},
    {SafetyFlag::Active, "on"},
    {SafetyFlag::CheckArea, "area"},
    {SafetyFlag::DisableSave, "save"},
    {SafetyFlag::DisableWarp, "warp"},
    {SafetyFlag::DisableAutoPlacement, "place"},
    {SafetyFlag::DisableTreasureBox, "box"},
    {SafetyFlag::DisableGrab, "grab"},
    {SafetyFlag::DisableBoot, "boot"},
    {SafetyFlag::DisableTime, "time"},
    {SafetyFlag::SaveWhenEnd, "end"},
    {SafetyFlag::DisableLoadingPause, "pause"},
    {SafetyFlag::NoTempSaveError, "err"},
}};

uptr find_safety_mgr(platform::IMemory& mem, uptr main_base, const BuildOffsets& build) noexcept {
  const GameEnv env{&mem, main_base, &build};
  auto scene = env.main_ptr<void>(build.scene_mgr_ptr)
                   .follow<void>(0)
                   .and_then([](auto sm) { return sm.template follow<void>(kSceneCurrentOff); });
  if (!scene.has_value())
    return 0;
  auto count = scene->read_at<u32>(kSceneCountOff);
  auto comps = scene->follow<void>(kSceneComponentsOff);
  if (!count.has_value() || !comps.has_value() || *count > kSceneComponentsMax)
    return 0;

  const uptr want_vt = main_base + build.vt_safety_mgr;
  for (u32 k = 0; k <= *count; ++k) {
    const u32 i = (k == 0) ? kSafetyEntryHint : (k - 1);
    if (i >= *count || (k > 0 && i == kSafetyEntryHint))
      continue;
    auto comp = comps->follow<void>(i * sizeof(uptr));
    if (!comp.has_value())
      continue;
    auto vt = comp->read_at<uptr>(0);
    if (vt.has_value() && *vt == want_vt)
      return comp->addr();
  }
  return 0;
}

}  // namespace

std::optional<SafetyState> read_safety_state(platform::IMemory& mem, uptr main_base,
                                             const BuildOffsets& build) noexcept {
  const uptr mgr_addr = find_safety_mgr(mem, main_base, build);
  if (!mgr_addr)
    return std::nullopt;
  const platform::GamePtr<void> mgr(&mem, mgr_addr);
  auto packed = mgr.read_at<u32>(kMgrFlagsOff);
  auto hash = mgr.read_at<u32>(kMgrNameHashOff);
  if (!packed.has_value() || !hash.has_value())
    return std::nullopt;
  return SafetyState{
      .manager = mgr_addr,
      .flags = SafetyFlags(static_cast<u16>(*packed & 0xFFFFu)),
      .name_hash = *hash,
  };
}

std::optional<SafetyState> safety_state() noexcept {
  const auto& env = active_env();
  if (!env)
    return std::nullopt;
  return read_safety_state(*env.mem, env.main_base, *env.build);
}

std::optional<SafetyAddresses> safety_addresses() noexcept {
  const auto& env = active_env();
  if (!env)
    return std::nullopt;
  const uptr mgr = find_safety_mgr(*env.mem, env.main_base, *env.build);
  if (!mgr)
    return std::nullopt;
  return SafetyAddresses{
      .flags_addr = mgr + kMgrFlagsOff,
      .name_hash_addr = mgr + kMgrNameHashOff,
  };
}

std::string_view safety_setting_name(u32 name_hash) noexcept {
  for (const auto& s : kSafetySettings) {
    if (s.hash == name_hash)
      return s.name;
  }
  return {};
}

void safety_flags_text(SafetyFlags flags, StringSink& out) noexcept {
  u16 rest = flags.raw();
  bool any = false;
  for (const auto& fw : kFlagWords) {
    if (!flags.has(fw.bit))
      continue;
    if (any)
      out.push_back(' ');
    out.append(fw.word);
    rest = static_cast<u16>(rest & ~std::to_underlying(fw.bit));
    any = true;
  }
  if (rest != 0) {
    if (any)
      out.push_back(' ');
    out.append("+0x");
    out.append_hex(rest);
    any = true;
  }
  if (!any)
    out.push_back('0');
}

}  // namespace gz::game
