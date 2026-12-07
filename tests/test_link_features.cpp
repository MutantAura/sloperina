#include <cassert>
#include <cstdio>

#include "app/binds.hpp"
#include "app/lang.hpp"
#include "features/link/levitate.hpp"
#include "features/link/lock.hpp"
#include "game/patch_abi.hpp"

using namespace gz;
using namespace gz::features;

int main() {
  // 1. LockFeature bitmask composition.
  LockFeature lf;
  assert(lf.compute_mask() == 0);
  lf.lock_x = true;
  assert(lf.compute_mask() == ((1ull << game::kLockBitX) | (1ull << game::kLockBitCollision)));
  lf.no_void_outs = true;
  assert((lf.compute_mask() & (1ull << game::kPatchBitNoVoid)) != 0);
  lf.lock_x = false;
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

  // 3. LangTable lookup & fallback.
  app::LangTable lang;
  assert(lang.add("cheats", "triches"));
  assert(lang.translate("cheats") == "triches");
  assert(lang.translate("warps") == "warps");

  std::printf("test_link_features: all checks passed\n");
  return 0;
}
