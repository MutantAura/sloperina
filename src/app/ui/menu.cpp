#include "app/ui/menu.hpp"

#include "app/binds.hpp"
#include "core/string.hpp"

namespace gz::app {

namespace {

constexpr usize kVisibleRows = 16;
constexpr u32 kColorTitle = 0xF5D685u;
constexpr u32 kColorNormal = 0xECE8DEu;
constexpr u32 kColorSelected = 0xFFFFFFu;
constexpr u32 kColorMuted = 0x969187u;
constexpr u32 kColorOn = 0xF5D685u;
constexpr u32 kColorOff = 0x969187u;

constinit MenuSystem g_menu{};

// TODO(PORT_TODO PT-08): Replace format_i32 with shared <charconv> helper in core/string.hpp.
void format_i32(FixedString<32>& out, i32 v) noexcept {
  out.clear();
  std::array<char, 16> tmp{};
  usize n = 0;
  u32 mag = 0;
  if (v < 0) {
    out.push_back('-');
    mag = static_cast<u32>(-(v + 1)) + 1u;
  } else {
    mag = static_cast<u32>(v);
  }
  do {
    tmp[n++] = static_cast<char>('0' + (mag % 10u));
    mag /= 10u;
  } while (mag > 0);
  while (n > 0)
    out.push_back(tmp[--n]);
}

std::string_view default_hint_for(const MenuItem& it) noexcept {
  if (!it.hint.empty())
    return it.hint;
  switch (it.kind) {
    case ItemKind::Toggle: return "L or d-left/right: toggle";
    case ItemKind::IntRange: return "d-left/right: change value";
    case ItemKind::Bind: return "L: rebind   L held: unbind";
    default: return {};
  }
}

}  // namespace

MenuSystem& menu_system() noexcept { return g_menu; }

void MenuSystem::reset() noexcept {
  pages_.clear();
  stack_.clear();
  open_ = false;
  (void)create_page("sloperinaGZ");
}

u16 MenuSystem::create_page(std::string_view title) noexcept {
  if (pages_.full())
    return 0;
  const u16 id = static_cast<u16>(pages_.size());
  MenuPage p{};
  p.title = title;
  pages_.push_back(p);
  return id;
}

MenuPage* MenuSystem::page(u16 id) noexcept {
  return id < pages_.size() ? &pages_[id] : nullptr;
}

void MenuSystem::ensure_valid_cursor(MenuPage& p) noexcept {
  if (p.items.empty()) {
    p.cursor = 0;
    p.scroll = 0;
    return;
  }
  if (p.cursor >= p.items.size() || !is_selectable(p.items[p.cursor])) {
    for (usize i = 0; i < p.items.size(); ++i) {
      if (is_selectable(p.items[i])) {
        p.cursor = i;
        break;
      }
    }
  }
  if (p.cursor < p.scroll)
    p.scroll = p.cursor;
  else if (p.cursor >= p.scroll + kVisibleRows)
    p.scroll = p.cursor - kVisibleRows + 1;
}

void MenuSystem::finalize_pages() noexcept {
  for (usize i = 0; i < pages_.size(); ++i) {
    auto& p = pages_[i];
    if (i > 0) {
      const bool has_back = !p.items.empty() && p.items[p.items.size() - 1].kind == ItemKind::Back;
      if (!has_back && !p.items.full())
        p.items.push_back(MenuItem{.kind = ItemKind::Back, .label = "return", .indent = 0});
    }
    ensure_valid_cursor(p);
  }
}

void MenuSystem::set_open(bool o) noexcept {
  open_ = o;
  if (open_ && stack_.empty() && !pages_.empty())
    stack_.push_back(0);
  if (open_) {
    if (auto* p = page(current_page()))
      ensure_valid_cursor(*p);
  }
}

void MenuSystem::move_cursor(int delta) noexcept {
  MenuPage* p = page(current_page());
  if (!p || p->items.empty())
    return;
  const isize n = static_cast<isize>(p->items.size());
  isize idx = static_cast<isize>(p->cursor);
  for (isize step = 0; step < n; ++step) {
    idx = (idx + delta + n) % n;
    if (is_selectable(p->items[static_cast<usize>(idx)]))
      break;
  }
  p->cursor = static_cast<usize>(idx);
  if (p->cursor < p->scroll)
    p->scroll = p->cursor;
  else if (p->cursor >= p->scroll + kVisibleRows)
    p->scroll = p->cursor - kVisibleRows + 1;
}

void MenuSystem::adjust_item(int delta) noexcept {
  MenuPage* p = page(current_page());
  if (!p || p->cursor >= p->items.size())
    return;
  MenuItem& it = p->items[p->cursor];
  if (it.kind == ItemKind::Toggle && it.toggle_ptr) {
    *it.toggle_ptr = !(*it.toggle_ptr);
    if (it.on_change)
      it.on_change(it.change_ctx);
  } else if (it.kind == ItemKind::IntRange && it.int_ptr) {
    i32 v = *it.int_ptr + delta * it.step;
    if (v < it.min_val)
      v = it.min_val;
    if (v > it.max_val)
      v = it.max_val;
    if (v != *it.int_ptr) {
      *it.int_ptr = v;
      if (it.on_change)
        it.on_change(it.change_ctx);
    }
  }
}

void MenuSystem::activate_item() noexcept {
  MenuPage* p = page(current_page());
  if (!p || p->cursor >= p->items.size())
    return;
  MenuItem& it = p->items[p->cursor];
  switch (it.kind) {
    case ItemKind::Submenu:
      if (it.target_page < pages_.size() && !stack_.full()) {
        stack_.push_back(it.target_page);
        if (auto* sub = page(it.target_page))
          ensure_valid_cursor(*sub);
      }
      break;
    case ItemKind::Toggle:
      adjust_item(1);
      break;
    case ItemKind::Action:
      if (it.action_fn)
        it.action_fn(it.action_ctx);
      break;
    case ItemKind::Back:
      go_back();
      break;
    case ItemKind::Bind:
      if (it.bind_cmd < Command::Count)
        binds().start_record(it.bind_cmd);
      break;
    default:
      break;
  }
}

void MenuSystem::go_back() noexcept {
  // TODO(PORT_TODO PT-03): Replace manual copy loop with stack_.pop_back().
  if (stack_.size() > 1) {
    stack_.pop_back();
    if (auto* p = page(current_page()))
      ensure_valid_cursor(*p);
  } else {
    open_ = false;
  }
}

void MenuSystem::handle_input(u32 fired, bool select_pressed, bool back_pressed) noexcept {
  if (!open_)
    return;
  if (back_pressed) {
    go_back();
    return;
  }
  if (fired & btn::DUp)
    move_cursor(-1);
  if (fired & btn::DDown)
    move_cursor(1);
  if (fired & btn::DLeft)
    adjust_item(-1);
  if (fired & btn::DRight)
    adjust_item(1);
  if (select_pressed)
    activate_item();
}

void MenuSystem::handle_binds(BindManager& bm, u32 held, u32 pressed) noexcept {
  if (!open_)
    return;
  if (bm.is_recording()) {
    (void)bm.record_frame(held, pressed);
    return;
  }
  if (bm.triggered(Command::MenuReturn) || bm.triggered(Command::MenuBack)) {
    go_back();
    return;
  }
  if (bm.repeated(Command::MenuUp))
    move_cursor(-1);
  if (bm.repeated(Command::MenuDown))
    move_cursor(1);
  if (bm.repeated(Command::MenuLeft))
    adjust_item(-1);
  if (bm.repeated(Command::MenuRight))
    adjust_item(1);
  if (bm.triggered(Command::MenuSelect))
    activate_item();
}

void MenuSystem::render(render::TextPanel& out, i32 scale) const noexcept {
  out.clear();
  if (!open_ || pages_.empty())
    return;

  const u16 pid = current_page();
  if (pid >= pages_.size())
    return;
  const MenuPage& p = pages_[pid];

  out.visible = true;
  out.is_menu = true;
  out.show_controls = true;
  out.x = 24;
  out.y = 24;
  out.scale = scale;

  const auto& bm = binds();
  out.bind_select = bm.bind(Command::MenuSelect);
  out.bind_return = bm.bind(Command::MenuReturn);
  out.bind_menu = bm.bind(Command::MenuOpen);

  // Build breadcrumb: "sloperinaGZ > link > position"
  FixedString<128> crumb;
  for (usize i = 0; i < stack_.size(); ++i) {
    const u16 id = stack_[i];
    if (id >= pages_.size())
      continue;
    if (i > 0)
      crumb.append(" > ");
    crumb.append(pages_[id].title);
  }
  if (crumb.empty())
    crumb.append(p.title);
  out.set_crumb(crumb.view());

  out.put_text(0, 0, crumb.view(), kColorTitle);
  out.set_row_meta(0, render::RowKind::Title, 0, false, crumb.view());
  out.put_text(0, 1, "--------------------------------", kColorMuted);
  out.set_row_meta(1, render::RowKind::Gap, 0, false, {});

  const usize end =
      (p.scroll + kVisibleRows < p.items.size()) ? (p.scroll + kVisibleRows) : p.items.size();
  out.scroll_first = 2;
  out.scroll_visible = static_cast<i32>(end - p.scroll);
  out.scroll_total = static_cast<i32>(p.items.size());
  out.scroll_top = static_cast<i32>(p.scroll);

  for (usize i = p.scroll; i < end; ++i) {
    const usize row = 2 + (i - p.scroll);
    const MenuItem& it = p.items[i];
    const bool sel = (i == p.cursor) && is_selectable(it);
    const u32 fg = !is_selectable(it) ? kColorMuted : (sel ? kColorSelected : kColorNormal);

    const usize col_off = 2u + static_cast<usize>(it.indent) * 2u;
    out.put_text(0, row, sel ? "> " : "  ", fg);
    out.put_text(col_off, row, it.label, it.kind == ItemKind::Heading ? kColorTitle : fg);

    if (it.kind == ItemKind::Heading) {
      out.set_row_meta(row, render::RowKind::Heading, 0, false, it.label);
    } else if (it.kind == ItemKind::Label) {
      out.set_row_meta(row, render::RowKind::Normal, it.indent, false, it.label);
    } else if (it.kind == ItemKind::Submenu) {
      out.put_text(32, row, ">", fg);
      out.set_row_meta(row, render::RowKind::Submenu, it.indent, sel, it.label, ">");
    } else if (it.kind == ItemKind::Toggle && it.toggle_ptr) {
      const bool on = *it.toggle_ptr;
      out.put_text(30, row, on ? "[on]" : "[off]", on ? kColorOn : kColorOff);
      out.set_row_meta(row, on ? render::RowKind::ToggleOn : render::RowKind::ToggleOff, it.indent,
                       sel, it.label, on ? "[on]" : "[off]");
    } else if (it.kind == ItemKind::IntRange && it.int_ptr) {
      FixedString<32> num;
      format_i32(num, *it.int_ptr);
      out.put_text(30, row, num.view(), fg);
      out.set_row_meta(row, render::RowKind::Item, it.indent, sel, it.label, num.view());
    } else if (it.kind == ItemKind::Bind && it.bind_cmd < Command::Count) {
      FixedString<64> btxt = bm.is_recording(it.bind_cmd) ? bm.record_text()
                                                          : format_bind(bm.bind(it.bind_cmd));
      out.put_text(28, row, btxt.view(), fg);
      out.set_row_meta(row, render::RowKind::Item, it.indent, sel, it.label, btxt.view());
    } else if (it.kind == ItemKind::Back) {
      out.set_row_meta(row, render::RowKind::Back, 0, sel, it.label);
    } else {
      out.set_row_meta(row, render::RowKind::Item, it.indent, sel, it.label);
    }
  }

  // Hint for the currently selected item (or active bind recorder).
  if (bm.is_recording()) {
    out.set_hint(bm.record_hint());
  } else if (p.cursor < p.items.size()) {
    out.set_hint(default_hint_for(p.items[p.cursor]));
  }
}

}  // namespace gz::app
