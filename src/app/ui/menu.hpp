#pragma once

#include <array>
#include <string_view>

#include "app/binds.hpp"
#include "core/containers.hpp"
#include "core/types.hpp"
#include "render/cpu_ui.hpp"

namespace gz::app {

inline constexpr usize kMaxMenuPages = 256;
inline constexpr usize kMaxItemsPerPage = 64;
inline constexpr usize kMaxMenuDepth = 8;

enum class ItemKind : u8 {
  Label,
  Heading,
  Submenu,
  Toggle,
  IntRange,
  Action,
  Back,
  Bind,
};

// TODO(PORT_TODO PT-12): Replace fat MenuItem (~1.5 MiB static .bss across 256x64 items) with
// std::variant<Label, Submenu, Toggle, IntRange, Choice, Action> + std::visit(Overloaded{...}).
struct MenuItem {
  ItemKind kind = ItemKind::Label;
  std::string_view label{};
  std::string_view hint{};
  u8 indent = 0;
  u16 target_page = 0;  // for Submenu
  bool* toggle_ptr = nullptr;
  i32* int_ptr = nullptr;
  i32 min_val = 0;
  i32 max_val = 0;
  i32 step = 1;
  Command bind_cmd = Command::Count;
  void (*action_fn)(void*) noexcept = nullptr;
  void* action_ctx = nullptr;
  void (*on_change)(void*) noexcept = nullptr;
  void* change_ctx = nullptr;
};

struct MenuPage {
  std::string_view title{};
  FixedVec<MenuItem, kMaxItemsPerPage> items{};
  usize cursor = 0;
  usize scroll = 0;
};

class MenuSystem {
 public:
  constexpr MenuSystem() noexcept = default;

  void reset() noexcept;
  u16 create_page(std::string_view title) noexcept;
  MenuPage* page(u16 id) noexcept;
  void finalize_pages() noexcept;

  bool is_open() const noexcept { return open_; }
  void set_open(bool o) noexcept;
  void toggle_open() noexcept { set_open(!open_); }

  void handle_input(u32 fired, bool select_pressed, bool back_pressed) noexcept;
  void handle_binds(BindManager& bm, u32 held, u32 pressed) noexcept;
  void render(render::TextPanel& out, i32 scale) const noexcept;

  u16 root_page() const noexcept { return 0; }
  u16 current_page() const noexcept { return stack_.empty() ? 0 : stack_[stack_.size() - 1]; }

 private:
  static bool is_selectable(const MenuItem& it) noexcept {
    return it.kind != ItemKind::Label && it.kind != ItemKind::Heading;
  }

  void ensure_valid_cursor(MenuPage& p) noexcept;
  void move_cursor(int delta) noexcept;
  void adjust_item(int delta) noexcept;
  void activate_item() noexcept;
  void go_back() noexcept;

  FixedVec<MenuPage, kMaxMenuPages> pages_{};
  FixedVec<u16, kMaxMenuDepth> stack_{};
  bool open_ = false;
};

MenuSystem& menu_system() noexcept;

}  // namespace gz::app
