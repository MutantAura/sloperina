#include "features/views/markers.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "app/ui/osk.hpp"
#include "features/link/hsstore.hpp"
#include "features/link/position.hpp"
#include "game/camera.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "render/overlay3d.hpp"

namespace gz::features {

namespace {

constinit MarkersFeature g_markers{};

constexpr usize kRingSegs = 24;
constexpr f32 kRingRadius = 0.65f;
constexpr f32 kBeamHeight = 14.0f;
constexpr f32 kPrismRadius = 0.14f;
constexpr f32 kPi2 = 6.28318530718f;

std::string_view trim_sv(std::string_view s) noexcept {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r'))
    s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r'))
    s.remove_suffix(1);
  return s;
}

bool parse_f32(std::string_view s, f32& out) noexcept {
  s = trim_sv(s);
  if (s.empty())
    return false;
  bool neg = false;
  if (s.front() == '-') {
    neg = true;
    s.remove_prefix(1);
  } else if (s.front() == '+') {
    s.remove_prefix(1);
  }
  if (s.empty())
    return false;
  f64 val = 0.0;
  bool any_digit = false;
  while (!s.empty() && s.front() >= '0' && s.front() <= '9') {
    val = val * 10.0 + static_cast<f64>(s.front() - '0');
    s.remove_prefix(1);
    any_digit = true;
  }
  if (!s.empty() && s.front() == '.') {
    s.remove_prefix(1);
    f64 place = 0.1;
    while (!s.empty() && s.front() >= '0' && s.front() <= '9') {
      val += static_cast<f64>(s.front() - '0') * place;
      place *= 0.1;
      s.remove_prefix(1);
      any_digit = true;
    }
  }
  if (!any_digit || !s.empty())
    return false;
  out = static_cast<f32>(neg ? -val : val);
  return true;
}

bool split_csv_field(std::string_view& rest, std::string_view& field) noexcept {
  if (rest.empty())
    return false;
  usize comma = 0;
  while (comma < rest.size() && rest[comma] != ',')
    ++comma;
  field = trim_sv(rest.substr(0, comma));
  if (comma < rest.size())
    rest.remove_prefix(comma + 1);
  else
    rest = {};
  return true;
}

}  // namespace

MarkersFeature& markers_feature() noexcept { return g_markers; }

void MarkersFeature::on_init() noexcept { (void)load_file(platform::sd_fs()); }

void MarkersFeature::auto_save() noexcept { (void)save_file(platform::sd_fs()); }

bool MarkersFeature::add_marker(Vec3 pos, std::string_view map, std::string_view label,
                                bool shown) noexcept {
  if (markers_.full())
    return false;
  Marker m{};
  m.shown = shown;
  m.pos = pos;
  m.map.assign(map);
  m.name.assign(label);
  return markers_.push_back(m);
}

bool MarkersFeature::remove_marker(usize i) noexcept {
  if (i >= markers_.size())
    return false;
  for (usize k = i + 1; k < markers_.size(); ++k)
    markers_[k - 1] = markers_[k];
  markers_.pop_back();
  return true;
}

bool MarkersFeature::rename_marker(usize i, std::string_view label) noexcept {
  if (i >= markers_.size())
    return false;
  markers_[i].name.assign(label);
  return true;
}

bool MarkersFeature::goto_marker(usize i) noexcept {
  if (i >= markers_.size())
    return false;
  const auto& m = markers_[i];
  position_feature().goto_pos(m.pos.x, m.pos.y, m.pos.z);
  return true;
}

bool MarkersFeature::save_file(platform::IFileSystem& fs) const noexcept {
  std::array<char, 8192> buf{};
  usize pos = 0;
  auto append_raw = [&](std::string_view s) {
    const usize avail = buf.size() > pos ? (buf.size() - pos) : 0;
    const usize n = s.size() < avail ? s.size() : avail;
    if (n > 0) {
      std::memcpy(buf.data() + pos, s.data(), n);
      pos += n;
    }
  };

  append_raw("# sloperinaGZ markers: shown, x, y, z, map, name\n");
  for (usize i = 0; i < markers_.size(); ++i) {
    const auto& m = markers_[i];
    std::array<char, 256> line{};
    const int n = std::snprintf(line.data(), line.size(), "%d, %.2f, %.2f, %.2f, %s, %s\n",
                                m.shown ? 1 : 0, static_cast<double>(m.pos.x),
                                static_cast<double>(m.pos.y), static_cast<double>(m.pos.z),
                                m.map.c_str(), m.name.c_str());
    if (n > 0)
      append_raw({line.data(), static_cast<usize>(n)});
  }

  (void)fs.create_dir("ootgz:/sloperinaGZ");
  return fs.write_file(kMarkersPath, {reinterpret_cast<const u8*>(buf.data()), pos}).has_value();
}

bool MarkersFeature::load_file(platform::IFileSystem& fs) noexcept {
  std::array<u8, 8192> buf{};
  auto n = fs.read_file(kMarkersPath, buf);
  if (!n.has_value())
    return false;
  markers_.clear();

  std::string_view text(reinterpret_cast<const char*>(buf.data()), *n);
  while (!text.empty()) {
    usize nl = 0;
    while (nl < text.size() && text[nl] != '\n')
      ++nl;
    std::string_view line = trim_sv(text.substr(0, nl));
    text.remove_prefix(nl < text.size() ? nl + 1 : text.size());
    if (line.empty() || line.front() == '#')
      continue;

    std::string_view f_shown, f_x, f_y, f_z, f_map;
    if (!split_csv_field(line, f_shown) || !split_csv_field(line, f_x) ||
        !split_csv_field(line, f_y) || !split_csv_field(line, f_z) ||
        !split_csv_field(line, f_map)) {
      continue;
    }
    const std::string_view f_name = trim_sv(line);
    if (f_shown != "0" && f_shown != "1")
      continue;
    f32 x = 0.0f, y = 0.0f, z = 0.0f;
    if (!parse_f32(f_x, x) || !parse_f32(f_y, y) || !parse_f32(f_z, z))
      continue;
    (void)add_marker({x, y, z}, f_map, f_name, f_shown == "1");
  }
  return true;
}

void MarkersFeature::on_overlay(render::Overlay3D& ov) noexcept {
  if (!show_markers)
    return;

  FixedString<64> cur_map{};
  if (auto gd = game::active_gamedata(); gd.has_value()) {
    if (auto m = gd->get_str(game::field::kCurrentMap); m.has_value())
      cur_map = *m;
  }

  for (usize i = 0; i < markers_.size(); ++i) {
    const auto& m = markers_[i];
    if (!m.shown)
      continue;
    if (!cur_map.empty() && !m.map.empty() && m.map.view() != cur_map.view())
      continue;

    const u32 col = 0xFFFFD840u;
    const u32 beam_col = 0xCCFFAA20u;

    // 24-segment horizontal ring on the ground.
    for (usize s = 0; s < kRingSegs; ++s) {
      const f32 a0 = kPi2 * static_cast<f32>(s) / static_cast<f32>(kRingSegs);
      const f32 a1 = kPi2 * static_cast<f32>(s + 1) / static_cast<f32>(kRingSegs);
      const Vec3 p0{m.pos.x + std::cos(a0) * kRingRadius, m.pos.y + 0.05f,
                    m.pos.z + std::sin(a0) * kRingRadius};
      const Vec3 p1{m.pos.x + std::cos(a1) * kRingRadius, m.pos.y + 0.05f,
                    m.pos.z + std::sin(a1) * kRingRadius};
      ov.line(p0, p1, col, true, 2.0f);
    }

    // 3-edge vertical prism beam.
    if (show_beams) {
      for (int e = 0; e < 3; ++e) {
        const f32 a = kPi2 * static_cast<f32>(e) / 3.0f;
        const f32 ox = std::cos(a) * kPrismRadius;
        const f32 oz = std::sin(a) * kPrismRadius;
        ov.line({m.pos.x + ox, m.pos.y, m.pos.z + oz},
                {m.pos.x + ox, m.pos.y + kBeamHeight, m.pos.z + oz}, beam_col, true, 1.5f);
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

void MarkersFeature::rebuild_edit_page(usize idx) noexcept {
  if (edit_page_id_ == 0xFFFFu || idx >= markers_.size())
    return;
  auto& ms = app::menu_system();
  auto* page = ms.page(edit_page_id_);
  if (!page)
    return;
  page->items.clear();
  edit_idx_ = idx;
  auto& m = markers_[idx];

  app::MenuBuilder b(ms, edit_page_id_);
  b.action("go to marker", [this, idx]() noexcept { (void)goto_marker(idx); });
  b.toggle("shown", m.shown);
  b.action("rename...", [this, idx]() noexcept {
    if (idx >= markers_.size())
      return;
    app::ui::open_text_input("marker name", markers_[idx].name.view(), 31, false,
                             [this, idx]() noexcept {
                               const auto txt = app::ui::osk().text();
                               if (!txt.empty() && rename_marker(idx, txt))
                                 auto_save();
                             });
  });
  b.action("x +1", [this, idx]() noexcept {
    if (idx < markers_.size()) {
      markers_[idx].pos.x += 1.0f;
      auto_save();
    }
  });
  b.action("y +1", [this, idx]() noexcept {
    if (idx < markers_.size()) {
      markers_[idx].pos.y += 1.0f;
      auto_save();
    }
  });
  b.action("z +1", [this, idx]() noexcept {
    if (idx < markers_.size()) {
      markers_[idx].pos.z += 1.0f;
      auto_save();
    }
  });
  b.action("delete marker", [this, idx]() noexcept {
    if (remove_marker(idx)) {
      auto_save();
      rebuild_list_page();
    }
  });
}

void MarkersFeature::rebuild_list_page() noexcept {
  if (list_page_id_ == 0xFFFFu)
    return;
  auto& ms = app::menu_system();
  auto* page = ms.page(list_page_id_);
  if (!page)
    return;
  const usize saved_cursor = page->cursor;
  page->items.clear();

  app::MenuBuilder b(ms, list_page_id_);
  b.toggle("show markers", show_markers)
      .hint("draw placed markers in the world")
      .toggle("show beams", show_beams)
      .hint("draw tall vertical beams at each marker");
  b.action("mark link", [this]() noexcept {
    auto pos = game::link_drawn_pos();
    if (!pos.has_value())
      return;
    FixedString<64> map{};
    if (auto gd = game::active_gamedata(); gd.has_value()) {
      if (auto m = gd->get_str(game::field::kCurrentMap); m.has_value())
        map = *m;
    }
    FixedString<32> lbl{};
    lbl.append("marker ");
    lbl.append_int(static_cast<i64>(markers_.size() + 1));
    if (add_marker(*pos, map.view(), lbl.view())) {
      auto_save();
      rebuild_list_page();
    }
  }).hint("place a marker at Link's current position");
  b.action("mark hookshot", [this]() noexcept {
    auto hpos = hsstore_feature().hook_pos();
    if (!hpos.has_value())
      return;
    FixedString<64> map{};
    if (auto gd = game::active_gamedata(); gd.has_value()) {
      if (auto m = gd->get_str(game::field::kCurrentMap); m.has_value())
        map = *m;
    }
    if (add_marker(*hpos, map.view(), "hookshot")) {
      auto_save();
      rebuild_list_page();
    }
  }).hint("place a marker at the hookshot hook");
  b.action("mark camera", [this]() noexcept {
    auto pose = game::CameraSteer::read_pose();
    if (!pose.has_value())
      return;
    FixedString<64> map{};
    if (auto gd = game::active_gamedata(); gd.has_value()) {
      if (auto m = gd->get_str(game::field::kCurrentMap); m.has_value())
        map = *m;
    }
    const Vec3 p{static_cast<f32>(pose->at[0]), static_cast<f32>(pose->at[1]),
                 static_cast<f32>(pose->at[2])};
    if (add_marker(p, map.view(), "camera")) {
      auto_save();
      rebuild_list_page();
    }
  }).hint("place a marker at the camera focus");

  static FixedString<48> s_marker_labels[32]{};
  b.heading("markers");
  for (usize i = 0; i < markers_.size() && i < 32; ++i) {
    s_marker_labels[i].clear();
    s_marker_labels[i].append(markers_[i].shown ? "* " : "  ");
    s_marker_labels[i].append(markers_[i].name.empty() ? std::string_view{"(unnamed)"}
                                                       : markers_[i].name.view());
    b.action(s_marker_labels[i].view(), [this, i]() noexcept { (void)goto_marker(i); })
        .hint("{bind_select}: warp Link to this marker");
  }
  b.end_group().back("return");
  if (!page->items.empty())
    page->cursor = saved_cursor < page->items.size() ? saved_cursor : (page->items.size() - 1);
}

void MarkersFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("debug", [this](app::MenuBuilder& d) {
    d.submenu("mark coordinates", [this](app::MenuBuilder& m) {
      list_page_id_ = m.page_id();
      edit_page_id_ = app::menu_system().create_page("edit marker");
      if (auto* p = app::menu_system().page(list_page_id_)) {
        p->on_enter = [this]() noexcept { rebuild_list_page(); };
      }
      rebuild_list_page();
    });
  });
}

bool MarkersFeature::on_remote(std::string_view cmd, std::string_view args,
                               StringSink& out) noexcept {
  if (cmd != "markers")
    return false;
  if (args == "count") {
    out.append_int(static_cast<i64>(markers_.size()));
    return true;
  }
  if (args == "clear") {
    markers_.clear();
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
