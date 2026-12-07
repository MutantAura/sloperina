#pragma once

#include <string_view>

#include "app/ui/menu.hpp"

namespace gz::app {

// Fluent builder for declarative menu construction (dissolves monolithic menus.c).
// TODO(PORT_TODO PT-12): Replace C-style void(*)(void*)+void* ctx callbacks with a zero-heap
// trivially-copyable SmallAction<16> SBO callable and add setting_toggle() to eliminate
// duplicated mark_dirty trampolines, const_cast, and void* index bit-packing across features/.
class MenuBuilder {
 public:
  constexpr MenuBuilder(MenuSystem& sys, u16 page_id) noexcept : sys_(sys), page_id_(page_id) {}

  MenuBuilder& label(std::string_view text) noexcept {
    if (auto* p = sys_.page(page_id_))
      p->items.push_back(MenuItem{.kind = ItemKind::Label, .label = text});
    return *this;
  }

  MenuBuilder& toggle(std::string_view text, bool& bound,
                      void (*on_change)(void*) noexcept = nullptr,
                      void* ctx = nullptr) noexcept {
    if (auto* p = sys_.page(page_id_)) {
      p->items.push_back(MenuItem{
          .kind = ItemKind::Toggle,
          .label = text,
          .toggle_ptr = &bound,
          .on_change = on_change,
          .change_ctx = ctx,
      });
    }
    return *this;
  }

  MenuBuilder& int_range(std::string_view text, i32& bound, i32 min_v, i32 max_v, i32 step = 1,
                         void (*on_change)(void*) noexcept = nullptr,
                         void* ctx = nullptr) noexcept {
    if (auto* p = sys_.page(page_id_)) {
      p->items.push_back(MenuItem{
          .kind = ItemKind::IntRange,
          .label = text,
          .int_ptr = &bound,
          .min_val = min_v,
          .max_val = max_v,
          .step = step,
          .on_change = on_change,
          .change_ctx = ctx,
      });
    }
    return *this;
  }

  MenuBuilder& action(std::string_view text, void (*fn)(void*) noexcept,
                      void* ctx = nullptr) noexcept {
    if (auto* p = sys_.page(page_id_)) {
      p->items.push_back(MenuItem{
          .kind = ItemKind::Action,
          .label = text,
          .action_fn = fn,
          .action_ctx = ctx,
      });
    }
    return *this;
  }

  template <typename BuildFn>
  MenuBuilder& submenu(std::string_view title, BuildFn&& build_sub) noexcept {
    if (auto* p = sys_.page(page_id_)) {
      for (const auto& item : p->items) {
        if (item.kind == ItemKind::Submenu && item.label == title) {
          MenuBuilder sub(sys_, item.target_page);
          build_sub(sub);
          return *this;
        }
      }
    }
    const u16 sub_id = sys_.create_page(title);
    if (auto* p = sys_.page(page_id_)) {
      p->items.push_back(MenuItem{
          .kind = ItemKind::Submenu,
          .label = title,
          .target_page = sub_id,
      });
    }
    MenuBuilder sub(sys_, sub_id);
    build_sub(sub);
    return *this;
  }

 private:
  MenuSystem& sys_;
  u16 page_id_;
};

}  // namespace gz::app
