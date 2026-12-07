#include "app/ui/osk.hpp"

#include "app/binds.hpp"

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

}  // namespace

void OskState::open(std::string_view title, std::string_view initial) noexcept {
  title_.assign(title);
  text_.assign(initial);
  row_ = 1;
  col_ = 0;
  shift_ = false;
  active_ = true;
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

  if ((fired & btn::Y) != 0)
    shift_ = !shift_;

  if ((fired & btn::X) != 0 && !text_.empty())
    text_.pop_back();

  if ((fired & btn::A) != 0) {
    const char ch = (shift_ ? kRowsUpper[row_] : kRowsLower[row_])[col_];
    text_.push_back(ch);
  }

  if ((fired & btn::Plus) != 0) {
    active_ = false;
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
  line.append(text_.view());
  line.push_back('_');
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
  panel.put_text(1, 9, "A:type X:del Y:case +:ok B:cancel", 0x94A3B8u);
}

}  // namespace gz::app::ui
