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

enum class UiStyle : u8 {
  Native = 0,
  Classic = 1,
};

enum class PanelCorner : u8 {
  TopLeft = 0,
  TopRight = 1,
  BottomLeft = 2,
  BottomRight = 3,
  Custom = 4,
};

enum class InputDisplayStyle : u8 {
  Row = 0,
  Pro = 1,
  Minimal = 2,
};

enum class InputDisplaySize : u8 {
  Small = 0,
  Medium = 1,
  Large = 2,
};

enum class InputDisplayAttach : u8 {
  AboveWatches = 0,
  BelowWatches = 1,
  Free = 2,
};

struct WatchRow {
  std::array<char, 16> label{};
  std::array<char, 40> value{};
  u32 rgb = 0xFFFFFFu;
  bool locked = false;
};

struct WatchFrame {
  bool visible = false;
  PanelCorner corner = PanelCorner::BottomLeft;
  i32 x = 24;
  i32 y = 24;
  usize count = 0;
  std::array<WatchRow, 24> rows{};
};

struct LogNoticeEntry {
  std::array<char, 96> text{};
  u32 rgb = 0xF5EFE0u;
  u16 age_frames = 0;
  u16 max_frames = 180;
};

struct LogFrame {
  usize count = 0;
  std::array<LogNoticeEntry, 8> entries{};
};

struct InputDisplayFrame {
  bool visible = false;
  InputDisplayStyle style = InputDisplayStyle::Row;
  InputDisplaySize size = InputDisplaySize::Medium;
  InputDisplayAttach attach = InputDisplayAttach::AboveWatches;
  i32 x = 24;
  i32 y = 24;
  u32 buttons = 0;
  i32 lx = 0;
  i32 ly = 0;
  i32 rx = 0;
  i32 ry = 0;
  u8 controller = 0;
};

struct GuideFrame {
  bool visible = false;
  std::array<char, 192> text{};
};

struct PauseIconState {
  bool visible = false;
  bool stepping = false;
};

struct SplashState {
  bool visible = false;
  f32 alpha = 1.0f;
  std::array<char, 48> title{};
  std::array<char, 64> subtitle{};
};

struct CpuUiFrame {
  UiStyle style = UiStyle::Native;
  f32 opacity = 0.90f;
  TextPanel menu{};
  TextPanel notice{};
  WatchFrame watches{};
  LogFrame log_notices{};
  InputDisplayFrame input_display{};
  GuideFrame guide{};
  PauseIconState pause_icon{};
  SplashState splash{};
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
