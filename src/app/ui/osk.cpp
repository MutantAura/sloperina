#include "app/ui/osk.hpp"

#include <algorithm>
#include <array>

#include "app/binds.hpp"
#include "app/lang.hpp"
#include "app/settings.hpp"
#include "render/ui_frame.hpp"
#include "platform/swkbd.hpp"

namespace gz::app::ui {

namespace {

// On-screen keyboard rows.
constexpr std::array<std::string_view, 4> kRowsLower = {{
    "1234567890",
    "qwertyuiop",
    "asdfghjkl-",
    "zxcvbnm,.",
}};

constexpr std::array<std::string_view, 4> kRowsUpper = {{
    "1234567890",
    "QWERTYUIOP",
    "ASDFGHJKL_",
    "ZXCVBNM,.",
}};

constexpr std::array<std::string_view, 5> kCmds = {{"shift", "space", "back", "del", "ok"}};

// Column clamped to the row's length (rows are not all the same width).
constexpr i32 clamp_col(i32 col, std::string_view row) noexcept {
  const i32 last = static_cast<i32>(row.size()) - 1;
  return std::min(col, last);
}

// What each row's controls do: the text line, the key rows, the command row (none for return).
constexpr std::string_view kTextHint = "d-left/right: cursor   L: done";
constexpr std::string_view kKeyHint = "d-left/right: key   L: type it";
constexpr std::string_view kCmdHint = "L: shift / space / backspace / delete / done";

constinit OskState g_osk{};

}  // namespace

OskState& osk() noexcept { return g_osk; }

void OskState::open(std::string_view title, std::string_view initial, usize max_len,
                    SmallAction<24> on_commit) noexcept {
  title_.assign(title);
  text_.assign(initial);
  max_len_ = (max_len > 0 && max_len < 63) ? max_len : 63;
  if (text_.size() > max_len_)
    text_.assign(sv_slice(text_.view(), 0, max_len_));
  cursor_ = text_.size();
  nav_row_ = 0;  // on the text line
  key_col_ = 0;
  shift_ = false;
  on_commit_ = on_commit;
  active_ = true;
  suspended_ = false;
}

void OskState::replace_range(usize pos, usize len, std::string_view repl) noexcept {
  FixedString<64> next;
  next.cat(sv_slice(text_.view(), 0, pos), repl, sv_slice(text_.view(), pos + len));
  text_ = next;
}

void OskState::insert_char(char ch) noexcept {
  if (text_.size() >= max_len_)
    return;
  replace_range(cursor_, 0, std::string_view(&ch, 1));
  ++cursor_;
}

i32 OskState::row_width(i32 r) noexcept {
  return r == 5 ? kCmdCount : static_cast<i32>(kRowsLower[static_cast<usize>(r - 1)].size());
}

// The picked column, kept between the key rows and the command row (a shorter row takes its last).
i32 OskState::column() const noexcept {
  const i32 n = row_width(nav_row_);
  return key_col_ < n ? key_col_ : n - 1;
}

void OskState::confirm() noexcept {
  active_ = false;
  if (on_commit_)
    on_commit_();
}

void OskState::update_binds(BindManager& bm) noexcept {
  if (!active_)
    return;

  if (bm.triggered(Command::MenuReturn) || bm.triggered(Command::MenuBack)) {
    active_ = false;
    return;
  }

  if (bm.repeated(Command::MenuUp))
    nav_row_ = (nav_row_ - 1 + kTotalRows) % kTotalRows;
  if (bm.repeated(Command::MenuDown))
    nav_row_ = (nav_row_ + 1) % kTotalRows;
  const i32 col_delta = bm.repeated(Command::MenuLeft) ? -1 : bm.repeated(Command::MenuRight) ? 1 : 0;
  if (col_delta != 0) {
    if (nav_row_ == 0) {
      if (col_delta < 0 && cursor_ > 0)
        --cursor_;
      else if (col_delta > 0 && cursor_ < text_.size())
        ++cursor_;
    } else if (nav_row_ >= 1 && nav_row_ <= kKeyRows + 1) {
      const i32 n = row_width(nav_row_);
      key_col_ = (column() + col_delta + n) % n;
    }
  }

  if (bm.triggered(Command::MenuSelect)) {
    if (nav_row_ == 0) {
      confirm();
    } else if (nav_row_ >= 1 && nav_row_ <= kKeyRows) {
      const auto row_str = (shift_ ? kRowsUpper : kRowsLower)[static_cast<usize>(nav_row_ - 1)];
      insert_char(row_str[static_cast<usize>(clamp_col(key_col_, row_str))]);
    } else if (nav_row_ == 5) {
      switch (column()) {
        case 0:
          shift_ = !shift_;
          break;
        case 1:
          insert_char(' ');
          break;
        case 2:
          if (cursor_ > 0 && !text_.empty())
            replace_range(--cursor_, 1, {});
          break;
        case 3:
          if (cursor_ < text_.size())
            replace_range(cursor_, 1, {});
          break;
        case 4:
          confirm();
          break;
      }
    } else if (nav_row_ == kReturnRow) {
      active_ = false;
    }
  }
}

void OskState::format_row(i32 r, StringSink& out) const noexcept {
  if (r == 0) {
    out.cat(text_.view(), '_');
  } else if (r <= kKeyRows) {
    const auto row = (shift_ ? kRowsUpper : kRowsLower)[static_cast<usize>(r - 1)];
    for (usize c = 0; c < row.size(); ++c) {
      if (c > 0)
        out.push_back(' ');
      out.push_back(row[c]);
    }
  } else if (r == 5) {
    for (i32 i = 0; i < kCmdCount; ++i)
      out.cat(i ? " " : "", i == 0 && shift_ ? std::string_view("SHIFT") : kCmds[static_cast<usize>(i)]);
  } else {
    out.append(tr("return"));
  }
}

void OskState::row_line(StringSink& out) const noexcept { format_row(nav_row_, out); }

void OskState::render(render::TextPanel& panel) const noexcept {
  if (!active_)
    return;
  panel.clear();
  render::gpu::translate_ui_words(panel);
  panel.translated = lang_table().count() > 0;
  init_menu_panel(panel);
  panel.rows = 9;
  const auto& bm = binds();

  // As a menu page is laid out: the breadcrumb (the menus it was opened from, then its own title) wrapped to
  // the width of its widest line (the commands') and its hints, the rows its longest hint takes.
  constexpr std::array kHints = {kTextHint, kKeyHint, kCmdHint};
  const usize cmds_w = 2 + std::string_view("shift space back del ok").size();  // not menu text
  const usize items_w = std::max(2 + text_.size() + 1, cmds_w);  // the text and its _
  const MenuSystem::OverLayout lay = menu_system().over_layout(title_.view(), items_w, kHints);
  panel.set_crumb(lay.crumb.view());
  panel.title_rows = static_cast<u8>(lay.title_rows);
  panel.hint_rows = static_cast<u8>(lay.hint_rows);
  panel.set_row_meta(0, render::RowKind::Title, 0, false, lay.crumb.view());
  panel.set_row_meta(1, render::RowKind::Gap, 0, false, {});
  // its scroll bar over all its rows, the thumb filling it
  panel.scroll_first = 2;
  panel.scroll_visible = 7;
  panel.scroll_total = 7;
  panel.scroll_top = 0;

  // A selectable grid row; the selected one carries the cursor span.
  auto grid_row = [&](usize prow, std::string_view text, bool selected, usize cursor_start,
                      usize cursor_len) {
    panel.set_row_meta(prow, render::RowKind::Item, 0, selected, text);
    panel.row_meta[prow].grid = true;
    if (selected) {
      panel.row_meta[prow].cursor_start = static_cast<i16>(cursor_start);
      panel.row_meta[prow].cursor_len = static_cast<i16>(cursor_len);
    }
  };

  // Row 2: the text line, the _ showing the cursor at the end.
  FixedString<64> field;
  auto fs = field.sink();
  format_row(0, fs);
  grid_row(2, field.view(), nav_row_ == 0, cursor_, 1);

  // Rows 3..6: the key rows, their keys one space apart.
  const auto& rows = shift_ ? kRowsUpper : kRowsLower;
  for (i32 r = 0; r < kKeyRows; ++r) {
    FixedString<40> line;
    auto ls = line.sink();
    format_row(r + 1, ls);
    grid_row(static_cast<usize>(3 + r), line.view(), nav_row_ == r + 1,
             static_cast<usize>(clamp_col(key_col_, rows[static_cast<usize>(r)])) * 2, 1);
  }

  // Row 7: the commands (shift space back del ok).
  FixedString<40> cmd_line;
  usize cmd_start = 0;
  usize cmd_len = 0;
  const i32 cmd_col = std::min(key_col_, kCmdCount - 1);
  for (i32 i = 0; i < kCmdCount; ++i) {
    if (i > 0)
      cmd_line.push_back(' ');
    const std::string_view word = i == 0 && shift_ ? std::string_view("SHIFT") : kCmds[static_cast<usize>(i)];
    if (i == cmd_col) {
      cmd_start = cmd_line.size();
      cmd_len = word.size();
    }
    cmd_line.append(word);
  }
  grid_row(7, cmd_line.view(), nav_row_ == 5, cmd_start, cmd_len);

  // Row 8: return.
  panel.set_row_meta(8, render::RowKind::Back, 0, nav_row_ == kReturnRow, tr("return"));

  panel.cols = lay.cols;  // the page's width (the lines put above widen it as they go)
  panel.has_any_hint = true;
  const std::string_view hint = nav_row_ == 0 ? kTextHint : nav_row_ <= kKeyRows ? kKeyHint
                                : nav_row_ == 5 ? kCmdHint : std::string_view{};
  FixedString<128> h;
  auto sink = h.sink();
  bm.expand(tr(hint), sink);
  panel.set_hint(h.view());
}

void open_text_input(std::string_view title, std::string_view initial, usize max_len,
                     bool use_system_keyboard, SmallAction<24> on_commit) noexcept {
  if (use_system_keyboard) {
    FixedString<64> result;
    auto sw = platform::show_swkbd(title, initial, max_len, result);
    if (sw.has_value()) {
      g_osk.open(title, result.view(), max_len, {});
      g_osk.close();
      if (on_commit)
        on_commit();
      return;
    }
    if (sw.error() == platform::SwkbdError::Cancelled)
      return;
  }
  g_osk.open(title, initial, max_len, on_commit);
}

}  // namespace gz::app::ui
