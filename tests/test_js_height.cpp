#include <cassert>
#include <cstdio>

#include "fakes/fake_memory.hpp"
#include "features/views/watches.hpp"

using namespace gz;
using namespace gz::features;

// Keep saved watch IDs stable (ported from master:tests/js_height.c).
static_assert(static_cast<u8>(BuiltinWatch::X) == 0);
static_assert(static_cast<u8>(BuiltinWatch::Airwall) == 16);
static_assert(static_cast<u8>(BuiltinWatch::JsHeight) == 17);
static_assert(static_cast<u8>(BuiltinWatch::Safety) == 18);
static_assert(static_cast<u8>(BuiltinWatch::SafetyFlags) == 19);
static_assert(static_cast<u8>(BuiltinWatch::TimeOfDay) == 20);
static_assert(static_cast<u8>(BuiltinWatch::DoorClose) == 21);
static_assert(static_cast<u8>(BuiltinWatch::Drown) == 22);
static_assert(static_cast<u8>(BuiltinWatch::FadeOut) == 23);
static_assert(static_cast<u8>(BuiltinWatch::Respawn) == 24);
static_assert(static_cast<u8>(BuiltinWatch::DrownState) == 25);
static_assert(static_cast<u8>(BuiltinWatch::RespawnX) == 26);
static_assert(static_cast<u8>(BuiltinWatch::RespawnY) == 27);
static_assert(static_cast<u8>(BuiltinWatch::RespawnZ) == 28);
static_assert(kBuiltinWatchCount == 29);

int main() {
  // Synthetic 64-bit addresses above 4 GiB matching master:tests/js_height.c.
  constexpr uptr kBase = 0x1'0000'0000ull;
  constexpr uptr kActor = kBase;
  constexpr uptr kComps = kBase + 0x1000ull;
  constexpr uptr kPlayer = kBase + 0x2000ull;

  test::FakeMemory mem;
  mem.add_region(kActor, 0x400);
  mem.add_region(kComps, 0x400);
  mem.add_region(kPlayer, 0x2000);

  // Unlinked pointer chain returns nullopt cleanly.
  assert(!WatchesFeature::read_js_height(0, mem).has_value());
  assert(!WatchesFeature::read_js_height(kActor, mem).has_value());

  // Wire actor+0x270 -> comps, comps+0x358 -> player, player+0x18E8 -> 12.75f.
  assert(mem.write<u64>(kActor + 0x270u, kComps).has_value());
  assert(mem.write<u64>(kComps + 0x358u, kPlayer).has_value());
  assert(mem.write<f32>(kPlayer + 0x18E8u, 12.75f).has_value());

  auto h = WatchesFeature::read_js_height(kActor, mem);
  assert(h.has_value() && *h == 12.75f);

  // Resetting JS height writes 0.0f cleanly.
  assert(WatchesFeature::reset_js_height(kActor, mem));
  auto h2 = WatchesFeature::read_js_height(kActor, mem);
  assert(h2.has_value() && *h2 == 0.0f);

  // Built-in watch label customization & toggling.
  WatchesFeature wf;
  wf.on_init();
  assert(wf.builtin_enabled(BuiltinWatch::X));
  assert(wf.builtin_enabled(BuiltinWatch::JsHeight));
  wf.set_builtin_enabled(BuiltinWatch::JsHeight, false);
  assert(!wf.builtin_enabled(BuiltinWatch::JsHeight));
  wf.set_builtin_enabled(BuiltinWatch::JsHeight, true);
  assert(wf.builtin_enabled(BuiltinWatch::JsHeight));
  wf.set_builtin_label(BuiltinWatch::JsHeight, "JSH");
  assert(wf.builtin_label(BuiltinWatch::JsHeight) == "JSH");

  std::printf("test_js_height: all checks passed\n");
  return 0;
}
