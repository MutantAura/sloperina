#pragma once

#include <span>

#include "core/types.hpp"

namespace gz::render {

struct GlyphMetrics {
  i32 advance = 0;
  i32 lsb = 0;
  i32 x0 = 0;
  i32 y0 = 0;
  i32 x1 = 0;
  i32 y1 = 0;
};

// Lightweight TrueType font wrapper (zero heap allocation; uses caller-supplied TTF buffer).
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
