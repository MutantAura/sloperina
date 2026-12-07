#include "game/safety_mgr.hpp"

namespace gz::game {

namespace {
constexpr u32 kSceneComponentsPtr = 0x20;
constexpr u32 kSceneComponentCount = 48;
constexpr u32 kSafetyHashOff = 0x48;
constexpr u32 kSafetyFlagsLo = 0x50;
constexpr u32 kSafetyFlagsHi = 0x54;
}  // namespace

std::optional<SafetyState> read_safety_state(platform::IMemory& mem, uptr main_base,
                                             const BuildOffsets& build) noexcept {
  if (!build.scene_mgr_ptr || !build.vt_safety_mgr)
    return std::nullopt;
  auto scene_mgr = mem.read_ptr(main_base + build.scene_mgr_ptr);
  if (!scene_mgr.has_value() || *scene_mgr < 0x1000u)
    return std::nullopt;
  auto comps = mem.read_ptr(*scene_mgr + kSceneComponentsPtr);
  if (!comps.has_value() || *comps < 0x1000u)
    return std::nullopt;

  const uptr expected_vt = main_base + build.vt_safety_mgr;
  for (u32 i = 0; i < kSceneComponentCount; ++i) {
    auto comp = mem.read_ptr(*comps + static_cast<usize>(i) * 8u);
    if (!comp.has_value() || *comp < 0x1000u)
      continue;
    auto vt = mem.read_ptr(*comp);
    if (!vt.has_value() || *vt != expected_vt)
      continue;
    auto h = mem.read<u32>(*comp + kSafetyHashOff);
    auto lo = mem.read<u32>(*comp + kSafetyFlagsLo);
    auto hi = mem.read<u32>(*comp + kSafetyFlagsHi);
    if (!h || !lo || !hi)
      return std::nullopt;
    return SafetyState{*comp, *h, *lo, *hi};
  }
  return std::nullopt;
}

}  // namespace gz::game
