#include "app/ui/osk.hpp"

#include <array>

#include "app/binds.hpp"
#include "app/settings.hpp"
#include "platform/swkbd.hpp"

namespace gz::app::ui {

namespace {

// Exact master osk.c key rows.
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
  return col < last ? col : last;
}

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
  nav_row_ = 1;
  key_col_ = 0;
  cmd_col_ = 0;
  shift_ = false;
  on_commit_ = on_commit;
  active_ = true;
}

void OskState::replace_range(usize pos, usize len, std::string_view repl) noexcept {
  FixedString<64> next;
  next.append(sv_slice(text_.view(), 0, pos));
  next.append(repl);
  next.append(sv_slice(text_.view(), pos + len));
  text_ = next;
}

void OskState::insert_char(char ch) noexcept {
  if (text_.size() >= max_len_)
    return;
  replace_range(cursor_, 0, std::string_view(&ch, 1));
  ++cursor_;
}

void OskState::erase_before_cursor() noexcept {
  if (cursor_ == 0 || text_.empty())
    return;
  replace_range(cursor_ - 1, 1, {});
  --cursor_;
}

void OskState::erase_at_cursor() noexcept {
  if (cursor_ >= text_.size())
    return;
  replace_range(cursor_, 1, {});
}

void OskState::move_row(i32 delta) noexcept {
  nav_row_ = (nav_row_ + delta + kTotalRows) % kTotalRows;
}

void OskState::move_cursor(i32 delta) noexcept {
  if (delta < 0 && cursor_ > 0)
    --cursor_;
  else if (delta > 0 && cursor_ < text_.size())
    ++cursor_;
}

void OskState::move_col(i32 delta) noexcept {
  if (nav_row_ == 0) {
    move_cursor(delta);
  } else if (nav_row_ >= 1 && nav_row_ <= kKeyRows) {
    const i32 len = static_cast<i32>(kRowsLower[nav_row_ - 1].size());
    key_col_ = (clamp_col(key_col_, kRowsLower[nav_row_ - 1]) + len + delta) % len;
  } else if (nav_row_ == 5) {
    cmd_col_ = (cmd_col_ + kCmdCount + delta) % kCmdCount;
  }
}

void OskState::type_selected_key() noexcept {
  const auto row_str = (shift_ ? kRowsUpper : kRowsLower)[nav_row_ - 1];
  insert_char(row_str[static_cast<usize>(clamp_col(key_col_, row_str))]);
}

OskResult OskState::confirm() noexcept {
  active_ = false;
  if (on_commit_)
    on_commit_();
  return OskResult::Confirmed;
}

OskResult OskState::update(u32 fired) noexcept {
  if (!active_)
    return OskResult::Cancelled;

  if ((fired & btn::DUp) != 0)
    move_row(-1);
  if ((fired & btn::DDown) != 0)
    move_row(1);
  if ((fired & btn::DLeft) != 0)
    move_col(-1);
  if ((fired & btn::DRight) != 0)
    move_col(1);

  if ((fired & btn::L) != 0)
    move_cursor(-1);
  if ((fired & btn::R) != 0)
    move_cursor(1);
  if ((fired & btn::Y) != 0)
    shift_ = !shift_;
  if ((fired & btn::X) != 0)
    erase_before_cursor();

  if ((fired & btn::A) != 0 && nav_row_ >= 1 && nav_row_ <= kKeyRows)
    type_selected_key();

  if ((fired & btn::Plus) != 0)
    return confirm();

  if ((fired & btn::B) != 0) {
    active_ = false;
    return OskResult::Cancelled;
  }

  return OskResult::Active;
}

OskResult OskState::update_binds(BindManager& bm) noexcept {
  if (!active_)
    return OskResult::Cancelled;

  if (bm.triggered(Command::MenuReturn) || bm.triggered(Command::MenuBack)) {
    active_ = false;
    return OskResult::Cancelled;
  }

  if (bm.repeated(Command::MenuUp))
    move_row(-1);
  if (bm.repeated(Command::MenuDown))
    move_row(1);
  if (bm.repeated(Command::MenuLeft))
    move_col(-1);
  if (bm.repeated(Command::MenuRight))
    move_col(1);

  if (bm.triggered(Command::MenuSelect)) {
    if (nav_row_ >= 1 && nav_row_ <= kKeyRows) {
      type_selected_key();
    } else if (nav_row_ == 5) {
      switch (cmd_col_) {
        case 0:
          shift_ = !shift_;
          break;
        case 1:
          insert_char(' ');
          break;
        case 2:
          erase_before_cursor();
          break;
        case 3:
          erase_at_cursor();
          break;
        case 4:
          return confirm();
      }
    } else if (nav_row_ == 6) {
      active_ = false;
      return OskResult::Cancelled;
    }
  }

  return OskResult::Active;
}

void OskState::render(render::TextPanel& panel) const noexcept {
  if (!active_)
    return;
  panel.clear(0x14161Eu);
  panel.visible = true;
  panel.is_menu = true;
  panel.show_controls = true;
  panel.scale = 2;
  panel.scale_units = core_settings().menu_scale;
  panel.menu_opacity = core_settings().menu_opacity;
  panel.page_id = 0xFFFEu;
  panel.selected_item_id = nav_row_ * 16 + (nav_row_ == 5 ? cmd_col_ : key_col_);
  panel.cols = 34;
  panel.rows = 9;

  const auto& bm = binds();
  panel.bind_select = bm.bind(Command::MenuSelect);
  panel.bind_return = bm.bind(Command::MenuReturn);
  panel.bind_menu = bm.bind(Command::MenuOpen);

  panel.set_crumb(title_.view());
  panel.put_text(0, 0, title_.view(), 0xF5D685u);
  panel.set_row_meta(0, render::RowKind::Title, 0, false, title_.view());
  panel.set_row_meta(1, render::RowKind::Gap, 0, false, {});

  // Row 2: editable text field.
  FixedString<64> field;
  field.append(sv_slice(text_.view(), 0, cursor_));
  field.push_back('_');
  field.append(sv_slice(text_.view(), cursor_));
  panel.put_text(2, 2, field.view(), nav_row_ == 0 ? 0xFFFFFFu : 0xECE8DEu);
  panel.set_row_meta(2, render::RowKind::Item, 0, nav_row_ == 0, field.view());
  panel.row_meta[2].grid = true;
  panel.row_meta[2].item_id = 0;
  if (nav_row_ == 0) {
    panel.row_meta[2].cursor_start = static_cast<i16>(cursor_);
    panel.row_meta[2].cursor_len = 1;
  }

  // Rows 3..6: 4 keyboard rows.
  const auto& rows = shift_ ? kRowsUpper : kRowsLower;
  for (i32 r = 0; r < kKeyRows; ++r) {
    FixedString<40> line;
    const auto rstr = rows[r];
    for (usize c = 0; c < rstr.size(); ++c) {
      if (c > 0)
        line.append("  ");
      line.push_back(rstr[c]);
    }
    const usize prow = static_cast<usize>(3 + r);
    const bool row_sel = (nav_row_ == r + 1);
    const i32 clamped_col = clamp_col(key_col_, rstr);
    panel.put_text(2, prow, line.view(), row_sel ? 0xFFFFFFu : 0xECE8DEu);
    panel.set_row_meta(prow, render::RowKind::Item, 0, row_sel, line.view());
    panel.row_meta[prow].grid = true;
    panel.row_meta[prow].item_id = 1 + r;
    if (row_sel) {
      panel.row_meta[prow].cursor_start = static_cast<i16>(clamped_col * 3);
      panel.row_meta[prow].cursor_len = 1;
    }
  }

  // Row 7: command row (shift  space  back  del  ok).
  FixedString<40> cmd_line;
  i16 cmd_start = 0;
  i16 cmd_len = 0;
  for (i32 i = 0; i < kCmdCount; ++i) {
    if (i > 0)
      cmd_line.append("  ");
    if (i == cmd_col_) {
      cmd_start = static_cast<i16>(cmd_line.size());
      cmd_len = static_cast<i16>(kCmds[i].size());
    }
    cmd_line.append(kCmds[i]);
  }
  panel.put_text(2, 7, cmd_line.view(), nav_row_ == 5 ? 0xFFFFFFu : 0xECE8DEu);
  panel.set_row_meta(7, render::RowKind::Item, 0, nav_row_ == 5, cmd_line.view());
  panel.row_meta[7].grid = true;
  panel.row_meta[7].item_id = 5;
  if (nav_row_ == 5) {
    panel.row_meta[7].cursor_start = cmd_start;
    panel.row_meta[7].cursor_len = cmd_len;
  }

  // Row 8: return.
  panel.put_text(2, 8, "return", nav_row_ == 6 ? 0xFFFFFFu : 0xECE8DEu);
  panel.set_row_meta(8, render::RowKind::Back, 0, nav_row_ == 6, "return");
  panel.row_meta[8].item_id = 6;

  panel.set_widest(cmd_line.view(), {}, {});
  panel.has_any_hint = true;
  FixedString<128> h;
  auto sink = h.sink();
  bm.expand("{bind_select}: type   {bind_return}: cancel", sink);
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
