#include <cassert>
#include <cstdio>

#include "fakes/fake_memory.hpp"
#include "game/builds.hpp"
#include "game/safety_mgr.hpp"

using namespace gz;
using namespace gz::game;

int main() {
  test::FakeMemory mem;
  const auto& build = kBuilds[1];  // 1.1.1
  const uptr kMain = 0x10000000;
  const uptr kSceneMgr = 0x20000000;
  const uptr kCompArr = 0x20010000;
  const uptr kSafety = 0x20020000;

  // Missing regions -> clean nullopt.
  assert(!read_safety_state(mem, kMain, build).has_value());

  mem.add_region(kMain + build.scene_mgr_ptr, 0x100);
  mem.add_region(kSceneMgr, 0x100);
  mem.add_region(kCompArr, 0x400);
  mem.add_region(kSafety, 0x100);

  assert(mem.write<uptr>(kMain + build.scene_mgr_ptr, kSceneMgr).has_value());
  assert(mem.write<uptr>(kSceneMgr + 0x20, kCompArr).has_value());
  assert(mem.write<uptr>(kCompArr + 28u * 8u, kSafety).has_value());
  assert(mem.write<uptr>(kSafety, kMain + build.vt_safety_mgr).has_value());
  assert(mem.write<u32>(kSafety + 0x48, 0xCAFEBABEu).has_value());
  assert(mem.write<u32>(kSafety + 0x50, 0x00000005u).has_value());
  assert(mem.write<u32>(kSafety + 0x54, 0x00000001u).has_value());

  auto st = read_safety_state(mem, kMain, build);
  assert(st.has_value());
  assert(st->manager == kSafety);
  assert(st->setting_hash == 0xCAFEBABEu);
  assert(st->flags_lo == 5u && st->flags_hi == 1u);

  std::printf("test_safety: all checks passed\n");
  return 0;
}
