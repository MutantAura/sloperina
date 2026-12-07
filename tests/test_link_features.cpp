#include <cassert>
#include <cstdio>
#include <cstring>

#include "app/binds.hpp"
#include "app/lang.hpp"
#include "features/link/age.hpp"
#include "features/link/lank.hpp"
#include "features/link/levitate.hpp"
#include "features/link/lock.hpp"
#include "game/patch_abi.hpp"

using namespace gz;
using namespace gz::features;

int main() {
  // 1. LockFeature bitmask composition + temporary hold_set.
  LockFeature lf;
  assert(lf.compute_mask() == 0);
  lf.lock_x = true;
  assert(lf.compute_mask() == ((1ull << game::kLockBitX) | (1ull << game::kLockBitCollision)));
  lf.no_void_outs = true;
  assert((lf.compute_mask() & (1ull << game::kPatchBitNoVoid)) != 0);
  lf.lock_x = false;
  assert(lf.compute_mask() == (1ull << game::kPatchBitNoVoid));
  lf.hold_set(true);
  assert((lf.compute_mask() & (1ull << game::kLockBitX)) != 0);
  assert((lf.compute_mask() & (1ull << game::kLockBitY)) != 0);
  assert((lf.compute_mask() & (1ull << game::kLockBitZ)) != 0);
  lf.hold_set(false);
  assert(lf.compute_mask() == (1ull << game::kPatchBitNoVoid));

  // 2. LevitateFeature vertical stepping (X up, B down, neither = hover).
  LevitateFeature lev;
  lev.speed = 4;  // 1.0 unit/frame
  Vec3 p = lev.step_position({10.0f, 5.0f, 20.0f}, 0);
  assert(p.y == 5.0f);
  p = lev.step_position({10.0f, 4.0f, 20.0f}, app::btn::X);
  assert(p.y == 6.0f);
  p = lev.step_position({10.0f, 6.0f, 20.0f}, app::btn::B);
  assert(p.y == 5.0f);
  p = lev.step_position({10.0f, 0.0f, 20.0f}, app::btn::X | app::btn::B);
  assert(p.y == 5.0f);

  // 3. AgeFeature map version resolution.
  AgeFeature af;
  assert(af.map_has_version("HyruleCastle", kAgeAdult));
  assert(af.map_has_version("GanonCastle", kAgeChild));
  assert(!af.map_has_version("DinolfosStage", kAgeChild));
  assert(af.map_has_version("DinolfosStage", kAgeAdult));

  // 4. lank_swap_names round-trip on a synthetic BYML string table.
  u8 tbl[512]{};
  usize off = 0;
  auto push_str = [&](const char* s) {
    const usize n = std::strlen(s) + 1;
    std::memcpy(tbl + off, s, n);
    off += n;
  };
  push_str("ModelProjectName");
  push_str("Player_Child_Demo_Animation");
  push_str("Player_Child_01_Animation");
  push_str("Player_Child_02_Animation");
  push_str("Player_Child_03_Animation");
  push_str("Player_Child_04_Animation");
  push_str("Player_Child_Cba_Animation");
  assert(lank_swap_names({tbl, off}, kLankChild, true) == 6);
  assert(lank_swap_names({tbl, off}, kLankChild, true) == 0);
  assert(lank_swap_names({tbl, off}, kLankChild, false) == 6);

  // 5. LangTable lookup & fallback.
  app::LangTable lang;
  assert(lang.add("cheats", "triches"));
  assert(lang.translate("cheats") == "triches");
  assert(lang.translate("warps") == "warps");

  std::printf("test_link_features: all checks passed\n");
  return 0;
}
