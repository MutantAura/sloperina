#include "render/native_ui.hpp"

#include <span>

#include "render/font_bitmap.hpp"

namespace gz::render {

// Software RGBA8 canvas implementing IUiCanvas (used for host preview and CPU fallback).
// TODO(PORT_TODO PT-19): Audit parity with master nativeui.c & host/nativepreview.c.
class CpuCanvas final : public IUiCanvas {
 public:
  CpuCanvas(std::span<u32> pixels, i32 width, i32 height) noexcept
      : pixels_(pixels), width_(width), height_(height) {}

  void fill_rect(i32 x, i32 y, i32 w, i32 h, u32 rgba) noexcept override {
    if (w <= 0 || h <= 0 || width_ <= 0 || height_ <= 0)
      return;
    const i32 x0 = x < 0 ? 0 : x;
    const i32 y0 = y < 0 ? 0 : y;
    const i32 x1 = (x + w) > width_ ? width_ : (x + w);
    const i32 y1 = (y + h) > height_ ? height_ : (y + h);
    for (i32 py = y0; py < y1; ++py) {
      const usize row = static_cast<usize>(py) * static_cast<usize>(width_);
      for (i32 px = x0; px < x1; ++px) {
        const usize idx = row + static_cast<usize>(px);
        if (idx < pixels_.size())
          pixels_[idx] = rgba;
      }
    }
  }

  void draw_text(i32 x, i32 y, std::string_view text, u32 rgba, i32 scale) noexcept override {
    if (scale <= 0)
      scale = 1;
    i32 cx = x;
    for (char ch : text) {
      const u8 uc = static_cast<u8>(ch);
      if (uc >= kFontFirst && uc <= kFontLast) {
        const auto& glyph = kFont8x8[uc - kFontFirst];
        for (i32 gy = 0; gy < 8; ++gy) {
          const u8 bits = glyph[static_cast<usize>(gy)];
          for (i32 gx = 0; gx < 8; ++gx) {
            if ((bits & (0x80u >> gx)) != 0)
              fill_rect(cx + gx * scale, y + gy * scale, scale, scale, rgba);
          }
        }
      }
      cx += 8 * scale;
    }
  }

 private:
  std::span<u32> pixels_;
  i32 width_ = 0;
  i32 height_ = 0;
};

void render_canvas_sample(std::span<u32> rgba_buf, i32 w, i32 h,
                          std::string_view title) noexcept {
  CpuCanvas canvas(rgba_buf, w, h);
  canvas.fill_rect(0, 0, w, h, 0xFF14161Eu);
  canvas.draw_text(8, 8, title, 0xFFFFFFFFu, 1);
}

}  // namespace gz::render
