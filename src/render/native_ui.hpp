#pragma once

#include <string_view>

#include "core/types.hpp"

namespace gz::render {

// Abstract 2D UI canvas implemented by GpuUi (Switch 2 NVN) and CpuCanvas (host nativepreview).
// Abstract 2D UI canvas for software preview (CpuCanvas) and extensible panel rendering.
class IUiCanvas {
 protected:
  ~IUiCanvas() = default;

 public:
  virtual void fill_rect(i32 x, i32 y, i32 w, i32 h, u32 rgba) noexcept = 0;
  virtual void draw_text(i32 x, i32 y, std::string_view text, u32 rgba, i32 scale) noexcept = 0;
  virtual void draw_band(i32 x, i32 y, i32 w, i32 h, u32 rgba, i32 /*feather*/) noexcept {
    fill_rect(x, y, w, h, rgba);
  }
};

}  // namespace gz::render
