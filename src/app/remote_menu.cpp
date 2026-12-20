#include "app/remote_menu.hpp"

#include <algorithm>
#include <limits>
#include <variant>

#include "app/binds.hpp"
#include "app/lang.hpp"
#include "app/remote_args.hpp"
#include "app/ui/menu.hpp"
#include "app/ui/osk.hpp"
#include "core/containers.hpp"
#include "render/game_image.hpp"

namespace gz::app::remote {

namespace {

using Chain = FixedVec<u16, kMaxMenuDepth>;

// What a path names: the pages from the root to the one its last part is in, and that item
// (index -1 for the empty path: the root page itself).
struct Target {
  Chain chain{};
  i32 index = -1;

  MenuPage* page() const noexcept { return menu_system().page(chain.back()); }
  MenuItem* item() const noexcept {
    MenuPage* p = page();
    return p && index >= 0 && static_cast<usize>(index) < p->items.size()
               ? &p->items[static_cast<usize>(index)]
               : nullptr;
  }
};

// A named value row that steps (with on_change) and starts with a whole number ("-" while unknown) is a
// number to a script, set by stepping it there. Rows that step through parts or lines (a watch, a
// memory row, a filter) aren't.
struct NumberRow {
  bool is_number = false;
  std::optional<i32> value{};
};

NumberRow parse_number_row(const MenuItem& it, const DynamicValueData& dv) noexcept {
  if (!dv.on_change || !dv.format || it.label.empty())
    return {};
  FixedString<80> shown;
  auto s = shown.sink();
  dv.format(s);
  const std::string_view text = shown.view();
  if (text == "-")
    return {.is_number = true};
  usize n = text.starts_with('-') ? 1 : 0;
  const usize start = n;
  while (n < text.size() && text[n] >= '0' && text[n] <= '9')
    ++n;
  if (n > start && (n == text.size() || text[n] == ' '))  // "12", "5 / 9"
    return {.is_number = true, .value = parse_int(sv_slice(text, 0, n))};
  return {};
}

std::string_view kind_name(const MenuItem& it) noexcept {
  return std::visit(Overloaded{
                        [](const SubmenuData&) -> std::string_view { return "menu"; },
                        [](const ActionData&) -> std::string_view { return "action"; },
                        [](const ToggleData&) -> std::string_view { return "check"; },
                        [](const ChoiceData&) -> std::string_view { return "option"; },
                        [](const BackData&) -> std::string_view { return "back"; },
                        [](const BindData&) -> std::string_view { return "action"; },
                        [](const NumberData&) -> std::string_view { return "number"; },
                        [](const ButtonsData&) -> std::string_view { return "action"; },
                        [&it](const DynamicValueData& dv) -> std::string_view {
                          return parse_number_row(it, dv).is_number ? "number"
                                 : dv.selectable                    ? "action"
                                                                    : "text";
                        },
                        [](const auto&) -> std::string_view { return "text"; },
                    },
                    it.data);
}

// A line of text has no name to a script, only its text as a value.
bool has_name(const MenuItem& it) noexcept {
  return !it.label.empty() && !std::holds_alternative<BackData>(it.data) &&
         !std::holds_alternative<LabelData>(it.data);
}

// A label as the menu shows it: translated, its binds' buttons in place of their {key}.
void shown_label(const MenuItem& it, StringSink& out) noexcept {
  FixedString<160> text;
  auto ts = text.sink();
  binds().expand(tr(it.label), ts);
  plain_name(text.view(), out);
}

FixedString<96> plain(std::string_view s) noexcept {
  FixedString<96> out;
  auto sink = out.sink();
  plain_name(s, sink);
  return out;
}

// After a part's name: an optional "#n", then the '/' before the next part or the end. Gives n and
// how much was read; false if something else follows (the name only began a longer one).
bool part_end(std::string_view after, i32& nth, usize& used) noexcept {
  usize p = 0;
  nth = 1;
  if (p < after.size() && after[p] == '#') {
    i32 n = 0;
    for (++p; p < after.size() && after[p] >= '0' && after[p] <= '9' && n < 10000; ++p)
      n = n * 10 + (after[p] - '0');
    if (n < 1)
      return false;
    nth = n;
  }
  while (p < after.size() && after[p] == ' ')
    ++p;
  if (p < after.size() && after[p] == '/')
    ++p;
  else if (p < after.size())
    return false;
  while (p < after.size() && after[p] == ' ')
    ++p;
  used = p;
  return true;
}

// The item of `page` that the start of `rest` names: "@7" is item 7; otherwise the longest name
// that fits (names may hold a '/'), "name#2" the second of that name. -1 if none.
i32 match_item(const MenuPage& page, std::string_view rest, usize& used) noexcept {
  i32 nth = 1;
  usize tail = 0;
  if (rest.starts_with('@')) {
    usize p = 1;
    i32 index = 0;
    if (p >= rest.size() || rest[p] < '0' || rest[p] > '9')
      return -1;
    for (; p < rest.size() && rest[p] >= '0' && rest[p] <= '9' && index < 100000; ++p)
      index = index * 10 + (rest[p] - '0');
    if (static_cast<usize>(index) >= page.items.size() || !part_end(sv_slice(rest, p), nth, tail) ||
        nth != 1)
      return -1;
    used = p + tail;
    return index;
  }
  usize best = 0;
  i32 best_nth = 1;
  for (const MenuItem& it : page.items) {
    if (!has_name(it))
      continue;
    const auto name = plain(it.label);
    if (name.size() > best && rest.starts_with(name.view()) &&
        part_end(sv_slice(rest, name.size()), nth, tail)) {
      best = name.size();
      best_nth = nth;
      used = best + tail;
    }
  }
  if (best == 0)
    return -1;
  const std::string_view want = sv_slice(rest, 0, best);
  for (usize i = 0; i < page.items.size(); ++i) {
    if (has_name(page.items[i]) && plain(page.items[i].label).view() == want && --best_nth == 0)
      return static_cast<i32>(i);
  }
  return -1;
}

// Follows `path`; writes what's wrong to `problem` and returns false if it names nothing.
bool resolve(std::string_view path, Target& t, StringSink& problem) noexcept {
  auto& ms = menu_system();
  FixedString<200> plain_path;
  auto sink = plain_path.sink();
  plain_name(path, sink);
  std::string_view rest = plain_path.view();
  t = Target{};
  if (rest.starts_with('~')) {
    if (!ms.is_open() || ms.page_stack().empty()) {
      problem.cat("no menu on screen for ~");
      return false;
    }
    for (const u16 id : ms.page_stack())
      t.chain.push_back(id);
    rest.remove_prefix(1);
    while (rest.starts_with('/') || rest.starts_with(' '))
      rest.remove_prefix(1);
  } else {
    t.chain.push_back(ms.root_page());
  }
  while (!rest.empty()) {
    if (const MenuItem* prev = t.item()) {
      const auto* sm = std::get_if<SubmenuData>(&prev->data);
      if (!sm) {
        problem.cat("\"", prev->label, "\" isn't a menu");
        return false;
      }
      if (t.chain.full()) {
        problem.cat("too many menus deep");
        return false;
      }
      t.chain.push_back(sm->target_page);
    }
    const MenuPage* page = t.page();
    usize used = 0;
    t.index = page ? match_item(*page, rest, used) : -1;
    if (t.index < 0) {
      problem.cat("no \"", sv_slice(rest, 0, 120), "\" in ");
      problem.cat(page ? sv_slice(page->title, 0, 40) : std::string_view("the menu"));
      return false;
    }
    rest.remove_prefix(used);
  }
  return true;
}

// The item as a resolved path's last part; `problem` gets "which item?" for the root itself.
MenuItem* resolve_item(std::string_view path, Target& t, StringSink& problem) noexcept {
  if (!resolve(path, t, problem))
    return nullptr;
  MenuItem* it = t.item();
  if (!it)
    problem.cat("which item?");
  return it;
}

void choice_name(const ChoiceData& ch, i32 index, StringSink& out) noexcept {
  if (index >= 0 && static_cast<usize>(index) < ch.options.size())
    plain_name(ch.options[static_cast<usize>(index)], out);
}

// "on", "2 (medium)", "150", a read-only line's text; nothing for an action or a menu.
void item_value(const MenuItem& it, StringSink& out) noexcept {
  std::visit(Overloaded{
                 [&](const ToggleData& t) noexcept {
                   if (t.has_binding())
                     out.cat(t.read() ? "on" : "off");
                 },
                 [&](const ChoiceData& ch) noexcept {
                   if (!ch.has_binding())
                     return;
                   const i32 idx = ch.read_index();
                   out.cat(idx, " (");
                   choice_name(ch, idx, out);
                   out.push_back(')');
                 },
                 [&](const NumberData& nd) noexcept {
                   if (!nd.get)
                     return;
                   if (const i32 v = nd.get(); v == kNumUnknown)
                     out.cat("unknown");
                   else
                     out.cat(v);
                 },
                 [&](const ButtonsData& b) noexcept {
                   if (!b.text)
                     return;
                   FixedString<160> shown;
                   auto s = shown.sink();
                   b.text(s);
                   plain_name(shown.view(), out);
                 },
                 [&](const HeadingData&) noexcept { shown_label(it, out); },
                 [&](const LabelData&) noexcept { shown_label(it, out); },
                 [&](const BindData& bd) noexcept {
                   if (bd.cmd >= Command::Count)
                     return;
                   FixedString<80> shown("< ");
                   shown.cat(format_bind(binds().bind(bd.cmd)).view(), " >");
                   plain_name(shown.view(), out);
                 },
                 [&](const DynamicValueData& dv) noexcept {
                   if (!dv.format)
                     return;
                   if (const auto nr = parse_number_row(it, dv); nr.is_number) {
                     if (nr.value.has_value())
                       out.cat(*nr.value);
                     else
                       out.cat("unknown");
                     return;
                   }
                   FixedString<80> shown;
                   auto s = shown.sink();
                   dv.format(s);
                   plain_name(shown.view(), out);
                 },
                 [](const auto&) noexcept {},
             },
             it.data);
}

// Runs an item as the menu would on select, with the menu closed. Returns what's wrong, or "".
std::string_view choose(MenuItem& it) noexcept {
  auto& ms = menu_system();
  const bool was_open = ms.is_open();
  // the page the menu opens on, and the page return goes to from it
  const u16 page_before = ms.current_page();
  const MenuPage* pb = ms.page(page_before);
  const u16 parent_before = pb ? pb->parent() : kNoMenuPage;
  std::string_view problem = std::visit(
      Overloaded{
          [](ActionData& a) noexcept -> std::string_view {
            if (!a.fn)
              return "nothing to do on it";
            a.fn();
            return {};
          },
          [](NumberData& nd) noexcept -> std::string_view {
            if (!nd.fill)
              return "nothing to do on it";
            nd.fill();
            return {};
          },
          [](ButtonsData& b) noexcept -> std::string_view {
            if (!b.press)
              return "nothing to do on it";
            b.press(0);  // as a list's scroll arrow: its first part
            return {};
          },
          [](ToggleData& t) noexcept -> std::string_view {
            if (!t.has_binding())
              return "can't be changed";
            t.write(!t.read());
            t.on_change();
            return {};
          },
          [](ChoiceData& ch) noexcept -> std::string_view {
            if (!ch.has_binding() || ch.options.empty())
              return "can't be changed";
            const i32 cur = ch.read_index();
            ch.write_index(cur < 0 ? 0 : (cur + 1) % static_cast<i32>(ch.options.size()));
            ch.on_change();
            return {};
          },
          [](DynamicValueData& dv) noexcept -> std::string_view {
            if (!dv.selectable)  // a line of text
              return "not something to choose";
            if (!dv.on_activate)
              return "nothing to do on it";
            dv.on_activate();
            return {};
          },
          [](SubmenuData&) noexcept -> std::string_view {
            return "a menu: list it, or name an item in it";
          },
          [&ms](BackData&) noexcept -> std::string_view {
            if (!ms.is_open())
              return "no menu on screen to go back in";
            ms.back();
            return {};
          },
          [](BindData& bd) noexcept -> std::string_view {
            if (bd.cmd >= Command::Count)
              return "not something to choose";
            binds().start_record(bd.cmd);  // as L on the row: its new buttons are pressed next
            return {};
          },
          [](auto&) noexcept -> std::string_view { return "not something to choose"; },
      },
      it.data);
  const bool moved = ms.current_page() != page_before;  // a page gone to (goto_page) while closed
  if (problem.empty() && !was_open &&
      (ms.is_open() || ms.editing() || ui::osk().active() || binds().is_recording() || moved)) {
    if (moved) {  // the menu opens where it was
      ms.goto_page(page_before);
      if (MenuPage* p = ms.page(page_before))
        p->set_parent(parent_before);
    }
    // read before set_open(false) puts it away: a keyboard the row opened goes, one the user had
    // put away with the menu stays
    const bool keyboard = ui::osk().active();
    ms.set_open(false);
    if (keyboard)
      ui::osk().close();
    if (binds().is_recording())  // with the menu closed nothing would read its buttons
      binds().cancel_record();
    return "it opened something to type or pick in: that needs the menu";
  }
  return problem;
}

std::optional<bool> parse_bool(std::string_view value, std::optional<i32> number) noexcept {
  if (iequals(value, "on") || iequals(value, "true") || iequals(value, "yes") ||
      (number && *number == 1))
    return true;
  if (iequals(value, "off") || iequals(value, "false") || iequals(value, "no") ||
      (number && *number == 0))
    return false;
  return std::nullopt;
}

std::string_view assign(MenuItem& it, std::string_view value) noexcept {
  const auto number = parse_int(value);
  return std::visit(
      Overloaded{
          [&](ToggleData& t) noexcept -> std::string_view {
            const auto b = parse_bool(value, number);
            if (!t.has_binding() || !b)
              return "a checkbox: on or off";
            t.write(*b);
            t.on_change();
            return {};
          },
          [&](ChoiceData& ch) noexcept -> std::string_view {
            if (!ch.has_binding())
              return "can't be changed";
            i32 choice = number ? *number : -1;
            const auto wanted = plain(value);
            for (usize i = 0; choice < 0 && i < ch.options.size(); ++i) {
              if (iequals(plain(ch.options[i]).view(), wanted.view()))
                choice = static_cast<i32>(i);
            }
            if (choice < 0 || static_cast<usize>(choice) >= ch.options.size())
              return "not one of its choices (get shows the current one, by number and name)";
            ch.write_index(choice);
            ch.on_change();
            return {};
          },
          [&](NumberData& nd) noexcept -> std::string_view {
            if (!nd.set || !number)
              return "a number";
            const i32 max = nd.max ? nd.max() : std::numeric_limits<i32>::max();
            if (*number < nd.min_val || (max != kNumUnknown && *number > max))
              return "out of its range";
            nd.set(*number);
            return {};
          },
          [&](DynamicValueData& dv) noexcept -> std::string_view {
            const auto nr = parse_number_row(it, dv);
            if (!nr.is_number)
              return "not something with a value: do chooses it";
            if (!number)
              return "a number";
            if (!nr.value)
              return "can't be changed";
            if (*number != *nr.value)
              dv.on_change(*number - *nr.value);
            return {};
          },
          [](auto&) noexcept -> std::string_view {
            return "not something with a value: do chooses it";
          },
      },
      it.data);
}

bool fail(StringSink& out, std::string_view verb, std::string_view problem) noexcept {
  return reply_err(out, verb, ": ", problem);
}

void append_item_value(const MenuItem& it, StringSink& out, bool always_eq) noexcept {
  FixedString<160> value;
  auto vs = value.sink();
  item_value(it, vs);
  if (always_eq || !value.empty())
    out.cat(" = ", value.view());
}

void kind_and_value(const MenuItem& it, StringSink& out, bool always_eq) noexcept {
  out.cat(kind_name(it));
  append_item_value(it, out, always_eq);
  out.push_back('\n');
}

void list_page(const MenuPage& page, StringSink& out) noexcept {
  for (usize i = 0; i < page.items.size(); ++i) {
    const MenuItem& it = page.items[i];
    out.cat("| @", i, ' ', kind_name(it), ' ');
    if (!std::holds_alternative<LabelData>(it.data))
      plain_name(it.label, out);
    append_item_value(it, out, false);
    out.push_back('\n');
  }
  out.cat(page.items.size(), " items in ",
          page.title.empty() ? std::string_view("the menu") : page.title, '\n');
}

bool resolve_or_fail(std::string_view verb, std::string_view path, Target& t,
                     StringSink& out) noexcept {
  FixedString<200> problem;
  auto ps = problem.sink();
  if (!resolve(path, t, ps))
    return fail(out, verb, problem.view());
  return true;
}

MenuItem* resolve_item_or_fail(std::string_view verb, std::string_view path, Target& t,
                               StringSink& out) noexcept {
  FixedString<200> problem;
  auto ps = problem.sink();
  MenuItem* it = resolve_item(path, t, ps);
  if (!it)
    fail(out, verb, problem.view());
  return it;
}

}  // namespace

void plain_name(std::string_view in, StringSink& out) noexcept {
  bool space = false;
  bool any = false;
  for (usize i = 0; i < in.size(); ++i) {
    const char c = in[i];
    if (c == '(') {
      usize end = i;
      bool has_bind = false;
      while (end < in.size() && in[end] != ')') {
        if (in[end] == '{')
          has_bind = true;
        ++end;
      }
      if (has_bind && end < in.size()) {
        i = end;
        continue;
      }
    }
    if (ascii_space(c) || c == '\n') {
      space = any;
      continue;
    }
    if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) >= 0x7F)
      continue;
    if (space)
      out.push_back(' ');
    space = false;
    out.push_back(ascii_lower(c));
    any = true;
  }
}

bool menu_path_value(std::string_view path, StringSink& out) noexcept {
  Target t;
  FixedString<200> problem;
  auto ps = problem.sink();
  const MenuItem* it = resolve_item(path, t, ps);
  if (!it)
    return false;
  item_value(*it, out);
  return true;
}

namespace {

bool verb_do(std::string_view args, StringSink& out) noexcept {
  Target t;
  MenuItem* it = resolve_item_or_fail("do", args, t, out);
  if (!it)
    return false;
  MenuItem item = *it;  // run from a copy: the action may build its page again over it
  if (const auto p = choose(item); !p.empty())
    return fail(out, "do", p);
  const MenuItem* now = t.item();
  kind_and_value(now ? *now : item, out, false);
  return true;
}

bool verb_set(std::string_view args, StringSink& out) noexcept {
  const usize eq = args.find('=');
  if (eq == std::string_view::npos)
    return fail(out, "set", "<menu path> = <value>");
  Target t;
  MenuItem* it = resolve_item_or_fail("set", trim_ascii(sv_slice(args, 0, eq)), t, out);
  if (!it)
    return false;
  MenuItem item = *it;  // run from a copy: the setter may build its page again over it
  if (const auto p = assign(item, trim_ascii(sv_slice(args, eq + 1))); !p.empty())
    return fail(out, "set", p);
  const MenuItem* now = t.item();
  kind_and_value(now ? *now : item, out, true);
  return true;
}

bool verb_get(std::string_view args, StringSink& out) noexcept {
  Target t;
  const MenuItem* it = resolve_item_or_fail("get", args, t, out);
  if (!it)
    return false;
  kind_and_value(*it, out, true);
  return true;
}

bool verb_list(std::string_view args, StringSink& out) noexcept {
  auto& ms = menu_system();
  Target t;
  if (!resolve_or_fail("list", args, t, out))
    return false;
  const MenuPage* page = t.page();
  if (const MenuItem* it = t.item()) {
    const auto* sm = std::get_if<SubmenuData>(&it->data);
    if (!sm)
      return fail(out, "list", "not a menu");
    page = ms.page(sm->target_page);
  }
  if (!page)
    return fail(out, "list", "not a menu");
  list_page(*page, out);
  return true;
}

bool verb_open(std::string_view args, StringSink& out) noexcept {
  auto& ms = menu_system();
  Target t;
  if (!resolve_or_fail("open", args, t, out))
    return false;
  const MenuItem* it = t.item();
  const auto* sm = it ? std::get_if<SubmenuData>(&it->data) : nullptr;
  if (sm && !t.chain.full())
    t.chain.push_back(sm->target_page);
  ms.open_chain(t.chain.span());
  MenuPage* page = ms.page(ms.current_page());
  if (it && !sm && page)
    ms.show_item(static_cast<usize>(t.index));  // on that row, a line of text too
  out.cat("open ", page ? page->title : std::string_view("?"), '\n');
  return true;
}

// "menu": where the menu on screen is, and the item under the cursor.
bool verb_menu(std::string_view /*args*/, StringSink& out) noexcept {
  auto& ms = menu_system();
  if (!ms.is_open()) {
    out.cat("menu closed\n");
    return true;
  }
  out.cat("menu open path=[");
  const auto stack = ms.page_stack();
  for (usize i = 1; i < stack.size(); ++i) {
    if (i > 1)
      out.push_back('/');
    if (const MenuPage* p = ms.page(stack[i]))
      out.cat(p->title);
  }
  if (const auto& k = ui::osk(); k.active()) {  // the keyboard: a page over the one it came from
    out.cat(stack.size() > 1 ? "/" : "", k.title(), "] cursor=@", k.row(),
            " kind=", k.on_return() ? "back" : "action", " editing=0 line=[");
    k.row_line(out);
    out.cat("]\n");
    return true;
  }
  const MenuPage* p = ms.page(ms.current_page());
  const MenuItem* it = p && p->cursor < p->items.size() ? &p->items[p->cursor] : nullptr;
  out.cat("] cursor=@", p ? p->cursor : 0, " kind=", it ? kind_name(*it) : std::string_view("-"));
  out.cat(" editing=", ms.editing() ? 1 : 0, " line=[");
  if (it)
    MenuSystem::item_line(*it, out, true);
  out.cat("]\n");
  return true;
}

}  // namespace

std::span<const RemoteVerb> menu_verbs() noexcept {
  static constexpr std::array<RemoteVerb, 6> kVerbs{{
    {"do", verb_do},
    {"set", verb_set},
    {"get", verb_get},
    {"list", verb_list},
    {"open", verb_open},
    {"menu", verb_menu},
  }};
  return kVerbs;
}

}  // namespace gz::app::remote
