#include "render/gpu/gpu_context.hpp"

#include <algorithm>
#include <array>
#include <string_view>

#include "platform/buttons.hpp"
#include "core/string.hpp"

namespace gz::render::gpu {

using namespace gz::render::theme;  // the UI palette (this file only)

void paint_disc(u8* base, i32 ax, i32 ay, i32 w, i32 h) noexcept {
  const f32 r = static_cast<f32>(w) * 0.5f;
  paint_rg8(base, ax, ay, w, h, [&](f32 fx, f32 fy) {
    const f32 dx = fx - r;
    const f32 dy = fy - r;
    return Rg8{255u, cov8(std::clamp(0.5f - (fast_sqrtf(dx * dx + dy * dy) - (r - 1.0f)), 0.0f, 1.0f))};
  });
}

void draw_disc(f32 cx, f32 cy, f32 radius, GpuColor col) noexcept {
  const i32 d = static_cast<i32>(radius * 2.0f + 2.0f);
  if (d < 4)
    return;
  const u32 key = 0xF1050000u | static_cast<u32>(d);
  const auto* ae = get_or_paint_shape(key, d, d, paint_disc);
  push_atlas_entry(ae, cx - static_cast<f32>(d) * 0.5f, cy - static_cast<f32>(d) * 0.5f,
                   static_cast<f32>(d), static_cast<f32>(d), col);
}

// --- gz's icons as characters in a line of text --------------------------------------------------

namespace {

enum Dir : int { kDirRight, kDirLeft, kDirUp, kDirDown };
constexpr std::array<int, 4> kDirs = {kDirRight, kDirLeft, kDirUp, kDirDown};

bool in_rounded(f32 x, f32 y, f32 x0, f32 y0, f32 x1, f32 y1, f32 r) noexcept {
  if (x < x0 || x > x1 || y < y0 || y > y1)
    return false;
  const f32 cx = x < x0 + r ? x0 + r : x > x1 - r ? x1 - r : x;
  const f32 cy = y < y0 + r ? y0 + r : y > y1 - r ? y1 - r : y;
  return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
}

// A chevron's two strokes, pointing its way (*arg: a Dir), filling its w x h.
void paint_chevron_dir(u8* base, i32 ax, i32 ay, i32 w, i32 h, const void* arg) noexcept {
  const int dir = *static_cast<const int*>(arg);
  const bool across = dir == kDirRight || dir == kDirLeft;
  const f32 fw = static_cast<f32>(w), fh = static_cast<f32>(h);
  f32 t = (across ? fw : fh) * 0.34f;
  t = std::max(t, 1.2f);
  const f32 pad = t / 2.0f + 0.5f;
  f32 pax = pad, pay = pad, pbx = fw - pad, pby = fh / 2.0f, pcx = pad, pcy = fh - pad;  // right
  if (!across) {  // down: the tip at the bottom
    pbx = fw / 2.0f;
    pby = fh - pad;
    pcx = fw - pad;
    pcy = pad;
  }
  paint_rg8(base, ax, ay, w, h, [&](f32 px, f32 py) noexcept {
    if (dir == kDirLeft)
      px = fw - px;
    if (dir == kDirUp)
      py = fh - py;
    const f32 d1 = dist_seg(px, py, pax, pay, pbx, pby);
    const f32 d2 = dist_seg(px, py, pbx, pby, pcx, pcy);
    return Rg8{255u, cov8(std::clamp(t / 2.0f + 0.5f - std::min(d2, d1), 0.0f, 1.0f))};
  });
}

// A thin cross (arg null) or plus (arg set) filling its square.
void paint_cross(u8* base, i32 ax, i32 ay, i32 w, i32 h, const void* arg) noexcept {
  const f32 s = static_cast<f32>(w);
  const f32 t = std::max(1.2f, s * 0.16f);
  const f32 p = t / 2.0f + 0.5f;
  paint_rg8(base, ax, ay, w, h, [&](f32 px, f32 py) noexcept {
    f32 d1, d2;
    if (arg) {
      d1 = dist_seg(px, py, s / 2.0f, p, s / 2.0f, s - p);
      d2 = dist_seg(px, py, p, s / 2.0f, s - p, s / 2.0f);
    } else {
      d1 = dist_seg(px, py, p, p, s - p, s - p);
      d2 = dist_seg(px, py, s - p, p, p, s - p);
    }
    return Rg8{255u, cov8(std::clamp(t / 2.0f + 0.5f - std::min(d2, d1), 0.0f, 1.0f))};
  });
}

// The tick of a checked box (a badge's here).
void paint_tick(u8* base, i32 ax, i32 ay, i32 w, i32 h) noexcept {
  const f32 s = static_cast<f32>(w);
  const f32 t = std::max(1.3f, s * 0.15f);
  paint_rg8(base, ax, ay, w, h, [&](f32 ux, f32 uy) noexcept {
    const f32 d1 = dist_seg(ux, uy, s * 0.26f, s * 0.52f, s * 0.43f, s * 0.69f);
    const f32 d2 = dist_seg(ux, uy, s * 0.43f, s * 0.69f, s * 0.75f, s * 0.32f);
    return Rg8{255u, cov8(std::clamp(t / 2.0f + 0.5f - std::min(d2, d1), 0.0f, 1.0f))};
  });
}

// gz's folder as an outline: a body with a tab on its top left.
void paint_folder(u8* base, i32 ax, i32 ay, i32 w, i32 h) noexcept {
  const f32 fw = static_cast<f32>(w), fh = static_cast<f32>(h);
  const f32 t = std::max(1.2f, fh * 0.12f);
  const f32 r = fh * 0.14f;
  paint_sampled_rg8(base, ax, ay, w, h, [&](f32 x, f32 y) noexcept {
    const bool outer = in_rounded(x, y, 0, fh * 0.22f, fw, fh, r) || in_rounded(x, y, 0, 0, fw * 0.45f, fh * 0.4f, r);
    const bool inner = in_rounded(x, y, t, fh * 0.22f + t, fw - t, fh - t, r * 0.5f) ||
                       in_rounded(x, y, t, t, fw * 0.45f - t, fh * 0.4f, r * 0.5f);
    return outer && !inner;
  });
}

// A floppy disk as an outline: its top right corner cut, its shutter (filled) at the top and its
// label (an outline) at the bottom.
void paint_floppy(u8* base, i32 ax, i32 ay, i32 w, i32 h) noexcept {
  const f32 fw = static_cast<f32>(w), fh = static_cast<f32>(h);
  const f32 t = std::max(1.2f, fh * 0.12f);
  const f32 cut = fw * 0.24f;
  paint_sampled_rg8(base, ax, ay, w, h, [&](f32 x, f32 y) noexcept {
    const bool outer = in_rounded(x, y, 0, 0, fw, fh, fh * 0.1f) && x - (fw - cut) <= y;
    if (!outer)
      return false;
    const bool inner = x > t && x < fw - t && y > t && y < fh - t && x - (fw - cut) <= y - t * 1.4f;
    const bool shutter = x >= fw * 0.28f && x <= fw * 0.64f && y <= fh * 0.36f;
    const bool label = x >= fw * 0.2f && x <= fw * 0.8f && y >= fh * 0.56f &&
                       !(x > fw * 0.2f + t && x < fw * 0.8f - t && y > fh * 0.56f + t);
    return !inner || shutter || label;
  });
}

// gz's padlock: a body, its shackle above it (arg set: the shackle open).
void paint_lock(u8* base, i32 ax, i32 ay, i32 w, i32 h, const void* arg) noexcept {
  const bool open = arg != nullptr;
  const f32 fw = static_cast<f32>(w), fh = static_cast<f32>(h);
  const f32 t = std::max(1.2f, fw * 0.15f);
  const f32 body = fh * 0.5f;
  paint_sampled_rg8(base, ax, ay, w, h, [&](f32 x, f32 y) noexcept {
    if (in_rounded(x, y, 0, body, fw, fh, fw * 0.14f))
      return true;
    // the shackle: an upturned U, an arc over two legs down into the body (open: no right leg)
    const f32 cx = fw / 2.0f, cy = fh * (open ? 0.28f : 0.32f), ro = fw * 0.32f, dx = x - cx;
    if (y > cy) {
      if (open && dx > 0)
        return false;
      return y < body + 1 && dx * dx <= ro * ro && dx * dx >= (ro - t) * (ro - t);
    }
    const f32 d = fast_sqrtf(dx * dx + (y - cy) * (y - cy));
    return d <= ro && d >= ro - t;
  });
}

// Shape keys: 0xF12S0000 | size (S the shape).
constexpr u32 kKeyChevron = 0xF1200000u;  // + dir << 16
constexpr u32 kKeyCross = 0xF1240000u;
constexpr u32 kKeyPlus = 0xF1250000u;
constexpr u32 kKeyTick = 0xF1260000u;
constexpr u32 kKeyFolder = 0xF1270000u;
constexpr u32 kKeyFloppy = 0xF1280000u;
constexpr u32 kKeyLock = 0xF1290000u;
constexpr u32 kKeyUnlock = 0xF12A0000u;

u32 shape_key(u32 kind, i32 a, i32 b = 0) noexcept {
  return kind | (static_cast<u32>(a) & 0xFFu) << 8 | (static_cast<u32>(b) & 0xFFu);
}

// A shape at (x, y), pixel-aligned as gz's atlas draws its shapes.
void push_shape(const AtlasEntry* ae, f32 x, f32 y, f32 w, f32 h, GpuColor col) noexcept {
  push_atlas_entry(ae, static_cast<f32>(static_cast<i32>(x + 0.5f)), static_cast<f32>(static_cast<i32>(y + 0.5f)), w,
                   h, col);
}

// A chevron of height h (pointing across) or width h (up or down) with its middle at (x, y).
void chevron_dir(int dir, f32 h, f32 x, f32 y, GpuColor col) noexcept {
  const i32 big = static_cast<i32>(h + 0.5f), small = static_cast<i32>(h * 0.56f + 0.5f);
  if (big < 3)
    return;
  const bool across = dir == kDirRight || dir == kDirLeft;
  const i32 w = across ? small : big, hh = across ? big : small;
  const auto* ae = get_or_paint_shape_arg(kKeyChevron | static_cast<u32>(dir) << 16 | shape_key(0, w, hh), w,
                                          hh, paint_chevron_dir, &kDirs[dir]);
  push_shape(ae, x - static_cast<f32>(w) / 2.0f, y - static_cast<f32>(hh) / 2.0f, static_cast<f32>(w),
                   static_cast<f32>(hh), col);
}

void cross_shape(bool plus, i32 size, f32 cx, f32 cy, GpuColor col) noexcept {
  if (size < 2)
    return;
  const auto* ae = get_or_paint_shape_arg(shape_key(plus ? kKeyPlus : kKeyCross, size, size), size, size,
                                          paint_cross, plus ? &kDirs[0] : nullptr);
  push_shape(ae, cx - static_cast<f32>(size) / 2.0f, cy - static_cast<f32>(size) / 2.0f,
                   static_cast<f32>(size), static_cast<f32>(size), col);
}

constexpr GpuColor kGreen{0x5C / 255.0f, 0xD6 / 255.0f, 0x5C / 255.0f, 1.0f};  // gz's accents
constexpr GpuColor kRed{0xF0 / 255.0f, 0x4A / 255.0f, 0x4A / 255.0f, 1.0f};

// The folder, floppy and padlock in a w x h place at (x, y), with their badges.
void boxed_icon(u8 c, f32 x, f32 y, f32 w, f32 h, GpuColor col) noexcept {
  if (w <= 0.0f || h <= 0.0f)
    return;
  const GpuColor shade{0.0f, 0.0f, 0.0f, 0.85f * col.a};
  const GpuColor green{kGreen.r, kGreen.g, kGreen.b, col.a};
  if (c == gfx_icon::kSave || c == gfx_icon::kSaveHere || c == gfx_icon::kSaveAdd) {
    const i32 s = static_cast<i32>(h * 0.62f + 0.5f);
    if (s < 3)
      return;
    const f32 fx = x + (w - static_cast<f32>(s)) / 2.0f, fy = y + (h - static_cast<f32>(s)) / 2.0f;
    push_shape(get_or_paint_shape(shape_key(kKeyFloppy, s, s), s, s, paint_floppy), fx, fy,
                     static_cast<f32>(s), static_cast<f32>(s), col);
    if (c == gfx_icon::kSaveHere) {
      const i32 size = static_cast<i32>(static_cast<f32>(s) * 0.8f + 0.5f);
      const i32 outline = static_cast<i32>(static_cast<f32>(s) * 1.05f + 0.5f);
      const f32 bx = fx + static_cast<f32>(s) - static_cast<f32>(size) * 0.35f;
      const f32 by = fy + static_cast<f32>(s) - static_cast<f32>(size) * 0.4f;
      push_shape(get_or_paint_shape(shape_key(kKeyTick, outline, outline), outline, outline, paint_tick),
                       bx - static_cast<f32>(outline) / 2.0f, by - static_cast<f32>(outline) / 2.0f,
                       static_cast<f32>(outline), static_cast<f32>(outline), shade);
      push_shape(get_or_paint_shape(shape_key(kKeyTick, size, size), size, size, paint_tick),
                       bx - static_cast<f32>(size) / 2.0f, by - static_cast<f32>(size) / 2.0f,
                       static_cast<f32>(size), static_cast<f32>(size), green);
    }
    if (c == gfx_icon::kSaveAdd) {  // a green + on its lower right corner, as the new folder's
      const i32 size = static_cast<i32>(static_cast<f32>(s) * 0.62f + 0.5f);
      const i32 outline = static_cast<i32>(static_cast<f32>(s) * 0.86f + 0.5f);
      const f32 bx = fx + static_cast<f32>(s) - static_cast<f32>(size) * 0.4f;
      const f32 by = fy + static_cast<f32>(s) - static_cast<f32>(size) * 0.4f;
      cross_shape(true, outline, bx, by, shade);
      cross_shape(true, size, bx, by, green);
    }
    return;
  }
  const bool folder = c == gfx_icon::kFolder || c == gfx_icon::kFolderAdd || c == gfx_icon::kFolderRemove ||
                      c == gfx_icon::kFolderUp;
  const bool lock = c == gfx_icon::kLock || c == gfx_icon::kUnlock;
  if (!folder && !lock)
    return;
  const i32 sh = static_cast<i32>(h * (folder ? 0.62f : 0.7f) + 0.5f);
  const i32 sw = folder ? static_cast<i32>(static_cast<f32>(sh) * 1.3f + 0.5f)
                        : static_cast<i32>(static_cast<f32>(sh) * 0.78f + 0.5f);
  if (sh < 3 || sw < 2)
    return;
  const f32 fx = x + (w - static_cast<f32>(sw)) / 2.0f, fy = y + (h - static_cast<f32>(sh)) / 2.0f;
  const AtlasEntry* ae =
      folder ? get_or_paint_shape(shape_key(kKeyFolder, sw, sh), sw, sh, paint_folder)
             : get_or_paint_shape_arg(shape_key(c == gfx_icon::kLock ? kKeyLock : kKeyUnlock, sw, sh), sw, sh,
                                      paint_lock, c == gfx_icon::kUnlock ? &kDirs[1] : nullptr);
  push_shape(ae, fx, fy, static_cast<f32>(sw), static_cast<f32>(sh), col);
  if (c == gfx_icon::kFolderUp) {  // a green ^ on its lower right corner, on a dark one a little bigger
    const f32 size = static_cast<f32>(sh) * 0.7f;
    const f32 bx = fx + static_cast<f32>(sw) - size * 0.5f, by = fy + static_cast<f32>(sh) - size * 0.4f;
    chevron_dir(kDirUp, static_cast<f32>(sh) * 0.95f, bx, by, shade);
    chevron_dir(kDirUp, size, bx, by, green);
  }
  if (c == gfx_icon::kFolderAdd || c == gfx_icon::kFolderRemove) {  // its badge on the lower right
    const bool add = c == gfx_icon::kFolderAdd;
    const i32 size = static_cast<i32>(static_cast<f32>(sh) * 0.62f + 0.5f);
    const i32 outline = static_cast<i32>(static_cast<f32>(sh) * 0.86f + 0.5f);
    const f32 bx = fx + static_cast<f32>(sw) - static_cast<f32>(size) * 0.55f;
    const f32 by = fy + static_cast<f32>(sh) - static_cast<f32>(size) * 0.55f;
    cross_shape(add, outline, bx, by, shade);
    cross_shape(add, size, bx, by, add ? green : GpuColor{kRed.r, kRed.g, kRed.b, col.a});
  }
}

// gz's checkbox, rounded: its outline, or (arg set) filled.
void paint_box(u8* base, i32 ax, i32 ay, i32 w, i32 h, const void* arg) noexcept {
  const f32 s = static_cast<f32>(w), line = std::max(1.2f, s / 8.0f);
  const f32 half = s / 2.0f - 0.5f;
  paint_rg8(base, ax, ay, w, h, [&](f32 px, f32 py) noexcept {
    const f32 d = rounded_box_sd(px - s / 2.0f, py - s / 2.0f, half, half, s * 0.24f);
    const f32 edge = d + line / 2.0f < 0 ? -(d + line / 2.0f) : d + line / 2.0f;
    return Rg8{255u, cov8(std::clamp(arg ? 0.5f - d : line / 2.0f + 0.5f - edge, 0.0f, 1.0f))};
  });
}

constexpr u32 kKeyBox = 0xF12B0000u;
constexpr u32 kKeyBoxFilled = 0xF12C0000u;

}  // namespace

void draw_gz_chevron(int dir, f32 h, f32 cx, f32 cy, GpuColor col) noexcept { chevron_dir(dir, h, cx, cy, col); }

void draw_gz_cross(bool plus, i32 size, f32 cx, f32 cy, GpuColor col) noexcept {
  cross_shape(plus, size, cx, cy, col);
}

void draw_gz_boxed_icon(u8 c, f32 x, f32 y, f32 w, f32 h, GpuColor col) noexcept { boxed_icon(c, x, y, w, h, col); }

void draw_gz_checkbox(f32 x, f32 y, i32 size, bool on, GpuColor col) noexcept {
  if (size < 4)
    return;
  const f32 sz = static_cast<f32>(size);
  const f32 sx = static_cast<f32>(static_cast<i32>(x + 0.5f)), sy = static_cast<f32>(static_cast<i32>(y + 0.5f));
  if (on) {
    push_atlas_entry(get_or_paint_shape_arg(shape_key(kKeyBoxFilled, size, size), size, size, paint_box, &kDirs[0]),
                     sx, sy, sz, sz, rgb_to_gpu(kCheckOnRgb, col.a));
    push_atlas_entry(get_or_paint_shape(shape_key(kKeyTick, size, size), size, size, paint_tick), sx, sy, sz, sz,
                     rgb_to_gpu(kBandDarkRgb, col.a));
  } else {
    push_atlas_entry(get_or_paint_shape_arg(shape_key(kKeyBox, size, size), size, size, paint_box, nullptr), sx, sy,
                     sz, sz, GpuColor{col.r, col.g, col.b, 0.9f * col.a});
  }
}

void draw_gz_centred_glyph(u32 cp, i32 gem, f32 cx, f32 cy, GpuColor col) noexcept {
  const RasterGlyph* rg = game_font_glyph(FontFace::Glyphs, cp, gem);
  if (!rg)
    return;
  const AtlasEntry* ae = get_atlas_glyph_plain(*rg);
  if (!ae)
    return;
  // the pen and baseline that put its middle there, the glyph pixel-aligned on the pen as gz draws it
  const f32 pen = cx - static_cast<f32>(rg->w) / 2.0f - static_cast<f32>(rg->xoff);
  const f32 top = cy - static_cast<f32>(rg->h) / 2.0f;
  const auto at = [&](f32 p) noexcept { return static_cast<f32>(static_cast<i32>(p + 0.5f) + rg->xoff); };
  push_atlas_entry(ae, at(pen + 1.0f), top + 1.0f, static_cast<f32>(ae->w), static_cast<f32>(ae->h),
                   GpuColor{0, 0, 0, 0.5f * col.a});
  push_atlas_entry(ae, at(pen), top, static_cast<f32>(ae->w), static_cast<f32>(ae->h), col);
}

bool is_text_icon(u8 k) noexcept {
  return (k >= gfx_icon::kCheckOff && k <= 0x09 && k != gfx_icon::kWideRest) ||
         k == gfx_icon::kRight || k == gfx_icon::kLeft || k == gfx_icon::kPicture ||
         (k >= gfx_icon::kFolderAdd && k <= gfx_icon::kSaveAdd) || k == gfx_icon::kLock ||
         k == gfx_icon::kUnlock;
}

usize text_icon_len(std::string_view text, usize at, int& cells) noexcept {
  const u8 k = static_cast<u8>(text[at]);
  if (k == gfx_icon::kPicture) {  // two cells, the picture's number in the second
    cells = 2;
    return at + 1 < text.size() ? 2 : 1;
  }
  const bool wide = at + 1 < text.size() && static_cast<u8>(text[at + 1]) == gfx_icon::kWideRest;
  cells = wide ? 2 : 1;
  return wide ? 2 : 1;
}

f32 text_cell_w(i32 px_h) noexcept { return static_cast<f32>(px_h) * 8.0f / 9.0f; }

f32 draw_text_icon(u8 k, int cells, f32 left, f32 mid_y, i32 em, GpuColor col, bool draw) noexcept {
  const f32 cell_w = text_cell_w(em);
  const f32 width = static_cast<f32>(cells) * cell_w;
  if (!draw || k == gfx_icon::kPicture)
    return width;
  const f32 fem = static_cast<f32>(em);
  if (k == gfx_icon::kCheckOff || k == gfx_icon::kCheckOn) {  // at the right of its cells
    const i32 size = static_cast<i32>(fem * 0.8f + 0.5f);
    const f32 sz = static_cast<f32>(size);
    if (size >= 6)
      draw_gz_checkbox(left + width - sz - fem * 0.4f, mid_y - sz / 2.0f, size,
                       k == gfx_icon::kCheckOn, col);
    return width;
  }
  const f32 cx = left + width / 2.0f;
  const int dir = k == gfx_icon::kUp     ? kDirUp
                  : k == gfx_icon::kDown ? kDirDown
                  : k == gfx_icon::kLeft ? kDirLeft
                  : k == gfx_icon::kRight ? kDirRight
                                          : -1;
  if (dir >= 0) {
    chevron_dir(dir, fem * 0.62f, cx, mid_y, col);
    return width;
  }
  if (k == gfx_icon::kRemove || k == gfx_icon::kAdd) {
    cross_shape(k == gfx_icon::kAdd, static_cast<i32>(fem * 0.5f + 0.5f), cx, mid_y, col);
    return width;
  }
  if (k == gfx_icon::kWrench) {  // the game's gear, as big as the text's capitals
    draw_centred_glyph(glyph::kGear, static_cast<i32>(fem * 1.25f), cx, mid_y, col, true);
    return width;
  }
  const f32 h = 10.0f * fem / 9.0f;  // gz's cell height
  boxed_icon(k, left, mid_y - h / 2.0f, width, h, col);
  return width;
}

void draw_centred_glyph(u32 cp, i32 em, f32 cx, f32 cy, GpuColor col, bool shadow) noexcept {
  em = std::max(em, 6);
  const RasterGlyph* rg = game_font_glyph(FontFace::Glyphs, cp, em);
  if (!rg || rg->w <= 0 || rg->h <= 0)
    return;
  const AtlasEntry* ae = get_atlas_glyph(*rg);
  if (!ae)
    return;
  const f32 gx = cx - static_cast<f32>(rg->w) * 0.5f;
  const f32 gy = cy - static_cast<f32>(rg->h) * 0.5f;
  if (shadow) {
    const f32 off = static_cast<f32>(em) > 18.0f ? 2.0f : 1.0f;
    push_atlas_entry(ae, gx + off, gy + off, static_cast<f32>(rg->w), static_cast<f32>(rg->h),
                     GpuColor{0.0f, 0.0f, 0.0f, 0.55f * col.a});
  }
  push_atlas_entry(ae, gx, gy, static_cast<f32>(rg->w), static_cast<f32>(rg->h), col);
}


}  // namespace gz::render::gpu
