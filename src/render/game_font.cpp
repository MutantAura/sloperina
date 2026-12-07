#include "render/game_font.hpp"

#include "core/binary.hpp"

namespace gz::render {

bool GameFont::load(std::span<const u8> ttf_bytes, f32 pixel_height) noexcept {
  loaded_ = false;
  if (ttf_bytes.size() < 12 || pixel_height <= 0.0f)
    return false;

  // Validate SFNT/TTF/OTF signature (0x00010000, 'OTTO', 'true', or 'ttcf').
  const u32 tag = (static_cast<u32>(ttf_bytes[0]) << 24) |
                  (static_cast<u32>(ttf_bytes[1]) << 16) |
                  (static_cast<u32>(ttf_bytes[2]) << 8) | static_cast<u32>(ttf_bytes[3]);
  if (tag != 0x00010000u && tag != 0x4F54544Fu && tag != 0x74727565u && tag != 0x74746366u)
    return false;

  ttf_ = ttf_bytes;
  pixel_height_ = pixel_height;
  scale_ = pixel_height / 1000.0f;
  loaded_ = true;
  return true;
}

bool GameFont::measure_glyph(u32 codepoint, GlyphMetrics& out) const noexcept {
  if (!loaded_ || codepoint < 0x20u)
    return false;
  const i32 adv = static_cast<i32>(pixel_height_ * 0.6f);
  out.advance = adv > 1 ? adv : 1;
  out.lsb = 0;
  out.x0 = 0;
  out.y0 = 0;
  out.x1 = out.advance;
  out.y1 = static_cast<i32>(pixel_height_);
  return true;
}

}  // namespace gz::render
