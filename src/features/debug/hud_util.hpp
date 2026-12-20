#pragma once

#include <array>
#include <string_view>

#include "app/settings.hpp"
#include "core/string.hpp"
#include "core/types.hpp"
#include "render/ui_frame.hpp"

namespace gz::features {

constexpr i32 kStickDeadzone = 4000;

inline f32 stick_axis(i32 v) noexcept {
  return v > kStickDeadzone || v < -kStickDeadzone ? static_cast<f32>(v) / 32767.0f : 0.0f;
}

inline void append_panel_row(render::TextPanel& p, usize& row, render::RowKind kind,
                             std::string_view text, u8 indent = 0, bool plain = false,
                             bool shifted = false) noexcept {
  p.set_row_meta(row, kind, indent, false, text);
  p.row_meta[row].plain = plain;
  p.row_meta[row].shifted = shifted;
  ++row;
}

inline render::TextPanel& begin_hud_panel(render::UiFrame& ui, std::string_view title,
                                          usize& row) noexcept {
  auto& p = ui.menu;
  p.clear();
  p.visible = true;
  p.cols = render::kPanelCols;
  p.scale_units = app::core_settings().menu_scale;
  p.menu_opacity = app::core_settings().menu_opacity;
  p.set_crumb(title);
  row = 0;
  append_panel_row(p, row, render::RowKind::Title, title, 0, true);
  append_panel_row(p, row, render::RowKind::Gap, {}, 0, true);
  return p;
}

inline void append_xyz_rows(render::TextPanel& p, usize& row, std::string_view heading,
                            const std::array<f64, 3>& axes) noexcept {
  append_panel_row(p, row, render::RowKind::Heading, heading);
  static constexpr std::array<char, 3> kAxes{'x', 'y', 'z'};
  for (usize i = 0; i < 3; ++i) {
    FixedString<24> num;
    num.sink().cat(Fixed{axes[i], 2});
    FixedString<32> line;
    line.push_back(kAxes[i]);
    line.push_back(' ');
    for (usize w = num.size(); w < 9; ++w)  // one width: the panel doesn't jump
      line.push_back(' ');
    line.cat(num.view());
    append_panel_row(p, row, render::RowKind::Line, line.view(), 1, true, true);
  }
}

inline void show_guide(render::UiFrame& ui, std::string_view text) noexcept {
  ui.guide.visible = true;
  ui.guide.alpha = 1.0f;
  copy_to_array(ui.guide.text, text);
}

}  // namespace gz::features
