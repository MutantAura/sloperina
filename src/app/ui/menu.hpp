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
template <typename Sig, usize MaxSize = 24>
class SmallFn;

template <typename R, typename... Args, usize MaxSize>
class SmallFn<R(Args...), MaxSize> {
 public:
  constexpr SmallFn() noexcept = default;
  constexpr SmallFn(std::nullptr_t) noexcept {}

  template <typename F>
    requires(!std::same_as<std::decay_t<F>, SmallFn> &&
             !std::same_as<std::decay_t<F>, std::nullptr_t> &&
             std::is_trivially_copyable_v<std::decay_t<F>> &&
             sizeof(std::decay_t<F>) <= MaxSize && alignof(std::decay_t<F>) <= 8 &&
             std::is_invocable_r_v<R, const std::decay_t<F>&, Args...>)
  SmallFn(F fn) noexcept {
    using Fn = std::decay_t<F>;
    std::memcpy(storage_.data(), &fn, sizeof(Fn));
    invoke_ = [](const void* buf, Args... args) noexcept -> R {
      alignas(Fn) u8 tmp[sizeof(Fn)];
      std::memcpy(tmp, buf, sizeof(Fn));
      if constexpr (std::is_void_v<R>) {
        (*reinterpret_cast<const Fn*>(tmp))(static_cast<Args&&>(args)...);
      } else {
        return (*reinterpret_cast<const Fn*>(tmp))(static_cast<Args&&>(args)...);
      }
    };
  }

  constexpr explicit operator bool() const noexcept { return invoke_ != nullptr; }
  R operator()(Args... args) const noexcept {
    if (invoke_)
      return invoke_(storage_.data(), static_cast<Args&&>(args)...);
    if constexpr (!std::is_void_v<R>)
      return R{};
  }

 private:
  alignas(8) std::array<u8, MaxSize> storage_{};
  R (*invoke_)(const void*, Args...) noexcept = nullptr;
};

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

struct LabelData {
  bool plain = false;  // true = normal white, false = dim
};
struct HeadingData {};
struct SubmenuData {
  u16 target_page = 0;
};
struct ToggleData {
  bool* ptr = nullptr;
  SmallAction<> on_change{};
  bool (*get)(void* ctx) noexcept = nullptr;
  void (*set)(void* ctx, bool on) noexcept = nullptr;
  void* ctx = nullptr;
};
struct IntRangeData {
  i32* ptr = nullptr;
  i32 min_val = 0;
  i32 max_val = 0;
  i32 step = 1;
  bool wrap = true;
  i32 big_step = 10;
  SmallAction<> on_change{};
  SmallAction<> on_fill{};
  void (*format)(i32 val, StringSink& out) noexcept = nullptr;
  i32 (*dynamic_max)(void* ctx) noexcept = nullptr;
  void* ctx = nullptr;
};
struct ActionData {
  SmallAction<> fn{};
  void (*on_change)(int delta, void* ctx) noexcept = nullptr;
  void (*format_value)(void* ctx, StringSink& out) noexcept = nullptr;
  void* ctx = nullptr;
};
struct BackData {};
struct BindData {
  Command cmd = Command::Count;
};
struct ChoiceData {
  i32* ptr = nullptr;
  std::span<const std::string_view> options{};
  std::span<const render::GamePic> choice_icons{};
  SmallAction<> on_change{};
  SmallFn<i32(), 8> get{};
  SmallFn<void(i32), 8> set{};

  bool has_binding() const noexcept { return ptr != nullptr || (bool(get) && bool(set)); }
  i32 read_index() const noexcept { return ptr ? *ptr : (get ? get() : 0); }
  void write_index(i32 v) const noexcept {
    if (ptr)
      *ptr = v;
    else if (set)
      set(v);
  }
};
struct DynamicValueData {
  SmallFn<void(StringSink&)> format{};
  bool selectable = false;
  bool plain = false;
  SmallAction<> on_activate{};
  SmallFn<void(int)> on_change{};
};

using MenuItemPayload = std::variant<LabelData, HeadingData, SubmenuData, ToggleData, IntRangeData,
                                     ActionData, BackData, BindData, ChoiceData, DynamicValueData>;

struct MenuItem {
  std::string_view label{};
  std::string_view hint{};
  u8 indent = 0;
  u8 gfx_icon = 0;
  bool grid = false;
  u8 squeeze_from = 0;
  render::GamePic icon = render::GamePic::None;
  MenuItemPayload data = LabelData{};
};

struct MenuPage {
  std::string_view title{};
  FixedVec<MenuItem, kMaxItemsPerPage> items{};
  SmallAction<> on_enter{};
  usize cursor = 0;
  usize scroll = 0;
  usize pinned = 0;
  usize pinned_end = 0;
  usize footer = 0;
  i32 inner_first = 0;
  i32 inner_rows = 0;
  i32 inner_items = 0;
  i32 inner_top = 0;
  std::string_view inner_widest{};
  bool scroll_text = false;
};

using MenuEditFn = bool (*)(void* ctx, u32 held, u32 pressed, u32 fired) noexcept;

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

  void set_visible_rows(usize rows) noexcept;
  void goto_page(u16 page_id) noexcept;
  void refresh_page(u16 page_id) noexcept;

  void start_edit(MenuEditFn fn, void* ctx, std::string_view hint, bool alone = false) noexcept;
  void stop_edit() noexcept;
  bool is_editing() const noexcept { return edit_fn_ != nullptr; }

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
  void update_scroll(MenuPage& p) noexcept;
  void move_cursor(int delta) noexcept;
  void adjust_item(int delta, bool big = false) noexcept;
  void activate_item() noexcept;
  void go_back() noexcept;

  static constexpr usize kDefaultVisibleRows = 16;
  usize effective_visible_rows() const noexcept {
    return visible_rows_ != 0 ? visible_rows_ : kDefaultVisibleRows;
  }

  FixedVec<MenuPage, kMaxMenuPages> pages_{};
  FixedVec<u16, kMaxMenuDepth> stack_{};
  bool open_ = false;
  usize visible_rows_ = 0;  // 0 -> kDefaultVisibleRows (keeps g_menu in .bss)
  mutable i8 nav_dir_ = 0;
  bool select_held_ = false;
  bool select_used_as_mod_ = false;
  MenuEditFn edit_fn_ = nullptr;
  void* edit_ctx_ = nullptr;
  std::string_view edit_hint_{};
  bool edit_alone_ = false;
};

MenuSystem& menu_system() noexcept;

}  // namespace gz::app
