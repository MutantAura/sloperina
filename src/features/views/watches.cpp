#include "features/views/watches.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>

#include "app/binds.hpp"
#include "app/remote/remote.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/osk.hpp"
#include "core/hash.hpp"
#include "core/math.hpp"
#include "core/string.hpp"
#include "features/debug/memview.hpp"
#include "features/link/lock.hpp"
#include "features/scene/timeofday.hpp"
#include "features/views/airwall.hpp"
#include "features/views/actors/drownview.hpp"
#include "features/views/actors/interactview.hpp"
#include "game/offsets.hpp"
#include "game/actors.hpp"
#include "game/env.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "game/phive.hpp"
#include "platform/input.hpp"
#include "platform/time.hpp"
#include "render/cpu_ui.hpp"

namespace gz::features {

namespace {

constinit WatchesStore g_watches_store{};

constexpr std::array<std::string_view, kBuiltinWatchCount> kBuiltinNames = {{
    "X",          "Y",          "Z",          "speed",      "y speed",
    "facing",     "health",     "rupees",     "magic",      "map",
    "age",        "frame",      "timer",      "lag",        "action",
    "on ground",  "airwall",    "js height",  "safety",     "safety flg",
    "time",       "door close", "drown",      "fade out",   "respawn",
    "drown st",   "respawn X",  "respawn Y",  "respawn Z",
}};

constexpr std::array<std::string_view, 3> kInputStyles = {{"row", "controller", "minimal"}};
constexpr std::array<std::string_view, 3> kInputSizes = {{"small", "medium", "large"}};
constexpr std::array<std::string_view, 5> kCornerLabels = {
    {"top-left", "top-right", "bottom-left", "bottom-right", "custom"}};
constexpr std::array<std::string_view, 3> kAttachLabels = {
    {"off", "above watches", "below watches"}};

// Display types: a float as a decimal, a rounded whole number or its bits; an angle in degrees,
// the game's 16-bit angle, the same signed, or radians; a count in decimal or hex; the timer as
// m:s or seconds; the time of day on a 24- or 12-hour clock, or the clock's seconds.
constexpr std::array<std::string_view, 3> kFloatTypes = {{"f32", "s32", "x32"}};
constexpr std::array<std::string_view, 4> kAngleTypes = {{"deg", "hex", "s16", "rad"}};
constexpr std::array<std::string_view, 2> kCountTypes = {{"dec", "hex"}};
constexpr std::array<std::string_view, 2> kTimerTypes = {{"m:s", "sec"}};
constexpr std::array<std::string_view, 3> kClockTypes = {{"24h", "12h", "sec"}};
constexpr std::array<std::string_view, 9> kMemoryTypes = {
    {"u8", "s8", "u16", "s16", "u32", "s32", "f32", "x32", "x64"}};
enum : u8 { kAsF32, kAsS32, kAsX32 };
enum : u8 { kAsDeg, kAsHex, kAsS16, kAsRad };
enum : u8 { kAs24h, kAs12h, kAsSec };

std::span<const std::string_view> builtin_types(BuiltinWatch id) noexcept {
  switch (id) {
    case BuiltinWatch::X:
    case BuiltinWatch::Y:
    case BuiltinWatch::Z:
    case BuiltinWatch::Speed:
    case BuiltinWatch::YSpeed:
    case BuiltinWatch::RespawnX:
    case BuiltinWatch::RespawnY:
    case BuiltinWatch::RespawnZ:
      return kFloatTypes;
    case BuiltinWatch::Facing:
      return kAngleTypes;
    case BuiltinWatch::Rupees:
    case BuiltinWatch::Magic:
    case BuiltinWatch::Frame:
    case BuiltinWatch::Lag:
      return kCountTypes;
    case BuiltinWatch::Timer:
      return kTimerTypes;
    case BuiltinWatch::TimeOfDay:
      return kClockTypes;
    default:
      return {};
  }
}

// Row columns: the remove cross, the shown box, the wrench, the lock, then label, type, value and
// the arrows that move the watch up and down the list.
constexpr i32 kColShow = 2;
constexpr i32 kColWrench = 5;
constexpr i32 kColLock = 7;
// Icon codes drawn by the grid renderer; the checkboxes span two cells.
constexpr char kRemoveIcon[] = {static_cast<char>(render::gfx_icon::kRemove), '\0'};
constexpr char kAddIcon[] = {static_cast<char>(render::gfx_icon::kAdd), '\0'};
constexpr char kWrenchIcon[] = {static_cast<char>(render::gfx_icon::kWrench), '\0'};
constexpr char kShownIcon[] = {static_cast<char>(render::gfx_icon::kCheckOn),
                               static_cast<char>(render::gfx_icon::kWideRest), '\0'};
constexpr char kHiddenIcon[] = {static_cast<char>(render::gfx_icon::kCheckOff),
                                static_cast<char>(render::gfx_icon::kWideRest), '\0'};
constexpr char kLockIcon[] = {static_cast<char>(render::gfx_icon::kLock), '\0'};
constexpr char kUnlockIcon[] = {static_cast<char>(render::gfx_icon::kUnlock), '\0'};
constexpr char kUpIcon[] = {static_cast<char>(render::gfx_icon::kUp), '\0'};
constexpr char kDownIcon[] = {static_cast<char>(render::gfx_icon::kDown), '\0'};
constexpr i32 kColLabel = 9;
constexpr i32 kLabelW = static_cast<i32>(kWatchLabelMax);
constexpr i32 kColType = kColLabel + kLabelW + 1;
constexpr i32 kTypeW = 5;  // inside "< ... >"
constexpr i32 kColValue = kColType + kTypeW + 3;
constexpr i32 kValueW = 12;
constexpr i32 kColUp = kColValue + kValueW + 1;
constexpr i32 kColDown = kColUp + 2;
constexpr i32 kRowLen = kColDown + 1;

// The add row while typing an address: the cancel cross, then the digits and the type.
constexpr i32 kCustomDigits = 10;
constexpr i32 kColCustomDigits = 3;

constexpr std::array<std::string_view, 8> kPartHints = {{
    "L: take it off the list   d-left/right: pick a button",
    "L: show or hide it on screen (it stays on the list)",
    "L: see its value in memory (debug > memory)",
    "L: lock its value (written back every frame) or unlock it",
    "L: rename it (empty: its own name again)",
    "L: the next display type",
    "L: move it up the list",
    "L: move it down the list",
}};
constexpr std::string_view kCustomHint = "d-left/right: digit   d-up/down: change   L: add   B: cancel";

BuiltinWatchEntry* builtin_entry(BuiltinWatch id) noexcept {
  const usize idx = std::to_underlying(id);
  return idx < kBuiltinWatchCount ? &g_watches_store.builtins[idx] : nullptr;
}

i32 find_builtin(BuiltinWatch id) noexcept {
  const auto& list = g_watches_store.list;
  for (usize i = 0; i < list.size(); ++i)
    if (!list[i].memory && list[i].id == id)
      return static_cast<i32>(i);
  return -1;
}

usize memory_count() noexcept {
  usize n = 0;
  for (const auto& s : g_watches_store.list)
    n += s.memory ? 1u : 0u;
  return n;
}

usize type_size(WatchType t) noexcept {
  switch (t) {
    case WatchType::U8:
    case WatchType::I8:
      return 1;
    case WatchType::U16:
    case WatchType::I16:
      return 2;
    case WatchType::Hex64:
      return 8;
    default:
      return 4;
  }
}

bool read_raw(platform::IMemory& mem, uptr addr, WatchType t, u64& out) noexcept {
  out = 0;
  switch (type_size(t)) {
    case 1:
      if (auto v = mem.read<u8>(addr)) return out = *v, true;
      return false;
    case 2:
      if (auto v = mem.read<u16>(addr)) return out = *v, true;
      return false;
    case 8:
      if (auto v = mem.read<u64>(addr)) return out = *v, true;
      return false;
    default:
      if (auto v = mem.read<u32>(addr)) return out = *v, true;
      return false;
  }
}

MemViewFormat view_of(WatchType t) noexcept {
  switch (t) {
    case WatchType::U8:
    case WatchType::I8:
      return MemViewFormat::Byte;
    case WatchType::U16:
    case WatchType::I16:
      return MemViewFormat::Halfword;
    case WatchType::F32:
      return MemViewFormat::Float;
    case WatchType::Hex64:
      return MemViewFormat::Pointer;
    default:
      return MemViewFormat::Word;
  }
}

void put_float(f32 v, u8 type, int decimals, StringSink& out) noexcept {
  if (type == kAsS32)
    out.cat(static_cast<i32>(v < 0.0f ? v - 0.5f : v + 0.5f));
  else if (type == kAsX32)
    out.cat("0x", Hex{std::bit_cast<u32>(v), 8, false});
  else
    out.cat(Fixed{v, decimals});
}

void put_count(i64 v, u8 type, StringSink& out) noexcept {
  if (type == 1)
    out.cat("0x", Hex{static_cast<u64>(v), 0, false});
  else
    out.cat(v);
}

// Writes `text` into `line` from column `at`, cut to `width`.
void put_col(std::span<char> line, i32 at, i32 width, std::string_view text) noexcept {
  for (i32 i = 0; i < width && static_cast<usize>(i) < text.size(); ++i) {
    const usize at_i = static_cast<usize>(at + i);
    if (at_i < line.size())
      line[at_i] = text[static_cast<usize>(i)];
  }
}

}  // namespace

constinit WatchesFeature g_watches{};
WatchesStore& WatchesFeature::store() noexcept { return g_watches_store; }

std::string_view WatchesFeature::builtin_default_name(BuiltinWatch id) noexcept {
  const usize idx = std::to_underlying(id);
  return idx < kBuiltinWatchCount ? kBuiltinNames[idx] : std::string_view{"?"};
}

void WatchesFeature::ensure_builtins_init() noexcept {
  if (builtins_ready_)
    return;
  for (usize i = 0; i < kBuiltinWatchCount; ++i) {
    store().builtins[i] = BuiltinWatchEntry{};
    store().builtins[i].id = static_cast<BuiltinWatch>(i);
  }
  // Default watches: X, Y, Z, Facing, Speed, JsHeight.
  store().list.clear();
  for (const auto id : {BuiltinWatch::X, BuiltinWatch::Y, BuiltinWatch::Z, BuiltinWatch::Facing,
                        BuiltinWatch::Speed, BuiltinWatch::JsHeight}) {
    WatchSlot s{};
    s.id = id;
    (void)store().list.push_back(s);
  }
  builtins_ready_ = true;
}

void WatchesFeature::on_init() noexcept { ensure_builtins_init(); }

bool WatchesFeature::builtin_enabled(BuiltinWatch id) const noexcept {
  return find_builtin(id) >= 0;
}

void WatchesFeature::set_builtin_enabled(BuiltinWatch id, bool on) noexcept {
  ensure_builtins_init();
  if (std::to_underlying(id) >= kBuiltinWatchCount)
    return;
  const i32 at = find_builtin(id);
  if (on && at < 0) {
    WatchSlot s{};
    s.id = id;
    (void)store().list.push_back(s);
  } else if (!on && at >= 0) {
    store().list.remove_at(static_cast<usize>(at));
  }
}

void WatchesFeature::set_builtin_label(BuiltinWatch id, std::string_view label) noexcept {
  ensure_builtins_init();
  if (auto* e = builtin_entry(id))
    e->custom_label.assign(label);
}

std::string_view WatchesFeature::builtin_label(BuiltinWatch id) const noexcept {
  const auto* e = builtin_entry(id);
  if (!e)
    return "?";
  return e->custom_label.empty() ? kBuiltinNames[std::to_underlying(id)] : e->custom_label.view();
}

void WatchesFeature::set_builtin_locked(BuiltinWatch id, bool on) noexcept {
  ensure_builtins_init();
  auto* e = builtin_entry(id);
  if (!e)
    return;
  e->locked = on;
  const bool drown = id == BuiltinWatch::Drown || id == BuiltinWatch::DrownState ||
                     id == BuiltinWatch::FadeOut || id == BuiltinWatch::Respawn;
  if (drown) {
    e->locked = drownview_feature().lock_set(on) && on;
  } else if (on && id == BuiltinWatch::TimeOfDay) {
    e->locked_u32 = timeofday_feature().get_seconds().value_or(0u);
  } else if (on && id == BuiltinWatch::DoorClose) {
    const auto addr = interactview_feature().door_close_address();
    const auto v = addr ? to_optional(game::active_env().mem->read<f32>(*addr)) : std::nullopt;
    if (v)
      e->locked_val = *v;
    else
      e->locked = false;
  } else if (on && id == BuiltinWatch::YSpeed) {
    e->locked_val = y_speed_;
  } else if (on && id == BuiltinWatch::JsHeight) {
    if (has_js_height_)
      e->locked_val = js_height_;
    else
      e->locked = false;
  } else if (on && id == BuiltinWatch::Facing) {
    e->locked_val = facing_deg_;
  }
}

bool WatchesFeature::builtin_locked(BuiltinWatch id) const noexcept {
  if (id == BuiltinWatch::Drown || id == BuiltinWatch::DrownState || id == BuiltinWatch::FadeOut ||
      id == BuiltinWatch::Respawn)
    return drownview_feature().is_locked();
  const auto* e = builtin_entry(id);
  return e && e->locked;
}

namespace {

// Address of the player component's JS height slot, or nullopt if any link in the chain is bad.
std::optional<uptr> js_height_addr(uptr link_actor, platform::IMemory& mem) noexcept {
  const uptr player = game::actor_component(mem, link_actor, game::off::kCompPlayer);
  if (!player)
    return std::nullopt;
  return player + game::off::kPlayerJsHeight;
}

}  // namespace

std::optional<f32> WatchesFeature::read_js_height(uptr link_actor,
                                                  platform::IMemory& mem) noexcept {
  const auto addr = js_height_addr(link_actor, mem);
  if (!addr)
    return std::nullopt;
  auto v = mem.read<f32>(*addr);
  if (!v || !(*v == *v))
    return std::nullopt;
  return *v;
}

bool WatchesFeature::reset_js_height(uptr link_actor, platform::IMemory& mem) noexcept {
  const auto addr = js_height_addr(link_actor, mem);
  return addr && mem.write<f32>(*addr, std::numeric_limits<f32>::max()).has_value();
}

void WatchesFeature::format_js_height(std::optional<f32> height, StringSink& out) noexcept {
  if (!height)
    out.cat("N/A");
  else if (*height == std::numeric_limits<f32>::max())
    out.cat("Max");
  else
    out.cat(Fixed{*height, 2});
}

bool WatchesFeature::add_watch(uptr addr, WatchType type, std::string_view label) noexcept {
  ensure_builtins_init();
  if (memory_count() >= kMemoryWatchMax || store().list.full())
    return false;
  WatchSlot s{};
  s.memory = true;
  s.mem.addr = addr;
  s.mem.type = type;
  s.mem.label.assign(label);
  return store().list.push_back(s);
}

void WatchesFeature::clear_watches() noexcept {
  (void)store().list.erase_if([](const WatchSlot& s) noexcept { return s.memory; });
}

usize WatchesFeature::watch_count() const noexcept { return memory_count(); }

MemoryWatch* WatchesFeature::watch_at(usize i) noexcept {
  for (auto& s : store().list) {
    if (!s.memory)
      continue;
    if (i == 0)
      return &s.mem;
    --i;
  }
  return nullptr;
}

void WatchesFeature::apply_locks(platform::IMemory& mem) noexcept {
  for (const auto& s : store().list) {
    if (!s.memory)
      continue;
    const auto& w = s.mem;
    if (!w.locked || w.addr == 0)
      continue;
    switch (w.type) {
      case WatchType::U8:
      case WatchType::I8:
        (void)mem.write<u8>(w.addr, static_cast<u8>(w.locked_raw));
        break;
      case WatchType::U16:
      case WatchType::I16:
        (void)mem.write<u16>(w.addr, static_cast<u16>(w.locked_raw));
        break;
      case WatchType::U32:
      case WatchType::I32:
      case WatchType::F32:
      case WatchType::Hex32:
        (void)mem.write<u32>(w.addr, static_cast<u32>(w.locked_raw));
        break;
      case WatchType::Hex64:
        (void)mem.write<u64>(w.addr, w.locked_raw);
        break;
    }
  }
}

FixedString<48> WatchesFeature::format_watch(const MemoryWatch& w,
                                             platform::IMemory& mem) noexcept {
  FixedString<48> out{};
  auto sink = out.sink();
  const usize before = sink.size();
  switch (w.type) {
    case WatchType::U8:
      if (auto v = mem.read<u8>(w.addr))
        sink.cat(*v);
      break;
    case WatchType::I8:
      if (auto v = mem.read<i8>(w.addr))
        sink.cat(*v);
      break;
    case WatchType::U16:
      if (auto v = mem.read<u16>(w.addr))
        sink.cat(*v);
      break;
    case WatchType::I16:
      if (auto v = mem.read<i16>(w.addr))
        sink.cat(*v);
      break;
    case WatchType::U32:
      if (auto v = mem.read<u32>(w.addr))
        sink.cat(*v);
      break;
    case WatchType::I32:
      if (auto v = mem.read<i32>(w.addr))
        sink.cat(*v);
      break;
    case WatchType::F32:
      if (auto v = mem.read<f32>(w.addr))
        sink.cat(Fixed{static_cast<f64>(*v), 3});
      break;
    case WatchType::Hex32:
      if (auto v = mem.read<u32>(w.addr)) {
        sink.cat("0x", Hex{*v, 8});
      }
      break;
    case WatchType::Hex64:
      if (auto v = mem.read<u64>(w.addr)) {
        sink.cat("0x", Hex{*v, 16});
      }
      break;
  }
  if (sink.size() == before)
    sink.cat("?");
  return out;
}

void WatchesFeature::on_frame(bool menu_open) noexcept {
  ensure_builtins_init();

  if (!menu_open) {
    auto& b = app::binds();
    if (b.triggered(app::Command::Watches)) {
      show_hud = !show_hud;
      render::post_notice(show_hud ? "watches shown" : "watches hidden");
    }
    if (b.triggered(app::Command::Timer)) {
      toggle_timer();
      render::post_notice("timer started/stopped");
    }
    if (b.triggered(app::Command::ResetTimer)) {
      reset_timer();
      render::post_notice("timer reset");
    }
    if (b.triggered(app::Command::ResetLag)) {
      reset_lag();
      render::post_notice("lag counter reset");
    }
    if (b.triggered(app::Command::ResetJs)) {
      const auto env = game::active_env();
      const uptr link = game::link_actor();
      const bool ok = env.valid() && link && reset_js_height(link, *env.mem);
      render::post_notice(ok ? "jump height reset to maximum" : "jump height unavailable or read-only");
    }
  }

  // Wall-clock cntpct timer + 60 Hz lag counter.
  const u64 now = platform::monotonic_ticks();
  const u64 freq = platform::tick_frequency();
  if (last_cntpct_ != 0 && now > last_cntpct_ && freq > 0) {
    const u64 dt = now - last_cntpct_;
    if (timer_running) {
      timer_ticks_ += dt;
      ++timer_frames_;
    }
    const u64 frame_ticks = freq / 60u;
    if (frame_ticks > 0 && dt > frame_ticks + frame_ticks / 2u) {
      const u32 missed = static_cast<u32>((dt - frame_ticks / 2u) / frame_ticks);
      if (missed > 1u && missed < 60u)
        lag_frames_ += (missed - 1u);
    }
  }
  last_cntpct_ = now;
  ++game_frame_;

  const auto env = game::active_env();
  if (env.valid())
    apply_locks(*env.mem);

  if (auto gd = game::active_gamedata(); gd.has_value()) {
    if (auto m = gd->get_str(game::field::kCurrentMap); m.has_value())
      map_name_ = *m;
    rupees_ = gd->get_int(game::field::kRupees).value_or(0);
    magic_ = gd->get_int(game::field::kMagic.hash).value_or(0);
    is_child_ = gd->get_bool(game::field::kIsChildhood).value_or(true);
  }

  const auto drawn = game::link_drawn_pos();
  has_pos_ = drawn.has_value();
  if (has_pos_)
    pos_ = *drawn;

  const uptr link = game::link_actor();
  if (link) {
    if (auto v = game::cct_velocity(link); v.has_value()) {
      h_speed_ = fast_sqrtf(v->x * v->x + v->z * v->z);
      y_speed_ = v->y;
    }
    if (env.valid()) {
      auto jsh = read_js_height(link, *env.mem);
      has_js_height_ = jsh.has_value();
      js_height_ = jsh.value_or(0.0f);
    }
  }
  if (auto f = game::link_facing(); f.has_value()) {
    facing_deg_ =
        std::atan2(static_cast<f32>(f->fx), static_cast<f32>(f->fz)) * kRadToDeg;
  }
  const auto hp = game::link_health();
  has_hp_ = hp.has_value();
  if (has_hp_) {
    hp_cur_ = hp->cur.read().value_or(0);
    hp_max_ = hp->max.read().value_or(0);
  }

  const auto& tod = store().builtins[std::to_underlying(BuiltinWatch::TimeOfDay)];
  if (tod.locked) {
    const auto now = timeofday_feature().get_seconds();
    if (now && *now != static_cast<f32>(tod.locked_u32))
      timeofday_feature().set_seconds(static_cast<f32>(tod.locked_u32));
  }
  const auto& door = store().builtins[std::to_underlying(BuiltinWatch::DoorClose)];
  if (door.locked)
    if (const auto addr = interactview_feature().door_close_address())
      (void)game::active_env().mem->write<f32>(*addr, static_cast<f32>(door.locked_val));
  const auto& ys = store().builtins[std::to_underlying(BuiltinWatch::YSpeed)];
  if (ys.locked && link)
    (void)game::cct_set_vertical_velocity(link, static_cast<f32>(ys.locked_val));
  const auto& js = store().builtins[std::to_underlying(BuiltinWatch::JsHeight)];
  if (js.locked && link && env.valid())
    if (const auto addr = js_height_addr(link, *env.mem))
      (void)env.mem->write<f32>(*addr, static_cast<f32>(js.locked_val));

  if (store().list.size() != built_rows_)
    rebuild_page();
}

void WatchesFeature::format_builtin_value(BuiltinWatch id, StringSink& out) const noexcept {
  const usize before = out.size();
  auto& drown = drownview_feature();
  Vec3 respawn{};
  const auto* entry = builtin_entry(id);
  const usize n_types = builtin_types(id).size();
  const u8 type = entry && n_types ? static_cast<u8>(entry->type % n_types) : 0;
  switch (id) {
    case BuiltinWatch::X:
      if (has_pos_)
        put_float(pos_.x, type, 2, out);
      break;
    case BuiltinWatch::Y:
      if (has_pos_)
        put_float(pos_.y, type, 2, out);
      break;
    case BuiltinWatch::Z:
      if (has_pos_)
        put_float(pos_.z, type, 2, out);
      break;
    case BuiltinWatch::Speed:
      put_float(h_speed_, type, 2, out);
      break;
    case BuiltinWatch::YSpeed:
      put_float(y_speed_, type, 2, out);
      break;
    case BuiltinWatch::Facing: {
      const f32 turn = facing_deg_ < 0.0f ? facing_deg_ + 360.0f : facing_deg_;
      const u16 bin = static_cast<u16>(static_cast<u32>(turn / 360.0f * 65536.0f) & 0xFFFFu);
      if (type == kAsHex)
        out.cat("0x", Hex{bin, 4, false});
      else if (type == kAsS16)
        out.cat(static_cast<i16>(bin));
      else if (type == kAsRad)
        out.cat(Fixed{facing_deg_ * (kPi / 180.0f), 3});
      else
        out.cat(Fixed{facing_deg_, 1});
      break;
    }
    case BuiltinWatch::Health:
      if (has_hp_) {
        out.cat(hp_cur_, '/', hp_max_);
      }
      break;
    case BuiltinWatch::Rupees:
      put_count(rupees_, type, out);
      break;
    case BuiltinWatch::Magic:
      put_count(magic_, type, out);
      break;
    case BuiltinWatch::Map:
      out.cat(map_name_.view());
      return;
    case BuiltinWatch::Age:
      out.cat(is_child_ ? "child" : "adult");
      return;
    case BuiltinWatch::Frame:
      put_count(game_frame_, type, out);
      break;
    case BuiltinWatch::Timer: {
      const u32 total_cs = (timer_frames_ * 100u) / 60u;
      if (type == 1)
        out.cat(total_cs / 100u, '.');
      else
        out.cat(total_cs / 6000u, ':', Pad{(total_cs / 100u) % 60u, 2, '0'}, '.');
      out.cat(Pad{total_cs % 100u, 2, '0'});
      break;
    }
    case BuiltinWatch::Lag:
      put_count(lag_frames_, type, out);
      break;
    case BuiltinWatch::Airwall:
      if (auto q = airwall_feature().query_link()) {
        out.cat(Fixed{q->penetration, 2});
        if (q->inside)
          out.cat(" IN");
      }
      break;
    case BuiltinWatch::JsHeight:
      if (has_js_height_)
        format_js_height(js_height_, out);
      break;
    case BuiltinWatch::TimeOfDay:
      if (auto sec = timeofday_feature().get_seconds()) {
        const u32 s_int = static_cast<u32>(*sec);
        const u32 h = (s_int / 3600u) % 24u;
        if (type == kAsSec) {
          out.cat(s_int);
        } else if (type == kAs12h) {
          out.cat(h % 12u == 0 ? 12u : h % 12u, ':', Pad{(s_int / 60u) % 60u, 2, '0'});
          out.cat(h < 12u ? " AM" : " PM");
        } else {
          out.cat(Pad{h, 2, '0'}, ':', Pad{(s_int / 60u) % 60u, 2, '0'});
        }
      }
      break;
    case BuiltinWatch::DoorClose:
      interactview_feature().door_text(out);
      break;
    case BuiltinWatch::Drown:
      drown.text(kDwDrown, out);
      break;
    case BuiltinWatch::FadeOut:
      drown.text(kDwFade, out);
      break;
    case BuiltinWatch::Respawn:
      drown.text(kDwRespawn, out);
      break;
    case BuiltinWatch::DrownState:
      drown.text(kDwState, out);
      break;
    case BuiltinWatch::RespawnX:
      if (drown.respawn_point(respawn))
        put_float(respawn.x, type, 3, out);
      break;
    case BuiltinWatch::RespawnY:
      if (drown.respawn_point(respawn))
        put_float(respawn.y, type, 3, out);
      break;
    case BuiltinWatch::RespawnZ:
      if (drown.respawn_point(respawn))
        put_float(respawn.z, type, 3, out);
      break;
    default:
      break;
  }
  if (out.size() == before)
    out.cat("--");
}

void WatchesFeature::on_ui_frame(render::CpuUiFrame& ui) noexcept {
  ensure_builtins_init();

  if (show_hud) {
    auto& wf = ui.watches;
    wf.count = 0;
    wf.corner = watches_corner;
    wf.x = watches_x;
    wf.y = watches_y;
    for (const auto& slot : store().list) {
      if (wf.count >= wf.rows.size())
        break;
      if (slot.hidden)
        continue;
      auto& row = wf.rows[wf.count++];
      std::array<char, 40> buf{};
      StringSink ls(buf);
      slot_label(slot, ls);
      copy_to_array(row.label, ls.view());
      StringSink vs(buf);
      slot_value(slot, vs);
      copy_to_array(row.value, vs.view());
      row.locked = slot_locked(slot);
      row.rgb = row.locked ? 0xFFE090u : 0xECE8DEu;
    }
    wf.visible = wf.count > 0;
  }

  if (input_display_show) {
    auto& idf = ui.input_display;
    idf.visible = true;
    idf.show_background = input_display_bg;
    idf.show_lstick = input_display_lstick;
    idf.show_rstick = input_display_rstick;
    idf.show_buttons = input_display_buttons;
    idf.style = input_display_style;
    idf.size = input_display_size;
    switch (input_display_attach) {
      case WatchAttach::AboveWatches:
        idf.attach = render::InputDisplayAttach::AboveWatches;
        break;
      case WatchAttach::BelowWatches:
        idf.attach = render::InputDisplayAttach::BelowWatches;
        break;
      default:
        idf.attach = render::InputDisplayAttach::Free;
        break;
    }
    idf.corner = input_display_corner;
    idf.x = input_display_x;
    idf.y = input_display_y;
    const auto& inp = platform::npad_input();
    const auto st = inp.sticks();
    idf.buttons = inp.held();
    idf.lx = st.lx;
    idf.ly = st.ly;
    idf.rx = st.rx;
    idf.ry = st.ry;
    idf.controller = static_cast<u8>(inp.controller());
  }
}

namespace {

// Moves a panel's custom position with the d-pad (L: faster) until the edit is closed.
void start_move_edit(i32& x, i32& y) noexcept {
  app::menu_system().start_edit(
      [px = &x, py = &y](u32 held, u32 /*pressed*/, u32 /*fired*/) noexcept {
        const i32 step = (held & app::btn::L) ? 16 : 4;
        if (held & app::btn::DLeft)
          *px -= step;
        if (held & app::btn::DRight)
          *px += step;
        if (held & app::btn::DUp)
          *py -= step;
        if (held & app::btn::DDown)
          *py += step;
        *px = *px < 0 ? 0 : *px;
        *py = *py < 0 ? 0 : *py;
        app::core_settings().dirty = true;
        return true;
      },
      "d-pad: move   L: faster   {bind_return}: done", true);
}

}  // namespace

// --- the watch list ---------------------------------------------------------------------------

void WatchesFeature::slot_label(const WatchSlot& s, StringSink& out) const noexcept {
  if (!s.memory)
    out.cat(builtin_label(s.id));
  else if (!s.mem.label.empty())
    out.cat(s.mem.label.view());
  else
    out.cat(Hex{s.mem.addr, static_cast<usize>(kCustomDigits), false});
}

void WatchesFeature::slot_value(const WatchSlot& s, StringSink& out) const noexcept {
  if (!s.memory) {
    format_builtin_value(s.id, out);
    return;
  }
  const auto env = game::active_env();
  if (env.valid())
    out.cat(format_watch(s.mem, *env.mem).view());
  else
    out.cat("?");
}

std::span<const std::string_view> WatchesFeature::slot_types(const WatchSlot& s,
                                                             usize& current) noexcept {
  if (s.memory) {
    current = std::to_underlying(s.mem.type) % kMemoryTypes.size();
    return kMemoryTypes;
  }
  const auto types = builtin_types(s.id);
  const auto* e = builtin_entry(s.id);
  current = types.empty() || !e ? 0 : e->type % types.size();
  return types;
}

bool WatchesFeature::slot_has_address(const WatchSlot& s) noexcept {
  if (s.memory)
    return true;
  switch (s.id) {
    case BuiltinWatch::JsHeight:
    case BuiltinWatch::TimeOfDay:
    case BuiltinWatch::DoorClose:
    case BuiltinWatch::Drown:
    case BuiltinWatch::FadeOut:
    case BuiltinWatch::Respawn:
    case BuiltinWatch::DrownState:
      return true;
    default:
      return false;
  }
}

bool WatchesFeature::slot_address(const WatchSlot& s, uptr& addr, WatchType& type) const noexcept {
  addr = 0;
  type = WatchType::F32;
  if (s.memory) {
    addr = s.mem.addr;
    type = s.mem.type;
    return addr != 0;
  }
  switch (s.id) {
    case BuiltinWatch::JsHeight: {
      const auto env = game::active_env();
      const uptr link = game::link_actor();
      if (env.valid() && link)
        addr = js_height_addr(link, *env.mem).value_or(0);
      break;
    }
    case BuiltinWatch::TimeOfDay:
      addr = timeofday_feature().time_address();
      type = WatchType::Hex32;
      break;
    case BuiltinWatch::DoorClose:
      addr = interactview_feature().door_close_address().value_or(0);
      break;
    case BuiltinWatch::Drown:
    case BuiltinWatch::FadeOut:
    case BuiltinWatch::Respawn:
    case BuiltinWatch::DrownState: {
      bool is_f32 = false;
      if (drownview_feature().address(addr, is_f32))
        type = is_f32 ? WatchType::F32 : WatchType::Hex64;
      else
        addr = 0;
      break;
    }
    default:
      break;
  }
  return addr != 0;
}

bool WatchesFeature::slot_can_lock(const WatchSlot& s) noexcept {
  if (s.memory)
    return true;
  switch (s.id) {
    case BuiltinWatch::X:
    case BuiltinWatch::Y:
    case BuiltinWatch::Z:
    case BuiltinWatch::YSpeed:
    case BuiltinWatch::JsHeight:
    case BuiltinWatch::TimeOfDay:
    case BuiltinWatch::DoorClose:
    case BuiltinWatch::Drown:
    case BuiltinWatch::FadeOut:
    case BuiltinWatch::Respawn:
    case BuiltinWatch::DrownState:
      return true;
    default:
      return false;
  }
}

bool WatchesFeature::slot_locked(const WatchSlot& s) const noexcept {
  if (s.memory)
    return s.mem.locked;
  const auto& lock = lock_feature();
  switch (s.id) {
    case BuiltinWatch::X:
      return lock.lock_x;
    case BuiltinWatch::Y:
      return lock.lock_y;
    case BuiltinWatch::Z:
      return lock.lock_z;
    default:
      return builtin_locked(s.id);
  }
}

usize WatchesFeature::row_parts(const WatchSlot& s, std::span<Part, kParts> out) const noexcept {
  usize n = 0;
  usize current = 0;
  out[n++] = Part::Remove;
  out[n++] = Part::Show;
  if (slot_has_address(s))
    out[n++] = Part::Wrench;
  if (slot_can_lock(s))
    out[n++] = Part::Lock;
  out[n++] = Part::Label;
  if (!slot_types(s, current).empty())
    out[n++] = Part::Type;
  out[n++] = Part::Up;
  out[n++] = Part::Down;
  return n;
}

WatchesFeature::Part WatchesFeature::row_part(usize i) const noexcept {
  if (i >= store().list.size())
    return Part::Remove;
  std::array<Part, kParts> parts{};
  const usize n = row_parts(store().list[i], parts);
  return parts[part_ < n ? part_ : n - 1];
}

void WatchesFeature::format_row(usize i, StringSink& out) const noexcept {
  if (i >= store().list.size()) {
    out.cat("-");
    return;
  }
  const WatchSlot& s = store().list[i];
  std::array<char, kRowLen> buf{};
  std::span<char> line(buf);
  for (char& ch : line)
    ch = ' ';
  put_col(line, 0, 1, kRemoveIcon);
  put_col(line, kColShow, 2, s.hidden ? kHiddenIcon : kShownIcon);
  if (slot_has_address(s))
    put_col(line, kColWrench, 1, kWrenchIcon);
  if (slot_can_lock(s))
    put_col(line, kColLock, 1, slot_locked(s) ? kLockIcon : kUnlockIcon);
  std::array<char, 40> text{};
  StringSink ts(text);
  slot_label(s, ts);
  put_col(line, kColLabel, kLabelW, ts.view());
  usize current = 0;
  if (const auto types = slot_types(s, current); !types.empty()) {
    const std::string_view t = types[current];
    const i32 tlen = std::min(static_cast<i32>(t.size()), kTypeW);
    const i32 lpad = (kTypeW - tlen) / 2;
    put_col(line, kColType, 1, "<");
    put_col(line, kColType + 1 + lpad, tlen, t);
    put_col(line, kColType + kTypeW + 1, 1, ">");
  }
  StringSink vs(text);
  slot_value(s, vs);
  put_col(line, kColValue, kValueW, vs.view());
  put_col(line, kColUp, 1, kUpIcon);
  put_col(line, kColDown, 1, kDownIcon);
  out.append({buf.data(), buf.size()});
}

i32 WatchesFeature::selected_row() const noexcept {
  const auto* p = app::menu_system().page(page_id_);
  if (!p || p->cursor < first_row_)
    return -1;
  const usize i = p->cursor - first_row_;
  return i < store().list.size() ? static_cast<i32>(i) : -1;
}

bool WatchesFeature::row_cursor(i16& start, i16& len) const noexcept {
  const i32 i = selected_row();
  if (i < 0)
    return false;
  len = 1;
  switch (row_part(static_cast<usize>(i))) {
    case Part::Remove:
      start = 0;
      return true;
    case Part::Show:
      start = kColShow;
      len = 2;
      return true;
    case Part::Wrench:
      start = kColWrench;
      return true;
    case Part::Lock:
      start = kColLock;
      return true;
    case Part::Label: {
      std::array<char, 40> text{};
      StringSink ts(text);
      slot_label(store().list[static_cast<usize>(i)], ts);
      start = kColLabel;
      len = static_cast<i16>(std::clamp(static_cast<i32>(ts.size()), 1, kLabelW));
      return true;
    }
    case Part::Type:
      start = kColType;
      len = kTypeW + 2;
      return true;
    case Part::Up:
      start = kColUp;
      return true;
    default:
      start = kColDown;
      return true;
  }
}

void WatchesFeature::refresh_hints() noexcept {
  auto* p = app::menu_system().page(page_id_);
  if (!p)
    return;
  for (usize i = 0; i < store().list.size() && first_row_ + i < p->items.size(); ++i)
    p->items[first_row_ + i].hint = kPartHints[std::to_underlying(row_part(i))];
}

void WatchesFeature::set_part(int dir) noexcept {
  const i32 i = selected_row();
  if (i < 0)
    return;
  std::array<Part, kParts> parts{};
  const i32 n = static_cast<i32>(row_parts(store().list[static_cast<usize>(i)], parts));
  const i32 cur = std::min(static_cast<i32>(part_), n - 1);
  part_ = static_cast<u8>(std::clamp(cur + (dir < 0 ? -1 : 1), 0, n - 1));
  refresh_hints();
}

void WatchesFeature::remove_row(usize i) noexcept {
  auto& list = store().list;
  if (i >= list.size())
    return;
  const WatchSlot& s = list[i];
  if (!s.memory && s.id != BuiltinWatch::X && s.id != BuiltinWatch::Y && s.id != BuiltinWatch::Z &&
      builtin_locked(s.id))
    set_builtin_locked(s.id, false);
  list.remove_at(i);
}

void WatchesFeature::move_row(usize i, int dir) noexcept {
  auto& list = store().list;
  const i32 to = static_cast<i32>(i) + dir;
  if (i >= list.size() || to < 0 || to >= static_cast<i32>(list.size()))
    return;
  std::swap(list[i], list[static_cast<usize>(to)]);
  if (auto* p = app::menu_system().page(page_id_))
    p->cursor = first_row_ + static_cast<usize>(to);
  refresh_hints();
}

bool WatchesFeature::toggle_lock(usize i) noexcept {
  WatchSlot& s = store().list[i];
  if (!slot_can_lock(s))
    return false;
  if (s.memory) {
    if (s.mem.locked) {
      s.mem.locked = false;
      return true;
    }
    const auto env = game::active_env();
    if (!env.valid() || !read_raw(*env.mem, s.mem.addr, s.mem.type, s.mem.locked_raw))
      return false;
    s.mem.locked = true;
    return true;
  }
  auto& lock = lock_feature();
  bool* axis = s.id == BuiltinWatch::X   ? &lock.lock_x
               : s.id == BuiltinWatch::Y ? &lock.lock_y
               : s.id == BuiltinWatch::Z ? &lock.lock_z
                                         : nullptr;
  if (axis) {
    if (!*axis && !lock.available())
      return false;
    *axis = !*axis;
    app::core_settings().dirty = true;
    return true;
  }
  const bool want = !builtin_locked(s.id);
  set_builtin_locked(s.id, want);
  return builtin_locked(s.id) == want;
}

void WatchesFeature::next_type(usize i) noexcept {
  WatchSlot& s = store().list[i];
  if (s.memory) {
    s.mem.type = static_cast<WatchType>((std::to_underlying(s.mem.type) + 1u) % kMemoryTypes.size());
    if (s.mem.locked) {
      const auto env = game::active_env();
      s.mem.locked = env.valid() && read_raw(*env.mem, s.mem.addr, s.mem.type, s.mem.locked_raw);
    }
    return;
  }
  const usize n = builtin_types(s.id).size();
  if (auto* e = builtin_entry(s.id); e && n) {
    e->type = static_cast<u8>((e->type + 1u) % n);
    app::core_settings().dirty = true;
  }
}

void WatchesFeature::press(usize i) noexcept {
  auto& list = store().list;
  if (i >= list.size())
    return;
  std::array<char, 40> text{};
  StringSink ls(text);
  slot_label(list[i], ls);
  const Part part = row_part(i);
  switch (part) {
    case Part::Remove:
      render::post_noticef("removed watch %s", ls.c_str());
      remove_row(i);
      app::core_settings().dirty = true;
      rebuild_page();
      break;
    case Part::Show:
      list[i].hidden = !list[i].hidden;
      app::core_settings().dirty = true;
      render::post_noticef("%s %s", ls.c_str(), list[i].hidden ? "hidden" : "shown");
      break;
    case Part::Wrench: {
      uptr addr = 0;
      WatchType type = WatchType::F32;
      if (slot_address(list[i], addr, type))
        memview_feature().open_at(addr, view_of(type));
      else
        render::post_noticef("%s: not in memory right now", ls.c_str());
      break;
    }
    case Part::Lock:
      if (toggle_lock(i))
        render::post_noticef("%s %s", ls.c_str(), slot_locked(list[i]) ? "locked" : "unlocked");
      else
        render::post_noticef("%s: can't lock right now", ls.c_str());
      break;
    case Part::Label: {
      const WatchSlot& s = list[i];
      const std::string_view initial = s.memory ? s.mem.label.view() : builtin_label(s.id);
      app::ui::open_text_input(
          "watch label", initial, kWatchLabelMax, app::core_settings().system_keyboard,
          [this, i]() noexcept {
            auto& l = store().list;
            if (i >= l.size())
              return;
            const auto txt = app::ui::osk().text();
            if (l[i].memory)
              l[i].mem.label.assign(txt);
            else
              set_builtin_label(l[i].id, txt);
            app::core_settings().dirty = true;
          });
      break;
    }
    case Part::Type: {
      next_type(i);
      usize current = 0;
      const auto types = slot_types(list[i], current);
      if (!types.empty())
        render::post_noticef("%s: %.*s", ls.c_str(), static_cast<int>(types[current].size()),
                             types[current].data());
      break;
    }
    case Part::Up:
    case Part::Down:
      move_row(i, part == Part::Up ? -1 : 1);
      app::core_settings().dirty = true;
      break;
    default:
      break;
  }
}

// --- adding a memory watch ----------------------------------------------------------------------

void WatchesFeature::format_custom(StringSink& out) const noexcept {
  if (!custom_editing_ || !app::menu_system().editing()) {
    out.cat(kAddIcon, " memory watch");
    return;
  }
  out.cat(kRemoveIcon, "  ", Hex{custom_addr_, static_cast<usize>(kCustomDigits), false}, "  ");
  out.cat(kMemoryTypes[std::to_underlying(custom_type_) % kMemoryTypes.size()]);
}

bool WatchesFeature::custom_cursor(i16& start, i16& len) const noexcept {
  if (!custom_editing_ || !app::menu_system().editing())
    return false;
  start = static_cast<i16>(custom_digit_ < 0 ? 0 : kColCustomDigits + custom_digit_);
  len = 1;
  return true;
}

void WatchesFeature::start_custom_edit() noexcept {
  custom_addr_ = game::active_env().main_base;
  custom_type_ = WatchType::Hex32;
  for (usize i = store().list.size(); i-- > 0;) {
    if (store().list[i].memory) {
      custom_addr_ = store().list[i].mem.addr;
      custom_type_ = store().list[i].mem.type;
      break;
    }
  }
  custom_digit_ = kCustomDigits - 1;
  custom_editing_ = true;
  app::menu_system().start_edit(
      [this](u32, u32 pressed, u32 fired) noexcept { return custom_edit(pressed, fired); },
      kCustomHint);
}

bool WatchesFeature::custom_edit(u32 pressed, u32 fired) noexcept {
  namespace btn = app::btn;
  if (fired & btn::DLeft) {
    custom_digit_ = custom_digit_ > -1 ? custom_digit_ - 1 : -1;
  } else if (fired & btn::DRight) {
    custom_digit_ = custom_digit_ < kCustomDigits - 1 ? custom_digit_ + 1 : kCustomDigits - 1;
  } else if (custom_digit_ >= 0 && (fired & (btn::DUp | btn::DDown))) {
    const i32 shift = (kCustomDigits - 1 - custom_digit_) * 4;
    const uptr dir = (fired & btn::DUp) ? 1u : 15u;
    const uptr digit = ((custom_addr_ >> shift) + dir) & 0xFu;
    custom_addr_ = (custom_addr_ & ~(uptr{0xFu} << shift)) | (digit << shift);
  } else if (pressed & btn::L) {
    custom_editing_ = false;
    if (custom_digit_ < 0) {
      render::post_notice("memory watch cancelled");
      return false;
    }
    for (const auto& s : store().list) {
      if (s.memory && s.mem.addr == custom_addr_) {
        render::post_notice("that address is already watched");
        return false;
      }
    }
    if (!add_watch(custom_addr_, custom_type_, "")) {
      render::post_notice("no room for another watch");
      return false;
    }
    render::post_noticef("added watch %0*llx", kCustomDigits,
                         static_cast<unsigned long long>(custom_addr_));
    rebuild_page();
    return false;
  }
  return true;
}

// --- the menu -----------------------------------------------------------------------------------

void WatchesFeature::fill_page(app::MenuBuilder& b) noexcept {
  b.setting_toggle("show on screen", show_hud)
      .hint("display the watches box on screen")
      .setting_toggle("show while exploring", app::core_settings().watches_while_exploring)
      .hint("keep watches visible in free camera / placer")
      .heading("watches box")
      .setting_choice("position", watches_corner, kCornerLabels)
      .action("move watches position",
              [this]() noexcept {
                watches_corner = render::PanelCorner::Custom;
                start_move_edit(watches_x, watches_y);
              })
      .hint("move the watches box with the d-pad")
      .heading("watches");
  if (const auto* p = app::menu_system().page(page_id_))
    first_row_ = p->items.size();
  for (usize i = 0; i < store().list.size(); ++i) {
    b.dynamic_value(
         "", [this, i](StringSink& out) noexcept { format_row(i, out); }, true,
         [this, i]() noexcept { press(i); }, [this](int dir) noexcept { set_part(dir); })
        .activate_on_press()
        .cursor([](i16& start, i16& len) noexcept {
          return watches_feature().row_cursor(start, len);
        })
        .grid(true, static_cast<u8>(kColLabel))
        .hint(kPartHints[std::to_underlying(row_part(i))]);
  }
  if (store().list.empty())
    b.label("none: add one below");
  if (known_page_id_ != app::MenuBuilder::kNoPage)
    b.submenu_link("known watches", known_page_id_)
        .gfx_icon(render::gfx_icon::kFolder)
        .hint("the built-in watches: L on one adds it to the list");
  if (const auto* p = app::menu_system().page(page_id_))
    add_row_ = p->items.size();
  b.dynamic_value("", [this](StringSink& out) noexcept { format_custom(out); }, true,
                  [this]() noexcept { start_custom_edit(); })
      .activate_on_press()
      .cursor([](i16& start, i16& len) noexcept {
        return watches_feature().custom_cursor(start, len);
      })
      .grid()
      .hint("L: a memory watch at an address you type");
  b.heading("timer")
      .action("start/stop timer", [this]() noexcept { toggle_timer(); })
      .hint("{bind_timer}: start or stop the timer")
      .action("reset timer", [this]() noexcept { reset_timer(); })
      .hint("{bind_reset_timer}: reset the timer to zero")
      .action("reset lag counter", [this]() noexcept { reset_lag(); })
      .hint("{bind_reset_lag}: reset the lag counter")
      .end_group()
      .back("return");
}

void WatchesFeature::rebuild_page() noexcept {
  built_rows_ = store().list.size();
  auto& ms = app::menu_system();
  auto* p = ms.page(page_id_);
  if (!p)
    return;
  const bool on_add = p->cursor == add_row_ && add_row_ != 0;
  ms.rebuild_page(page_id_, [this](app::MenuBuilder& b) noexcept { fill_page(b); });
  if (on_add)
    p->cursor = add_row_;
}

void WatchesFeature::on_menu(app::MenuBuilder& root) noexcept {
  ensure_builtins_init();
  root.submenu("watches", [this](app::MenuBuilder& m) {
    page_id_ = m.page_id();
    auto& ms = app::menu_system();
    known_page_id_ = ms.create_page("known watches").value_or(app::MenuBuilder::kNoPage);
    ms.rebuild_page(known_page_id_, [this](app::MenuBuilder& k) noexcept {
      for (usize i = 0; i < kBuiltinWatchCount; ++i)
        k.dynamic_value(
             kBuiltinNames[i],
             [this, i](StringSink& out) noexcept {
               if (builtin_enabled(static_cast<BuiltinWatch>(i)))
                 out.cat("(in the list)");
             },
             true,
             [this, i]() noexcept {
               const auto id = static_cast<BuiltinWatch>(i);
               if (builtin_enabled(id)) {
                 render::post_notice("that watch is already in the list");
                 return;
               }
               set_builtin_enabled(id, true);
               app::core_settings().dirty = true;
               app::menu_system().go_back();
             })
            .hint("L: add this watch to the list");
      k.back("return");
    });
    rebuild_page();
  });

  root.submenu("settings", [this](app::MenuBuilder& settings) {
    settings.submenu("input display", [this](app::MenuBuilder& sub) {
      sub.heading("display options")
          .setting_toggle("show", input_display_show)
          .hint("the sticks and the buttons held (hidden while the menu is open)")
          .setting_toggle("background", input_display_bg)
          .indent(2)
          .hint("behind the whole input display, as the watches have")
          .setting_toggle("left stick", input_display_lstick)
          .indent(2)
          .setting_toggle("right stick", input_display_rstick)
          .indent(2)
          .setting_toggle("buttons", input_display_buttons)
          .indent(2)
          .setting_choice("style", input_display_style, kInputStyles)
          .indent(2)
          .hint("row: gz's line   controller: a Pro Controller   minimal: its outlines in one short line")
          .setting_choice("size", input_display_size, kInputSizes)
          .indent(2)
          .hint("small, medium, large: half, three quarters or all of the menu's text size")
          .setting_choice("attach to watches", input_display_attach, kAttachLabels)
          .indent(2)
          .hint("join it to the watches box, just above or below it at the same width: the two go "
                "where the watches go (while the watches show)")
          .setting_choice("position", input_display_corner, kCornerLabels)
          .indent(2)
          .hint("where it goes on its own (not attached, or with the watches hidden)")
          .action("move input display position",
                  [this]() noexcept {
                    input_display_attach = WatchAttach::Off;
                    input_display_corner = render::PanelCorner::Custom;
                    start_move_edit(input_display_x, input_display_y);
                  })
          .indent(2)
          .hint("L: move the input display around the screen")
          .end_group();
    });
  });
}

void WatchesFeature::on_settings(app::SettingsVisitor& v) noexcept {
  ensure_builtins_init();
  v.visit("watches_shown", show_hud);
  v.visit("watches_corner", watches_corner);
  v.visit("watches_x", watches_x);
  v.visit("watches_y", watches_y);
  v.visit("input_display_show", input_display_show);
  v.visit("input_display_bg", input_display_bg);
  v.visit("input_display_lstick", input_display_lstick);
  v.visit("input_display_rstick", input_display_rstick);
  v.visit("input_display_buttons", input_display_buttons);
  v.visit("input_display_style", input_display_style);
  v.visit("input_display_size", input_display_size);
  v.visit("input_display_attach", input_display_attach);
  v.visit("input_display_corner", input_display_corner);
  v.visit("input_display_x", input_display_x);
  v.visit("input_display_y", input_display_y);
  // watch_list: a bit per built-in watch listed. watch_order: the built-ins in list order, a
  // letter each ('a' + id, upper case when hidden). watch_types: a digit per built-in, its type.
  // The watches that follow one actor (kActorWatches) are left out: they are never read back.
  u32 mask = 0;
  for (const auto& s : store().list)
    if (!s.memory && !actor_watch(s.id))
      mask |= 1u << std::to_underlying(s.id);
  const u32 mask_before = mask;
  v.visit("watch_list", mask);
  if (mask != mask_before)
    for (usize i = 0; i < kBuiltinWatchCount; ++i)
      if (!actor_watch(static_cast<BuiltinWatch>(i)))
        set_builtin_enabled(static_cast<BuiltinWatch>(i), (mask & (1u << i)) != 0);

  FixedString<64> order{};
  for (const auto& s : store().list)
    if (!s.memory && !actor_watch(s.id))
      order.push_back(static_cast<char>((s.hidden ? 'A' : 'a') + std::to_underlying(s.id)));
  const FixedString<64> order_before = order;
  v.visit_string("watch_order", order);
  if (order.view() != order_before.view()) {
    FixedVec<WatchSlot, kWatchListMax> list{};
    for (const char c : order.view()) {
      const bool hidden = c >= 'A' && c < 'A' + static_cast<char>(kBuiltinWatchCount);
      const i32 id = c - (hidden ? 'A' : 'a');
      if (id < 0 || id >= static_cast<i32>(kBuiltinWatchCount) || actor_watch(static_cast<BuiltinWatch>(id)))
        continue;
      bool dup = false;
      for (const auto& s : list)
        dup = dup || s.id == static_cast<BuiltinWatch>(id);
      if (dup)
        continue;
      WatchSlot s{};
      s.id = static_cast<BuiltinWatch>(id);
      s.hidden = hidden;
      (void)list.push_back(s);
    }
    for (const auto& s : store().list)
      if (s.memory || actor_watch(s.id))
        (void)list.push_back(s);
    store().list = list;
  }

  FixedString<64> types{};
  for (usize i = 0; i < kBuiltinWatchCount; ++i)
    types.push_back(static_cast<char>('0' + store().builtins[i].type % 10u));
  v.visit_string("watch_types", types);
  for (usize i = 0; i < kBuiltinWatchCount && i < types.size(); ++i) {
    const usize n = builtin_types(static_cast<BuiltinWatch>(i)).size();
    const char c = types.view()[i];
    store().builtins[i].type = static_cast<u8>(n && c >= '0' && c <= '9' ? (c - '0') % n : 0);
  }
}

bool WatchesFeature::remote_watch(std::string_view /*args*/, StringSink& out) noexcept {
  out.cat("map=", map_name_.view());
  if (has_pos_) {
    out.cat(" pos=(", Fixed{static_cast<f64>(pos_.x), 2}, ',');
    out.cat(Fixed{static_cast<f64>(pos_.y), 2}, ',', Fixed{static_cast<f64>(pos_.z), 2}, ')');
  }
  if (has_hp_) {
    out.cat(" hp=", hp_cur_, '/', hp_max_);
  }
  return true;
}

bool WatchesFeature::remote_watches(std::string_view args, StringSink& out) noexcept {
  (void)app::remote_toggle_flag("watches", args, show_hud, out);
  return true;
}

bool WatchesFeature::remote_timer(std::string_view args, StringSink& out) noexcept {
  if (args == "start")
    timer_running = true;
  else if (args == "stop")
    timer_running = false;
  else if (args == "reset")
    reset_timer();
  else
    toggle_timer();
  out.cat(timer_running ? "running" : "stopped");
  return true;
}

std::span<const app::FeatureVerb> WatchesFeature::remote_verbs() const noexcept {
  static constexpr std::array kVerbs{
      app::feature_verb("watch", &WatchesFeature::remote_watch),
      app::feature_verb("watches", &WatchesFeature::remote_watches),
      app::feature_verb("timer", &WatchesFeature::remote_timer)};
  return kVerbs;
}

}  // namespace gz::features
