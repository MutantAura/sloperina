#include "render/gpu/gpu_context.hpp"

#include <array>
#include <cstring>
#include <string_view>

#include "core/string.hpp"
#include "platform/time.hpp"

namespace gz::render::gpu {

namespace {

struct RectF {
  f32 x = 0, y = 0, w = 0, h = 0;
  bool valid = false;
};

void place_corner_rect(PanelCorner corner, i32 custom_x, i32 custom_y, f32 w, f32 h, i32 tex_w,
                       i32 tex_h, f32 margin, f32& out_x, f32& out_y) noexcept {
  out_x = static_cast<f32>(custom_x);
  out_y = static_cast<f32>(custom_y);
  switch (corner) {
    case PanelCorner::TopLeft:
      out_x = margin;
      out_y = margin;
      break;
    case PanelCorner::TopRight:
      out_x = static_cast<f32>(tex_w) - w - margin;
      out_y = margin;
      break;
    case PanelCorner::BottomLeft:
      out_x = margin;
      out_y = static_cast<f32>(tex_h) - h - margin;
      break;
    case PanelCorner::BottomRight:
      out_x = static_cast<f32>(tex_w) - w - margin;
      out_y = static_cast<f32>(tex_h) - h - margin;
      break;
    case PanelCorner::Custom:
      break;
  }
  if (out_x < 0.0f) out_x = 0.0f;
  if (out_y < 0.0f) out_y = 0.0f;
}

void measure_watches_gpu(const WatchFrame& watches, f32 fp_px, f32& out_w, f32& out_h) noexcept {
  const i32 row_px = static_cast<i32>(9.0f * fp_px + 0.5f);
  const f32 cap_h = watches.show_header ? (12.0f * fp_px) : 0.0f;
  const f32 row_h = 11.0f * fp_px;
  const f32 pad_x = 10.0f * fp_px;
  const f32 pad_y = 6.0f * fp_px;
  const f32 fl = 12.0f * fp_px;
  const f32 fr = 16.0f * fp_px;

  f32 max_lbl = 56.0f * fp_px;
  f32 max_val = 48.0f * fp_px;
  for (usize i = 0; i < watches.count && i < watches.rows.size(); ++i) {
    const auto& r = watches.rows[i];
    const f32 lw = measure_text(r.label.data(), FontFace::Regular, row_px);
    const f32 vw = measure_text(r.value.data(), FontFace::Regular, row_px);
    if (lw > max_lbl) max_lbl = lw;
    if (vw > max_val) max_val = vw;
  }
  const f32 content_w = max_lbl + 12.0f * fp_px + max_val;
  out_w = fl + pad_x + content_w + pad_x + fr;
  out_h = pad_y * 2.0f + cap_h + static_cast<f32>(watches.count) * row_h;
}

void draw_watches_at_gpu(const WatchFrame& watches, f32 x, f32 y, f32 band_w, f32 band_h,
                         f32 fp_px, f32 opacity) noexcept {
  const i32 cap_px = static_cast<i32>(7.5f * fp_px + 0.5f);
  const i32 row_px = static_cast<i32>(9.0f * fp_px + 0.5f);
  const f32 cap_h = watches.show_header ? (12.0f * fp_px) : 0.0f;
  const f32 row_h = 11.0f * fp_px;
  const f32 pad_x = 10.0f * fp_px;
  const f32 pad_y = 6.0f * fp_px;
  const f32 fl = 12.0f * fp_px;
  const f32 fr = 16.0f * fp_px;

  draw_band(x, y, band_w, band_h, fl, fr, 0.0f, 0.0f, opacity);
  const f32 cx = x + fl + pad_x;
  const f32 rx = x + band_w - fr - pad_x;
  f32 cy = y + pad_y;
  if (watches.show_header) {
    push_text(cx, cy + (cap_h - static_cast<f32>(cap_px)) * 0.38f, "watches", FontFace::Bold,
              cap_px, rgb_to_gpu(kTitleRgb, 0.92f));
    draw_faded_strip(cx, rx, cy + cap_h - 2.5f * fp_px, 1.0f * fp_px, 0.02f, 0.35f, kTitleRgb,
                     0.55f);
    cy += cap_h;
  }
  for (usize i = 0; i < watches.count && i < watches.rows.size(); ++i) {
    const auto& r = watches.rows[i];
    const f32 ty = cy + (row_h - static_cast<f32>(row_px)) * 0.5f;
    push_text(cx, ty, r.label.data(), FontFace::Regular, row_px, rgb_to_gpu(kDimRgb, 1.0f));
    const u32 vcol = r.locked ? kNoticeRgb : (r.rgb ? r.rgb : kNormalRgb);
    const f32 vw = measure_text(r.value.data(), FontFace::Regular, row_px);
    push_text(rx - vw, ty, r.value.data(), FontFace::Regular, row_px, rgb_to_gpu(vcol, 1.0f));
    cy += row_h;
  }
}

// --- Master-parity Input Display (Row, Controller Picture + Fallback, Minimal) -----------------

namespace {

constexpr f32 kInputCellW = 8.0f;
constexpr f32 kInputCellHt = 10.0f;
constexpr f32 kInputTextTop = 5.0f;
constexpr f32 kInputTextFill = 0.90f;
constexpr f32 kCtrlPicW = 1160.0f;
constexpr f32 kCtrlPicH = 680.0f;
constexpr f32 kHeldAlpha = 0.70f;

struct CtrlSpot {
  i16 x, y, r;
};
struct CtrlPoint {
  f32 x, y;
};

constexpr std::array<CtrlPoint, 28> kProLBand = {{
    {255, 106}, {270, 86},  {285, 75},  {300, 67},  {315, 61},  {330, 56},  {345, 53},
    {360, 51},  {375, 49},  {390, 47},  {405, 46},  {420, 48},  {435, 54},  {452, 62},
    {452, 64},  {435, 65},  {420, 66},  {405, 67},  {390, 68},  {375, 70},  {360, 72},
    {345, 74},  {330, 78},  {315, 82},  {300, 87},  {285, 94},  {270, 102}, {255, 111},
}};

struct CtrlPictureGeom {
  i16 crop[4];
  f32 stick_x[2], stick_y[2], stick_r, stick_line, travel;
  u8 under_stick;
  bool cross;
  f32 cross_x, cross_y, arm_half, arm_len;
  CtrlSpot dpad[4];  // Up, Down, Left, Right
  CtrlSpot abxy[4];  // A, B, X, Y
  CtrlSpot minus, plus;
  bool bands;
  i16 shoulder[2];
};

constexpr std::array<CtrlPictureGeom, 3> kCtrlPics = {{
    // 0: Controller_Pro
    {{150, 30, 1010, 660},
     {348.5f, 683.5f},
     {227.3f, 347.7f},
     51.5f,
     2.0f,
     17.0f,
     59,
     true,
     455.5f,
     347.75f,
     21.5f,
     66.0f,
     {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}},
     {{868, 228, 33}, {800, 288, 33}, {800, 168, 33}, {732, 228, 33}},
     {478, 160, 18},
     {683, 160, 18},
     true,
     {353, 807}},
    // 1: Controller_Grip
    {{195, 25, 965, 665},
     {364.7f, 792.0f},
     {196.8f, 351.8f},
     47.5f,
     1.6f,
     14.0f,
     92,
     false,
     0,
     0,
     0,
     0,
     {{368, 305, 22}, {366, 392, 22}, {320, 350, 22}, {410, 352, 22}},
     {{838, 196, 22}, {792, 238, 22}, {792, 152, 22}, {745, 195, 22}},
     {425, 108, 14},
     {738, 106, 14},
     false,
     {360, 800}},
    // 2: Controller_Console
    {{25, 90, 1125, 585},
     {110.5f, 1046.5f},
     {226.0f, 343.0f},
     36.0f,
     1.3f,
     11.0f,
     92,
     false,
     0,
     0,
     0,
     0,
     {{112, 308, 18}, {112, 376, 18}, {75, 343, 18}, {146, 342, 18}},
     {{1078, 225, 18}, {1045, 258, 18}, {1045, 190, 18}, {1012, 225, 18}},
     {152, 160, 10},
     {1005, 157, 10},
     false,
     {100, 1050}},
}};

constexpr u8 cov_byte(f32 v) noexcept {
  if (v <= 0.0f) return 0u;
  if (v >= 1.0f) return 255u;
  return static_cast<u8>(v * 255.0f + 0.5f);
}

void write_rg8_pixel(u8* base, i32 ax, i32 ay, i32 x, i32 y, u8 alpha) noexcept {
  const usize off = static_cast<usize>(ay + y) * kAtlasStride + static_cast<usize>(ax + x) * 2u;
  base[off + 0u] = 255u;
  base[off + 1u] = alpha;
}

void paint_sampled_rg8(u8* base, i32 ax, i32 ay, i32 w, i32 h,
                       bool (*inside)(f32 x, f32 y, i32 w, i32 h, const void* arg) noexcept,
                       const void* arg) noexcept {
  for (i32 y = 0; y < h; ++y) {
    for (i32 x = 0; x < w; ++x) {
      int hits = 0;
      for (int sy = 0; sy < 4; ++sy) {
        for (int sx = 0; sx < 4; ++sx) {
          if (inside(static_cast<f32>(x) + (static_cast<f32>(sx) + 0.5f) * 0.25f,
                     static_cast<f32>(y) + (static_cast<f32>(sy) + 0.5f) * 0.25f, w, h, arg))
            ++hits;
        }
      }
      write_rg8_pixel(base, ax, ay, x, y, static_cast<u8>((hits * 255 + 8) / 16));
    }
  }
}

bool inside_pad_arm(f32 x, f32 y, i32 w, i32 h, const void* arg) noexcept {
  const int dir = *static_cast<const int*>(arg);  // 0=Up, 1=Down, 2=Left, 3=Right
  const f32 across = (dir == 0 || dir == 1) ? static_cast<f32>(w) : static_cast<f32>(h);
  const f32 r = across * 0.2f;
  const f32 u = (dir == 0) ? y : (dir == 1 ? static_cast<f32>(h) - y : (dir == 2 ? x : static_cast<f32>(w) - x));
  const f32 v = (dir == 0 || dir == 1) ? x : y;
  if (u >= r || (v >= r && v <= across - r))
    return true;
  const f32 cv = (v < r) ? r : (across - r);
  const f32 du = u - r;
  const f32 dv = v - cv;
  return du * du + dv * dv <= r * r;
}

void paint_pad_arm(u8* base, i32 ax, i32 ay, i32 w, i32 h, const void* arg) noexcept {
  paint_sampled_rg8(base, ax, ay, w, h, inside_pad_arm, arg);
}

struct BandPaintArg {
  f32 x0, y0, k;
  bool mirror;
};

bool inside_pad_band(f32 x, f32 y, i32 w, i32 /*h*/, const void* arg) noexcept {
  const auto* b = static_cast<const BandPaintArg*>(arg);
  const f32 px = b->x0 + (b->mirror ? static_cast<f32>(w) - x : x) / b->k;
  const f32 py = b->y0 + y / b->k;
  bool in = false;
  const int n = static_cast<int>(kProLBand.size());
  for (int i = 0, j = n - 1; i < n; j = i++) {
    const CtrlPoint a = kProLBand[static_cast<usize>(i)];
    const CtrlPoint c = kProLBand[static_cast<usize>(j)];
    if ((a.y > py) != (c.y > py) && px < (c.x - a.x) * (py - a.y) / (c.y - a.y) + a.x)
      in = !in;
  }
  return in;
}

void paint_pad_band(u8* base, i32 ax, i32 ay, i32 w, i32 h, const void* arg) noexcept {
  paint_sampled_rg8(base, ax, ay, w, h, inside_pad_band, arg);
}

void paint_cap_ring(u8* base, i32 ax, i32 ay, i32 w, i32 h, const void* arg) noexcept {
  const f32 line = *static_cast<const f32*>(arg);
  const f32 radius = static_cast<f32>(w) * 0.5f;
  for (i32 y = 0; y < h; ++y) {
    for (i32 x = 0; x < w; ++x) {
      const f32 dx = static_cast<f32>(x) + 0.5f - static_cast<f32>(w) * 0.5f;
      const f32 dy = static_cast<f32>(y) + 0.5f - static_cast<f32>(h) * 0.5f;
      const f32 d = radius - fast_sqrtf(dx * dx + dy * dy);
      const f32 cov = (d < line * 0.5f) ? (d + 0.5f) : (line + 0.5f - d);
      write_rg8_pixel(base, ax, ay, x, y, cov_byte(cov));
    }
  }
}

struct MiniPaintArg {
  int kind;     // 0=rounded box/circle, 1=cross
  bool filled;
  f32 line;
};

f32 mini_box_sdf(f32 px, f32 py, f32 w, f32 h) noexcept {
  const f32 r = (w < h ? w : h) * 0.5f;
  const f32 ax = px - w * 0.5f;
  const f32 ay = py - h * 0.5f;
  const f32 qx = (ax < 0.0f ? -ax : ax) - (w * 0.5f - r);
  const f32 qy = (ay < 0.0f ? -ay : ay) - (h * 0.5f - r);
  const f32 ox = qx > 0.0f ? qx : 0.0f;
  const f32 oy = qy > 0.0f ? qy : 0.0f;
  const f32 in = qx > qy ? qx : qy;
  return fast_sqrtf(ox * ox + oy * oy) + (in < 0.0f ? in : 0.0f) - r;
}

void paint_mini_shape(u8* base, i32 ax, i32 ay, i32 w, i32 h, const void* arg) noexcept {
  const auto* m = static_cast<const MiniPaintArg*>(arg);
  const f32 fw = static_cast<f32>(w);
  const f32 fh = static_cast<f32>(h);
  // Master: arm_w = w * (2 * 3 + 1) / (2 * 9 + 1) = w * 7 / 19
  const f32 arm_w = fw * (7.0f / 19.0f);
  for (i32 y = 0; y < h; ++y) {
    for (i32 x = 0; x < w; ++x) {
      const f32 px = static_cast<f32>(x) + 0.5f;
      const f32 py = static_cast<f32>(y) + 0.5f;
      f32 d = 0.0f;
      if (m->kind == 1) {
        const f32 dx = px - fw * 0.5f;
        const f32 dy = py - fh * 0.5f;
        const f32 adx = dx < 0.0f ? -dx : dx;
        const f32 ady = dy < 0.0f ? -dy : dy;
        const f32 across = adx - arm_w * 0.5f;
        const f32 down = ady - arm_w * 0.5f;
        const f32 along_x = adx - fw * 0.5f;
        const f32 along_y = ady - fh * 0.5f;
        const f32 bar_v = across > along_y ? across : along_y;
        const f32 bar_h = down > along_x ? down : along_x;
        d = bar_v < bar_h ? bar_v : bar_h;
      } else {
        d = mini_box_sdf(px, py, fw, fh);
      }
      f32 cov = 0.0f;
      if (m->filled) {
        cov = 0.5f - d;
      } else {
        const f32 edge = d + m->line * 0.5f;
        const f32 aedge = edge < 0.0f ? -edge : edge;
        cov = m->line * 0.5f + 0.5f - aedge;
      }
      write_rg8_pixel(base, ax, ay, x, y, cov_byte(cov));
    }
  }
}


i32 stick_percent(i32 raw) noexcept {
  i32 p = raw * 100 / 32767;
  if (p < -100) p = -100;
  if (p > 100) p = 100;
  return p;
}

constinit f32 g_stick_press_amt[2]{};
constinit u64 g_stick_press_last[2]{};

f32 stick_pressed_ease(int s, bool clicked) noexcept {
  const u64 now = platform::monotonic_ms();
  f32 ms = 1000.0f;
  if (g_stick_press_last[s] != 0 && now >= g_stick_press_last[s]) {
    ms = static_cast<f32>(now - g_stick_press_last[s]);
  }
  g_stick_press_last[s] = now;
  const f32 step = ms / (clicked ? 70.0f : 140.0f);
  g_stick_press_amt[s] = clampf(g_stick_press_amt[s] + (clicked ? step : -step), 0.0f, 1.0f);
  return smooth(g_stick_press_amt[s]);
}

void draw_mini_shape(int kind, bool filled, f32 ox, f32 oy, f32 x0, f32 y0, f32 x1, f32 y1,
                     f32 sc, GpuColor col, bool shadow) noexcept {
  i32 line = static_cast<i32>(1.1f * sc + 0.5f);
  if (line < 1) line = 1;
  if (line > 15) line = 15;
  const i32 w = static_cast<i32>((x1 - x0 + 1.0f) * sc + 0.5f);
  const i32 h = static_cast<i32>((y1 - y0 + 1.0f) * sc + 0.5f);
  if (w < 2 || h < 2)
    return;
  const u32 key = 0x90000000u ^ (static_cast<u32>(kind) << 26) ^ (static_cast<u32>(filled) << 25) ^
                  (static_cast<u32>(line) << 20) ^ (static_cast<u32>(w) << 10) ^ static_cast<u32>(h);
  const MiniPaintArg arg{kind, filled, static_cast<f32>(line)};
  const AtlasEntry* ae = get_or_paint_shape_arg(key, w, h, paint_mini_shape, &arg);
  if (!ae)
    return;
  const f32 sx = ox + x0 * sc;
  const f32 sy = oy + y0 * sc;
  if (shadow) {
    const f32 off = sc > 1.0f ? sc * 0.6f : 1.0f;
    push_atlas_entry(ae, sx + off, sy + off, static_cast<f32>(w), static_cast<f32>(h),
                     GpuColor{0.0f, 0.0f, 0.0f, 0.5f * col.a});
  }
  push_atlas_entry(ae, sx, sy, static_cast<f32>(w), static_cast<f32>(h), col);
}

struct InputRowSlot {
  u32 bit;
  i32 name_len;
  u32 glyph_cp;
};

constexpr std::array<InputRowSlot, 16> kRowButtonSlots = {{
    {app::btn::A, 1, glyph::kBtnA},         {app::btn::B, 1, glyph::kBtnB},
    {app::btn::X, 1, glyph::kBtnX},         {app::btn::Y, 1, glyph::kBtnY},
    {app::btn::L, 1, glyph::kBtnL},         {app::btn::R, 1, glyph::kBtnR},
    {app::btn::ZL, 2, glyph::kBtnZL},       {app::btn::ZR, 2, glyph::kBtnZR},
    {app::btn::Plus, 1, glyph::kPlus},      {app::btn::Minus, 1, glyph::kMinus},
    {app::btn::L3, 2, glyph::kLStickPress}, {app::btn::R3, 2, glyph::kRStickPress},
    {app::btn::DUp, 1, glyph::kDpadUp},     {app::btn::DDown, 1, glyph::kDpadDown},
    {app::btn::DLeft, 1, glyph::kDpadLeft}, {app::btn::DRight, 1, glyph::kDpadRight},
}};

struct MiniBtnBox {
  u32 bit;
  i16 x0, y0, x1, y1;
};

constexpr std::array<MiniBtnBox, 10> kMiniButtons = {{
    {app::btn::ZL, 4, 0, 18, 4},       {app::btn::L, 22, 0, 36, 4},
    {app::btn::R, 116, 0, 130, 4},     {app::btn::ZR, 134, 0, 148, 4},
    {app::btn::Minus, 62, 0, 68, 6},   {app::btn::Plus, 84, 0, 90, 6},
    {app::btn::A, 140, 16, 146, 22},   {app::btn::B, 133, 23, 139, 29},
    {app::btn::X, 133, 9, 139, 15},    {app::btn::Y, 126, 16, 132, 22},
}};

}  // namespace

f32 input_display_scale(const InputDisplayFrame& pad, f32 fp_px) noexcept {
  const f32 sz_mult = (pad.size == InputDisplaySize::Small)
                          ? 0.50f
                          : (pad.size == InputDisplaySize::Medium ? 0.75f : 1.00f);
  return fp_px * sz_mult;
}

void measure_input_display_gpu(const InputDisplayFrame& pad, f32 fp_px, f32 band_sc, f32& out_w,
                               f32& out_h) noexcept {
  const f32 sc = input_display_scale(pad, fp_px);
  const int dev = pad.controller <= 2 ? static_cast<int>(pad.controller) : 0;
  const bool have_pic = (pad.style == InputDisplayStyle::Pro) && ctrl_tex_ready(dev);
  const f32 fl = pad.show_background ? (12.0f * band_sc) : 0.0f;
  const f32 fr = pad.show_background ? (16.0f * band_sc) : 0.0f;
  const f32 pad_l = pad.show_background ? (fl + 4.0f * band_sc) : 0.0f;
  const f32 pad_r = pad.show_background ? (fr + 4.0f * band_sc) : 0.0f;
  const f32 pad_y = pad.show_background ? (4.0f * sc) : 0.0f;

  f32 content_w = 0.0f;
  f32 content_h = 0.0f;
  if (pad.style == InputDisplayStyle::Row) {
    i32 total_cols = 0;
    if (pad.show_lstick) total_cols += 10;
    if (pad.show_rstick) total_cols += 10;
    if (pad.show_buttons) {
      for (const auto& s : kRowButtonSlots)
        total_cols += s.name_len + 1;
    }
    if (total_cols == 0) total_cols = 10;
    content_w = static_cast<f32>(total_cols + 2) * kInputCellW * sc;
    content_h = (kInputTextTop * 2.0f + kInputCellHt) * sc;
  } else if (pad.style == InputDisplayStyle::Minimal) {
    content_w = 21.0f * kInputCellW * sc;
    content_h = (kInputTextTop + 1.0f + 4.0f * kInputCellHt + kInputTextTop - 3.0f) * sc;
  } else {
    content_h = (kInputTextTop + 1.0f + 10.0f * kInputCellHt + kInputTextTop) * sc;
    if (have_pic) {
      const f32 readouts_top = (kInputTextTop + 1.0f + 9.0f * kInputCellHt) * sc;
      const f32 area_h = readouts_top - kInputCellHt * sc - 3.0f * sc;
      const auto& geom = kCtrlPics[static_cast<usize>(dev)];
      const f32 cw = static_cast<f32>(geom.crop[2] - geom.crop[0]);
      const f32 ch = static_cast<f32>(geom.crop[3] - geom.crop[1]);
      content_w = (area_h > 0.0f && ch > 0.0f) ? (cw * area_h / ch + 2.0f * kInputCellW * sc)
                                               : (22.0f * kInputCellW * sc);
    } else {
      content_w = 22.0f * kInputCellW * sc;
    }
  }
  out_w = content_w + pad_l + pad_r;
  out_h = content_h + pad_y * 2.0f;
}

void draw_input_display_at_gpu(const InputDisplayFrame& pad, f32 x, f32 y, f32 band_w, f32 band_h,
                               f32 fp_px, f32 band_sc, f32 opacity) noexcept {
  const f32 sc = input_display_scale(pad, fp_px);
  const int dev = pad.controller <= 2 ? static_cast<int>(pad.controller) : 0;
  const bool have_pic = (pad.style == InputDisplayStyle::Pro) && ctrl_tex_ready(dev);
  const f32 fl = pad.show_background ? (12.0f * band_sc) : 0.0f;
  const f32 fr = pad.show_background ? (16.0f * band_sc) : 0.0f;
  const f32 pad_l = pad.show_background ? (fl + 4.0f * band_sc) : 0.0f;
  const f32 pad_r = pad.show_background ? (fr + 4.0f * band_sc) : 0.0f;
  const f32 pad_y = pad.show_background ? (4.0f * sc) : 0.0f;

  if (pad.show_background)
    draw_band(x, y, band_w, band_h, fl, fr, 0.0f, 0.0f, opacity);

  const f32 ix = x + pad_l;
  const f32 iy = y + pad_y;
  const f32 iw = band_w - pad_l - pad_r;
  const f32 ih = band_h - pad_y * 2.0f;
  const i32 sticks[4] = {
      pad.show_lstick ? stick_percent(pad.lx) : 0,
      pad.show_lstick ? stick_percent(pad.ly) : 0,
      pad.show_rstick ? stick_percent(pad.rx) : 0,
      pad.show_rstick ? stick_percent(pad.ry) : 0,
  };
  const i32 em = static_cast<i32>(kInputCellHt * kInputTextFill * sc + 0.5f) > 7
                     ? static_cast<i32>(kInputCellHt * kInputTextFill * sc + 0.5f)
                     : 7;
  const i32 gem = static_cast<i32>(static_cast<f32>(em) * 1.5f);
  const bool shadow = !pad.show_background;

  // --- 1. Row style ----------------------------------------------------------------------------
  if (pad.style == InputDisplayStyle::Row) {
    const f32 ox = ix + kInputCellW * sc;
    const f32 mid_y = iy + ih * 0.5f;
    const f32 ty = mid_y - static_cast<f32>(em) * 0.5f;
    i32 col = 0;
    auto draw_stick_pair = [&](i32 sx, i32 sy) {
      std::array<char, 8> bx{}, by{};
      std::snprintf(bx.data(), bx.size(), "%d", sx);
      std::snprintf(by.data(), by.size(), "%d", sy);
      const f32 wx = measure_text(bx.data(), FontFace::Regular, em);
      const f32 wy = measure_text(by.data(), FontFace::Regular, em);
      const f32 rx1 = ox + static_cast<f32>(col + 4) * kInputCellW * sc;
      const f32 rx2 = ox + static_cast<f32>(col + 9) * kInputCellW * sc;
      push_text(rx1 - wx, ty, bx.data(), FontFace::Regular, em, rgb_to_gpu(kLogRgb, 1.0f));
      push_text(rx2 - wy, ty, by.data(), FontFace::Regular, em, rgb_to_gpu(kLogRgb, 1.0f));
      col += 10;
    };
    if (pad.show_lstick) draw_stick_pair(sticks[0], sticks[1]);
    if (pad.show_rstick) draw_stick_pair(sticks[2], sticks[3]);
    if (pad.show_buttons) {
      for (const auto& s : kRowButtonSlots) {
        if ((pad.buttons & s.bit) != 0) {
          const f32 cx = ox + (static_cast<f32>(col) + static_cast<f32>(s.name_len) * 0.5f) *
                                  kInputCellW * sc;
          draw_centred_glyph(s.glyph_cp, gem, cx, mid_y, rgb_to_gpu(kNormalRgb, 1.0f), shadow);
        }
        col += s.name_len + 1;
      }
    }
    return;
  }

  // --- 2. Minimal style ------------------------------------------------------------------------
  if (pad.style == InputDisplayStyle::Minimal) {
    const f32 grid_w = 19.0f * kInputCellW * sc;
    f32 ox = ix + (iw - grid_w) * 0.5f;
    if (ox < ix + kInputCellW * sc) ox = ix + kInputCellW * sc;
    const f32 oy = iy + (kInputTextTop + 1.0f) * sc;
    const GpuColor line_col = rgb_to_gpu(kNormalRgb, 0.90f);
    const GpuColor lit_col = rgb_to_gpu(kNormalRgb, 1.00f);

    if (pad.show_buttons) {
      for (const auto& b : kMiniButtons) {
        const bool held = (pad.buttons & b.bit) != 0;
        draw_mini_shape(0, held, ox, oy, static_cast<f32>(b.x0), static_cast<f32>(b.y0),
                        static_cast<f32>(b.x1), static_cast<f32>(b.y1), sc,
                        held ? lit_col : line_col, shadow);
      }
      // D-pad cross outline + filled held arms.
      constexpr f32 kDx = 16.0f, kDy = 19.0f, kArm = 9.0f, kHalf = 3.0f;
      draw_mini_shape(1, false, ox, oy, kDx - kArm, kDy - kArm, kDx + kArm, kDy + kArm, sc,
                      line_col, shadow);
      constexpr struct { u32 bit; f32 x0, y0, x1, y1; } kMiniArms[4] = {
          {app::btn::DUp, -kHalf, -kArm, kHalf, -1.0f},
          {app::btn::DDown, -kHalf, 1.0f, kHalf, kArm},
          {app::btn::DLeft, -kArm, -kHalf, -1.0f, kHalf},
          {app::btn::DRight, 1.0f, -kHalf, kArm, kHalf},
      };
      for (const auto& a : kMiniArms) {
        if ((pad.buttons & a.bit) != 0)
          draw_mini_shape(0, true, ox, oy, kDx + a.x0, kDy + a.y0, kDx + a.x1, kDy + a.y1, sc,
                          lit_col, false);
      }
    }

    // Left & right sticks: ring + faint click fill + moving dot.
    constexpr f32 kStickX[2] = {62.0f, 90.0f};
    constexpr f32 kStickY = 19.0f, kStickR = 10.0f, kDot = 3.0f;
    constexpr u32 kClickBit[2] = {app::btn::L3, app::btn::R3};
    for (int k = 0; k < 2; ++k) {
      const f32 cx = kStickX[k];
      if ((pad.buttons & kClickBit[k]) != 0) {
        draw_mini_shape(0, true, ox, oy, cx - kStickR, kStickY - kStickR, cx + kStickR,
                        kStickY + kStickR, sc, rgb_to_gpu(kNormalRgb, 0.30f), false);
      }
      draw_mini_shape(0, false, ox, oy, cx - kStickR, kStickY - kStickR, cx + kStickR,
                      kStickY + kStickR, sc, line_col, shadow);
      const f32 sx = cx + static_cast<f32>(sticks[2 * k]) * kStickR / 100.0f;
      const f32 sy = kStickY - static_cast<f32>(sticks[2 * k + 1]) * kStickR / 100.0f;
      draw_mini_shape(0, true, ox, oy, sx - kDot, sy - kDot, sx + kDot, sy + kDot, sc, lit_col,
                      shadow);
    }

    // Readouts on row 3 under the schematic.
    const f32 row_top = oy + 3.0f * kInputCellHt * sc;
    const f32 ty = row_top + (kInputCellHt * sc - static_cast<f32>(em)) * 0.5f;
    const f32 slot_w = measure_text("-100", FontFace::Regular, em);
    const f32 gap = static_cast<f32>(em) * 0.45f;
    const f32 lw = measure_text("L", FontFace::Regular, em);
    const f32 rw = measure_text("R", FontFace::Regular, em);
    const f32 label_w = lw > rw ? lw : rw;
    const f32 total_w = label_w + 2.0f * (gap + slot_w);
    const f32 grid_right = ox + grid_w;
    const bool show_s[2] = {pad.show_lstick, pad.show_rstick};
    for (int s = 0; s < 2; ++s) {
      if (!show_s[s]) continue;
      const f32 left = s ? (grid_right - total_w) : ox;
      push_text(left, ty, s ? "R" : "L", FontFace::Regular, em, rgb_to_gpu(kLogRgb, 1.0f));
      for (int v = 0; v < 2; ++v) {
        std::array<char, 8> txt{};
        std::snprintf(txt.data(), txt.size(), "%d", sticks[2 * s + v]);
        const f32 right = left + label_w + static_cast<f32>(v + 1) * (gap + slot_w);
        const f32 tw = measure_text(txt.data(), FontFace::Regular, em);
        push_text(right - tw, ty, txt.data(), FontFace::Regular, em, rgb_to_gpu(kLogRgb, 1.0f));
      }
    }
    return;
  }

  // --- 3. Controller style (Pro / Grip / Console) ----------------------------------------------
  const f32 readouts_top = iy + (kInputTextTop + 1.0f + 9.0f * kInputCellHt) * sc;
  if (have_pic) {
    const auto& geom = kCtrlPics[static_cast<usize>(dev)];
    const f32 shoulder_row = kInputCellHt * sc;
    const f32 area_x = ix + kInputCellW * sc;
    const f32 area_w = iw - 2.0f * kInputCellW * sc;
    const f32 area_y = iy + shoulder_row + 2.0f * sc;
    const f32 area_h = readouts_top - area_y - sc;
    const f32 cw = static_cast<f32>(geom.crop[2] - geom.crop[0]);
    const f32 ch = static_cast<f32>(geom.crop[3] - geom.crop[1]);
    const f32 k = (area_w / cw < area_h / ch) ? (area_w / cw) : (area_h / ch);
    const f32 px = area_x + (area_w - cw * k) * 0.5f;
    const f32 py = area_y + (area_h - ch * k) * 0.5f;
    auto on_x = [&](f32 ux) -> f32 { return px + (ux - static_cast<f32>(geom.crop[0])) * k; };
    auto on_y = [&](f32 uy) -> f32 { return py + (uy - static_cast<f32>(geom.crop[1])) * k; };

    // Base controller picture.
    const f32 pic_st[4] = {
        static_cast<f32>(geom.crop[0]) / kCtrlPicW,
        static_cast<f32>(geom.crop[1]) / kCtrlPicH,
        static_cast<f32>(geom.crop[2]) / kCtrlPicW,
        static_cast<f32>(geom.crop[3]) / kCtrlPicH,
    };
    push_ctrl_image(dev, px, py, cw * k, ch * k, pic_st, GpuColor{1.0f, 1.0f, 1.0f, 1.0f});

    // Moving & clicking stick caps cut from the picture.
    constexpr u32 kClickBit[2] = {app::btn::L3, app::btn::R3};
    for (int s = 0; s < 2; ++s) {
      const f32 press = stick_pressed_ease(s, (pad.buttons & kClickBit[s]) != 0);
      const i32 tx = sticks[2 * s];
      const i32 ty_s = sticks[2 * s + 1];
      if (tx == 0 && ty_s == 0 && press <= 0.0f)
        continue;
      const f32 cx = geom.stick_x[s];
      const f32 cy = geom.stick_y[s];
      const f32 r = geom.stick_r;
      const f32 under = static_cast<f32>(geom.under_stick) / 255.0f;
      draw_disc(on_x(cx), on_y(cy), (r + 1.0f) * k, GpuColor{under, under, under, 1.0f});
      const f32 scale = 1.0f - 0.08f * press;
      const f32 shade = 1.0f - 0.22f * press;
      const f32 mx = on_x(cx + static_cast<f32>(tx) * geom.travel / 100.0f);
      const f32 my = on_y(cy - static_cast<f32>(ty_s) * geom.travel / 100.0f);
      const f32 R = r * k * scale;
      const int rows = static_cast<int>(2.0f * R + 1.0f);
      for (int j = 0; j < rows; ++j) {
        const f32 top = my - R + static_cast<f32>(j);
        const f32 dy = top + 0.5f - my;
        if (dy * dy >= R * R) continue;
        const f32 half = fast_sqrtf(R * R - dy * dy);
        const f32 h = (top + 1.0f > my + R) ? (my + R - top) : 1.0f;
        const f32 sx0 = cx - half / (k * scale);
        const f32 sx1 = cx + half / (k * scale);
        const f32 sy0 = cy + (top - my) / (k * scale);
        const f32 sy1 = cy + (top + h - my) / (k * scale);
        const f32 st[4] = {sx0 / kCtrlPicW, sy0 / kCtrlPicH, sx1 / kCtrlPicW, sy1 / kCtrlPicH};
        push_ctrl_image(dev, mx - half, top, 2.0f * half, h, st,
                        GpuColor{shade, shade, shade, 1.0f});
      }
      const i32 ring = static_cast<i32>(2.0f * R + 0.5f);
      f32 line = geom.stick_line * k * scale;
      if (line < 1.0f) line = 1.0f;
      const u32 rkey = 0x91000000u ^ (static_cast<u32>(dev) << 20) ^
                       (static_cast<u32>(ring) << 8) ^ static_cast<u32>(line * 16.0f);
      if (const AtlasEntry* ae = get_or_paint_shape_arg(rkey, ring, ring, paint_cap_ring, &line)) {
        push_atlas_entry(ae, mx - static_cast<f32>(ring) * 0.5f, my - static_cast<f32>(ring) * 0.5f,
                         static_cast<f32>(ring), static_cast<f32>(ring),
                         GpuColor{0.0f, 0.0f, 0.0f, 0.90f});
      }
    }

    // Lit held buttons on the controller picture.
    if (pad.show_buttons) {
      auto light_spot = [&](CtrlSpot sp) {
        const f32 r = static_cast<f32>(sp.r) * k;
        draw_disc(on_x(static_cast<f32>(sp.x)), on_y(static_cast<f32>(sp.y)), r < 1.5f ? 1.5f : r,
                  rgb_to_gpu(kNormalRgb, kHeldAlpha));
      };
      constexpr u32 kAbxyBits[4] = {app::btn::A, app::btn::B, app::btn::X, app::btn::Y};
      for (int i = 0; i < 4; ++i) {
        if ((pad.buttons & kAbxyBits[i]) != 0)
          light_spot(geom.abxy[i]);
      }
      if ((pad.buttons & app::btn::Minus) != 0) light_spot(geom.minus);
      if ((pad.buttons & app::btn::Plus) != 0) light_spot(geom.plus);

      constexpr u32 kDpadBits[4] = {app::btn::DUp, app::btn::DDown, app::btn::DLeft, app::btn::DRight};
      for (int dir = 0; dir < 4; ++dir) {
        if ((pad.buttons & kDpadBits[dir]) == 0) continue;
        if (geom.cross) {
          const f32 hw = geom.arm_half, len = geom.arm_len, inner = hw + 2.0f;
          f32 x0 = 0, y0 = 0, x1 = 0, y1 = 0;
          if (dir == 0) { x0 = geom.cross_x - hw; x1 = geom.cross_x + hw; y0 = geom.cross_y - len; y1 = geom.cross_y - inner; }
          else if (dir == 1) { x0 = geom.cross_x - hw; x1 = geom.cross_x + hw; y0 = geom.cross_y + inner; y1 = geom.cross_y + len; }
          else if (dir == 2) { x0 = geom.cross_x - len; x1 = geom.cross_x - inner; y0 = geom.cross_y - hw; y1 = geom.cross_y + hw; }
          else { x0 = geom.cross_x + inner; x1 = geom.cross_x + len; y0 = geom.cross_y - hw; y1 = geom.cross_y + hw; }
          const i32 aw = static_cast<i32>((x1 - x0) * k + 0.5f);
          const i32 ah = static_cast<i32>((y1 - y0) * k + 0.5f);
          if (aw >= 2 && ah >= 2) {
            const u32 akey = 0x92000000u ^ (static_cast<u32>(dir) << 20) ^
                             (static_cast<u32>(aw) << 10) ^ static_cast<u32>(ah);
            if (const AtlasEntry* ae = get_or_paint_shape_arg(akey, aw, ah, paint_pad_arm, &dir)) {
              push_atlas_entry(ae, on_x(x0), on_y(y0), static_cast<f32>(aw), static_cast<f32>(ah),
                               rgb_to_gpu(kNormalRgb, kHeldAlpha));
            }
          }
        } else {
          light_spot(geom.dpad[dir]);
        }
      }

      if (geom.bands) {
        for (int side = 0; side < 2; ++side) {
          const u32 bit = side == 0 ? app::btn::L : app::btn::R;
          if ((pad.buttons & bit) == 0) continue;
          f32 bx0 = 1e9f, bx1 = -1e9f, by0 = 1e9f, by1 = -1e9f;
          for (const auto& q : kProLBand) {
            if (q.x < bx0) bx0 = q.x;
            if (q.x > bx1) bx1 = q.x;
            if (q.y < by0) by0 = q.y;
            if (q.y > by1) by1 = q.y;
          }
          const i32 bw = static_cast<i32>((bx1 - bx0) * k + 1.5f);
          const i32 bh = static_cast<i32>((by1 - by0) * k + 1.5f);
          if (bw >= 2 && bh >= 2) {
            const BandPaintArg barg{bx0, by0, k, side == 1};
            const f32 left = side ? (kCtrlPicW - bx1) : bx0;
            const u32 bkey = 0x93000000u ^ (static_cast<u32>(side) << 20) ^
                             (static_cast<u32>(bw) << 10) ^ static_cast<u32>(bh);
            if (const AtlasEntry* ae = get_or_paint_shape_arg(bkey, bw, bh, paint_pad_band, &barg)) {
              push_atlas_entry(ae, on_x(left), on_y(by0), static_cast<f32>(bw),
                               static_cast<f32>(bh), rgb_to_gpu(kNormalRgb, kHeldAlpha));
            }
          }
        }
      }

      // Shoulder glyphs above the picture: ZL/ZR always, and L/R when not drawn as bands.
      const RasterGlyph* zl_g = game_font_glyph(FontFace::Glyphs, glyph::kBtnZL, gem);
      const f32 step = zl_g ? static_cast<f32>(zl_g->w) * 1.15f : static_cast<f32>(gem) * 0.8f;
      const f32 gy = iy + shoulder_row * 0.5f + sc;
      for (int side = 0; side < 2; ++side) {
        const u32 in_bit = side ? app::btn::R : app::btn::L;
        const u32 out_bit = side ? app::btn::ZR : app::btn::ZL;
        const u32 in_cp = side ? glyph::kBtnR : glyph::kBtnL;
        const u32 out_cp = side ? glyph::kBtnZR : glyph::kBtnZL;
        const f32 sx = on_x(static_cast<f32>(geom.shoulder[side]));
        f32 ox = geom.bands ? sx : (sx + (side ? step : -step));
        if (ox - step * 0.5f < area_x) ox = area_x + step * 0.5f;
        if (ox + step * 0.5f > area_x + area_w) ox = area_x + area_w - step * 0.5f;
        if (!geom.bands) {
          draw_centred_glyph(in_cp, gem, sx, gy,
                             rgb_to_gpu(kNormalRgb, (pad.buttons & in_bit) ? 1.0f : 0.38f), shadow);
        }
        draw_centred_glyph(out_cp, gem, ox, gy,
                           rgb_to_gpu(kNormalRgb, (pad.buttons & out_bit) ? 1.0f : 0.38f), shadow);
      }
    }

    // Stick readouts "%d, %d" centered under each shown stick (or side-by-side if close).
    const f32 ty = readouts_top + (kInputCellHt * sc - static_cast<f32>(em)) * 0.5f;
    const f32 widest = measure_text("-100, -100", FontFace::Regular, em);
    const f32 gap = static_cast<f32>(em) * 1.2f;
    f32 at[2] = {on_x(geom.stick_x[0]), on_x(geom.stick_x[1])};
    if (pad.show_lstick && pad.show_rstick && at[1] - at[0] < widest + gap) {
      const f32 mid = on_x(static_cast<f32>(geom.crop[0] + geom.crop[2]) * 0.5f);
      at[0] = mid - (widest + gap) * 0.5f;
      at[1] = mid + (widest + gap) * 0.5f;
    }
    const bool show_s[2] = {pad.show_lstick, pad.show_rstick};
    for (int s = 0; s < 2; ++s) {
      if (!show_s[s]) continue;
      std::array<char, 16> txt{};
      std::snprintf(txt.data(), txt.size(), "%d, %d", sticks[2 * s], sticks[2 * s + 1]);
      const f32 tw = measure_text(txt.data(), FontFace::Regular, em);
      f32 left = at[s] - tw * 0.5f;
      if (at[s] - widest * 0.5f < area_x)
        left = area_x;
      else if (at[s] + widest * 0.5f > area_x + area_w)
        left = area_x + area_w - tw;
      push_text(left, ty, txt.data(), FontFace::Regular, em, rgb_to_gpu(kLogRgb, 1.0f));
    }
    return;
  }

  // Fallback controller view (when controller pictures aren't cached): exact master glyph layout.
  const f32 ox = ix + kInputCellW * sc;
  const f32 oy = iy + (kInputTextTop + 1.0f) * sc;
  if (pad.show_buttons) {
    constexpr struct { u32 bit; f32 col; f32 row; u32 cp; } kPadGlyphs[] = {
        {app::btn::ZL, 2.0f, 0.5f, glyph::kBtnZL},    {app::btn::L, 4.5f, 0.5f, glyph::kBtnL},
        {app::btn::R, 16.5f, 0.5f, glyph::kBtnR},     {app::btn::ZR, 19.0f, 0.5f, glyph::kBtnZR},
        {app::btn::Minus, 8.5f, 2.5f, glyph::kMinus}, {app::btn::Plus, 12.5f, 2.5f, glyph::kPlus},
        {app::btn::X, 16.5f, 2.5f, glyph::kBtnX},     {app::btn::Y, 14.5f, 3.5f, glyph::kBtnY},
        {app::btn::A, 18.5f, 3.5f, glyph::kBtnA},     {app::btn::B, 16.5f, 4.5f, glyph::kBtnB},
    };
    for (const auto& b : kPadGlyphs) {
      draw_centred_glyph(b.cp, gem, ox + b.col * kInputCellW * sc, oy + b.row * kInputCellHt * sc,
                         rgb_to_gpu(kNormalRgb, (pad.buttons & b.bit) ? 1.0f : 0.38f), shadow);
    }
    // D-pad glyph + lit held arms.
    const f32 dx = ox + 64.0f * sc;
    const f32 dy = oy + 56.0f * sc;
    const u32 dmask = app::btn::DUp | app::btn::DDown | app::btn::DLeft | app::btn::DRight;
    if ((pad.buttons & dmask) == 0) {
      draw_centred_glyph(glyph::kDpad, gem * 2, dx, dy, rgb_to_gpu(kNormalRgb, 0.38f), shadow);
    } else {
      if (pad.buttons & app::btn::DUp) draw_centred_glyph(glyph::kDpadUp, gem * 2, dx, dy, rgb_to_gpu(kNormalRgb, 1.0f), shadow);
      if (pad.buttons & app::btn::DDown) draw_centred_glyph(glyph::kDpadDown, gem * 2, dx, dy, rgb_to_gpu(kNormalRgb, 1.0f), shadow);
      if (pad.buttons & app::btn::DLeft) draw_centred_glyph(glyph::kDpadLeft, gem * 2, dx, dy, rgb_to_gpu(kNormalRgb, 1.0f), shadow);
      if (pad.buttons & app::btn::DRight) draw_centred_glyph(glyph::kDpadRight, gem * 2, dx, dy, rgb_to_gpu(kNormalRgb, 1.0f), shadow);
    }
  }
  constexpr f32 kFallbackSticks[2][2] = {{36.0f, 36.0f}, {96.0f, 56.0f}};
  constexpr u32 kClickBit[2] = {app::btn::L3, app::btn::R3};
  for (int k = 0; k < 2; ++k) {
    const f32 cx = kFallbackSticks[k][0], cy = kFallbackSticks[k][1];
    if ((pad.buttons & kClickBit[k]) != 0)
      draw_disc(ox + cx * sc, oy + cy * sc, 10.0f * sc, rgb_to_gpu(kNormalRgb, 0.30f));
    draw_mini_shape(0, false, ox, oy, cx - 10.0f, cy - 10.0f, cx + 10.0f, cy + 10.0f, sc,
                    rgb_to_gpu(kNormalRgb, 0.55f), shadow);
    const f32 sx = ox + (cx + static_cast<f32>(sticks[2 * k]) * 7.0f / 100.0f) * sc;
    const f32 sy = oy + (cy - static_cast<f32>(sticks[2 * k + 1]) * 7.0f / 100.0f) * sc;
    draw_disc(sx, sy, 2.3f * sc, rgb_to_gpu(kNormalRgb, 1.0f));
  }
  const f32 ty = readouts_top + (kInputCellHt * sc - static_cast<f32>(em)) * 0.5f;
  if (pad.show_lstick) {
    std::array<char, 20> buf{};
    std::snprintf(buf.data(), buf.size(), "L%4d%4d", sticks[0], sticks[1]);
    push_text(ox + 1.0f * kInputCellW * sc, ty, buf.data(), FontFace::Regular, em,
              rgb_to_gpu(kLogRgb, 1.0f));
  }
  if (pad.show_rstick) {
    std::array<char, 20> buf{};
    std::snprintf(buf.data(), buf.size(), "R%4d%4d", sticks[2], sticks[3]);
    push_text(ox + 11.0f * kInputCellW * sc, ty, buf.data(), FontFace::Regular, em,
              rgb_to_gpu(kLogRgb, 1.0f));
  }
}

void emit_guide_gpu(const GuideFrame& guide, i32 tex_w, i32 tex_h, f32 fp_px,
                    f32 opacity) noexcept {
  if (!guide.visible || guide.alpha <= 0.01f)
    return;
  const std::string_view text(guide.text.data());
  if (text.empty())
    return;
  const i32 px_h = static_cast<i32>(9.0f * fp_px + 0.5f);
  const f32 row_h = 14.0f * fp_px;
  const f32 pad_em = 0.9f * static_cast<f32>(px_h);
  const f32 fade_em = 2.5f * static_cast<f32>(px_h);
  const GpuColor tc = rgb_to_gpu(kNormalRgb, guide.alpha);
  const GpuColor bc = rgb_to_gpu(kSelectedRgb, guide.alpha);

  std::string_view lines[3]{};
  f32 widths[3]{};
  int n = 0;
  usize pos = 0;
  f32 max_w = 0.0f;
  while (pos < text.size() && n < 3) {
    const usize nl = text.find('\n', pos);
    lines[n] = (nl == std::string_view::npos) ? sv_slice(text, pos) : sv_slice(text, pos, nl - pos);
    widths[n] = draw_or_measure_rich_text(0.0f, 0.0f, lines[n], FontFace::Regular, px_h, tc, bc, false);
    if (widths[n] > max_w) max_w = widths[n];
    ++n;
    if (nl == std::string_view::npos)
      break;
    pos = nl + 1;
  }
  if (n == 0)
    return;

  const f32 band_w = max_w + (pad_em + fade_em) * 2.0f;
  const f32 band_h = static_cast<f32>(n) * row_h + 6.0f * fp_px;
  const f32 bx = (static_cast<f32>(tex_w) - band_w) * 0.5f;
  const f32 by = static_cast<f32>(tex_h) - band_h - 6.0f * fp_px;
  draw_band(bx, by, band_w, band_h, fade_em, fade_em, 0.0f, 0.0f, opacity * guide.alpha);
  for (int i = 0; i < n; ++i) {
    const f32 lx = (static_cast<f32>(tex_w) - widths[i]) * 0.5f;
    const f32 ly = by + 3.0f * fp_px + static_cast<f32>(i) * row_h + (row_h - static_cast<f32>(px_h)) * 0.5f;
    (void)draw_or_measure_rich_text(lx, ly, lines[i], FontFace::Regular, px_h, tc, bc, true);
  }
}

void emit_splash_and_logs_gpu(const SplashState& splash, const LogFrame& logs,
                              f32 bottom_right_offset, i32 tex_w, i32 tex_h, f32 fp_px) noexcept {
  const i32 px_h = static_cast<i32>(9.0f * fp_px + 0.5f);
  const f32 row_h = 11.5f * fp_px;
  const f32 margin = 16.0f * fp_px;
  f32 cur_bottom = static_cast<f32>(tex_h) - margin - bottom_right_offset;

  // Bottom-right on-screen log notices (no background, right-aligned, fading row by row).
  for (usize i = 0; i < logs.count && i < logs.entries.size(); ++i) {
    const auto& e = logs.entries[i];
    const std::string_view t(e.text.data());
    if (t.empty())
      continue;
    f32 fade = 1.0f;
    const u16 solid = e.max_frames / 2u;
    if (e.max_frames > solid && e.age_frames > solid)
      fade = clampf(static_cast<f32>(e.max_frames - e.age_frames) /
                        static_cast<f32>(e.max_frames - solid),
                    0.0f, 1.0f);
    cur_bottom -= row_h;
    const f32 tw = measure_text(t, FontFace::Regular, px_h);
    push_text(static_cast<f32>(tex_w) - margin - tw, cur_bottom, t, FontFace::Regular, px_h,
              rgb_to_gpu(e.rgb ? e.rgb : kLogRgb, fade));
  }

  // Master startup splash: bottom-right, NO background, exact master colors & button-glyph prompt.
  if (splash.visible && splash.alpha > 0.01f) {
    const struct { std::string_view s; u32 col; } lines[5] = {
        {splash.title.data(), kDimRgb},
        {splash.date.data(), kDimRgb},
        {splash.url.data(), kLogRgb},
        {"", kLogRgb},
        {splash.prompt.data(), kNormalRgb},
    };
    for (int i = 4; i >= 0; --i) {
      cur_bottom -= row_h;
      if (lines[i].s.empty())
        continue;
      const GpuColor tc = rgb_to_gpu(lines[i].col, splash.alpha);
      const GpuColor bc = rgb_to_gpu(kSelectedRgb, splash.alpha);
      const f32 tw = draw_or_measure_rich_text(0.0f, cur_bottom, lines[i].s, FontFace::Regular,
                                               px_h, tc, bc, false);
      (void)draw_or_measure_rich_text(static_cast<f32>(tex_w) - margin - tw, cur_bottom, lines[i].s,
                                      FontFace::Regular, px_h, tc, bc, true);
    }
  }
}

void emit_pause_icon_gpu(const PauseIconState& pause, i32 tex_w, i32 tex_h, f32 fp_px) noexcept {
  if (!pause.visible)
    return;
  const f32 h = 17.0f * fp_px;
  const f32 x = static_cast<f32>(tex_w) * 0.035f;
  const f32 y = static_cast<f32>(tex_h) * 0.045f;
  const f32 sh = 1.5f * fp_px;
  const GpuColor shadow{0.0f, 0.0f, 0.0f, 0.50f};
  const GpuColor fg = rgb_to_gpu(kPauseRgb, 0.96f);
  if (pause.stepping) {
    // Stepping: play triangle approximated with 5 horizontal tapering bars.
    const f32 w = h * 0.85f;
    for (int i = 0; i < 6; ++i) {
      const f32 frac = 1.0f - static_cast<f32>(i) / 6.0f;
      const f32 bh = h * frac;
      const f32 bx = x + w * (static_cast<f32>(i) / 6.0f);
      const f32 by = y + (h - bh) * 0.5f;
      push_rect(bx + sh, by + sh, w / 6.0f + 0.5f, bh, shadow);
      push_rect(bx, by, w / 6.0f + 0.5f, bh, fg);
    }
  } else {
    const f32 bw = h * 0.28f;
    const f32 gap = h * 0.22f;
    push_rect(x + sh, y + sh, bw, h, shadow);
    push_rect(x + bw + gap + sh, y + sh, bw, h, shadow);
    push_rect(x, y, bw, h, fg);
    push_rect(x + bw + gap, y, bw, h, fg);
  }
}

void emit_watch_panel_gpu(const TextPanel& panel) noexcept {
  if (!panel.visible || panel.cols == 0 || panel.rows == 0)
    return;

  const i32 font_px = 16 + (panel.scale - 1) * 3;
  const f32 row_h = static_cast<f32>(font_px + 7);
  const f32 pad_x = 18.0f;
  const f32 pad_y = 12.0f;

  f32 max_w = 140.0f;
  usize used_rows = 0;
  for (usize r = 0; r < panel.rows && r < kPanelRows; ++r) {
    char raw[kPanelCols + 1]{};
    usize len = 0;
    for (usize c = 0; c < panel.cols && c < kPanelCols; ++c) {
      const char ch = panel.cells[r * kPanelCols + c].ch
                          ? static_cast<char>(panel.cells[r * kPanelCols + c].ch)
                          : ' ';
      raw[c] = ch;
      if (ch != ' ')
        len = c + 1;
    }
    if (len > 0) {
      used_rows = r + 1;
      const f32 w = measure_text(std::string_view(raw, len), FontFace::Regular, font_px);
      if (w > max_w)
        max_w = w;
    }
  }
  if (used_rows == 0)
    return;

  const f32 panel_w = max_w + pad_x * 2.0f;
  const f32 panel_h = static_cast<f32>(used_rows) * row_h + pad_y * 2.0f;
  const f32 px = static_cast<f32>(panel.x);
  const f32 py = static_cast<f32>(panel.y);

  draw_band(px - 10.0f, py - 8.0f, panel_w + 34.0f, panel_h + 16.0f, 14.0f, 32.0f, 10.0f, 10.0f,
            0.70f);

  for (usize r = 0; r < used_rows; ++r) {
    char raw[kPanelCols + 1]{};
    usize len = 0;
    for (usize c = 0; c < panel.cols && c < kPanelCols; ++c) {
      const char ch = panel.cells[r * kPanelCols + c].ch
                          ? static_cast<char>(panel.cells[r * kPanelCols + c].ch)
                          : ' ';
      raw[c] = ch;
      if (ch != ' ')
        len = c + 1;
    }
    if (len == 0)
      continue;
    const f32 ry = py + pad_y + static_cast<f32>(r) * row_h;
    const u32 col = r == 0 ? kTitleRgb : kNormalRgb;
    (void)draw_or_measure_rich_text(px + pad_x, ry, std::string_view(raw, len), FontFace::Regular,
                                    font_px, rgb_to_gpu(col, 1.0f), rgb_to_gpu(kSelectedRgb, 1.0f),
                                    true);
  }
}


}  // namespace

f32 emit_hud_widgets_gpu(const CpuUiFrame& frame, i32 tex_w, i32 tex_h, f32 fp_px,
                         f32 band_op) noexcept {
  const bool has_w = frame.watches.visible && frame.watches.count > 0;
  const bool has_i = frame.input_display.visible;
  const bool attached = has_w && has_i && frame.input_display.attach != InputDisplayAttach::Free;
  const bool both_bl = has_w && has_i && !attached &&
                       frame.watches.corner == PanelCorner::BottomLeft &&
                       frame.input_display.corner == PanelCorner::BottomLeft &&
                       frame.input_display.show_background;
  const bool stacked = attached || both_bl;
  const f32 margin = 14.0f * fp_px;
  const f32 in_band_sc = stacked ? fp_px : input_display_scale(frame.input_display, fp_px);

  f32 w_w = 0.0f, w_h = 0.0f, i_w = 0.0f, i_h = 0.0f;
  if (has_w) measure_watches_gpu(frame.watches, fp_px, w_w, w_h);
  if (has_i) measure_input_display_gpu(frame.input_display, fp_px, in_band_sc, i_w, i_h);
  if (stacked) {
    const f32 wider = w_w > i_w ? w_w : i_w;
    w_w = wider;
    i_w = wider;
  }

  f32 wx = 0.0f, wy = 0.0f, ix = 0.0f, iy = 0.0f;
  if (attached) {
    f32 bx = 0.0f, by = 0.0f;
    place_corner_rect(frame.watches.corner, frame.watches.x, frame.watches.y, w_w, w_h + i_h,
                      tex_w, tex_h, margin, bx, by);
    wx = ix = bx;
    if (frame.input_display.attach == InputDisplayAttach::AboveWatches) {
      iy = by;
      wy = by + i_h;
    } else {
      wy = by;
      iy = by + w_h;
    }
  } else {
    if (has_w)
      place_corner_rect(frame.watches.corner, frame.watches.x, frame.watches.y, w_w, w_h,
                        tex_w, tex_h, margin, wx, wy);
    if (has_i) {
      if (both_bl) {
        ix = wx;
        iy = wy - i_h;
        if (iy < margin) iy = margin;
      } else {
        place_corner_rect(frame.input_display.corner, frame.input_display.x, frame.input_display.y,
                          i_w, i_h, tex_w, tex_h, margin, ix, iy);
      }
    }
  }
  if (has_w) draw_watches_at_gpu(frame.watches, wx, wy, w_w, w_h, fp_px, band_op);
  if (has_i) draw_input_display_at_gpu(frame.input_display, ix, iy, i_w, i_h, fp_px, in_band_sc, band_op);

  f32 br_offset = 0.0f;
  if (has_w && frame.watches.corner == PanelCorner::BottomRight) {
    const f32 top_y = (attached && iy < wy) ? iy : wy;
    br_offset = (static_cast<f32>(tex_h) - margin - top_y) + 8.0f * fp_px;
  } else if (has_i && !attached && frame.input_display.corner == PanelCorner::BottomRight) {
    br_offset = i_h + 8.0f * fp_px;
  }
  return br_offset;
}

void emit_hud_overlays_gpu(const CpuUiFrame& frame, f32 br_offset, i32 tex_w, i32 tex_h, f32 fp_px,
                           f32 band_op) noexcept {
  emit_watch_panel_gpu(frame.notice);
  emit_splash_and_logs_gpu(frame.splash, frame.log_notices, br_offset, tex_w, tex_h, fp_px);
  emit_guide_gpu(frame.guide, tex_w, tex_h, fp_px, band_op);
  emit_pause_icon_gpu(frame.pause_icon, tex_w, tex_h, fp_px);
}

}  // namespace gz::render::gpu
