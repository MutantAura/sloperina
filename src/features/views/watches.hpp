#pragma once

#include <string_view>

#include "app/feature.hpp"
#include "core/containers.hpp"
#include "core/math.hpp"
#include "core/string.hpp"
#include "platform/memory.hpp"

namespace gz::features {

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

struct MemoryWatch {
  uptr addr = 0;
  WatchType type = WatchType::U32;
  FixedString<24> label{};
  bool locked = false;
  u64 locked_raw = 0;
  bool visible = true;
};

class WatchesFeature final : public app::Feature {
 public:
  constexpr WatchesFeature() noexcept = default;

  std::string_view name() const noexcept override { return "watches"; }
  void on_frame(bool menu_open) noexcept override;
  void on_hud(render::TextPanel& hud) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  bool add_watch(uptr addr, WatchType type, std::string_view label) noexcept;
  void clear_watches() noexcept { custom_.clear(); }
  usize watch_count() const noexcept { return custom_.size(); }
  MemoryWatch* watch_at(usize i) noexcept { return i < custom_.size() ? &custom_[i] : nullptr; }

  // Apply locked watches and format one watch value over any IMemory (host-testable).
  void apply_locks(platform::IMemory& mem) noexcept;
  static FixedString<48> format_watch(const MemoryWatch& w, platform::IMemory& mem) noexcept;

  bool show_hud = true;
  bool show_timer = false;
  bool timer_running = false;

 private:
  FixedString<64> map_name_{"?"};
  Vec3 pos_{};
  bool has_pos_ = false;
  i32 hp_cur_ = 0;
  i32 hp_max_ = 0;
  bool has_hp_ = false;
  u32 game_frame_ = 0;
  u32 timer_frames_ = 0;
  FixedVec<MemoryWatch, 16> custom_{};
};

WatchesFeature& watches_feature() noexcept;

}  // namespace gz::features
