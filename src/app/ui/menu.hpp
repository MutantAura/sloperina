#pragma once

#include <array>
#include <concepts>
#include <cstring>
#include <span>
#include <string_view>
#include <type_traits>
#include <variant>

#include "app/binds.hpp"
#include "core/containers.hpp"
#include "core/string.hpp"
#include "core/types.hpp"
#include "render/cpu_ui.hpp"
#include "render/game_image.hpp"

namespace gz::app {

inline constexpr usize kMaxMenuPages = 256;
inline constexpr usize kMaxItemsPerPage = 64;
inline constexpr usize kMaxMenuDepth = 8;

// Zero-heap, trivially-copyable small-buffer callable for MenuBuilder actions & callbacks.
template <usize MaxSize = 24>
class SmallAction {
 public:
  constexpr SmallAction() noexcept = default;
  constexpr SmallAction(std::nullptr_t) noexcept {}

  // Legacy (fn, ctx) constructor for gradual migration.
  SmallAction(void (*fn)(void*) noexcept, void* ctx) noexcept {
    if (!fn)
      return;
    struct Legacy {
      void (*fn)(void*) noexcept;
      void* ctx;
    };
    static_assert(sizeof(Legacy) <= MaxSize);
    const Legacy leg{fn, ctx};
    std::memcpy(storage_.data(), &leg, sizeof(Legacy));
    invoke_ = [](const void* buf) noexcept {
      Legacy l{};
      std::memcpy(&l, buf, sizeof(Legacy));
      l.fn(l.ctx);
    };
  }

  template <typename F>
    requires(!std::same_as<std::decay_t<F>, SmallAction> &&
             !std::same_as<std::decay_t<F>, std::nullptr_t> &&
             std::is_trivially_copyable_v<std::decay_t<F>> &&
             sizeof(std::decay_t<F>) <= MaxSize && alignof(std::decay_t<F>) <= 8 &&
             std::is_invocable_v<const std::decay_t<F>&>)
  SmallAction(F fn) noexcept {
    using Fn = std::decay_t<F>;
    std::memcpy(storage_.data(), &fn, sizeof(Fn));
    invoke_ = [](const void* buf) noexcept {
      alignas(Fn) u8 tmp[sizeof(Fn)];
      std::memcpy(tmp, buf, sizeof(Fn));
      (*reinterpret_cast<const Fn*>(tmp))();
    };
  }

  constexpr explicit operator bool() const noexcept { return invoke_ != nullptr; }
  void operator()() const noexcept {
    if (invoke_)
      invoke_(storage_.data());
  }

 private:
  alignas(8) std::array<u8, MaxSize> storage_{};
  void (*invoke_)(const void*) noexcept = nullptr;
};

struct LabelData {};
struct HeadingData {};
struct SubmenuData {
  u16 target_page = 0;
};
struct ToggleData {
  bool* ptr = nullptr;
  SmallAction<> on_change{};
};
struct IntRangeData {
  i32* ptr = nullptr;
  i32 min_val = 0;
  i32 max_val = 0;
  i32 step = 1;
  SmallAction<> on_change{};
};
struct ActionData {
  SmallAction<> fn{};
};
struct BackData {};
struct BindData {
  Command cmd = Command::Count;
};
struct ChoiceData {
  i32* ptr = nullptr;
  std::span<const std::string_view> options{};
  SmallAction<> on_change{};
};
struct DynamicValueData {
  void (*format)(void* ctx, StringSink& out) noexcept = nullptr;
  void* ctx = nullptr;
  bool selectable = false;
  SmallAction<> on_activate{};
};

using MenuItemPayload = std::variant<LabelData, HeadingData, SubmenuData, ToggleData, IntRangeData,
                                     ActionData, BackData, BindData, ChoiceData, DynamicValueData>;

struct MenuItem {
  std::string_view label{};
  std::string_view hint{};
  u8 indent = 0;
  render::GamePic icon = render::GamePic::None;
  MenuItemPayload data = LabelData{};
};

struct MenuPage {
  std::string_view title{};
  FixedVec<MenuItem, kMaxItemsPerPage> items{};
  SmallAction<> on_enter{};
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
  u16 current_page() const noexcept { return stack_.empty() ? 0 : stack_.back(); }

 private:
  static bool is_selectable(const MenuItem& it) noexcept {
    if (std::holds_alternative<LabelData>(it.data) ||
        std::holds_alternative<HeadingData>(it.data)) {
      return false;
    }
    if (const auto* dv = std::get_if<DynamicValueData>(&it.data))
      return dv->selectable;
    return true;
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
