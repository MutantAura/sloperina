#pragma once

#include <string_view>

#include "app/binds.hpp"
#include "app/settings.hpp"
#include "app/ui/menu.hpp"

namespace gz::app {

// Fluent builder for declarative menu construction (dissolves monolithic menus.c).
class MenuBuilder {
 public:
  constexpr MenuBuilder(MenuSystem& sys, u16 page_id) noexcept : sys_(sys), page_id_(page_id) {}

  constexpr u16 page_id() const noexcept { return page_id_; }

  MenuBuilder& heading(std::string_view text) noexcept {
    if (auto* p = sys_.page(page_id_)) {
      p->items.push_back(MenuItem{.label = text, .indent = 0, .data = HeadingData{}});
      grouping_ = true;
    }
    return *this;
  }

  MenuBuilder& end_group() noexcept {
    grouping_ = false;
    return *this;
  }

  MenuBuilder& label(std::string_view text) noexcept {
    if (auto* p = sys_.page(page_id_)) {
      p->items.push_back(
          MenuItem{.label = text, .indent = grouping_ ? u8{1} : u8{0}, .data = LabelData{}});
    }
    return *this;
  }

  MenuBuilder& toggle(std::string_view text, bool& bound, SmallAction<> on_change = {}) noexcept {
    if (auto* p = sys_.page(page_id_)) {
      p->items.push_back(MenuItem{
          .label = text,
          .indent = grouping_ ? u8{1} : u8{0},
          .data = ToggleData{.ptr = &bound, .on_change = on_change},
      });
    }
    return *this;
  }

  MenuBuilder& toggle(std::string_view text, bool& bound, void (*on_change)(void*) noexcept,
                      void* ctx = nullptr) noexcept {
    return toggle(text, bound, SmallAction<>(on_change, ctx));
  }

  // Convenience toggle that automatically marks settings dirty on change.
  MenuBuilder& setting_toggle(std::string_view text, bool& bound) noexcept {
    return toggle(text, bound, []() noexcept { core_settings().dirty = true; });
  }

  MenuBuilder& int_range(std::string_view text, i32& bound, i32 min_v, i32 max_v, i32 step = 1,
                         SmallAction<> on_change = {}) noexcept {
    if (auto* p = sys_.page(page_id_)) {
      p->items.push_back(MenuItem{
          .label = text,
          .indent = grouping_ ? u8{1} : u8{0},
          .data = IntRangeData{.ptr = &bound,
                               .min_val = min_v,
                               .max_val = max_v,
                               .step = step,
                               .on_change = on_change},
      });
    }
    return *this;
  }

  MenuBuilder& int_range(std::string_view text, i32& bound, i32 min_v, i32 max_v, i32 step,
                         void (*on_change)(void*) noexcept, void* ctx = nullptr) noexcept {
    return int_range(text, bound, min_v, max_v, step, SmallAction<>(on_change, ctx));
  }

  MenuBuilder& setting_int_range(std::string_view text, i32& bound, i32 min_v, i32 max_v,
                                 i32 step = 1) noexcept {
    return int_range(text, bound, min_v, max_v, step,
                     []() noexcept { core_settings().dirty = true; });
  }

  MenuBuilder& action(std::string_view text, SmallAction<> fn) noexcept {
    if (auto* p = sys_.page(page_id_)) {
      p->items.push_back(MenuItem{
          .label = text,
          .indent = grouping_ ? u8{1} : u8{0},
          .data = ActionData{.fn = fn},
      });
    }
    return *this;
  }

  MenuBuilder& action(std::string_view text, void (*fn)(void*) noexcept,
                      void* ctx = nullptr) noexcept {
    return action(text, SmallAction<>(fn, ctx));
  }

  MenuBuilder& bind_item(Command cmd) noexcept {
    if (auto* p = sys_.page(page_id_)) {
      const auto& meta = kCommandMeta[static_cast<usize>(cmd)];
      p->items.push_back(MenuItem{
          .label = meta.label,
          .hint = "L: rebind   L held: unbind",
          .indent = grouping_ ? u8{1} : u8{0},
          .data = BindData{.cmd = cmd},
      });
    }
    return *this;
  }

  MenuBuilder& back(std::string_view text = "return") noexcept {
    grouping_ = false;
    if (auto* p = sys_.page(page_id_)) {
      p->items.push_back(MenuItem{.label = text, .indent = 0, .data = BackData{}});
    }
    return *this;
  }

  MenuBuilder& hint(std::string_view text) noexcept {
    if (auto* p = sys_.page(page_id_); p && !p->items.empty())
      p->items.back().hint = text;
    return *this;
  }

  MenuBuilder& icon(render::GamePic pic) noexcept {
    if (auto* p = sys_.page(page_id_); p && !p->items.empty())
      p->items.back().icon = pic;
    return *this;
  }

  MenuBuilder& on_enter(SmallAction<> fn) noexcept {
    if (auto* p = sys_.page(page_id_))
      p->on_enter = fn;
    return *this;
  }

  MenuBuilder& choice(std::string_view text, i32& bound,
                      std::span<const std::string_view> options,
                      SmallAction<> on_change = {}) noexcept {
    if (auto* p = sys_.page(page_id_)) {
      p->items.push_back(MenuItem{
          .label = text,
          .indent = grouping_ ? u8{1} : u8{0},
          .data = ChoiceData{.ptr = &bound, .options = options, .on_change = on_change},
      });
    }
    return *this;
  }

  MenuBuilder& dynamic_value(std::string_view text,
                             void (*format)(void* ctx, StringSink& out) noexcept,
                             void* ctx = nullptr, bool selectable = false,
                             SmallAction<> on_activate = {}) noexcept {
    if (auto* p = sys_.page(page_id_)) {
      p->items.push_back(MenuItem{
          .label = text,
          .indent = grouping_ ? u8{1} : u8{0},
          .data = DynamicValueData{
              .format = format, .ctx = ctx, .selectable = selectable, .on_activate = on_activate},
      });
    }
    return *this;
  }

  template <typename BuildFn>
  MenuBuilder& submenu(std::string_view title, BuildFn&& build_sub) noexcept {
    if (auto* p = sys_.page(page_id_)) {
      for (const auto& item : p->items) {
        if (const auto* sm = std::get_if<SubmenuData>(&item.data); sm && item.label == title) {
          MenuBuilder sub(sys_, sm->target_page);
          build_sub(sub);
          return *this;
        }
      }
    }
    const u16 sub_id = sys_.create_page(title);
    if (auto* p = sys_.page(page_id_)) {
      p->items.push_back(MenuItem{
          .label = title,
          .indent = grouping_ ? u8{1} : u8{0},
          .data = SubmenuData{.target_page = sub_id},
      });
    }
    MenuBuilder sub(sys_, sub_id);
    build_sub(sub);
    return *this;
  }

 private:
  MenuSystem& sys_;
  u16 page_id_;
  bool grouping_ = false;
};

}  // namespace gz::app
