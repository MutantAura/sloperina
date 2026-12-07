// Host tests for game_patch stored Zstd frames and full 4x4 LDR ASTC block decoding.
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>

#include "game/astc.hpp"
#include "game/game_patch.hpp"

using namespace gz;
using namespace gz::game;

namespace {

void test_stored_frame() {
  // Empty input -> 1 stored block with last=1, size=0.
  auto empty_frame = game_patch_stored_frame({});
  assert(empty_frame);
  assert(empty_frame.size() == 4 + 1 + 8 + 3);
  const u8* ef = empty_frame.data();
  assert(ef[0] == 0x28 && ef[1] == 0xB5 && ef[2] == 0x2F && ef[3] == 0xFD);
  assert(ef[4] == 0xE0);
  assert((ef[13] & 1u) == 1u);

  // Small payload -> single stored block.
  const std::array<u8, 6> hello = {'H', 'y', 'r', 'u', 'l', 'e'};
  auto small_frame = game_patch_stored_frame(hello);
  assert(small_frame);
  assert(small_frame.size() == 4 + 1 + 8 + 3 + 6);
  const u8* sf = small_frame.data();
  const u32 hdr = static_cast<u32>(sf[13]) | (static_cast<u32>(sf[14]) << 8) |
                  (static_cast<u32>(sf[15]) << 16);
  assert((hdr & 1u) == 1u);
  assert(((hdr >> 1) & 3u) == 0u);  // stored block
  assert((hdr >> 3) == 6u);
  assert(std::memcmp(sf + 16, hello.data(), 6) == 0);

  // Multi-block payload (> 128 KiB) -> 2 stored blocks.
  std::array<u8, 130 * 1024> big{};
  for (usize i = 0; i < big.size(); ++i)
    big[i] = static_cast<u8>(i & 0xFFu);
  auto big_frame = game_patch_stored_frame(big);
  assert(big_frame);
  assert(big_frame.size() == 4 + 1 + 8 + 2 * 3 + big.size());
  const u8* bf = big_frame.data();
  const u32 h0 = static_cast<u32>(bf[13]) | (static_cast<u32>(bf[14]) << 8) |
                 (static_cast<u32>(bf[15]) << 16);
  assert((h0 & 1u) == 0u);  // not last block
  assert((h0 >> 3) == 128 * 1024);
}

void test_astc_decode() {
  // 1. Void-extent solid color block (R=0x11, G=0x22, B=0x33, A=0xFF).
  std::array<u8, 16> void_blk{};
  void_blk[0] = 0xFC;
  void_blk[1] = 0xFD;  // bit 0 = 1 (LDR void extent), bit 1 = 0
  void_blk[9] = 0x11;
  void_blk[11] = 0x22;
  void_blk[13] = 0x33;
  void_blk[15] = 0xFF;

  std::array<u8, 64> rgba{};
  assert(astc_decode_block_4x4(void_blk, rgba));
  for (usize i = 0; i < 16; ++i) {
    assert(rgba[i * 4 + 0] == 0x11);
    assert(rgba[i * 4 + 1] == 0x22);
    assert(rgba[i * 4 + 2] == 0x33);
    assert(rgba[i * 4 + 3] == 0xFF);
  }

  // 2. Reserved / invalid block returns false and fills error magenta (255, 0, 255, 255).
  std::array<u8, 16> bad_blk{};
  assert(!astc_decode_block_4x4(bad_blk, rgba));
  assert(rgba[0] == 255 && rgba[1] == 0 && rgba[2] == 255 && rgba[3] == 255);
}

}  // namespace

int main() {
  test_stored_frame();
  test_astc_decode();
  std::printf("test_gamepatch: all checks passed\n");
  return 0;
}
