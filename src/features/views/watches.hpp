#pragma once

#include <array>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

#include "app/feature.hpp"
#include "core/containers.hpp"
#include "core/math.hpp"
#include "core/string.hpp"
#include "platform/memory.hpp"
#include "render/cpu_ui.hpp"

namespace gz::features {

// Stable built-in watch IDs (must stay stable for settings.ini persistence).
enum class BuiltinWatch : u8 {
  X = 0,
  Y = 1,
  Z = 2,
  Speed = 3,
  YSpeed = 4,
  Facing = 5,
  Health = 6,
  Rupees = 7,
  Magic = 8,
  Map = 9,
  Age = 10,
  Frame = 11,
  Timer = 12,
  Lag = 13,
  Action = 14,
  OnGround = 15,
  Airwall = 16,
  JsHeight = 17,
  Safety = 18,
  SafetyFlags = 19,
  TimeOfDay = 20,
  DoorClose = 21,
  Drown = 22,
  FadeOut = 23,
  Respawn = 24,
  DrownState = 25,
  RespawnX = 26,
  RespawnY = 27,
  RespawnZ = 28,
  Count = 29,
};

inline constexpr usize kBuiltinWatchCount = static_cast<usize>(BuiltinWatch::Count);
// The built-in watches that follow one actor chosen in the actor browser (door close, drowning).
inline constexpr u32 kActorWatches =
    (1u << std::to_underlying(BuiltinWatch::DoorClose)) | (1u << std::to_underlying(BuiltinWatch::Drown)) |
    (1u << std::to_underlying(BuiltinWatch::FadeOut)) | (1u << std::to_underlying(BuiltinWatch::Respawn)) |
    (1u << std::to_underlying(BuiltinWatch::DrownState)) | (1u << std::to_underlying(BuiltinWatch::RespawnX)) |
    (1u << std::to_underlying(BuiltinWatch::RespawnY)) | (1u << std::to_underlying(BuiltinWatch::RespawnZ));
constexpr bool actor_watch(BuiltinWatch id) noexcept {
  return std::to_underlying(id) < 32u && ((kActorWatches >> std::to_underlying(id)) & 1u) != 0;
}
inline constexpr usize kWatchLabelMax = 12;
inline constexpr usize kMemoryWatchMax = 16;
inline constexpr usize kWatchListMax = kBuiltinWatchCount + kMemoryWatchMax;

enum class WatchType : u8 {
  U8 = 0,
  I8,
  U16,
  I16,
  U32,
  I32,
  F32,
  Hex32,
  Hex64,
};

enum class InputDisplayStyle : i32 {
  Off = 0,
  Row = 1,
  Pro = 2,
  Minimal = 3,
};

struct MemoryWatch {
  uptr addr = 0;
  WatchType type = WatchType::U8;  // all-zero defaults keep the watch list in .bss
  FixedString<24> label{};
  bool locked = false;
  u64 locked_raw = 0;
};

struct BuiltinWatchEntry {
  BuiltinWatch id = BuiltinWatch::X;
  bool locked = false;
  f64 locked_val = 0.0;
  u32 locked_u32 = 0;
  u8 type = 0;  // index into the watch's display types (watch_types)
  FixedString<kWatchLabelMax + 1> custom_label{};
};

// One row of the watch list: a built-in watch (each at most once) or a memory watch.
struct WatchSlot {
  bool memory = false;
  bool hidden = false;  // kept in the list, not shown on screen
  BuiltinWatch id = BuiltinWatch::X;
  MemoryWatch mem{};
};

// WatchesFeature's watch lists, kept in a separate all-zero global so they stay in .bss (the
// feature has a vptr, which puts its whole object in .data).
struct WatchesStore {
  std::array<BuiltinWatchEntry, kBuiltinWatchCount> builtins{};
  FixedVec<WatchSlot, kWatchListMax> list{};  // in the order shown
};

class WatchesFeature final : public app::Feature {
 public:
  constexpr WatchesFeature() noexcept = default;

  std::string_view name() const noexcept override { return "watches"; }
  void on_init() noexcept override;
  void on_frame(bool menu_open) noexcept override;
  void on_ui_frame(render::CpuUiFrame& ui) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  std::span<const app::FeatureVerb> remote_verbs() const noexcept override;
  bool remote_timer(std::string_view args, StringSink& out) noexcept;
  bool remote_watch(std::string_view args, StringSink& out) noexcept;
  bool remote_watches(std::string_view args, StringSink& out) noexcept;

  // Memory watches, the i-th of them in list order (host-testable).
  bool add_watch(uptr addr, WatchType type, std::string_view label) noexcept;
  void clear_watches() noexcept;
  usize watch_count() const noexcept;
  MemoryWatch* watch_at(usize i) noexcept;
  void apply_locks(platform::IMemory& mem) noexcept;
  // The watch's value, as its type.
  static FixedString<48> format_watch(const MemoryWatch& w, platform::IMemory& mem) noexcept;

  // Built-in watches (all 29).
  static std::string_view builtin_default_name(BuiltinWatch id) noexcept;
  bool builtin_enabled(BuiltinWatch id) const noexcept;
  void set_builtin_enabled(BuiltinWatch id, bool on) noexcept;
  void set_builtin_label(BuiltinWatch id, std::string_view label) noexcept;
  std::string_view builtin_label(BuiltinWatch id) const noexcept;
  void set_builtin_locked(BuiltinWatch id, bool on) noexcept;
  bool builtin_locked(BuiltinWatch id) const noexcept;

  // Jumpslash height read/reset via IMemory.
  static std::optional<f32> read_js_height(uptr link_actor, platform::IMemory& mem) noexcept;
  static bool reset_js_height(uptr link_actor, platform::IMemory& mem) noexcept;
  // "Max" for the float maximum (the value after a load or a reset), "N/A" when unread.
  static void format_js_height(std::optional<f32> height, StringSink& out) noexcept;

  // Timer & 60 Hz lag counter.
  void toggle_timer() noexcept { timer_running = !timer_running; }
  void reset_timer() noexcept {
    timer_ticks_ = 0;
    timer_frames_ = 0;
  }
  void reset_lag() noexcept { lag_frames_ = 0; }
  u32 lag_frames() const noexcept { return lag_frames_; }
  u32 timer_frames() const noexcept { return timer_frames_; }

  enum class WatchAttach : u8 {
    Off = 0,
    AboveWatches = 1,
    BelowWatches = 2,
  };

  bool show_hud = true;
  bool show_timer = false;
  bool timer_running = false;
  render::PanelCorner watches_corner = render::PanelCorner::BottomLeft;
  i32 watches_x = 30;
  i32 watches_y = 600;
  bool input_display_show = false;
  bool input_display_bg = true;
  bool input_display_lstick = true;
  bool input_display_rstick = true;
  bool input_display_buttons = true;
  render::InputDisplayStyle input_display_style = render::InputDisplayStyle::Pro;
  render::InputDisplaySize input_display_size = render::InputDisplaySize::Small;
  WatchAttach input_display_attach = WatchAttach::Off;
  render::PanelCorner input_display_corner = render::PanelCorner::BottomLeft;
  i32 input_display_x = 30;
  i32 input_display_y = 800;

 private:
  // A watch row's buttons, d-left/right picking one, L pressing it.
  enum class Part : u8 { Remove, Show, Wrench, Lock, Label, Type, Up, Down, Count };
  static constexpr usize kParts = static_cast<usize>(Part::Count);

  void ensure_builtins_init() noexcept;
  void format_builtin_value(BuiltinWatch id, StringSink& out) const noexcept;
  void slot_label(const WatchSlot& s, StringSink& out) const noexcept;
  void slot_value(const WatchSlot& s, StringSink& out) const noexcept;
  // The watch's display types and its current one; empty when it has none.
  static std::span<const std::string_view> slot_types(const WatchSlot& s, usize& current) noexcept;
  bool slot_address(const WatchSlot& s, uptr& addr, WatchType& type) const noexcept;
  static bool slot_has_address(const WatchSlot& s) noexcept;
  static bool slot_can_lock(const WatchSlot& s) noexcept;
  bool slot_locked(const WatchSlot& s) const noexcept;
  usize row_parts(const WatchSlot& s, std::span<Part, kParts> out) const noexcept;
  Part row_part(usize i) const noexcept;

  void fill_page(app::MenuBuilder& b) noexcept;
  void rebuild_page() noexcept;
  void format_row(usize i, StringSink& out) const noexcept;
  bool row_cursor(i16& start, i16& len) const noexcept;
  i32 selected_row() const noexcept;
  void set_part(int dir) noexcept;
  void refresh_hints() noexcept;
  void press(usize i) noexcept;
  void remove_row(usize i) noexcept;
  void move_row(usize i, int dir) noexcept;
  bool toggle_lock(usize i) noexcept;
  void next_type(usize i) noexcept;
  void start_custom_edit() noexcept;
  bool custom_edit(u32 pressed, u32 fired) noexcept;
  bool custom_cursor(i16& start, i16& len) const noexcept;
  void format_custom(StringSink& out) const noexcept;

  bool builtins_ready_ = false;
  u16 page_id_ = 0xFFFFu;
  u16 known_page_id_ = 0xFFFFu;
  usize first_row_ = 0;
  usize add_row_ = 0;
  usize built_rows_ = 0;
  u8 part_ = 0;
  bool custom_editing_ = false;
  i32 custom_digit_ = 0;  // -1: on the cancel cross
  uptr custom_addr_ = 0;
  WatchType custom_type_ = WatchType::Hex32;

  FixedString<64> map_name_{"?"};
  Vec3 pos_{};
  bool has_pos_ = false;
  f32 h_speed_ = 0.0f;
  f32 y_speed_ = 0.0f;
  f32 facing_deg_ = 0.0f;
  i32 hp_cur_ = 0;
  i32 hp_max_ = 0;
  bool has_hp_ = false;
  i32 rupees_ = 0;
  i32 magic_ = 0;
  bool is_child_ = true;
  u32 game_frame_ = 0;
  u32 timer_frames_ = 0;
  u64 timer_ticks_ = 0;
  u64 last_cntpct_ = 0;
  u32 lag_frames_ = 0;
  f32 js_height_ = 0.0f;
  bool has_js_height_ = false;
  static WatchesStore& store() noexcept;
};

extern constinit WatchesFeature g_watches;
inline WatchesFeature& watches_feature() noexcept { return g_watches; }

}  // namespace gz::features
