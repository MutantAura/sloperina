#include <cassert>
#include <cstdio>
#include <cstring>

#include "app/feature.hpp"
#include "features/debug/frametrace.hpp"
#include "features/debug/freecam.hpp"
#include "features/link/hsstore.hpp"
#include "features/link/lank.hpp"
#include "features/link/ragdoll.hpp"

using namespace gz;

int main() {
  // 1. Registry now has all 37 modular bolt-on features.
  auto regs = app::feature_registry();
  assert(regs.size() == 37u);

  // 2. Zstd stored-frame builder (gamepatch).
  const u8 payload[] = {'B', 'Y', 'M', 'L', 1, 2, 3, 4};
  u8 frame[64]{};
  const usize n = features::build_zstd_stored_frame(payload, frame);
  assert(n == 4u + 1u + 8u + 3u + sizeof(payload));
  // Check Zstd magic 0xFD2FB528 LE.
  assert(frame[0] == 0x28 && frame[1] == 0xB5 && frame[2] == 0x2F && frame[3] == 0xFD);
  assert(frame[4] == 0xE0);
  // Check payload copy at offset 16.
  assert(std::memcmp(frame + 16, payload, sizeof(payload)) == 0);
  // Too-small buffer returns 0.
  assert(features::build_zstd_stored_frame(payload, std::span<u8>{frame, 8}) == 0u);

  // 3. Remote commands for lank, freecam, frametrace.
  FixedString<512> out{};
  auto sink = out.sink();
  assert(features::lank_feature().on_remote("lank", "lank", sink));
  assert(features::lank_feature().lank_enabled);
  out.clear();
  assert(features::freecam_feature().on_remote("freecam", "", sink));
  assert(features::freecam_feature().enabled);
  features::freecam_feature().set_enabled(false);
  out.clear();
  assert(features::frametrace_feature().on_remote("frametrace", "", sink));
  assert(features::frametrace_feature().enabled);
  features::frametrace_feature().set_enabled(false);

  std::printf("test_parity6: all checks passed (37 features + zstd stored frame + debug tools)\n");
  return 0;
}
