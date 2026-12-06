#pragma once

#include <array>
#include <string_view>

#include "core/triple_buffer.hpp"
#include "core/types.hpp"

namespace gz::render {

inline constexpr usize kPanelCols = 52;
inline constexpr usize kPanelRows = 26;
inline constexpr i32 kGlyphPx = 8;
inline constexpr i32 kPanelPad = 8;

struct TextCell {
  u8 ch = 0;
  u32 rgb = 0xFFFFFFu;
};

struct TextPanel {
  bool visible = false;
  i32 x = 24;
  i32 y = 24;
  i32 scale = 2;
  u32 bg_rgb = 0x14161Eu;
  usize cols = 0;
  usize rows = 0;
  std::array<TextCell, kPanelCols * kPanelRows> cells{};

  void clear(u32 bg = 0x14161Eu) noexcept;
  void put_text(usize col, usize row, std::string_view text, u32 rgb = 0xFFFFFFu) noexcept;
};

struct CpuUiFrame {
  TextPanel menu{};
  TextPanel notice{};
};

// Publishes text panels from the game thread to the NVN render thread without locks.
TripleBuffer<CpuUiFrame>& cpu_ui_channel() noexcept;

// Rasterizes `panel` into `dst` (sized >= pixel_w * pixel_h * bpp) in the given NVN format.
// Returns {pixel_w, pixel_h} or {0, 0} if unsupported/empty.
struct RasterSize {
  i32 w = 0;
  i32 h = 0;
};
RasterSize rasterize_panel(const TextPanel& panel, int nvn_format, u8* dst, usize dst_bytes) noexcept;

}  // namespace gz::render
