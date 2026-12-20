#include "features/views/markers.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <span>
#include <string_view>

#include "app/lang.hpp"
#include "app/remote_args.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "app/ui/osk.hpp"
#include "core/binary.hpp"
#include "core/containers.hpp"
#include "core/string.hpp"
#include "features/debug/freecam.hpp"
#include "features/debug/placer.hpp"
#include "features/link/hsstore.hpp"
#include "features/link/position.hpp"
#include "features/views/view_common.hpp"
#include "game/actors.hpp"
#include "game/camera.hpp"
#include "game/gamedata.hpp"
#include "platform/fs.hpp"
#include "platform/log.hpp"
#include "render/overlay3d.hpp"
#include "render/ui_frame.hpp"

namespace gz::features {

namespace {

constexpr std::string_view kMarkersPath = platform::sd_path<"markers.txt">();
constexpr usize kMarkersMax = 16;
constexpr usize kMarkerNameMax = 20;
constexpr usize kMarkerMapMax = 39;

struct Marker {
  bool hidden = false;
  Vec3 pos{};
  FixedString<64> map{};
  FixedString<32> name{};
};

struct Columns {
  i32 name;
  std::array<i32, 3> coord;
  i32 map;
  std::array<i32, 5> at;  // where name, x, y, z, map start
};

// Kept outside MarkersFeature (which has a vptr, so lives in .data) so everything stays in .bss.
struct State {
  FixedVec<Marker, kMarkersMax> list{};
  FixedString<32> edit_title{};
  usize edit_shown = 0;
  std::array<char, 4096> io{};
  u16 list_page_plus1 = 0;  // 0 = kNoPage
  u16 edit_page_plus1 = 0;  // 0 = kNoPage
  usize first_row = 0;
  i32 part = 0;
  usize last_cursor = 0;
  i32 armed_plus1 = 0;  // 0 = -1 (none)
  usize editing = 0;
  usize hss_marker = 0;
  i32 step = 0;  // initialized to 2 in on_menu()
  u32 version = 0;
  u32 saved_version = 0;
  u32 built_version = 0;
  u32 frames_since_change = 0;
  bool loaded = false;
};

constinit State g{};

u16 list_page_id() noexcept {
  return g.list_page_plus1 ? static_cast<u16>(g.list_page_plus1 - 1u) : app::MenuBuilder::kNoPage;
}
u16 edit_page_id() noexcept {
  return g.edit_page_plus1 ? static_cast<u16>(g.edit_page_plus1 - 1u) : app::MenuBuilder::kNoPage;
}
i32 armed() noexcept { return g.armed_plus1 - 1; }
void set_armed(i32 v) noexcept { g.armed_plus1 = v + 1; }
void changed() noexcept { ++g.version; g.frames_since_change = 0; }

constexpr u32 kSaveGapFrames = 30;
constexpr u32 kColour = 0xFFFF00FFu;  // magenta
constexpr u32 kRingSegs = 24;
constexpr f32 kRingRadius = 0.5f;
constexpr f32 kRingLift = 0.03f;
constexpr f32 kBeamHeight = 6.0f;
constexpr f32 kBeamWidth = 0.04f;

// Row columns: the delete cross, the shown box, then name, x, y, z and map.
constexpr i32 kColShow = 2;
constexpr i32 kColName = 5;
constexpr i32 kNameMax = 12;
constexpr i32 kGapNum = 1;
constexpr i32 kGapText = 2;
constexpr i32 kLineMax = 60;
constexpr u8 kCheckOff = 0x01;
constexpr u8 kCheckOn = 0x02;
constexpr char kWideRest = '\x03';

enum Part : i32 { kRemove, kShow, kName, kEdit, kParts };

constexpr std::array<std::string_view, kParts> kPartHints = {{
    "L: delete the marker (L again to be sure)",
    "L: show or hide it",
    "L: rename it",
    "L: edit its x, y, z, or take Link to it",
}};
constexpr std::array<std::string_view, 3> kSourceWords = {{"hook", "camera", "browser"}};
constexpr std::array<std::string_view, 4> kStepLabels = {{"0.01", "0.1", "1", "10"}};
constexpr std::array<f64, 4> kStepVals = {{0.01, 0.1, 1.0, 10.0}};
constexpr std::array<std::string_view, 3> kAxisLabels = {{"x", "y", "z"}};
constexpr std::array<std::string_view, 3> kAxisHints = {{
    "d-left/right: move the marker along x by the step (L held: ten steps)",
    "d-left/right: move the marker up or down by the step (L held: ten steps)",
    "d-left/right: move the marker along z by the step (L held: ten steps)",
}};

i32 axis_steps(const Vec3& v, usize axis) noexcept {
  const f64 s = static_cast<f64>(v[axis]) / kStepVals[static_cast<usize>(g.step)];
  if (s > 1e9 || s < -1e9)
    return app::kNumUnknown;
  return static_cast<i32>(s < 0 ? s - 0.5 : s + 0.5);
}

template <usize Axis>
void axis_text(i32 /*steps*/, StringSink& out) noexcept {
  if (g.edit_shown >= g.list.size()) {
    out.cat("-");
    return;
  }
  out.printf("%.2f", static_cast<double>(g.list[g.edit_shown].pos[Axis]));
}
constexpr std::array<void (*)(i32, StringSink&) noexcept, 3> kAxisText = {
    axis_text<0>, axis_text<1>, axis_text<2>};

void put_col(std::span<char> line, i32 at, i32 width, std::string_view text) noexcept {
  for (i32 i = 0; i < width && static_cast<usize>(i) < text.size(); ++i) {
    const usize at_i = static_cast<usize>(at + i);
    if (at_i < line.size())
      line[at_i] = text[static_cast<usize>(i)];
  }
}

std::string_view map_text(const Marker& m) noexcept {
  return m.map.empty() ? std::string_view{"?"} : m.map.view();
}

// --- markers.txt -------------------------------------------------------------------------------

bool next_field(std::string_view& pp) noexcept {
  std::string_view p = trim_ascii(pp);
  if (p.empty() || p.front() != ',')
    return false;
  pp = trim_ascii(sv_slice(p, 1));
  return true;
}

template <usize N>
void copy_field(std::string_view& p, FixedString<N>& out, usize max, bool to_comma) noexcept {
  usize end = 0;
  while (end < p.size() && p[end] != '\n' && p[end] != '\r' && !(to_comma && p[end] == ','))
    ++end;
  out.assign(sv_slice(trim_ascii(sv_slice(p, 0, end)), 0, max));
  p.remove_prefix(end);
}

bool parse_line(std::string_view p, Marker& m) noexcept {
  m = Marker{};
  p = trim_ascii(p);
  if (p.empty() || (p.front() != '0' && p.front() != '1'))
    return false;
  m.hidden = p.front() != '1';
  p.remove_prefix(1);
  for (usize k = 0; k < 3; ++k) {
    if (!next_field(p))
      return false;
    const auto v = consume_f64(p);
    if (!v)
      return false;
    m.pos[k] = static_cast<f32>(*v);
  }
  if (!next_field(p))
    return false;
  copy_field(p, m.map, kMarkerMapMax, true);
  if (!p.empty() && p.front() == ',') {
    p = trim_ascii(sv_slice(p, 1));
    copy_field(p, m.name, kMarkerNameMax, false);
  }
  return true;
}

template <usize N>
FixedString<N> clean(std::string_view in, bool commas) noexcept {
  FixedString<N> out{};
  for (const char c : in)
    out.push_back(c == '\n' || c == '\r' || (!commas && c == ',') ? ' ' : c);
  return out;
}

usize markers_parse(std::string_view text, std::span<Marker> out) noexcept {
  usize n = 0;
  while (!text.empty() && n < out.size()) {
    const usize nl = text.find('\n');
    const std::string_view line = trim_ascii(sv_slice(text, 0, nl == std::string_view::npos ? text.size() : nl));
    if (!line.empty() && line.front() != '#' && parse_line(line, out[n]))
      ++n;
    text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
  }
  return n;
}

usize markers_format(std::span<const Marker> list, std::span<char> buf) noexcept {
  if (buf.empty())
    return 0;
  StringSink out(buf);
  out.cat("# sloperinaGZ markers (debug > mark coordinates), one a line:\n"
          "# <shown 0|1>, <x>, <y>, <z>, <map it was marked in>, <name>\n");
  for (const Marker& m : list) {
    const auto map = clean<kMarkerMapMax + 1>(m.map.view(), false);
    const auto name = clean<kMarkerNameMax + 1>(m.name.view(), true);
    out.printf("%d, %.2f, %.2f, %.2f, %s, %s\n", m.hidden ? 0 : 1, static_cast<double>(m.pos.x),
               static_cast<double>(m.pos.y), static_cast<double>(m.pos.z), map.c_str(),
               name.c_str());
  }
  return out.size();
}

// --- list mutators -----------------------------------------------------------------------------

bool add_marker(Vec3 pos, std::string_view map, std::string_view label, bool shown = true) noexcept {
  if (g.list.full())
    return false;
  Marker m{};
  m.hidden = !shown;
  m.pos = pos;
  m.map.assign(sv_slice(map, 0, kMarkerMapMax));
  m.name.assign(sv_slice(label, 0, kMarkerNameMax));
  if (!g.list.push_back(m))
    return false;
  changed();
  return true;
}

void remove_marker(usize i) noexcept {
  if (i >= g.list.size())
    return;
  g.list.remove_at(i);
  changed();
}

void set_shown(usize i, bool shown) noexcept {
  if (i >= g.list.size() || g.list[i].hidden == !shown)
    return;
  g.list[i].hidden = !shown;
  changed();
}

void rename_marker(usize i, std::string_view name) noexcept {
  if (i >= g.list.size() || name.empty())
    return;
  g.list[i].name.assign(sv_slice(name, 0, kMarkerNameMax));
  changed();
}

void set_axis(usize i, usize axis, f32 value) noexcept {
  if (i >= g.list.size() || axis > 2 || g.list[i].pos[axis] == value)
    return;
  g.list[i].pos[axis] = value;
  changed();
}

bool goto_marker(usize i) noexcept {
  if (i >= g.list.size())
    return false;
  const Marker& m = g.list[i];
  if (!position_feature().goto_pos(m.pos.x, m.pos.y, m.pos.z))
    return false;
  const auto map = game::current_map();
  platform::log_printf("markers: go to %s at %.2f %.2f %.2f (marked in %.*s, now in %s)",
                       m.name.c_str(), static_cast<double>(m.pos.x), static_cast<double>(m.pos.y),
                       static_cast<double>(m.pos.z), static_cast<int>(map_text(m).size()),
                       map_text(m).data(), map.empty() ? "?" : map.c_str());
  render::post_noticef("go to marker %s", m.name.c_str());
  return true;
}

bool save_file(platform::IFileSystem& fs) noexcept {
  const usize n = markers_format(g.list.span(), g.io);
  (void)fs.create_dir(platform::kSdDir);
  return fs.write_file(kMarkersPath, bytes_of(std::as_const(g.io).data(), n)).has_value();
}

bool load_file(platform::IFileSystem& fs) noexcept {
  auto file = fs.open_scoped_file(kMarkersPath, platform::OpenMode::Read);
  if (!file.has_value())
    return false;
  const auto size = file->size();
  if (!size.has_value())
    return false;
  const usize want = std::min(static_cast<usize>(*size < 0 ? 0 : *size), g.io.size() - 1);
  usize got = 0;
  if (want > 0) {
    const auto n = file->read_at(0, bytes_of(g.io.data(), want));
    if (!n.has_value() || *n == 0)
      return false;
    got = *n;
  }
  std::array<Marker, kMarkersMax> read{};
  const usize n = markers_parse({g.io.data(), got}, read);
  g.list.clear();
  for (const Marker& m : std::span(read).first(n))
    (void)g.list.push_back(m);
  ++g.version;
  g.saved_version = g.version;
  return true;
}

bool reload_file() noexcept {
  if (!load_file(platform::sd_fs())) {
    render::post_notice("no markers file to read (sd:/sloperinaGZ/markers.txt)");
    return false;
  }
  platform::log_printf("markers: read %u from %.*s", static_cast<unsigned>(g.list.size()),
                       static_cast<int>(kMarkersPath.size()), kMarkersPath.data());
  render::post_noticef("read %d markers", static_cast<int>(g.list.size()));
  return true;
}

// --- menu helpers ------------------------------------------------------------------------------

Columns columns() noexcept {
  Columns c{};
  c.name = static_cast<i32>(app::tr("name").size());
  c.coord = {1, 1, 1};
  for (usize i = 0; i < g.list.size(); ++i) {
    const i32 n = static_cast<i32>(armed() == static_cast<i32>(i) ? app::tr("delete?").size()
                                                                  : g.list[i].name.size());
    c.name = std::clamp(n, c.name, kNameMax);
    for (usize k = 0; k < 3; ++k) {
      FixedString<24> v{};
      v.sink().printf("%.2f", static_cast<double>(g.list[i].pos[k]));
      c.coord[k] = std::max(c.coord[k], static_cast<i32>(v.size()));
    }
  }
  c.at[0] = kColName;
  c.at[1] = c.at[0] + c.name + kGapText;
  c.at[2] = c.at[1] + c.coord[0] + kGapNum;
  c.at[3] = c.at[2] + c.coord[1] + kGapNum;
  c.at[4] = c.at[3] + c.coord[2] + kGapText;
  c.map = std::clamp(kLineMax - c.at[4], 1, static_cast<i32>(kMarkerMapMax));
  return c;
}

void format_line(i32 i, StringSink& out) noexcept {
  if (i >= static_cast<i32>(g.list.size())) {
    out.cat("-");
    return;
  }
  const Columns c = columns();
  std::array<char, 80> buf{};
  const i32 n = std::clamp(c.at[4] + c.map, 0, static_cast<i32>(buf.size()));
  std::span<char> line(buf.data(), static_cast<usize>(n));
  for (char& ch : line)
    ch = ' ';
  std::array<FixedString<24>, 3> v{};
  std::string_view name;
  std::string_view map;
  if (i < 0) {
    name = app::tr("name");
    map = app::tr("map");
    for (usize k = 0; k < 3; ++k)
      v[k].push_back("xyz"[k]);
  } else {
    const Marker& m = g.list[static_cast<usize>(i)];
    if (line.size() > static_cast<usize>(kColShow) + 1) {
      line[static_cast<usize>(kColShow)] = static_cast<char>(m.hidden ? kCheckOff : kCheckOn);
      line[static_cast<usize>(kColShow) + 1] = kWideRest;
    }
    name = armed() == i ? app::tr("delete?") : m.name.view();
    map = map_text(m);
    for (usize k = 0; k < 3; ++k)
      v[k].sink().printf("%.2f", static_cast<double>(m.pos[k]));
  }
  put_col(line, c.at[0], c.name, name);
  for (usize k = 0; k < 3; ++k)
    put_col(line, c.at[1 + k], c.coord[k], v[k].view());
  put_col(line, c.at[4], c.map, map);
  usize len = line.size();
  while (len > 0 && line[len - 1] == ' ')
    --len;
  const usize from = i < 0 ? 0 : 2;
  if (len > from)
    out.append({buf.data() + from, len - from});
}

i32 selected_marker() noexcept {
  const auto* p = app::menu_system().page(list_page_id());
  if (!p || p->cursor < g.first_row)
    return -1;
  const usize i = p->cursor - g.first_row;
  return i < g.list.size() ? static_cast<i32>(i) : -1;
}

bool marker_cursor(i16& start, i16& len) noexcept {
  const i32 i = selected_marker();
  if (i < 0)
    return false;
  const Columns c = columns();
  switch (g.part) {
    case kRemove:
      start = 0;
      len = 1;
      return true;
    case kShow:
      start = kColShow;
      len = 2;
      return true;
    case kEdit:
      start = static_cast<i16>(c.at[1]);
      len = static_cast<i16>(c.at[3] + c.coord[2] - c.at[1]);
      return true;
    default:
      start = kColName;
      len = static_cast<i16>(
          std::clamp(static_cast<i32>(g.list[static_cast<usize>(i)].name.size()), 1, c.name));
      return true;
  }
}

void show_part_hints() noexcept {
  auto* p = app::menu_system().page(list_page_id());
  if (!p)
    return;
  for (usize k = g.first_row; k < g.first_row + g.list.size() && k < p->items.size(); ++k)
    p->items[k].hint = kPartHints[static_cast<usize>(g.part)];
}

void sync_part() noexcept {
  const auto* p = app::menu_system().page(list_page_id());
  if (!p || p->cursor == g.last_cursor)
    return;
  const auto is_row = [](usize item) noexcept {
    return item >= g.first_row && item - g.first_row < g.list.size();
  };
  const bool from_marker = is_row(g.last_cursor);
  g.last_cursor = p->cursor;
  if (is_row(p->cursor) && !from_marker && g.part != 0) {
    g.part = 0;
    show_part_hints();
  }
}

void set_part(int dir) noexcept {
  sync_part();
  g.part = std::clamp(g.part + (dir < 0 ? -1 : 1), 0, kParts - 1);
  set_armed(-1);
  show_part_hints();
}

void open_edit(usize i) noexcept {
  if (i >= g.list.size())
    return;
  auto& ms = app::menu_system();
  auto* p = ms.page(edit_page_id());
  if (!p)
    return;
  g.editing = i;
  g.edit_shown = i;
  g.edit_title.assign(g.list[i].name.view());
  p->title = g.edit_title.view();
  p->cursor = 0;
  ms.goto_page(edit_page_id());
}

void press(usize i) noexcept {
  sync_part();
  if (i >= g.list.size())
    return;
  if (g.part != kRemove)
    set_armed(-1);
  switch (g.part) {
    case kRemove:
      if (armed() != static_cast<i32>(i)) {
        set_armed(static_cast<i32>(i));
        return;
      }
      set_armed(-1);
      render::post_noticef("deleted marker %s", g.list[i].name.c_str());
      remove_marker(i);
      break;
    case kShow:
      set_shown(i, g.list[i].hidden);
      render::post_noticef("marker %s %s", g.list[i].name.c_str(),
                           g.list[i].hidden ? "hidden" : "shown");
      break;
    case kEdit:
      open_edit(i);
      break;
    default:
      app::ui::open_text_input(
          "marker name", g.list[i].name.view(), kMarkerNameMax,
          app::core_settings().system_keyboard, [i]() noexcept {
            const auto txt = app::ui::osk().text();
            if (i >= g.list.size() || txt.empty())
              return;
            render::post_noticef("renamed marker %s to %s", g.list[i].name.c_str(),
                                 FixedString<64>(txt).c_str());
            rename_marker(i, txt);
          });
      break;
  }
}

std::optional<usize> active_hss_marker() noexcept {
  if (g.hss_marker < g.list.size() && !g.list[g.hss_marker].hidden)
    return g.hss_marker;
  for (usize i = 0; i < g.list.size(); ++i)
    if (!g.list[i].hidden)
      return i;
  return std::nullopt;
}

void format_hss_marker(StringSink& out) noexcept {
  const auto idx = active_hss_marker();
  out.cat("< ", idx ? g.list[*idx].name.view() : std::string_view{"-"}, " >");
}

void step_hss_marker(int dir) noexcept {
  const auto cur = active_hss_marker();
  if (!cur)
    return;
  const usize n = g.list.size();
  usize i = *cur;
  do {
    i = (i + (dir < 0 ? n - 1 : 1)) % n;
  } while (g.list[i].hidden);
  g.hss_marker = i;
}

void activate_hss_marker() noexcept {
  const auto idx = active_hss_marker();
  if (!idx) {
    render::post_notice("no active markers");
    return;
  }
  const Marker& m = g.list[*idx];
  const auto res = hsstore_feature().set_storage_at(m.pos);
  if (!res) {
    const std::string_view err = game::hookshot_error_str(res.error());
    platform::log_printf("markers: set hookshot storage at %s failed: %.*s", m.name.c_str(),
                         static_cast<int>(err.size()), err.data());
    render::post_noticef("hookshot storage failed: %.*s", static_cast<int>(err.size()), err.data());
    return;
  }
  render::post_noticef("hookshot storage set: %s", m.name.c_str());
  app::menu_system().set_open(false);
}

void rebuild_list_page() noexcept {
  g.built_version = g.version;
  const u16 pid = list_page_id();
  if (pid == app::MenuBuilder::kNoPage)
    return;
  auto& self = markers_feature();
  app::menu_system().rebuild_page(pid, [&self, pid](app::MenuBuilder& b) noexcept {
    b.heading("mark")
        .action("hookshot hook", [&self]() noexcept { (void)self.mark(MarkSource::Hook); })
        .hint("L: mark the hook out now, or where it got to on the last shot")
        .action("free camera", [&self]() noexcept { (void)self.mark(MarkSource::Freecam); })
        .hint("L: mark where the free camera is (debug > free camera)")
        .action("actor browser", [&self]() noexcept { (void)self.mark(MarkSource::Browser); })
        .hint("L: mark the actor the browser's beam is on, or the spot it looks at")
        .end_group()
        .setting_toggle("show markers", self.show_markers)
        .hint("draw the markers ticked below; off: none of them (each keeps its own tick)")
        .log_label("markers:")
        .setting_toggle("show beam", self.show_beams)
        .hint("a magenta beam up from each marker's ring, to find it from afar")
        .log_label("marker beams:")
        .indent(2)
        .heading("markers");
    if (!g.list.empty()) {
      b.dynamic_value("", [](StringSink& out) noexcept { format_line(-1, out); })
          .grid(true, kColName);
    }
    if (const auto* p = app::menu_system().page(pid))
      g.first_row = p->items.size();
    for (usize i = 0; i < g.list.size(); ++i) {
      b.dynamic_value(
           "", [i](StringSink& out) noexcept { format_line(static_cast<i32>(i), out); }, true,
           [i]() noexcept { press(i); }, [](int dir) noexcept { set_part(dir); })
          .activate_on_press()
          .cursor(marker_cursor)
          .grid(true, kColName)
          .gfx_icon(render::gfx_icon::kRemove)
          .hint(kPartHints[static_cast<usize>(g.part)]);
    }
    if (g.list.empty())
      b.label("none yet");
    b.end_group()
        .action("read the markers file again", []() noexcept { (void)reload_file(); })
        .hint("L: sd:/sloperinaGZ/markers.txt, after editing it by hand (its lines: shown, x, y, "
              "z, map, name)");
    if (hsstore_feature().set_storage_available()) {
      b.dynamic_value("set hookshot storage", format_hss_marker, true, activate_hss_marker,
                      step_hss_marker)
          .activate_on_press()
          .hint("L: store the hookshot at this marker's coordinates; d-left/right: pick marker (1.0.0)");
    }
    b.back("return");
  });
}

void move_axis(usize axis, int steps) noexcept {
  if (g.editing >= g.list.size())
    return;
  const f64 delta = static_cast<f64>(steps) * kStepVals[static_cast<usize>(g.step)];
  const f32 value = static_cast<f32>(static_cast<f64>(g.list[g.editing].pos[axis]) + delta);
  set_axis(g.editing, axis, value);
  platform::log_printf("markers: %s %c %+.2f to %.2f", g.list[g.editing].name.c_str(), "xyz"[axis],
                       delta, static_cast<double>(value));
}

void build_edit_page() noexcept {
  auto& ms = app::menu_system();
  const auto id = ms.create_page(g.edit_title.view());
  if (!id)
    return;
  g.edit_page_plus1 = static_cast<u16>(*id + 1u);
  app::MenuBuilder b(ms, *id);
  for (usize axis = 0; axis < 3; ++axis) {
    b.number(
         kAxisLabels[axis],
         [axis]() noexcept -> i32 {
           return g.editing < g.list.size() ? axis_steps(g.list[g.editing].pos, axis)
                                            : app::kNumUnknown;
         },
         [axis](i32 steps) noexcept {
           if (g.editing >= g.list.size())
             return;
           const i32 now = axis_steps(g.list[g.editing].pos, axis);
           if (now != app::kNumUnknown)
             move_axis(axis, steps - now);
         },
         std::numeric_limits<i32>::min() + 1)
        .number_format(kAxisText[axis])
        .hint(kAxisHints[axis])
        .log_label("");
  }
  b.choice("step (m)", g.step, kStepLabels)
      .hint("how far each press of x, y or z moves the marker")
      .action("go to",
              []() noexcept {
                if (goto_marker(g.editing))
                  app::menu_system().set_open(false);
              })
      .hint("L: take Link to the marker, in this map (as load position moves him)")
      .dynamic_value("",
                     [](StringSink& out) noexcept {
                       out.cat(app::tr("marked in"), " ");
                       const std::string_view map =
                           g.editing < g.list.size() ? map_text(g.list[g.editing])
                                                     : std::string_view{};
                       out.append(map.empty() ? std::string_view{"?"} : map);
                     })
      .footer_rows(1);
}

}  // namespace

constinit MarkersFeature g_markers{};

bool MarkersFeature::mark(MarkSource source) noexcept {
  if (g.list.full()) {
    render::post_notice("the markers are full: delete one first");
    return false;
  }
  std::optional<Vec3> pos;
  FixedString<48> name{};
  switch (source) {
    case MarkSource::Hook:
      pos = hsstore_feature().hook_pos();
      if (!pos)
        render::post_notice("no hookshot hook to mark: fire the hookshot first");
      break;
    case MarkSource::Freecam:
      if (placer_feature().mode == PlacerMode::Off)
        pos = freecam_feature().eye();
      if (!pos)
        render::post_notice("turn the free camera on first");
      break;
    case MarkSource::Browser: {
      game::ActorInfo a{};
      if (const uptr actor = placer_feature().selected(); actor && game::actor_read(actor, a)) {
        pos = a.pos;
        name.assign(a.name.view());
      } else {
        pos = placer_feature().spot();
      }
      if (!pos)
        render::post_notice("open the actor browser first (debug > actors)");
      break;
    }
  }
  if (!pos)
    return false;
  if (name.empty())
    name.cat(kSourceWords[static_cast<usize>(source)], ' ', static_cast<i64>(g.list.size() + 1));
  const auto map = game::current_map();
  if (!add_marker(*pos, map.view(), name.view()))
    return false;
  const Marker& m = g.list[g.list.size() - 1];
  platform::log_printf("markers: %s at %.2f %.2f %.2f in %s", m.name.c_str(),
                       static_cast<double>(m.pos.x), static_cast<double>(m.pos.y),
                       static_cast<double>(m.pos.z), map.empty() ? "?" : map.c_str());
  render::post_noticef("marked %s: %.2f %.2f %.2f", m.name.c_str(), static_cast<double>(m.pos.x),
                       static_cast<double>(m.pos.y), static_cast<double>(m.pos.z));
  return true;
}

void MarkersFeature::on_frame(bool /*menu_open*/) noexcept {
  auto& fs = platform::sd_fs();
  if (fs.is_mounted()) {
    if (!g.loaded) {
      g.loaded = true;
      if (load_file(fs))
        platform::log_printf("markers: read %u from %.*s", static_cast<unsigned>(g.list.size()),
                             static_cast<int>(kMarkersPath.size()), kMarkersPath.data());
    } else if (g.version != g.saved_version && ++g.frames_since_change >= kSaveGapFrames) {
      if (save_file(fs))
        platform::log_printf("markers: saved %u", static_cast<unsigned>(g.list.size()));
      else
        platform::log_printf("markers: couldn't write %.*s", static_cast<int>(kMarkersPath.size()),
                             kMarkersPath.data());
      g.saved_version = g.version;
    }
  }
  if (g.built_version != g.version)
    rebuild_list_page();
  if (app::menu_system().current_page() != list_page_id())
    set_armed(-1);
  else
    sync_part();
}

void MarkersFeature::on_overlay(render::Overlay3D& ov) noexcept {
  ov.set_source(render::OverlaySource::Markers);
  if (!show_markers)
    return;
  for (const Marker& m : g.list) {
    if (m.hidden)
      continue;
    ov.ring({m.pos.x, m.pos.y + kRingLift, m.pos.z}, kRingRadius, kRingSegs, kColour, false);
    if (show_beams)
      view::prism_beam(ov, m.pos, kBeamWidth, kBeamHeight, 3, kColour, false, 2.0f);
  }
}

void MarkersFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit("markers_shown", show_markers);
  v.visit("marker_beams", show_beams);
}

void MarkersFeature::on_menu(app::MenuBuilder& root) noexcept {
  g.step = 2;
  root.submenu("debug", [](app::MenuBuilder& d) {
    d.submenu("mark coordinates", [](app::MenuBuilder& m) {
       g.list_page_plus1 = static_cast<u16>(m.page_id() + 1u);
       rebuild_list_page();
     }).hint("magenta markers at the hookshot's hook, the free camera or the actor browser, kept on the SD card");
  });
  build_edit_page();
}

bool MarkersFeature::remote_markers(std::string_view args, StringSink& out) noexcept {
  if (args == "count") {
    out.cat(static_cast<i64>(g.list.size()));
    return true;
  }
  if (args == "clear") {
    g.list.clear();
    changed();
    out.cat("ok");
    return true;
  }
  if (args == "save" || args == "load") {
    const bool ok = args == "save" ? save_file(platform::sd_fs()) : load_file(platform::sd_fs());
    if (!ok)
      return app::reply_err(out, args == "save" ? "markers save failed" : "markers load failed");
    out.cat("ok");
    return true;
  }
  return app::reply_err(out, "markers <count|clear|save|load>");
}

}  // namespace gz::features
