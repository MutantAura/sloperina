#pragma once

#include "app/feature.hpp"
#include "core/types.hpp"

namespace gz::features {

enum class MemViewFormat : i32 {
  Byte = 0,
  Halfword = 1,
  Word = 2,
  Float = 3,
  Pointer = 4,
};

// debug > memory: rows of 8 bytes as bytes, halfwords, words, floats or pointers; an address to type
// in; places to go to; scroll arrows; editing a row's digits in place; a watch from a row's
// address; in the pointer view, following a pointer. Nothing unmapped is read: those cells show ?.
class MemViewFeature final : public app::Feature {
 public:
  constexpr MemViewFeature() noexcept = default;

  void on_menu(app::MenuBuilder& root) noexcept override;
  bool remote_memview(std::string_view args, StringSink& out) noexcept;

  // The row holding `addr` first.
  void goto_addr(uptr addr) noexcept { base_addr_ = addr & ~uptr{7u}; }
  uptr base_addr() const noexcept { return base_addr_; }
  // Shows debug > memory at `addr` in `view`, its first row selected.
  void open_at(uptr addr, MemViewFormat view) noexcept;

  MemViewFormat format = MemViewFormat::Byte;

 private:
  enum class Edit : u8 { None, Address, Row };

  i32 cell_width() const noexcept;
  i32 row_positions() const noexcept;
  bool editing(Edit e) const noexcept;
  void format_address(StringSink& out) const noexcept;
  void format_header(StringSink& out) const noexcept;
  void format_row(usize r, StringSink& out) const noexcept;
  void page(int dir) noexcept;
  void set_place(i32 place) noexcept;
  void start_address_edit() noexcept;
  void start_row_edit(usize r) noexcept;
  bool address_edit() noexcept;
  bool row_edit() noexcept;
  void change_digit(uptr row, int dir) noexcept;
  void watch_row(uptr row) noexcept;
  void follow_pointer(uptr row) noexcept;
  bool address_cursor(i16& start, i16& len) const noexcept;
  bool row_cursor(i16& start, i16& len) const noexcept;

  uptr base_addr_ = 0;
  bool shown_ = false;  // main's start shown once

  uptr edit_addr_ = 0;
  u16 page_id_ = 0xFFFFu;
  i32 place_ = 0;
  i32 edit_pos_ = 0;
  usize edit_row_ = 0;
  Edit edit_ = Edit::None;
};

extern constinit MemViewFeature g_memview;
inline MemViewFeature& memview_feature() noexcept { return g_memview; }

}  // namespace gz::features
