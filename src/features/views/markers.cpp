#include "features/views/markers.hpp"

#include <array>
#include <optional>
#include <span>

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "features/link/hsstore.hpp"
#include "features/link/position.hpp"
#include "game/camera.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "render/overlay3d.hpp"

namespace gz::features {

namespace {

constinit MarkersFeature g_markers{};

// Kept outside MarkersFeature (which has a vptr, so lives in .data) so they stay in .bss.
constinit FixedVec<Marker, kMarkersMax> g_list{};
constinit std::array<FixedString<48>, kMarkersMax> g_labels{};
// markers.txt is read and written through this (at most kMarkersMax lines of ~150 bytes).
constinit std::array<char, 8192> g_io{};

constexpr u32 kRingSegs = 24;
constexpr f32 kRingRadius = 0.65f;
constexpr f32 kBeamHeight = 14.0f;
// The beam's three edges, at 0, 120 and 240 degrees round the marker.
constexpr f32 kPrismRadius = 0.14f;
constexpr std::array<Vec2, 3> kPrismEdges = {
    Vec2{1.0f, 0.0f}, Vec2{-0.5f, 0.8660254f}, Vec2{-0.5f, -0.8660254f}};

// Splits off the next comma-separated field of `rest` (trimmed); false once nothing is left.
bool split_csv_field(std::string_view& rest, std::string_view& field) noexcept {
  if (rest.empty())
    return false;
  const usize comma = rest.find(',');
  field = trim_ascii(sv_slice(rest, 0, comma));
  rest = comma == std::string_view::npos ? std::string_view{} : sv_slice(rest, comma + 1);
  return true;
}

}  // namespace

MarkersFeature& markers_feature() noexcept { return g_markers; }

void MarkersFeature::clear() noexcept { g_list.clear(); }
usize MarkersFeature::count() const noexcept { return g_list.size(); }
const Marker& MarkersFeature::at(usize i) const noexcept { return g_list[i]; }
Marker* MarkersFeature::at_mut(usize i) noexcept { return i < g_list.size() ? &g_list[i] : nullptr; }

void MarkersFeature::on_init() noexcept { (void)load_file(platform::sd_fs()); }

void MarkersFeature::auto_save() noexcept { (void)save_file(platform::sd_fs()); }

bool MarkersFeature::add_marker(Vec3 pos, std::string_view map, std::string_view label,
                                bool shown) noexcept {
  if (g_list.full())
    return false;
  Marker m{};
  m.hidden = !shown;
  m.pos = pos;
  m.map.assign(map);
  m.name.assign(label);
  return g_list.push_back(m);
}

bool MarkersFeature::remove_marker(usize i) noexcept {
  if (i >= g_list.size())
    return false;
  for (usize k = i + 1; k < g_list.size(); ++k)
    g_list[k - 1] = g_list[k];
  g_list.pop_back();
  return true;
}

bool MarkersFeature::rename_marker(usize i, std::string_view label) noexcept {
  if (i >= g_list.size())
    return false;
  g_list[i].name.assign(label);
  return true;
}

bool MarkersFeature::goto_marker(usize i) noexcept {
  if (i >= g_list.size())
    return false;
  const auto& m = g_list[i];
  position_feature().goto_pos(m.pos.x, m.pos.y, m.pos.z);
  return true;
}

bool MarkersFeature::save_file(platform::IFileSystem& fs) const noexcept {
  StringSink out(g_io);
  out.append("# sloperinaGZ markers: shown, x, y, z, map, name\n");
  for (const Marker& m : g_list) {
    out.append(m.hidden ? "0" : "1");
    for (const f32 v : {m.pos.x, m.pos.y, m.pos.z}) {
      out.append(", ");
      out.append_fixed(v, 2);
    }
    out.append(", ");
    out.append(m.map.view());
    out.append(", ");
    out.append(m.name.view());
    out.append("\n");
  }
  (void)fs.create_dir("ootgz:/sloperinaGZ");
  return fs.write_file(kMarkersPath, {reinterpret_cast<const u8*>(g_io.data()), out.size()})
      .has_value();
}

bool MarkersFeature::load_file(platform::IFileSystem& fs) noexcept {
  auto n = fs.read_file(kMarkersPath, {reinterpret_cast<u8*>(g_io.data()), g_io.size()});
  if (!n.has_value())
    return false;
  g_list.clear();

  std::string_view text(g_io.data(), *n);
  while (!text.empty()) {
    usize nl = 0;
    while (nl < text.size() && text[nl] != '\n')
      ++nl;
    std::string_view line = trim_ascii(sv_slice(text, 0, nl));
    text.remove_prefix(nl < text.size() ? nl + 1 : text.size());
    if (line.empty() || line.front() == '#')
      continue;

    std::string_view f_shown, f_x, f_y, f_z, f_map;
    if (!split_csv_field(line, f_shown) || !split_csv_field(line, f_x) ||
        !split_csv_field(line, f_y) || !split_csv_field(line, f_z) ||
        !split_csv_field(line, f_map)) {
      continue;
    }
    const std::string_view f_name = trim_ascii(line);
    if (f_shown != "0" && f_shown != "1")
      continue;
    const auto x = parse_f32(f_x), y = parse_f32(f_y), z = parse_f32(f_z);
    if (!x || !y || !z)
      continue;
    (void)add_marker({*x, *y, *z}, f_map, f_name, f_shown == "1");
  }
  return true;
}

void MarkersFeature::on_overlay(render::Overlay3D& ov) noexcept {
  if (!show_markers)
    return;

  const auto cur_map = game::current_map();

  for (usize i = 0; i < g_list.size(); ++i) {
    const auto& m = g_list[i];
    if (m.hidden)
      continue;
    if (!cur_map.empty() && !m.map.empty() && m.map.view() != cur_map.view())
      continue;

    const u32 col = 0xFFFFD840u;
    const u32 beam_col = 0xCCFFAA20u;

    ov.ring({m.pos.x, m.pos.y + 0.05f, m.pos.z}, kRingRadius, kRingSegs, col, true, 2.0f);
    if (show_beams) {
      for (const Vec2 e : kPrismEdges) {
        const Vec3 base{m.pos.x + e.x * kPrismRadius, m.pos.y, m.pos.z + e.y * kPrismRadius};
        ov.line(base, base + Vec3{0.0f, kBeamHeight, 0.0f}, beam_col, true, 1.5f);
      }
    }

    if (!m.name.empty()) {
      ov.label({m.pos.x, m.pos.y + 1.2f, m.pos.z}, m.name.view(), col);
    }
  }
}

void MarkersFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit("markers_shown", show_markers);
  v.visit("markers_beam", show_beams);
}

void MarkersFeature::rebuild_list_page() noexcept {
  if (list_page_id_ == app::MenuBuilder::kNoPage)
    return;
  app::menu_system().rebuild_page(list_page_id_, [this](app::MenuBuilder& b) noexcept {
    // A "mark ..." row: adds a marker at `pos` (when known) on the current map.
    const auto mark = [this](std::optional<Vec3> pos, std::string_view label) noexcept {
      if (!pos.has_value())
        return;
      FixedString<32> lbl(label);
      if (lbl.empty()) {
        lbl.append("marker ");
        lbl.append_int(static_cast<i64>(g_list.size() + 1));
      }
      if (add_marker(*pos, game::current_map().view(), lbl.view())) {
        auto_save();
        rebuild_list_page();
      }
    };
    b.setting_toggle("show markers", show_markers)
        .hint("draw placed markers in the world")
        .setting_toggle("show beams", show_beams)
        .hint("draw tall vertical beams at each marker")
        .action("mark link", [mark]() noexcept { mark(game::link_drawn_pos(), {}); })
        .hint("place a marker at Link's current position")
        .action("mark hookshot",
                [mark]() noexcept { mark(hsstore_feature().hook_pos(), "hookshot"); })
        .hint("place a marker at the hookshot hook")
        .action("mark camera",
                [mark]() noexcept {
                  mark(game::CameraSteer::read_pose().transform([](const game::CameraPose& p) {
                    return Vec3{static_cast<f32>(p.at[0]), static_cast<f32>(p.at[1]),
                                static_cast<f32>(p.at[2])};
                  }),
                       "camera");
                })
        .hint("place a marker at the camera focus")
        .heading("markers");
    for (usize i = 0; i < g_list.size(); ++i) {
      auto& lbl = g_labels[i];
      lbl.assign(g_list[i].hidden ? "  " : "* ");
      lbl.append(g_list[i].name.empty() ? std::string_view{"(unnamed)"} : g_list[i].name.view());
      b.action(lbl.view(), [this, i]() noexcept { (void)goto_marker(i); })
          .hint("{bind_select}: warp Link to this marker");
    }
    b.end_group().back("return");
  });
}

void MarkersFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("debug", [this](app::MenuBuilder& d) {
    d.submenu("mark coordinates", [this](app::MenuBuilder& m) {
      list_page_id_ = m.page_id();
      m.on_enter([this]() noexcept { rebuild_list_page(); });
      rebuild_list_page();
    });
  });
}

bool MarkersFeature::on_remote(std::string_view cmd, std::string_view args,
                               StringSink& out) noexcept {
  if (cmd != "markers")
    return false;
  if (args == "count") {
    out.append_int(static_cast<i64>(g_list.size()));
    return true;
  }
  if (args == "clear") {
    g_list.clear();
    auto_save();
    out.append("ok");
    return true;
  }
  if (args == "save") {
    out.append(save_file(platform::sd_fs()) ? "ok" : "err");
    return true;
  }
  if (args == "load") {
    out.append(load_file(platform::sd_fs()) ? "ok" : "err");
    return true;
  }
  out.append("usage: markers <count|clear|save|load>");
  return true;
}

}  // namespace gz::features
