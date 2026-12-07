#include "game/astc.hpp"

namespace gz::game {

bool astc_decode_block_4x4(std::span<const u8, 16> block, std::span<u8, 64> out_rgba) noexcept {
  // Void-extent (solid color) ASTC block fast-path (bits [8:0] == 0x1FC).
  const u32 hdr = static_cast<u32>(block[0]) | (static_cast<u32>(block[1]) << 8);
  if ((hdr & 0x1FFu) == 0x1FCu) {
    const u8 r = block[9];
    const u8 g = block[11];
    const u8 b = block[13];
    const u8 a = block[15];
    for (usize i = 0; i < 16; ++i) {
      out_rgba[i * 4 + 0] = r;
      out_rgba[i * 4 + 1] = g;
      out_rgba[i * 4 + 2] = b;
      out_rgba[i * 4 + 3] = a;
    }
    return true;
  }
  // Full partition/ISE decoding can expand here when game_image icon decoding is bolted on.
  for (usize i = 0; i < 64; ++i)
    out_rgba[i] = 0;
  return false;
}

}  // namespace gz::game
