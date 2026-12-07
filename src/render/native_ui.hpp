#pragma once

#include <string_view>

#include "core/types.hpp"

namespace gz::render {

// Abstract 2D UI canvas implemented by GpuUi (Switch 2 NVN) and CpuCanvas (host nativepreview).
class IUiCanvas {
 public:
  virtual ~IUiCanvas() = default;
  virtual void fill_rect(i32 x, i32 y, i32 w, i32 h, u32 rgba) noexcept = 0;
  virtual void draw_text(i32 x, i32 y, std::string_view text, u32 rgba, i32 scale) noexcept = 0;
};

}  // namespace gz::render
