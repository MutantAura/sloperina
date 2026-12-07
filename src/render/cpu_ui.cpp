#include "render/cpu_ui.hpp"

#include <cstdarg>
#include <cstdio>

#include "render/font_bitmap.hpp"
#include "render/nvn_types.hpp"

namespace gz::render {

namespace {

constinit TripleBuffer<CpuUiFrame> g_cpu_ui{};

u16 f32_to_f16(f32 v) noexcept {
  // Simple normalized [0..1] -> IEEE 754 binary16 conversion.
  if (v <= 0.0f)
    return 0;
  if (v >= 1.0f)
    return 0x3C00u;
  const u32 bits = __builtin_bit_cast(u32, v);
  const i32 exp = static_cast<i32>((bits >> 23) & 0xFFu) - 127 + 15;
  if (exp <= 0)
    return 0;
  const u32 mant = (bits >> 13) & 0x3FFu;
  return static_cast<u16>((static_cast<u32>(exp) << 10) | mant);
}

void write_pixel(u8* p, int fmt, u32 rgb) noexcept {
  const u8 r = static_cast<u8>((rgb >> 16) & 0xFFu);
  const u8 g = static_cast<u8>((rgb >> 8) & 0xFFu);
  const u8 b = static_cast<u8>(rgb & 0xFFu);
  switch (fmt) {
    case kNvnFmtRgba8:
    case kNvnFmtRgba8Srgb:
    case kNvnFmtRgbx8Srgb:
      p[0] = r;
      p[1] = g;
      p[2] = b;
      p[3] = 0xFFu;
      break;
    case kNvnFmtRgb10A2: {
      const u32 r10 = (static_cast<u32>(r) * 1023u) / 255u;
      const u32 g10 = (static_cast<u32>(g) * 1023u) / 255u;
      const u32 b10 = (static_cast<u32>(b) * 1023u) / 255u;
      const u32 packed = r10 | (g10 << 10) | (b10 << 20) | (3u << 30);
      p[0] = static_cast<u8>(packed);
      p[1] = static_cast<u8>(packed >> 8);
      p[2] = static_cast<u8>(packed >> 16);
      p[3] = static_cast<u8>(packed >> 24);
      break;
    }
    case kNvnFmtRgba16F: {
      const u16 hr = f32_to_f16(static_cast<f32>(r) / 255.0f);
      const u16 hg = f32_to_f16(static_cast<f32>(g) / 255.0f);
      const u16 hb = f32_to_f16(static_cast<f32>(b) / 255.0f);
      const u16 ha = 0x3C00u;
      auto* h = reinterpret_cast<u16*>(p);
      h[0] = hr;
      h[1] = hg;
      h[2] = hb;
      h[3] = ha;
      break;
    }
    default:
      break;
  }
}

}  // namespace

TripleBuffer<CpuUiFrame>& cpu_ui_channel() noexcept { return g_cpu_ui; }

void TextPanel::clear(u32 bg) noexcept {
  visible = false;
  is_menu = false;
  show_controls = false;
  edit_alone = false;
  has_any_hint = false;
  has_any_check = false;
  page_id = 0;
  nav_dir = 0;
  selected_item_id = -1;
  bg_rgb = bg;
  cols = 0;
  rows = 0;
  scroll_first = 0;
  scroll_visible = 0;
  scroll_total = 0;
  scroll_top = 0;
  inner_first = 0;
  inner_visible = 0;
  inner_total = 0;
  inner_top = 0;
  crumb[0] = '\0';
  hint[0] = '\0';
  widest_label[0] = '\0';
  widest_value[0] = '\0';
  widest_hint[0] = '\0';
  for (auto& rm : row_meta) {
    rm.kind = RowKind::Normal;
    rm.indent = 0;
    rm.selected = false;
    rm.plain = false;
    rm.is_choice = false;
    rm.grid = false;
    rm.squeeze_from = 0;
    rm.cursor_start = -1;
    rm.cursor_len = 0;
    rm.item_id = -1;
    rm.icon = GamePic::None;
    rm.gfx_icon = 0;
    rm.label[0] = '\0';
    rm.value[0] = '\0';
  }
  for (auto& c : cells) {
    c.ch = 0;
    c.rgb = 0xFFFFFFu;
  }
}

void TextPanel::set_row_meta(usize row, RowKind kind, u8 indent, bool selected,
                             std::string_view label, std::string_view value) noexcept {
  if (row >= kPanelRows)
    return;
  auto& rm = row_meta[row];
  rm.kind = kind;
  rm.indent = indent;
  rm.selected = selected;
  usize n = label.size() < rm.label.size() - 1 ? label.size() : rm.label.size() - 1;
  for (usize i = 0; i < n; ++i)
    rm.label[i] = label[i];
  rm.label[n] = '\0';
  n = value.size() < rm.value.size() - 1 ? value.size() : rm.value.size() - 1;
  for (usize i = 0; i < n; ++i)
    rm.value[i] = value[i];
  rm.value[n] = '\0';
}

void TextPanel::set_crumb(std::string_view text) noexcept {
  const usize n = text.size() < crumb.size() - 1 ? text.size() : crumb.size() - 1;
  for (usize i = 0; i < n; ++i)
    crumb[i] = text[i];
  crumb[n] = '\0';
}

void TextPanel::set_hint(std::string_view text) noexcept {
  const usize n = text.size() < hint.size() - 1 ? text.size() : hint.size() - 1;
  for (usize i = 0; i < n; ++i)
    hint[i] = text[i];
  hint[n] = '\0';
}

void TextPanel::set_widest(std::string_view label, std::string_view value,
                           std::string_view hint_text) noexcept {
  auto copy_to = [](auto& dst, std::string_view src) {
    const usize n = src.size() < dst.size() - 1 ? src.size() : dst.size() - 1;
    for (usize i = 0; i < n; ++i)
      dst[i] = src[i];
    dst[n] = '\0';
  };
  copy_to(widest_label, label);
  copy_to(widest_value, value);
  copy_to(widest_hint, hint_text);
}

void TextPanel::put_text(usize col, usize row, std::string_view text, u32 rgb) noexcept {
  if (row >= kPanelRows)
    return;
  if (row + 1 > rows)
    rows = row + 1;
  for (usize i = 0; i < text.size() && col + i < kPanelCols; ++i) {
    auto& cell = cells[row * kPanelCols + col + i];
    cell.ch = static_cast<u8>(text[i]);
    cell.rgb = rgb;
    if (col + i + 1 > cols)
      cols = col + i + 1;
  }
}

RasterSize rasterize_panel(const TextPanel& panel, int nvn_format, u8* dst, usize dst_bytes) noexcept {
  const usize bpp = nvn_format_bpp(nvn_format);
  if (!panel.visible || panel.cols == 0 || panel.rows == 0 || bpp == 0)
    return {};

  const i32 s = panel.scale < 1 ? 1 : (panel.scale > 4 ? 4 : panel.scale);
  const i32 w = static_cast<i32>(panel.cols) * kGlyphPx * s + kPanelPad * 2;
  const i32 h = static_cast<i32>(panel.rows) * kGlyphPx * s + kPanelPad * 2;
  const usize needed = static_cast<usize>(w) * static_cast<usize>(h) * bpp;
  if (needed > dst_bytes)
    return {};

  // Fill background.
  for (i32 y = 0; y < h; ++y) {
    u8* row_ptr = dst + static_cast<usize>(y) * static_cast<usize>(w) * bpp;
    for (i32 x = 0; x < w; ++x)
      write_pixel(row_ptr + static_cast<usize>(x) * bpp, nvn_format, panel.bg_rgb);
  }

  // Draw 1px border.
  constexpr u32 kBorder = 0x4A5568u;
  for (i32 x = 0; x < w; ++x) {
    write_pixel(dst + static_cast<usize>(x) * bpp, nvn_format, kBorder);
    write_pixel(dst + (static_cast<usize>(h - 1) * static_cast<usize>(w) + static_cast<usize>(x)) * bpp,
                nvn_format, kBorder);
  }
  for (i32 y = 0; y < h; ++y) {
    write_pixel(dst + static_cast<usize>(y) * static_cast<usize>(w) * bpp, nvn_format, kBorder);
    write_pixel(dst + (static_cast<usize>(y) * static_cast<usize>(w) + static_cast<usize>(w - 1)) * bpp,
                nvn_format, kBorder);
  }

  // Rasterize glyphs.
  for (usize r = 0; r < panel.rows; ++r) {
    for (usize c = 0; c < panel.cols; ++c) {
      const auto& cell = panel.cells[r * kPanelCols + c];
      if (cell.ch < kFontFirst || cell.ch > kFontLast)
        continue;
      const auto& glyph = kFont8x8[cell.ch - kFontFirst];
      const i32 gx = kPanelPad + static_cast<i32>(c) * kGlyphPx * s;
      const i32 gy = kPanelPad + static_cast<i32>(r) * kGlyphPx * s;
      for (i32 row_bit = 0; row_bit < 8; ++row_bit) {
        const u8 bits = glyph[static_cast<usize>(row_bit)];
        if (!bits)
          continue;
        for (i32 col_bit = 0; col_bit < 8; ++col_bit) {
          if ((bits & (0x80u >> col_bit)) == 0)
            continue;
          for (i32 dy = 0; dy < s; ++dy) {
            const i32 py = gy + row_bit * s + dy;
            u8* py_ptr = dst + static_cast<usize>(py) * static_cast<usize>(w) * bpp;
            for (i32 dx = 0; dx < s; ++dx) {
              const i32 px = gx + col_bit * s + dx;
              write_pixel(py_ptr + static_cast<usize>(px) * bpp, nvn_format, cell.rgb);
            }
          }
        }
      }
    }
  }

  return {w, h};
}

namespace {

constexpr usize kMaxLogNotices = 4;  // master GFX_LOG_MAX
constexpr u16 kNoticeTotalFrames = 120;  // 60 solid + 60 fade (master LOG_SOLID + LOG_FADE)

constinit std::array<LogNoticeEntry, kMaxLogNotices> g_notices{};
constinit bool g_any_notice_posted = false;

}  // namespace

void post_notice(std::string_view msg, u32 rgb) noexcept {
  if (msg.empty())
    return;
  for (usize i = kMaxLogNotices - 1; i > 0; --i)
    g_notices[i] = g_notices[i - 1];
  LogNoticeEntry e{};
  const usize n = msg.size() < e.text.size() - 1 ? msg.size() : e.text.size() - 1;
  for (usize i = 0; i < n; ++i)
    e.text[i] = msg[i];
  e.text[n] = '\0';
  e.rgb = rgb;
  e.age_frames = 0;
  e.max_frames = kNoticeTotalFrames;
  g_notices[0] = e;
  g_any_notice_posted = true;
}

void post_noticef(const char* fmt, ...) noexcept {
  if (!fmt)
    return;
  char buf[96]{};
  va_list va;
  va_start(va, fmt);
  const int n = std::vsnprintf(buf, sizeof(buf), fmt, va);
  va_end(va);
  if (n > 0) {
    const usize len = static_cast<usize>(n) < sizeof(buf) - 1 ? static_cast<usize>(n) : sizeof(buf) - 1;
    post_notice({buf, len});
  }
}

void tick_notices(LogFrame& out) noexcept {
  out.count = 0;
  for (usize i = 0; i < kMaxLogNotices; ++i) {
    auto& e = g_notices[i];
    if (e.text[0] == '\0')
      continue;
    if (++e.age_frames > e.max_frames) {
      e.text[0] = '\0';
      continue;
    }
    if (out.count < out.entries.size())
      out.entries[out.count++] = e;
  }
}

bool has_active_notices() noexcept { return g_any_notice_posted; }

}  // namespace gz::render
