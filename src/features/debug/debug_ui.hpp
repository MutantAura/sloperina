#pragma once

#include <algorithm>
#include <array>
#include <span>
#include <string_view>

#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "core/string.hpp"
#include "core/types.hpp"
#include "render/ui_frame.hpp"

namespace gz::features {

// Only the first character (gz's arrow) shows the cursor.
inline bool first_char_cursor(const app::MenuItem&, i16& start, i16& len) noexcept {
  start = 0;
  len = 1;
  return true;
}

inline void sync_inner_window(u16 page_id, i32 items, i32 top) noexcept {
  if (auto* p = app::menu_system().page(page_id)) {
    p->inner_items = items;
    p->inner_top = top;
  }
}

// "<up>  <first>-<last> / <count>" using StringSink::cat.
inline void format_scroll_range(StringSink& out, i32 top, i32 rows, i32 count) noexcept {
  const i32 last = std::min(top + rows, count);
  out.cat(static_cast<char>(render::gfx_icon::kUp), "  ", count ? top + 1 : 0, '-', last, " / ",
          count);
}

inline void add_scroll_arrow(app::MenuBuilder& m, u8 indent, std::string_view hint,
                             app::SmallFn<void(int), 16> on_press,
                             app::SmallFn<void(StringSink&), 16> line) noexcept {
  static constexpr std::array<std::string_view, 0> kNoParts{};
  m.buttons("", 1, on_press, line)
      .part_hints(kNoParts, true)
      .item_cursor(first_char_cursor)
      .indent(indent)
      .hint(hint);
}

}  // namespace gz::features
