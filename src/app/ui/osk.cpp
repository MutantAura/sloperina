#include "app/ui/osk.hpp"

#include "app/binds.hpp"
#include "platform/swkbd.hpp"

namespace gz::app::ui {

namespace {

constexpr const char* kRowsLower[4] = {
    "1234567890",
    "qwertyuiop",
    "asdfghjkl_",
    "zxcvbnm-. ",
};

constexpr const char* kRowsUpper[4] = {
    "1234567890",
    "QWERTYUIOP",
    "ASDFGHJKL_",
    "ZXCVBNM-. ",
};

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
  row_ = 1;
  col_ = 0;
  shift_ = false;
  on_commit_ = on_commit;
  active_ = true;
}

void OskState::insert_char(char ch) noexcept {
  if (text_.size() >= max_len_)
    return;
  FixedString<64> next;
  next.append(sv_slice(text_.view(), 0, cursor_));
  next.push_back(ch);
  next.append(sv_slice(text_.view(), cursor_));
  text_ = next;
  ++cursor_;
}

void OskState::erase_before_cursor() noexcept {
  if (cursor_ == 0 || text_.empty())
    return;
  FixedString<64> next;
  next.append(sv_slice(text_.view(), 0, cursor_ - 1));
  next.append(sv_slice(text_.view(), cursor_));
  text_ = next;
  --cursor_;
}

OskResult OskState::update(u32 fired) noexcept {
  if (!active_)
    return OskResult::Cancelled;

  if ((fired & btn::DUp) != 0)
    row_ = (row_ + kRows - 1) % kRows;
  if ((fired & btn::DDown) != 0)
    row_ = (row_ + 1) % kRows;
  if ((fired & btn::DLeft) != 0)
    col_ = (col_ + kCols - 1) % kCols;
  if ((fired & btn::DRight) != 0)
    col_ = (col_ + 1) % kCols;

  if ((fired & btn::L) != 0 && cursor_ > 0)
    --cursor_;
  if ((fired & btn::R) != 0 && cursor_ < text_.size())
    ++cursor_;

  if ((fired & btn::Y) != 0)
    shift_ = !shift_;

  if ((fired & btn::X) != 0)
    erase_before_cursor();

  if ((fired & btn::A) != 0) {
    const char ch = (shift_ ? kRowsUpper[row_] : kRowsLower[row_])[col_];
    insert_char(ch);
  }

  if ((fired & btn::Plus) != 0) {
    active_ = false;
    if (on_commit_)
      on_commit_();
    return OskResult::Confirmed;
  }

  if ((fired & btn::B) != 0) {
    active_ = false;
    return OskResult::Cancelled;
  }

  return OskResult::Active;
}

void OskState::render(render::TextPanel& panel) const noexcept {
  if (!active_)
    return;
  panel.clear(0x14161Eu);
  panel.visible = true;
  panel.cols = 34;
  panel.rows = 10;
  panel.put_text(1, 0, title_.view(), 0x38BDF8u);

  FixedString<40> line{};
  line.assign("> ");
  line.append(sv_slice(text_.view(), 0, cursor_));
  line.push_back('|');
  line.append(sv_slice(text_.view(), cursor_));
  panel.put_text(1, 2, line.view(), 0xFACC15u);

  const char* const* rows = shift_ ? kRowsUpper : kRowsLower;
  for (i32 r = 0; r < kRows; ++r) {
    for (i32 c = 0; c < kCols; ++c) {
      char cell[2] = {rows[r][c], '\0'};
      const bool sel = (r == row_ && c == col_);
      panel.put_text(static_cast<usize>(2 + c * 3), static_cast<usize>(4 + r), cell,
                     sel ? 0x22C55Eu : 0xE2E8F0u);
    }
  }
  panel.put_text(1, 9, "A:type X:del L/R:cur +:ok B:esc", 0x94A3B8u);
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
    // Unavailable -> fall back cleanly to in-menu OSK.
  }
  g_osk.open(title, initial, max_len, on_commit);
}

}  // namespace gz::app::ui
