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

enum class RowKind : u8 {
  Normal = 0,
  Title,
  Heading,
  Item,
  Submenu,
  ToggleOn,
  ToggleOff,
  Back,
  Hint,
  Gap,
};

struct RowMeta {
  RowKind kind = RowKind::Normal;
  u8 indent = 0;
  bool selected = false;
  std::array<char, 40> label{};
  std::array<char, 32> value{};
};

struct TextPanel {
  bool visible = false;
  bool is_menu = false;
  bool show_controls = false;
  i32 x = 24;
  i32 y = 24;
  i32 scale = 2;
  u32 bg_rgb = 0x14161Eu;
  usize cols = 0;
  usize rows = 0;
  i32 scroll_first = 0;
  i32 scroll_visible = 0;
  i32 scroll_total = 0;
  i32 scroll_top = 0;
  u32 bind_select = 0xFFFFFFFFu;
  u32 bind_return = 0xFFFFFFFFu;
  u32 bind_menu = 0xFFFFFFFFu;
  std::array<char, 128> crumb{};
  std::array<char, 160> hint{};
  std::array<RowMeta, kPanelRows> row_meta{};
  std::array<TextCell, kPanelCols * kPanelRows> cells{};

  void clear(u32 bg = 0x14161Eu) noexcept;
  void put_text(usize col, usize row, std::string_view text, u32 rgb = 0xFFFFFFu) noexcept;
  void set_row_meta(usize row, RowKind kind, u8 indent, bool selected, std::string_view label,
                    std::string_view value = {}) noexcept;
  void set_crumb(std::string_view text) noexcept;
  void set_hint(std::string_view text) noexcept;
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
