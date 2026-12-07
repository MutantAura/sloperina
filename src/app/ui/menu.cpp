#include "app/ui/menu.hpp"

#include "app/binds.hpp"
#include "core/string.hpp"

namespace gz::app {

namespace {

constexpr usize kVisibleRows = 16;
constexpr u32 kColorTitle = 0x7DD3FCu;
constexpr u32 kColorNormal = 0xE2E8F0u;
constexpr u32 kColorSelected = 0xFACC15u;
constexpr u32 kColorMuted = 0x94A3B8u;
constexpr u32 kColorOn = 0x4ADE80u;
constexpr u32 kColorOff = 0xF87171u;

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

void MenuSystem::set_open(bool o) noexcept {
  open_ = o;
  if (open_ && stack_.empty() && !pages_.empty())
    stack_.push_back(0);
}

void MenuSystem::move_cursor(int delta) noexcept {
  MenuPage* p = page(current_page());
  if (!p || p->items.empty())
    return;
  const isize n = static_cast<isize>(p->items.size());
  isize idx = static_cast<isize>(p->cursor);
  for (isize step = 0; step < n; ++step) {
    idx = (idx + delta + n) % n;
    if (p->items[static_cast<usize>(idx)].kind != ItemKind::Label)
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
      if (it.target_page < pages_.size() && !stack_.full())
        stack_.push_back(it.target_page);
      break;
    case ItemKind::Toggle:
      adjust_item(1);
      break;
    case ItemKind::Action:
      if (it.action_fn)
        it.action_fn(it.action_ctx);
      break;
    default:
      break;
  }
}

void MenuSystem::go_back() noexcept {
  // TODO(PORT_TODO PT-03): Replace manual copy loop with stack_.pop_back().
  if (stack_.size() > 1) {
    FixedVec<u16, kMaxMenuDepth> next{};
    for (usize i = 0; i + 1 < stack_.size(); ++i)
      next.push_back(stack_[i]);
    stack_ = next;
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

void MenuSystem::render(render::TextPanel& out, i32 scale) const noexcept {
  out.clear();
  if (!open_ || pages_.empty())
    return;

  const u16 pid = current_page();
  if (pid >= pages_.size())
    return;
  const MenuPage& p = pages_[pid];

  out.visible = true;
  out.x = 24;
  out.y = 24;
  out.scale = scale;

  out.put_text(0, 0, p.title, kColorTitle);
  out.put_text(0, 1, "--------------------------------", kColorMuted);

  const usize end =
      (p.scroll + kVisibleRows < p.items.size()) ? (p.scroll + kVisibleRows) : p.items.size();
  for (usize i = p.scroll; i < end; ++i) {
    const usize row = 2 + (i - p.scroll);
    const MenuItem& it = p.items[i];
    const bool sel = (i == p.cursor);
    const u32 fg = (it.kind == ItemKind::Label) ? kColorMuted : (sel ? kColorSelected : kColorNormal);

    out.put_text(0, row, sel ? "> " : "  ", fg);
    out.put_text(2, row, it.label, fg);

    if (it.kind == ItemKind::Submenu) {
      out.put_text(30, row, ">", fg);
    } else if (it.kind == ItemKind::Toggle && it.toggle_ptr) {
      const bool on = *it.toggle_ptr;
      out.put_text(28, row, on ? "[ON]" : "[  ]", on ? kColorOn : kColorOff);
    } else if (it.kind == ItemKind::IntRange && it.int_ptr) {
      FixedString<32> num;
      format_i32(num, *it.int_ptr);
      out.put_text(28, row, num.view(), fg);
    }
  }
}

}  // namespace gz::app
