#include "features/views/markers.hpp"

#include <array>

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "core/text_formats.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "platform/libc_imports.hpp"
#include "render/overlay3d.hpp"

namespace gz::features {

namespace {
constinit MarkersFeature g_markers{};
void mark_dirty(void*) noexcept { app::core_settings().dirty = true; }

void act_mark_link(void*) noexcept {
  auto pos = game::link_drawn_pos();
  if (!pos.has_value())
    return;
  FixedString<64> map("?");
  if (auto gd = game::active_gamedata(); gd.has_value()) {
    if (auto m = gd->get_str(game::field::kCurrentMap); m.has_value() && !m->empty())
      map = *m;
  }
  (void)g_markers.add_marker(*pos, map.view(), "link");
  (void)g_markers.save_file(platform::sd_fs());
}

void act_clear(void*) noexcept {
  g_markers.clear();
  (void)g_markers.save_file(platform::sd_fs());
}
}  // namespace

MarkersFeature& markers_feature() noexcept { return g_markers; }

bool MarkersFeature::add_marker(Vec3 pos, std::string_view map, std::string_view label) noexcept {
  Marker m{};
  m.shown = true;
  m.pos = pos;
  m.map.assign(map);
  m.name.assign(label);
  return markers_.push_back(m);
}

void MarkersFeature::on_overlay(render::Overlay3D& ov) noexcept {
  if (!show_markers)
    return;
  constexpr u32 kMagenta = 0xFFFF00FFu;
  for (const auto& m : markers_) {
    if (!m.shown)
      continue;
    if (show_beams)
      ov.beam(m.pos, 0.8f, 12.0f, kMagenta, true);
    else
      ov.ring(m.pos, 0.8f, 16, kMagenta, true);
    ov.label({m.pos.x, m.pos.y + 1.2f, m.pos.z}, m.name.view(), kMagenta);
  }
}

bool MarkersFeature::save_file(platform::IFileSystem& fs) const noexcept {
  (void)fs.create_dir(app::kSettingsDir);
  std::array<char, 4096> buf{};
  usize pos = 0;
  for (const auto& m : markers_) {
    const int n = snprintf(buf.data() + pos, buf.size() - pos, "%d %d %d %d %s %s\n",
                           m.shown ? 1 : 0, static_cast<int>(m.pos.x), static_cast<int>(m.pos.y),
                           static_cast<int>(m.pos.z), m.map.empty() ? "?" : m.map.c_str(),
                           m.name.empty() ? "m" : m.name.c_str());
    if (n > 0 && pos + static_cast<usize>(n) < buf.size())
      pos += static_cast<usize>(n);
  }
  return fs.write_file(kMarkersPath,
                       {reinterpret_cast<const u8*>(buf.data()), pos})
      .has_value();
}

bool MarkersFeature::load_file(platform::IFileSystem& fs) noexcept {
  std::array<u8, 4096> buf{};
  auto n = fs.read_file(kMarkersPath, buf);
  if (!n.has_value())
    return false;
  markers_.clear();
  LineTokenizer tok(std::string_view(reinterpret_cast<const char*>(buf.data()), *n));
  while (auto raw = tok.next()) {
    std::string_view line = trim_ascii(*raw);
    if (line.empty() || line.front() == '#')
      continue;
    auto take = [&]() -> std::string_view {
      line = trim_ascii(line);
      const usize sp = line.find(' ');
      if (sp == std::string_view::npos) {
        auto out = line;
        line = {};
        return out;
      }
      auto out = line.substr(0, sp);
      line.remove_prefix(sp + 1);
      return out;
    };
    auto shown_v = parse_i64(take(), 10);
    auto x_v = parse_i64(take(), 10);
    auto y_v = parse_i64(take(), 10);
    auto z_v = parse_i64(take(), 10);
    auto map_s = take();
    auto name_s = trim_ascii(line);
    if (!shown_v || !x_v || !y_v || !z_v)
      continue;
    Marker m{};
    m.shown = (*shown_v != 0);
    m.pos = {static_cast<f32>(*x_v), static_cast<f32>(*y_v), static_cast<f32>(*z_v)};
    m.map.assign(map_s);
    m.name.assign(name_s.empty() ? "m" : name_s);
    (void)markers_.push_back(m);
  }
  return true;
}

void MarkersFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("debug", [&](app::MenuBuilder& dbg) {
    dbg.submenu("mark coordinates", [&](app::MenuBuilder& sub) {
      sub.heading("mark")
          .toggle("show markers", show_markers, mark_dirty)
          .toggle("show beams", show_beams, mark_dirty)
          .action("mark link pos", act_mark_link)
          .action("clear markers", act_clear);
    });
  });
}

void MarkersFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit_bool("markers_shown", show_markers);
  v.visit_bool("marker_beams", show_beams);
}

bool MarkersFeature::on_remote(std::string_view cmd, std::string_view args,
                               FixedString<512>& out) noexcept {
  if (!iequals(cmd, "marker"))
    return false;
  if (iequals(args, "clear")) {
    clear();
    out.append("markers cleared\n");
    return true;
  }
  if (iequals(args, "add")) {
    act_mark_link(nullptr);
    out.append("marker added\n");
    return true;
  }
  out.append("err: marker <add|clear>\n");
  return true;
}

}  // namespace gz::features
