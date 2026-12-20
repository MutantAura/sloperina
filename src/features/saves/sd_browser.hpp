#pragma once

#include <array>
#include <span>
#include <string_view>

#include "app/lang.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "core/string.hpp"
#include "platform/fs.hpp"
#include "render/ui_frame.hpp"

namespace gz::features {

inline constexpr char kIconWideRest = '\x03';  // the second cell of a two-cell icon

inline bool is_bad_filename_char(char c) noexcept {
  return c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
         c == '>' || c == '|' || static_cast<u8>(c) < 0x20;
}

inline void append_clean_sd_name(StringSink& out, std::string_view text) noexcept {
  for (const char c : text) {
    if (!out.push_back(is_bad_filename_char(c) ? '_' : c))
      break;
  }
}

template <usize MaxLen>
FixedString<MaxLen + 1> clean_sd_name(std::string_view typed) noexcept {
  std::string_view v = typed;
  while (!v.empty() && v.front() == ' ')
    v.remove_prefix(1);
  FixedString<MaxLen + 1> out{};
  {
    auto s = out.sink();
    append_clean_sd_name(s, v);
  }
  std::string_view trimmed = out.view();
  while (!trimmed.empty() && (trimmed.back() == ' ' || trimmed.back() == '.'))
    trimmed.remove_suffix(1);
  return FixedString<MaxLen + 1>(trimmed);
}

// Case-insensitive comparison matching SD card name ordering.
inline int compare_sd_names(std::string_view a, std::string_view b) noexcept {
  usize i = 0;
  while (i < a.size() && i < b.size() && ascii_lower(a[i]) == ascii_lower(b[i]))
    ++i;
  const u8 ca = i < a.size() ? static_cast<u8>(ascii_lower(a[i])) : 0;
  const u8 cb = i < b.size() ? static_cast<u8>(ascii_lower(b[i])) : 0;
  return static_cast<int>(ca) - static_cast<int>(cb);
}

inline bool sd_dir_exists(platform::IFileSystem& fs, std::string_view path) noexcept {
  return fs.open_scoped_dir(path, platform::OpenDirMode::All).has_value();
}

template <usize Cap>
bool sd_browse_push(FixedString<Cap>& rel, std::string_view sub) noexcept {
  const usize need = rel.size() + (rel.empty() ? 0 : 1) + sub.size();
  if (need >= Cap)
    return false;
  if (!rel.empty())
    rel.push_back('/');
  rel.cat(sub);
  return true;
}

template <usize Cap>
void sd_browse_up(FixedString<Cap>& rel) noexcept {
  const auto sv = rel.view();
  const usize slash = sv.rfind('/');
  if (slash != std::string_view::npos)
    rel.assign(sv_slice(sv, 0, slash));
  else
    rel.clear();
}

inline void sd_format_rel_path(StringSink& out, std::string_view root,
                               std::string_view rel) noexcept {
  out.cat(root);
  if (!rel.empty())
    out.cat('/', rel);
}

inline void add_icon_button_bar(app::MenuBuilder& b, u8 count,
                                FnRef<void(int)> on_press,
                                FnRef<void(StringSink&)> on_draw,
                                std::span<const std::string_view> hints,
                                i32 start_part = 0) noexcept {
  b.buttons("", count, on_press, on_draw)
      .part_hints(hints)
      .start_part(start_part)
      .item_cursor([](const app::MenuItem& it, i16& start, i16& len) noexcept {
        const auto* bd = std::get_if<app::ButtonsData>(&it.data);
        start = static_cast<i16>(3 * (bd ? bd->part : 0));  // each two cells and a space
        len = 2;
        return true;
      })
      .grid()
      .hint(hints.empty() ? std::string_view{} : hints[0])
      .log_label("");
}

inline void open_delete_folder_confirm(u16 delete_page_id,
                                       std::span<const std::string_view, 3> lines,
                                       FnRef<void()> on_confirm) noexcept {
  if (delete_page_id == app::MenuBuilder::kNoPage)
    return;
  auto& ms = app::menu_system();
  ms.rebuild_page(delete_page_id, [&](app::MenuBuilder& d) noexcept {
    d.label(lines[0], true)
        .label(lines[1], true)
        .label(lines[2], true)
        .blank()
        .action("no, keep it",
                []() noexcept {
                  render::post_notice("folder kept");
                  app::menu_system().go_back();
                })
        .hint("L: back to the folder, nothing deleted")
        .log_label("")
        .action("yes, delete it", on_confirm)
        .hint("L: delete the folder and everything in it from the SD card")
        .log_label("");
  });
  if (auto* pg = ms.page(delete_page_id))
    pg->cursor = 4;  // three lines of warning, a blank, then "no, keep it"
}

}  // namespace gz::features
