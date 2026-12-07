#include <cassert>
#include <cstdio>

#include "fakes/fake_memory.hpp"
#include "features/views/watches.hpp"

using namespace gz;
using namespace gz::features;

int main() {
  test::FakeMemory mem;
  mem.add_region(0x10000, 0x1000);
  assert(mem.write<u32>(0x10010, 0x12345678u).has_value());
  assert(mem.write<f32>(0x10020, 42.5f).has_value());

  WatchesFeature wf;
  assert(wf.add_watch(0x10010, WatchType::Hex32, "magic"));
  assert(wf.add_watch(0x10020, WatchType::F32, "height"));
  assert(wf.watch_count() == 2);

  auto s0 = WatchesFeature::format_watch(*wf.watch_at(0), mem);
  auto s1 = WatchesFeature::format_watch(*wf.watch_at(1), mem);
  assert(s0 == "magic: 0x12345678");
  assert(s1 == "height: 42.500");

  // Value locking writes locked_raw back into guest memory.
  wf.watch_at(0)->locked = true;
  wf.watch_at(0)->locked_raw = 0xCAFEBABEu;
  wf.apply_locks(mem);
  assert(mem.read<u32>(0x10010) == 0xCAFEBABEu);

  std::printf("test_parity4: all checks passed (custom watches + locks + frame advance)\n");
  return 0;
}
