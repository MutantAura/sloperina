#pragma once

#include <string_view>

#include "core/types.hpp"
#include "render/cpu_ui.hpp"

namespace gz::render {

// Abstract 2D UI canvas implemented by GpuUiCanvas (Switch 2 NVN) and CpuCanvas (host nativepreview).
class IUiCanvas {
 protected:
  ~IUiCanvas() = default;

 public:
  virtual void fill_rect(i32 x, i32 y, i32 w, i32 h, u32 rgba) noexcept = 0;
  virtual void draw_text(i32 x, i32 y, std::string_view text, u32 rgba, i32 scale) noexcept = 0;
  virtual void draw_band(i32 x, i32 y, i32 w, i32 h, u32 rgba, i32 /*feather*/) noexcept {
    fill_rect(x, y, w, h, rgba);
  }
  virtual void draw_line(i32 x0, i32 y0, i32 x1, i32 y1, i32 width, u32 rgba) noexcept;
  virtual void draw_rect_turned(f32 cx, f32 cy, f32 w, f32 h, f32 /*angle_rad*/,
                                u32 rgba) noexcept {
    fill_rect(static_cast<i32>(cx - w * 0.5f), static_cast<i32>(cy - h * 0.5f),
              static_cast<i32>(w), static_cast<i32>(h), rgba);
  }
  virtual void draw_icon(i32 /*x*/, i32 /*y*/, i32 /*size*/, i32 /*pic_id*/,
                         f32 /*alpha*/ = 1.0f) noexcept {}
};

// Shared game-styled native UI panel layout renderers (used by both Switch 2 and host nativepreview).
void render_native_menu(IUiCanvas& canvas, const TextPanel& panel, i32 screen_w, i32 screen_h,
                        f32 opacity = 0.90f) noexcept;
void render_native_watches(IUiCanvas& canvas, const WatchFrame& watches, i32 screen_w, i32 screen_h,
                           f32 opacity = 0.90f) noexcept;
void render_native_input_display(IUiCanvas& canvas, const InputDisplayFrame& pad, i32 screen_w,
                                 i32 screen_h, f32 opacity = 0.90f) noexcept;
void render_native_guide(IUiCanvas& canvas, const GuideFrame& guide, i32 screen_w, i32 screen_h,
                         f32 opacity = 0.90f) noexcept;
void render_native_log_notices(IUiCanvas& canvas, const LogFrame& logs, i32 screen_w, i32 screen_h,
                               f32 opacity = 0.90f) noexcept;
void render_native_frame(IUiCanvas& canvas, const CpuUiFrame& frame, i32 screen_w,
                         i32 screen_h) noexcept;

}  // namespace gz::render
