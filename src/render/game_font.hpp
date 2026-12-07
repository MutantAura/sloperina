#pragma once

#include <span>

#include "core/types.hpp"

namespace gz::render {

enum class FontFace : u8 {
  Regular = 0,
  Bold = 1,
  Count = 2,
};

struct RasterGlyph {
  const u8* bitmap = nullptr;  // 1-byte alpha coverage, w * h
  i32 w = 0;
  i32 h = 0;
  i32 xoff = 0;
  i32 yoff = 0;
  i32 advance = 0;
  u32 key = 0;
};

// Loads Nintendo's ClarimoUDPE-Regular & DemiBold BFOTF fonts from RomFS on the game thread.
bool game_font_load() noexcept;
bool game_font_ready() noexcept;
// Rasterizes or fetches a cached antialiased glyph on the render thread.
const RasterGlyph* game_font_glyph(FontFace face, u32 codepoint, i32 pixel_height) noexcept;
i32 game_font_ascent(FontFace face, i32 pixel_height) noexcept;

struct GlyphMetrics {
  i32 advance = 0;
  i32 lsb = 0;
  i32 x0 = 0;
  i32 y0 = 0;
  i32 x1 = 0;
  i32 y1 = 0;
};

// Lightweight TrueType font wrapper (host-testable).
class GameFont {
 public:
  constexpr GameFont() noexcept = default;

  bool load(std::span<const u8> ttf_bytes, f32 pixel_height) noexcept;
  constexpr bool loaded() const noexcept { return loaded_; }
  constexpr f32 pixel_height() const noexcept { return pixel_height_; }

  bool measure_glyph(u32 codepoint, GlyphMetrics& out) const noexcept;

 private:
  std::span<const u8> ttf_{};
  f32 pixel_height_ = 0.0f;
  f32 scale_ = 0.0f;
  bool loaded_ = false;
};

}  // namespace gz::render
