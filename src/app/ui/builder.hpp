#pragma once

#include <string_view>

#include "app/binds.hpp"
#include "app/ui/menu.hpp"

namespace gz::app {

// Fluent builder for declarative menu construction (dissolves monolithic menus.c).
// TODO(PORT_TODO PT-12): Replace C-style void(*)(void*)+void* ctx callbacks with a zero-heap
// trivially-copyable SmallAction<16> SBO callable and add setting_toggle() to eliminate
// duplicated mark_dirty trampolines, const_cast, and void* index bit-packing across features/.
class MenuBuilder {
 public:
  constexpr MenuBuilder(MenuSystem& sys, u16 page_id) noexcept : sys_(sys), page_id_(page_id) {}

  MenuBuilder& heading(std::string_view text) noexcept {
    if (auto* p = sys_.page(page_id_)) {
      p->items.push_back(MenuItem{.kind = ItemKind::Heading, .label = text, .indent = 0});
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
          MenuItem{.kind = ItemKind::Label, .label = text, .indent = grouping_ ? u8{1} : u8{0}});
    }
    return *this;
  }

  MenuBuilder& toggle(std::string_view text, bool& bound,
                      void (*on_change)(void*) noexcept = nullptr,
                      void* ctx = nullptr) noexcept {
    if (auto* p = sys_.page(page_id_)) {
      p->items.push_back(MenuItem{
          .kind = ItemKind::Toggle,
          .label = text,
          .indent = grouping_ ? u8{1} : u8{0},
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
          .indent = grouping_ ? u8{1} : u8{0},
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
          .indent = grouping_ ? u8{1} : u8{0},
          .action_fn = fn,
          .action_ctx = ctx,
      });
    }
    return *this;
  }

  MenuBuilder& bind_item(Command cmd) noexcept {
    if (auto* p = sys_.page(page_id_)) {
      const auto& meta = kCommandMeta[static_cast<usize>(cmd)];
      p->items.push_back(MenuItem{
          .kind = ItemKind::Bind,
          .label = meta.label,
          .hint = "L: rebind   L held: unbind",
          .indent = grouping_ ? u8{1} : u8{0},
          .bind_cmd = cmd,
      });
    }
    return *this;
  }

  MenuBuilder& back(std::string_view text = "return") noexcept {
    grouping_ = false;
    if (auto* p = sys_.page(page_id_)) {
      p->items.push_back(MenuItem{.kind = ItemKind::Back, .label = text, .indent = 0});
    }
    return *this;
  }

  MenuBuilder& hint(std::string_view text) noexcept {
    if (auto* p = sys_.page(page_id_); p && !p->items.empty())
      p->items[p->items.size() - 1].hint = text;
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
          .indent = grouping_ ? u8{1} : u8{0},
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
  bool grouping_ = false;
};

}  // namespace gz::app
